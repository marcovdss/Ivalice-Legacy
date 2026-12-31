from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from coop_page_support import PageEnv  # noqa: E402

try:
    from lupa.lua55 import LuaRuntime
except ImportError:
    LuaRuntime = None

ROOT = Path(__file__).resolve().parents[1]
COOP = ROOT / 'package/x64/scripts/IvaliceLegacy/coop'

HARNESS = r'''
local module = ...
BASE, WORDS, FLAGS, LOG, SENT = 0x900000, {}, {}, {}, {}
READY, HUMANS, BRIDGE, REPLY, NOW = 3, 1, true, {}, 100000000
local function store() return setmetatable({}, {__index = function(_, at) return WORDS[at] or 0 end,
                                                __newindex = function(_, at, v) WORDS[at] = v end}) end
timers = {}
P = module.create({
  bridge = {is_ready = function() return BRIDGE end,
            get_status = function() READS = (READS or 0) + 1; return {ready_mask = READY, human_members = HUMANS} end,
            use_skill = function(member, action, handle)
              SENT[#SENT + 1] = {member = member, action = action, handle = handle, asked = WORDS[BASE + 80]}
              if REPLY then RESULT = OUTCOMES and OUTCOMES[#SENT]; return #SENT end
              return nil, 'CONFLICT'
            end,
            use_result = function(rid) return rid == #SENT and RESULT or nil end},
  codec = {enums = {ready_bit = {SETTINGS = 1, SKILLS = 2}}},
  memory = {getSymbol = function() return BASE end, u32 = store(), u64 = store()},
  event = {createFlag = function(n, v) FLAGS[n] = v end, setFlag = function(n, v) FLAGS[n] = v end},
  after = function(_, fn) timers[#timers + 1] = fn end, clock = function() return NOW end,
  log = function(t) LOG[#LOG + 1] = t end})
WORDS[BASE] = 0x31414C49
function offer(age_ms, step, ...)
  local list = {...}
  WORDS[BASE + 4], WORDS[BASE + 8] = (WORDS[BASE + 4] or 0) + 2, #list
  for i, member in ipairs(list) do
    local at = BASE + 16 + (i - 1) * 16
    WORDS[at], WORDS[at + 4], WORDS[at + 8] = member | step << 8 | (208 + member * 3) << 16, 77, age_ms
  end
end
function tick(n)
  for _ = 1, n or 1 do
    local t = timers
    timers, NOW = {}, NOW + 250000
    if not still then for i = 1, WORDS[BASE + 8] or 0 do local at = BASE + 8 + i * 16; WORDS[at] = (WORDS[at] or 0) + 250 end end
    for _, fn in ipairs(t) do fn() end
  end
end
P.start()
'''


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class AllyAnswerTest(unittest.TestCase):
    def run_lua(self, code):
        lua = LuaRuntime(unpack_returned_tuples=True)
        load = lua.eval('function(src, name) return assert(load(src, "@" .. name, "t", _ENV)) end')
        load(HARNESS, 'harness')(load((COOP / 'class_skills.lua').read_text(encoding='utf-8'), 'class_skills')())
        return lua.execute(code)

    def test_the_skill_script_hears_whether_the_module_is_ready(self):
        got = self.run_lua('''
          tick(); local on = FLAGS['IvaliceLegacy.skills.site']
          READY = 1; tick(4); local gone = FLAGS['IvaliceLegacy.skills.site']
          READY = 3; tick(4); BRIDGE = false; tick(4)
          return on, gone, FLAGS['IvaliceLegacy.skills.site']
        ''')
        self.assertEqual(got, (1, 0, 0))

    def test_an_ally_waits_and_then_answers_once(self):
        got = self.run_lua('''
          offer(2000, 1, 2); tick(); local early = #SENT
          offer(2600, 1, 2); tick(); offer(2900, 1, 2); tick(4)
          return early, #SENT, SENT[1].member, SENT[1].action, SENT[1].handle, SENT[1].asked
        ''')
        self.assertEqual(got, (0, 1, 2, 214, 77, 2 | 214 << 16))

    def test_a_player_who_could_answer_gets_longer(self):
        got = self.run_lua('''
          HUMANS = 0x3
          offer(4300, 1, 1, 2); tick(2); local early = #SENT
          tick()
          return early, #SENT, SENT[1].member
        ''')
        self.assertEqual(got, (0, 1, 2))

    def test_a_character_a_player_controls_is_never_sent(self):
        self.assertEqual(self.run_lua('HUMANS = 0x6; offer(7000, 1, 1, 2); tick(8); return #SENT'), 0)

    def test_nobody_is_sent_while_it_is_unknown_who_plays(self):
        self.assertEqual(self.run_lua('HUMANS = 0; offer(7000, 1, 2); tick(8); return #SENT'), 0)

    def test_the_next_ally_goes_when_the_first_order_led_to_nothing(self):
        got = self.run_lua('''
          offer(2600, 1, 2, 3); tick(2); offer(5000, 1, 2, 3); tick(8); local one = #SENT
          offer(6900, 1, 2, 3); tick(9)
          return one, #SENT, SENT[2].member
        ''')
        self.assertEqual(got, (1, 2, 3))

    def test_a_new_link_starts_the_wait_again(self):
        got = self.run_lua('''
          offer(2600, 1, 2); tick(2); offer(300, 2, 3); tick(2); local early = #SENT
          offer(2600, 2, 3); tick()
          return early, #SENT, SENT[2].member
        ''')
        self.assertEqual(got, (1, 2, 3))

    def test_a_refusal_clears_the_mark_and_passes_on(self):
        got = self.run_lua('''
          REPLY = false
          offer(2600, 1, 2, 3); tick(2); local mark = WORDS[BASE + 88]; tick(6)
          return mark, #SENT, #LOG
        ''')
        self.assertEqual(got, (0, 2, 2))

    def test_an_ally_in_mid_swing_is_asked_again_shortly(self):
        got = self.run_lua('''
          OUTCOMES = {'ACTING', 'ACTING', 'SENT'}
          offer(2600, 1, 2); tick(2); local mark = WORDS[BASE + 88]
          tick(); local cleared = WORDS[BASE + 88]
          tick(8)
          return mark ~= 0, cleared, #SENT, SENT[3].member, WORDS[BASE + 88] ~= 0
        ''')
        self.assertEqual(got, (True, 0, 3, 2, True))

    def test_another_ally_goes_at_once_when_the_first_is_busy(self):
        got = self.run_lua('''
          OUTCOMES = {'ACTING', 'SENT'}
          offer(2600, 1, 2, 3); tick(3)
          return #SENT, SENT[2].member
        ''')
        self.assertEqual(got, (2, 3))

    def test_an_ally_who_cannot_pay_is_not_asked_again_for_this_link(self):
        got = self.run_lua("OUTCOMES = {'ADMISSION'}; offer(2600, 1, 2); tick(20); return #SENT, WORDS[BASE + 88]")
        self.assertEqual(got, (1, 0))

    def test_an_order_without_a_result_is_given_up(self):
        got = self.run_lua('''
          offer(2600, 1, 2, 3); tick(10); local one = #SENT; tick(10)
          return one, #SENT
        ''')
        self.assertEqual(got, (1, 2))

    def test_nobody_is_sent_while_the_battle_stands_still(self):
        got = self.run_lua('''
          OUTCOMES = {'SENT', 'SENT'}
          still = true
          offer(2600, 1, 2, 3); tick(8); local paused = #SENT
          still = false; tick(); local first = #SENT
          still = true; tick(40); local held = #SENT
          still = false; tick(14); local before = #SENT; tick(3)
          return paused, first, held, before, #SENT
        ''')
        self.assertEqual(got, (0, 1, 1, 1, 2))

    def test_a_half_written_block_is_left_alone(self):
        self.assertEqual(self.run_lua('offer(7000, 1, 2); WORDS[BASE + 4] = 3; tick(4); return #SENT'), 0)

    def test_the_status_is_read_once_a_second(self):
        self.assertEqual(self.run_lua('tick(40); return READS'), 10)

    def test_both_scripts_name_the_same_layout(self):
        lua = LuaRuntime(unpack_returned_tuples=True)
        lua.execute('loadfile = function() return function() return {} end end')
        load = lua.eval('function(src) return load(src, "@m", "t", _ENV)() end')
        ours = load((COOP / 'class_skills.lua').read_text(encoding='utf-8'))
        writer = load((ROOT / 'prototypes/signature_skills.lua').read_text(encoding='utf-8'))
        self.assertEqual((ours.SHARE_SYMBOL, ours.SITE), (writer.SHARE_SYMBOL, writer.SITE))
        for key in ours.SHARE:
            self.assertEqual(ours.SHARE[key], writer.SHARE[key], key)
        page = load((COOP / 'page.lua').read_text(encoding='utf-8'))
        self.assertEqual(page.SKILLS_FILE, writer.SETTINGS_FILE)
        self.assertEqual(page.SKILLS_MODE, writer.STATE.mode)
        for key in ('enabled', 'allies'):
            self.assertEqual((page.SKILLS_REQUEST[key], page.SKILLS_STATE[key]), (writer.REQUEST[key], writer.STATE[key]))


@unittest.skipIf(LuaRuntime is None, 'requires Lupa Lua5.5')
class SwitchTest(unittest.TestCase):
    FLAGS = '''
      FLAGS = {}
      event = {createFlag = function(n, v) if FLAGS[n] == nil then FLAGS[n] = v end return true end,
               setFlag = function(n, v) FLAGS[n] = v return true end, getFlag = function(n) return FLAGS[n] end}
      config = {loadJson = function() return SAVED end}
    '''

    def page(self, code=''):
        env = PageEnv(pre=lambda lua: lua.execute(self.FLAGS + code))
        return env, env.lua.globals()

    def test_the_rows_show_the_saved_choice_until_the_script_answers(self):
        env, g = self.page('SAVED = {enabled = 0, allies = 1, chosen = 1}')
        self.assertEqual((env.page_mod.skillsValue('enabled'), env.page_mod.skillsValue('allies')), (0, 1))
        self.assertEqual(g.FLAGS['IvaliceLegacy.skills.enabled'], 0)
        g.FLAGS['IvaliceLegacy.skills.state.enabled'] = 1
        self.assertEqual(env.page_mod.skillsValue('enabled'), 1)

    def test_a_change_goes_out_as_a_request(self):
        env, g = self.page("FLAGS['IvaliceLegacy.skills.state.enabled'] = 1")
        self.assertTrue(env.page_mod.skillsSet('enabled', 0))
        self.assertEqual(g.FLAGS['IvaliceLegacy.skills.enabled'], 0)

    def test_it_says_why_a_switch_cannot_move(self):
        env, g = self.page()
        self.assertEqual(env.page_mod.skillsSet('enabled', 1), (False, 'Class skills are not running.'))
        g.FLAGS['IvaliceLegacy.skills.state.enabled'] = 0
        g.FLAGS['IvaliceLegacy.skills.state.mode'] = 'refused'
        self.assertIn('Another mod', env.page_mod.skillsSet('enabled', 1)[1])


if __name__ == '__main__':
    unittest.main()
