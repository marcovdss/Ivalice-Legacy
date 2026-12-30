from __future__ import annotations

import re
import unittest

from coop_menu_double import MENU_DOUBLE
from coop_page_support import LUA, PageEnv, LuaRuntime

SEAT_ACTIONS = ['TOGGLE_CONTROL', 'MOVE_UP', 'MOVE_DOWN', 'MOVE_LEFT', 'MOVE_RIGHT', 'WALK_RUN', 'FLEE', 'BATTLE_MENU',
                'MENU_UP', 'MENU_DOWN', 'MENU_LEFT', 'MENU_RIGHT', 'TARGET_PREV', 'TARGET_NEXT', 'QUICKENING', 'CONFIRM',
                'CANCEL', 'PARTY', 'PAUSE', 'IDENTIFY']
P1_ACTIONS = ['MENU_UP', 'MENU_DOWN', 'MENU_LEFT', 'MENU_RIGHT', 'CONFIRM', 'CANCEL', 'PARTY', 'PAUSE', 'IDENTIFY']
SUBSYSTEMS = ['inputIsolation', 'movement', 'party', 'camera', 'firewallMenus', 'wait', 'render', 'targetsCards']


def controls_page(i):
    actions = SEAT_ACTIONS if i > 1 else P1_ACTIONS
    rows = [(f'opCancelControls{i}', 'button')] + [(f'bind{i}_{a}', 'statusButton') for a in actions]
    return (f'controls{i}', 'submenu', rows + [(f'bindReset{i}', 'button')])


def player_page(i):
    rows = [(f'opCancelPlayer{i}', 'button'), (f'seatPad{i}', 'statusButton'), (f'seatCharacter{i}', 'carousel')]
    return (f'player{i}', 'submenu', rows + ([(f'seatPark{i}', 'toggle'), (f'seatIssue{i}', 'statusButton')] if i > 1 else []))


TREE = [
    ('status', 'statusButton'),
    ('coop', 'toggle'),
    ('safetyWarn', 'statusButton'),
    ('opCancel', 'button'),
    ('players', 'submenu', [('opCancelPlayers', 'button'), player_page(1), player_page(2), player_page(3), player_page(4),
                            ('keyboardSeat', 'carousel')]),
    ('online', 'submenu', [('onlineStatus', 'statusButton'), ('onlineAsks', 'statusButton'), ('onlineLetPlay', 'button'),
                           ('onlineLetAll', 'button'), ('onlineNo', 'button')] +
     [row for i in (1, 2, 3) for row in [(f'onlineFriend{i}', 'statusButton'), (f'onlineExtra{i}', 'toggle'), (f'onlineRemove{i}', 'statusButton')]] +
     [('onlineRoute', 'carousel'), ('onlineHost', 'button'), ('onlineConnect', 'button'),
      ('onlineStop', 'button'), ('onlineLeave', 'button')]),
    ('play', 'submenu', [('sharedCamera', 'toggle'), ('guestInteractions', 'toggle'), ('townView', 'carousel'),
                         ('waitPause', 'carousel'), ('guestPause', 'toggle'), ('jobGrowth', 'toggle'),
                         ('classSkills', 'toggle'), ('allyAnswers', 'toggle')]),
    ('hud', 'submenu', [
        ('hudStatus', 'statusButton'),
        ('hudPreset', 'carousel'),
        ('hudTheme', 'statusButton'),
        ('hudStatusIcons', 'carousel'),
        ('hudElements', 'submenu', [('hud_partyTimers', 'toggle'), ('hud_guestCursors', 'toggle'),
                                    ('hud_seatLines', 'toggle'), ('hud_circlesOff', 'toggle'),
                                    ('hud_seatDiamonds', 'toggle'), ('hud_battleLog', 'toggle'),
                                    ('hud_targetInfo', 'toggle')]),
        ('hudLog', 'submenu', [('hudLogCompact', 'carousel'), ('hudLogExpanded', 'carousel'), ('hudLogFade', 'carousel'),
                               ('hudLogExpand', 'carousel'), ('hudLogFilter', 'carousel'), ('hudLogSeat', 'carousel')]),
        ('colourMode', 'carousel')]),
    ('controls', 'submenu', [('killSwitch', 'statusButton'), ('opCancelControls', 'button')] +
     [controls_page(i) for i in range(1, 5)]),
    ('safety', 'submenu', [('safetyVision', 'statusButton'), ('safetyManifesto', 'statusButton'),
                           ('safetyRestore', 'button'), ('safetyResult', 'statusButton')]),
    ('advanced', 'submenu', [
        ('keepRunning', 'toggle'), ('moduleOn', 'toggle'),
        ('diagInteractions', 'statusButton'), ('devMode', 'toggle'),
        ('devOptions', 'submenu', [
            ('diagModule', 'statusButton'), ('statusArmed', 'statusButton'), ('diagFile', 'statusButton'),
            ('logPath', 'statusButton'), ('logLevel', 'toggle'),
            ('resistObserve', 'toggle'), ('resistClockLog', 'toggle')])]),
]

# The player-facing value rows: id -> (label, options, default index). The shipped defaults are the native defaults.
VALUE_ROWS = {
    'coop': ('Co-op', ['Off', 'On'], 1),
    'seatCharacter1': ('Player 1 character', ['Auto', 'Last used'], 0),
    'seatCharacter2': ('Player 2 character', ['Auto', 'Last used'], 1),
    'seatCharacter3': ('Player 3 character', ['Auto', 'Last used'], 1),
    'seatCharacter4': ('Player 4 character', ['Auto', 'Last used'], 0),
    'seatPark2': ('Player 2 takes part', ['Parked', 'Joined'], 1),
    'seatPark3': ('Player 3 takes part', ['Parked', 'Joined'], 1),
    'seatPark4': ('Player 4 takes part', ['Parked', 'Joined'], 1),
    'keyboardSeat': ('Keyboard and mouse', ['None', 'Player 1', 'Player 2', 'Player 3', 'Player 4'], 2),
    **{f'onlineExtra{i}': ('People, doors and shops', ['No', 'Yes'], 0) for i in (1, 2, 3)},
    'onlineRoute': ('Play over', ['Steam', 'This network'], 0),
    'sharedCamera': ('Shared camera', ['Off', 'On'], 1),
    'guestInteractions': ('Guests use doors, chests, NPCs and shops', ['Off', 'On'], 1),
    'townView': ('Towns show', ['Players only', 'Whole party'], 0),
    'waitPause': ('Wait mode pauses', ['Only when all are in a menu', 'When any player is in a menu'], 0),
    'guestPause': ('Guests may pause', ['No', 'Yes'], 1),
    'jobGrowth': ('Job growth', ['Off', 'On'], 1),
    'classSkills': ('Class skills', ['Off', 'On'], 1),
    'allyAnswers': ('Allies answer chains', ['Off', 'On'], 1),
    'hudPreset': ('Battle HUD', ['Off', 'Light', 'Standard', 'Full', 'Custom'], 2),
    'hudStatusIcons': ('Status icons', ['Our icons', 'Vanilla', 'Improved vanilla'], 2),
    'hud_partyTimers': ('Party timers', ['Off', 'On'], 0),
    'hud_guestCursors': ('Guest cursors', ['Off', 'On'], 1),
    'hud_seatLines': ('Target lines', ['Off', 'On'], 1),
    'hud_circlesOff': ('Target circle', ['Off', 'On'], 1),
    'hud_seatDiamonds': ('Seat diamonds', ['Off', 'On'], 1),
    'hud_battleLog': ('Battle log', ['Off', 'On'], 1),
    'hud_targetInfo': ('Target info', ['Off', 'On'], 1),
    'hudLogCompact': ('Compact lines', [str(n) for n in range(1, 9)], 4),
    'hudLogExpanded': ('Expanded lines', [str(n) for n in range(5, 21)], 15),
    'hudLogFade': ('Fade time', [f'{n} s' for n in range(3, 16)], 3),
    'hudLogExpand': ('Expand button', ['None', 'A', 'B', 'X', 'Y', 'LB', 'RB', 'Back', 'Start', 'L3', 'R3', 'D-pad Up',
                                       'D-pad Down', 'D-pad Left', 'D-pad Right', 'LT', 'RT', 'Left stick Up',
                                       'Left stick Down', 'Left stick Left', 'Left stick Right', 'Right stick Up',
                                       'Right stick Down', 'Right stick Left', 'Right stick Right'], 0),
    'hudLogFilter': ('Log shows', ['All', 'Party', 'Foes', 'Statuses', 'One player'], 0),
    'hudLogSeat': ('Log player', ['Player 1', 'Player 2', 'Player 3', 'Player 4'], 0),
    'colourMode': ('Player colours', ['By character', 'By player'], 0),
    'keepRunning': ('Keep running in background', ['Off', 'On'], 1),
    'moduleOn': ('Start co-op with the game', ['Off', 'On'], 1),
    'devMode': ('Developer options', ['Off', 'On'], 0),
    'logLevel': ('Log detail', ['Normal', 'Verbose'], 0),
    'resistObserve': ('Status resistance: observe only', ['Off', 'On'], 0),
    'resistClockLog': ('Status resistance: clock log', ['Off', 'On'], 0),
}


def walk(rows):
    for r in rows:
        yield r
        if len(r) == 3:
            yield from walk(r[2])


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class TreeTest(unittest.TestCase):
    def setUp(self):
        self.env = PageEnv()

    def test_the_exact_tree(self):
        self.assertEqual(self.env.tree(), TREE)

    def test_the_row_counts(self):
        tree = self.env.tree()
        top = {r[0]: r for r in tree}
        self.assertEqual([r[0] for r in tree if r[1] == 'submenu'], ['players', 'online', 'play', 'hud', 'controls', 'safety', 'advanced'])

        def leaves(rows):
            return [r for r in rows if r[1] not in ('submenu', 'button')]

        first_level = (leaves(tree) + leaves(top['players'][2]) + leaves(top['play'][2]) + leaves(top['hud'][2]) +
                       [x for r in top['players'][2] if r[1] == 'submenu' for x in leaves(r[2])])
        self.assertEqual(len(first_level), 2 + 1 + 1 + 11 + 8 + 5 + 3, 'status, co-op, the hidden settings warning; keyboard; P1 two rows and 3 x 3 player rows; 8 rules; 5 HUD rows (status, preset, theme, status icons, colours); 3 guest checks')
        player_facing = [r for r in walk([x for x in tree if x[0] not in ('controls', 'advanced')])
                         if r[1] not in ('submenu', 'button')]
        self.assertEqual(len(player_facing), 2 + 1 + 1 + 11 + 8 + 5 + 7 + 6 + 3 + 3 + 12,
                         'with the Online page, the Elements and Battle log pages and the Safety page (three status rows, no button)')
        for page_id in ('players', 'online', 'play', 'hud', 'controls', 'safety', 'advanced'):
            for r in walk(top[page_id][2]):
                if r[1] == 'submenu':
                    self.assertLessEqual(len(r[2]), 25, r[0] + ' stays a page the Mod Menu takes')

    def test_ids_are_unique_and_registered_once(self):
        ids = [r[0] for r in walk(self.env.tree())]
        self.assertEqual(len(ids), len(set(ids)))
        self.assertEqual(len(list(self.env.menu.rows.keys())), len(ids))

    def test_value_rows(self):
        env = self.env
        seen = set()
        for r in walk(env.tree()):
            if r[1] in ('toggle', 'carousel'):
                seen.add(r[0])
                self.assertIn(r[0], VALUE_ROWS, f'{r[0]} has no expectation')
        self.assertEqual(seen, set(VALUE_ROWS))
        for rid, (label, options, default) in VALUE_ROWS.items():
            row = env.row(rid)
            self.assertEqual(row.label, label, rid)
            self.assertEqual(env.options(rid), options, rid)
            self.assertEqual(row.default, default, rid)

    def test_toggles_list_off_before_on(self):
        pairs = {('Off', 'On'), ('Parked', 'Joined'), ('No', 'Yes'), ('Disarmed', 'Armed'), ('Normal', 'Verbose')}
        for r in walk(self.env.tree()):
            if r[1] == 'toggle':
                self.assertIn(tuple(self.env.options(r[0])), pairs, r[0])

    def test_removed_rows_are_gone(self):
        ids = {r[0] for r in walk(self.env.tree())}
        gone = ['statusDetail', 'coopLive', 'guestsParked', 'fullRoster', 'seats', 'colours', 'sounds', 'battleHud',
                'diagnostics', 'seatToggleKey2', 'seatState2', 'seatPark1', 'hudIdentify1',
                'hudIdentify2', 'hudOn', 'visionMinimap', 'visionOverheadHp', 'visionOverheadStatus', 'visionCombatLog',
                'hudDividerVision', 'playerColour1', 'characterColour_VAAN', 'uiSounds1', 'uiSounds2', 'seatDivider1',
                'hud_partyShrink', 'hud_aoeRing']
        for g in gone:
            self.assertNotIn(g, ids, g)
        self.assertFalse([i for i in ids if i.startswith(('playerColour', 'characterColour', 'uiSounds', 'vision'))])
        dividers = [r for r in walk(self.env.tree()) if r[1] == 'divider']
        self.assertEqual(dividers, [])

    def test_every_leaf_row_has_a_help_text_and_the_texts_are_right(self):
        env = self.env
        texts = {}
        for r in walk(env.tree()):
            if r[1] == 'submenu':
                continue
            row = env.row(r[0])
            help_text = row.help
            self.assertTrue(isinstance(help_text, str) and len(help_text) > 15, f'{r[0]} has no help')
            self.assertTrue(help_text.isascii() and row.label.isascii(), r[0])
            texts[r[0]] = help_text
        everything = ' '.join(texts.values()) + (LUA / 'page.lua').read_text(encoding='utf-8')
        for wrong in ('Seats page', 'Co-op right now', 'Bisect switch for the session', 'The log file has the details',
                      'Works solo and with co-op off too', 'Applies from the next launch.\n'):
            self.assertNotIn(wrong, everything, wrong)
        restart = [i for i, t in texts.items() if re.search(r'next launch|restart the game', t, re.I)]
        self.assertEqual(restart, ['safetyVision', 'safetyManifesto', 'safetyRestore', 'safetyResult', 'moduleOn'],
                         'only the start-with-the-game switch and the Safety rows (other mods apply at start) say restart')
        self.assertIn('restart the game', texts['moduleOn'])
        self.assertIn('not when co-op is Off at start', texts['keepRunning'])
        self.assertIn('Windowed and borderless only', texts['keepRunning'])
        self.assertIn('controller keeps working', texts['keepRunning'])
        self.assertIn('no restart', texts['coop'])
        self.assertIn('F8', texts['coop'])
        self.assertIn('hook.log', texts['logPath'])
        self.assertIn('Off at each launch', texts['resistObserve'])
        self.assertIn('Seat diamonds is Off', texts['bind1_IDENTIFY'])
        self.assertIn('Seat diamonds is Off', texts['bind2_IDENTIFY'])
        self.assertIn('does the same during play', texts['seatPark2'])
        self.assertIn('seat colour', texts['colourMode'])
        self.assertIn('not a regular', texts['colourMode'])          # guests that are not regulars use the seat colour
        self.assertIn('Identify', texts['hud_seatDiamonds'])
        self.assertIn('Player 1 can always pause', texts['guestPause'])
        self.assertIn('gateways', texts['guestInteractions'])
        self.assertIn('Player 1 only', texts['sharedCamera'])
        self.assertIn('Wait', texts['waitPause'])

    def test_registration_holds_for_the_blocked_views_too(self):
        mod = self.env.page_mod
        hidden = list(mod.SETTINGS_ROWS.values())
        self.assertEqual(hidden, ['coop', 'players', 'play', 'hud', 'controls', 'keepRunning'])
        self.assertNotIn('advanced', hidden)
        self.assertNotIn('moduleOn', hidden, 'the start-with-the-game switch stays reachable to bring the module back')


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class MenuRulesTest(unittest.TestCase):

    def setUp(self):
        self.env = PageEnv()
        self.mm = self.env.menu

    def refused(self, call, *args):
        with self.assertRaises(Exception) as cm:
            call('IvaliceLegacyCoop', *args)
        return str(cm.exception)

    def test_set_active_only_on_value_rows(self):
        self.mm.setActive('IvaliceLegacyCoop', 'coop', True)                 # a toggle: fine
        self.mm.setActive('IvaliceLegacyCoop', 'hudPreset', False)           # a carousel: fine
        for row in ('status', 'seatPad2', 'bind2_CONFIRM', 'killSwitch', 'opCancel', 'players', 'devOptions'):
            text = self.refused(self.mm.setActive, row, True)
            self.assertIn('it is not an owned value row', text, row)
            self.assertIn(f"IvaliceLegacyCoop.{row}", text)
        self.assertEqual(len(self.env.calls.refusals), 7)

    def test_the_other_calls_check_their_row_type_and_values(self):
        mm = self.mm
        self.assertIn('not a status row', self.refused(mm.setStatus, 'coop', 'x'))
        self.assertIn('not a value row', self.refused(mm.setValue, 'status', 0))
        self.assertIn('has no option 2', self.refused(mm.setValue, 'coop', 2))
        self.assertIn('not a value row', self.refused(mm.getValue, 'seatPad2'))
        self.assertIn('is not a registered row', self.refused(mm.setVisible, self.env.lua.table_from({'nowhere': True})))
        mm.setValue('IvaliceLegacyCoop', 'coop', 0)
        self.assertEqual(mm.getValue('IvaliceLegacyCoop', 'coop'), 0, 'getValue returns what was set')

    def test_registration_rules(self):
        lua = self.env.lua
        run = lua.eval('''function(src, ...) return assert(load(src, "@t", "t", _ENV))(...) end''')
        def register(rows):
            return run(MENU_DOUBLE + 'local calls = {}; local mm = newMenu(calls); return pcall(mm.addTable, ...)',
                       lua.table_from({'id': 'x', 'schema': rows}))
        ok = lua.eval('function() return {{id = "a", label = "A", type = "toggle", options = {"Off", "On"}, default = 0, callback = function() end}} end')
        self.assertEqual(register(ok())[0], True)
        dup = lua.eval('function() local r = {id = "a", label = "A", type = "toggle", options = {"Off", "On"}, default = 0, callback = function() end}; return {r, r} end')
        self.assertEqual(register(dup())[0], False, 'an id twice')
        bad = lua.eval('function() return {{id = "a", label = "A", type = "toggle", options = {"Off", "On"}, default = 2, callback = function() end}} end')
        self.assertEqual(register(bad())[0], False, 'a default outside the options')
        nocb = lua.eval('function() return {{id = "a", label = "A", type = "toggle", options = {"Off", "On"}, default = 0}} end')
        self.assertEqual(register(nocb())[0], False, 'a value row without a callback')


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class RefreshTest(unittest.TestCase):

    def setUp(self):
        self.env = PageEnv()
        self.P, self.calls, self.mm = self.env.P, self.env.calls, self.env.menu

    def view(self, kind, text='x', **extra):
        self.P.view = self.env.lua.table_from({'kind': kind, 'text': text, **extra})

    def settle(self):
        for _ in range(3):
            self.P.refresh()

    def test_the_first_refresh_and_the_start_have_no_refusals(self):
        self.assertEqual(list(self.calls.refusals.values()), [])
        self.P.refresh()
        self.assertEqual(list(self.calls.refusals.values()), [])

    def test_set_active_goes_only_to_toggles_and_carousels(self):
        env = self.env
        for ready in (False, True):
            if ready:
                env.go_ready()
            self.settle()
            sent = [i for i in env.menu.rows if env.menu.rows[i].active is not None]
            self.assertTrue(sent, 'some value rows were greyed or released')
            for i in sent:
                self.assertIn(env.menu.rows[i].type, ('toggle', 'carousel'), i)
        self.assertEqual(list(self.calls.refusals.values()), [])

    def test_greying_follows_the_module_and_the_file(self):
        env, rows = self.env, self.env.menu.rows
        self.settle()
        for rid in ('sharedCamera', 'hudPreset', 'coop', 'keepRunning'):
            self.assertIs(rows[rid].active, False, f'{rid}: no module yet')
        for rid in ('moduleOn', 'devMode'):
            self.assertIsNone(rows[rid].active, f'{rid} is never greyed: it can bring the module back')
        env.go_ready()
        self.settle()
        for rid in ('sharedCamera', 'hudPreset', 'coop', 'keepRunning', 'seatPark2'):
            self.assertIs(rows[rid].active, True, rid)
        env.store.readOnly = True
        self.settle()
        self.assertIs(rows['sharedCamera'].active, False, 'a read-only file greys the settings')
        self.assertIs(rows['coop'].active, True, 'the live switch is a command, not a setting: not greyed by the file')

    def test_every_view_and_flag_redraws_without_refusals(self):
        env = self.env
        env.go_ready()
        for kind in ('ok', 'starting', 'missing', 'unsupported', 'blocked', 'disabled', 'fault', 'switched_off'):
            self.view(kind, residue=(kind == 'ok'), interactionsFailed=(kind == 'ok'))
            self.settle()
        env.store.state.diagnostics.developer = True
        env.store.state.battleHud.log.filter = 'MINE'
        env.flows.pending = env.lua.table()
        env.flows.killed = True
        self.settle()
        env.flows.pending = None
        env.flows.killed = False
        env.store.state.diagnostics.developer = False
        self.settle()
        self.assertEqual(list(self.calls.refusals.values()), [])

    def test_an_unchanged_page_sends_nothing(self):
        self.env.go_ready()
        self.view('ok', 'Ready')
        self.settle()
        counts = {k: v for k, v in self.calls.counts.items()}
        self.settle()
        self.assertEqual({k: v for k, v in self.calls.counts.items()}, counts)

    def test_values_follow_the_store(self):
        env, rows, st = self.env, self.env.menu.rows, self.env.store
        st.state.play.waitPause = 'ANY'
        st.state.play.townView = 'PARTY'
        st.state.play.guestPause = False
        st.state.seats[3].parked = True
        st.state.seats[4].character = 'AUTO'
        st.state.keyboardSeat = 4
        self.env.flows.killed = True
        self.settle()
        self.assertEqual([rows[i].value for i in ('waitPause', 'townView', 'guestPause', 'seatPark3', 'seatCharacter4',
                                                  'keyboardSeat', 'coop')], [1, 1, 0, 0, 0, 4, 0])

    def test_the_developer_page_and_the_status_rows_are_shown_or_hidden(self):
        env, rows = self.env, self.env.menu.rows
        self.view('ok')
        self.settle()
        self.assertIs(rows['devOptions'].visible, False)
        env.store.state.diagnostics.developer = True
        self.settle()
        self.assertIs(rows['devOptions'].visible, True)
        self.view('missing')
        self.settle()
        self.assertIs(rows['players'].visible, False)
        self.assertIs(rows['keepRunning'].visible, False)
        self.view('disabled')
        self.settle()
        self.assertIs(rows['players'].visible, True)
        self.assertIsNone(rows['advanced'].visible, 'Advanced is never hidden')


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class RowBehaviourTest(unittest.TestCase):

    def setUp(self):
        self.env = PageEnv()
        self.P, self.st = self.env.P, self.env.store

    def change(self, rid, value):
        self.P.onChange('IvaliceLegacyCoop', rid, value)

    def test_the_play_rows(self):
        st = self.st.state
        self.assertEqual((st.play.sharedCamera, st.play.guestInteractions, st.play.townView, st.play.waitPause,
                          st.play.guestPause), (True, True, 'PLAYERS', 'ALL', True))
        self.change('sharedCamera', 0)
        self.change('guestInteractions', 0)
        self.change('townView', 1)
        self.change('waitPause', 1)
        self.change('guestPause', 0)
        st = self.st.state
        self.assertEqual((st.play.sharedCamera, st.play.guestInteractions, st.play.townView, st.play.waitPause,
                          st.play.guestPause), (False, False, 'PARTY', 'ANY', False))
        decode = self.env.lua.eval("""function(C, T) local r = C.decode('ilc_settings', T.encode(T.state, 1))
            return {r.shared_camera, r.guest_interactions, r.town_view, r.wait_pause, r.guest_pause} end""")
        self.assertEqual([decode(self.env.C, self.st)[k] for k in range(1, 6)], [0, 0, 1, 1, 0])
        self.change('waitPause', 0)
        self.assertEqual(self.st.state.play.waitPause, 'ALL')

    def test_the_hud_theme_row_cycles_the_themes(self):
        P, st = self.P, self.st
        self.assertEqual(st.state.battleHud.theme, '')
        self.assertEqual(P.themeText(), 'Bold Modern')
        seen = []
        for _ in range(3):
            P.nextTheme()
            seen.append(st.state.battleHud.theme)
        self.assertEqual(seen, ['legacy-humanist', 'legacy-crisp', ''], 'wraps back to the default')
        decode = self.env.lua.eval("""function(C, T) local r = C.decode('ilc_settings', T.encode(T.state, 1))
            return r.hud_theme end""")
        st.state.battleHud.theme = 'legacy-crisp'
        raw = decode(self.env.C, st)
        raw = raw.encode('latin-1') if isinstance(raw, str) else bytes(raw)
        self.assertEqual(raw, b'legacy-crisp' + bytes(20))
        self.assertEqual(P.themeText(), 'Crisp Vanilla')
        # Native's list with a player theme in it.
        self.env.go_ready()
        entries = self.env.lua.eval("""function() return {count = 4, refused = 0, scans = 1, entries = {
            {id = 'legacy-bold', name = 'Bold Modern', flags = 3}, {id = 'legacy-humanist', name = 'Refined Vanilla', flags = 1},
            {id = 'legacy-crisp', name = 'Crisp Vanilla', flags = 1}, {id = 'my-theme', name = 'My Theme', flags = 0}}} end""")
        self.env.bridge.get_themes = self.env.lua.eval('function(f) return function() return f() end end')(entries)
        P.themesAt = None
        P.themeList()   # read native's list once (cached), then the store pushes offline as in the other row tests
        self.env.bridge.is_ready = self.env.lua.eval('function() return false end')
        P.nextTheme()
        self.assertEqual(st.state.battleHud.theme, 'my-theme')
        self.assertEqual(P.themeText(), 'My Theme', 'native has not applied the choice yet: the chosen name')
        st.state.battleHud.theme = 'gone-theme'
        self.assertEqual(P.themeText(), 'gone-theme (not found; using default)')

    def test_the_hud_theme_row_says_when_native_fell_back(self):
        P, st = self.P, self.st
        lists = self.env.lua.eval("""function(flags_bold, flags_mine) return {count = 4, refused = 0, scans = 1, entries = {
            {id = 'legacy-bold', name = 'Bold Modern', flags = flags_bold},
            {id = 'legacy-humanist', name = 'Refined Vanilla', flags = 1},
            {id = 'legacy-crisp', name = 'Crisp Vanilla', flags = 1},
            {id = 'my-theme', name = 'My Theme', flags = flags_mine}}} end""")
        st.state.battleHud.theme = 'my-theme'
        for bold, mine, text in ((1 | 2 | 4, 8, 'My Theme (using default)'),   # asked for, default drawn
                                 (1 | 2, 4 | 8, 'My Theme'),                    # asked for and drawn
                                 (1 | 2 | 4 | 8, 0, 'My Theme')):               # not applied yet: no claim
            with self.subTest(bold=bold, mine=mine):
                P.themes = lists(bold, mine)
                P.themesAt = 0
                P.now = 0
                self.assertEqual(P.themeText(), text)
        st.state.battleHud.theme = ''
        P.themes = lists(1 | 2 | 4 | 8, 0)
        self.assertEqual(P.themeText(), 'Bold Modern')

    def test_using_default_only_when_the_default_is_drawn(self):
        P, st = self.P, self.st
        lists = self.env.lua.eval("""function(fb, fh, fc, fm) return {count = 4, refused = 0, scans = 1, entries = {
            {id = 'legacy-bold', name = 'Bold Modern', flags = fb},
            {id = 'legacy-humanist', name = 'Refined Vanilla', flags = fh},
            {id = 'legacy-crisp', name = 'Crisp Vanilla', flags = fc},
            {id = 'my-theme', name = 'My Theme', flags = fm}}} end""")
        for chosen, flags, text in (
                ('my-theme', (1 | 2 | 4, 1, 1, 8), 'My Theme (using default)'),        # control: the default drawn
                ('my-theme', (1 | 2, 1 | 4, 1, 8), 'My Theme'),                        # Refined drawn: not the default
                ('legacy-crisp', (1 | 2, 1 | 4, 1 | 8, 0), 'Crisp Vanilla'),           # a built-in, same rule
                ('legacy-crisp', (1 | 2 | 4, 1, 1 | 8, 0), 'Crisp Vanilla (using default)'),
                ('my-theme', (1 | 4, 1, 1, 8), 'My Theme')):                           # ACTIVE without DEFAULT
            with self.subTest(chosen=chosen, flags=flags):
                st.state.battleHud.theme = chosen
                P.themes = lists(*flags)
                P.themesAt = 0
                P.now = 0
                self.assertEqual(P.themeText(), text)

    def test_a_stored_theme_id_is_checked(self):
        valid = self.env.lua.eval("function(M, v) return M.validThemeId(v, 32) end")
        store_mod = self.env.module('store')
        for v, ok in (('', True), ('legacy-crisp', True), ('my_theme-2', True), ('Bad Theme', False), ('x' * 33, False)):
            self.assertEqual(valid(store_mod, v), ok, v)

    def test_the_wait_default_lists_first_and_is_all(self):
        self.assertEqual(self.env.options('waitPause')[0], 'Only when all are in a menu')
        self.assertEqual(self.st.state.play.waitPause, 'ALL')
        self.assertTrue(self.st.state.play.guestPause, 'guests may pause: Yes by default')

    def test_joined_and_parked(self):
        self.change('seatPark3', 0)
        self.assertEqual([self.st.state.seats[i].parked for i in (2, 3, 4)], [False, True, False])
        self.change('seatPark3', 1)
        self.assertIs(self.st.state.seats[3].parked, False)

    def test_character_auto_and_last_used(self):
        env = self.env
        self.change('seatCharacter4', 1)                         # nobody is in the game: nothing to remember
        self.assertEqual(self.st.state.seats[4].character, 'AUTO')
        self.assertIn('no character to remember', env.last_note())
        env.flows.seats = env.lt({'seats': {1: {'playing': True, 'liveMember': 1}, 2: {'playing': True, 'liveMember': 4},
                                            4: {'playing': True, 'liveMember': 0}}})
        self.change('seatCharacter4', 1)
        self.assertEqual(self.st.state.seats[4].character, 'VAAN', "the character the seat plays now")
        self.change('seatCharacter4', 0)
        self.assertEqual(self.st.state.seats[4].character, 'AUTO')
        self.assertEqual(self.env.P.rows.seatCharacter2.get(self.st.state), 1, 'Basch is stored: Last used')

    def test_keyboard_seat_is_none_or_a_player_one_to_four(self):
        self.change('keyboardSeat', 4)
        self.assertEqual(self.st.state.keyboardSeat, 4)
        self.change('keyboardSeat', 1)
        self.assertEqual(self.st.state.keyboardSeat, 1)
        self.assertEqual(self.env.P.rows.keyboardSeat.get(self.st.state), 1)
        self.change('keyboardSeat', 0)
        self.assertEqual(self.st.state.keyboardSeat, 0, 'None: nobody plays with the keyboard and mouse')
        self.assertEqual(self.env.P.rows.keyboardSeat.get(self.st.state), 0)

    def test_the_coop_switch_is_live_and_needs_the_module(self):
        env = self.env
        self.assertEqual(env.P.rows.coop.get(self.st.state), 1)
        self.change('coop', 0)                                   # the module is not running: refused, nothing changes
        self.assertIn('not running', env.last_note())
        self.assertIs(env.flows.killed, False)
        env.flows.killed = True
        self.assertEqual(env.P.rows.coop.get(self.st.state), 0, 'Off first: killed reads Off')

    def test_start_with_the_game_and_keep_running(self):
        self.change('moduleOn', 0)
        self.assertIs(self.st.state.module.enabledAtStart, False)
        self.change('keepRunning', 0)
        self.assertIs(self.st.state.keepRunning, False)
        self.assertIs(self.st.state.diagnostics.developer, False)

    def test_developer_rows(self):
        self.change('devMode', 1)
        self.change('logLevel', 1)
        d = self.st.state.diagnostics
        self.assertEqual((d.developer, self.st.state.logLevel), (True, 'VERBOSE'))
        self.assertEqual((d.hudTestDraw, d.disarm.render, d.disarm.camera), (False, False, False))

    def test_the_controls_pages_use_proper_pad_names(self):
        env = self.env
        flows = env.flows
        names = {5: 'LB', 6: 'RB', 7: 'Back', 8: 'Start', 11: 'D-pad Up', 12: 'D-pad Down', 13: 'D-pad Left',
                 14: 'D-pad Right', 15: 'LT', 16: 'RT', 17: 'Left stick Up', 24: 'Right stick Right', 9: 'L3'}
        for code, want in names.items():
            binding = env.lua.table_from({1: env.lua.table_from({'kind': 'PAD', 'code': code})})
            self.assertEqual(flows.binding_text(binding), want)
        labels = [env.row('hudLogExpand').options[k] for k in range(1, 26)]
        self.assertEqual(labels[0], 'None')
        self.assertEqual(len(labels), 25)
        for want in ('LB', 'RB', 'D-pad Up', 'Start', 'Back', 'Left stick Left', 'Right stick Down', 'R3'):
            self.assertIn(want, labels)
        for bad in ('Lb', 'Rb', 'Dpad up', 'Ls up', 'Rs left', 'Dpad right', 'Lt', 'Start '):
            self.assertNotIn(bad, labels)
        self.assertEqual(self.env.P.rows.bind2_CONFIRM.status(self.st.state), 'Space, Enter, Left mouse, A')
        self.assertEqual(self.env.P.rows.bind1_IDENTIFY.status(None), 'Unbound')
        self.assertEqual(self.env.P.rows.bind2_IDENTIFY.status(None), 'T, Back')

    def test_the_reset_button_restores_a_players_controls(self):
        self.st.change(self.env.lua.eval('function(st) st.seats[3].bindings.CONFIRM = {} end'), None)
        self.assertEqual(self.env.P.rows.bind3_CONFIRM.status(self.st.state), 'Unbound')
        self.change('bindReset3', None)
        self.assertNotEqual(self.env.P.rows.bind3_CONFIRM.status(self.st.state), 'Unbound')

    def test_the_status_text_names_the_players(self):
        env = self.env
        self.P.view = env.lua.table_from({'kind': 'ok', 'text': 'Ready'})
        self.assertEqual(self.P.statusText(), 'Ready', 'no seats read yet')
        env.flows.seats = env.lt({'seats': {1: {'playing': True}, 2: {'playing': True}, 3: {'parked': True},
                                            4: {'benched': True}}})
        self.assertEqual(self.P.statusText(), 'Ready, 2 players')
        env.flows.seats = env.lt({'seats': {1: {'playing': True}}})
        self.assertEqual(self.P.statusText(), 'Ready, 1 player')
        self.P.view = env.lua.table_from({'kind': 'ok', 'text': 'Starting'})
        self.assertEqual(self.P.statusText(), 'Starting')
        self.P.view = env.lua.table_from({'kind': 'disabled', 'text': 'Off (setting)'})
        self.assertEqual(self.P.statusText(), 'Off (setting)')

    def test_the_status_press_explains_who_plays_and_what_is_off(self):
        env = self.env
        env.go_ready(appliedSubsystems=0xFF & ~env.C.enums.subsystem.RENDER)
        self.P.view = env.lua.table_from({'kind': 'ok', 'text': 'Ready'})
        env.flows.seats = env.lt({'seats': {1: {'playing': True, 'liveMember': 0}, 2: {'playing': True, 'liveMember': 4}}})
        self.st.state.diagnostics.developer = True
        self.P.explain()
        note = env.last_note()
        self.assertIn('Ready, 2 players', note)
        self.assertIn('Player 1: Host, playing as Vaan', note)
        self.assertIn('Player 2: Playing as Basch', note)
        self.assertIn('Parts off: Render (co-op switched off).', note)
        self.assertNotIn('Settings are waiting', note)

    def test_the_dry_armed_status_is_not_called_ready_without_saying_why(self):
        text = self.env.S.REASONS.DRY_ARMED.text
        self.assertIn('developer override', text)
        self.assertNotIn('dry-armed', text)

    def test_status_advice_names_the_current_rows(self):
        S = self.env.S
        self.assertNotIn('Co-op on to', S.SWITCH_ADVICE)
        self.assertIn('Co-op back On', S.SWITCH_ADVICE)
        self.assertIn('Start co-op with the game', S.ADVICE.disabled)
        self.assertNotIn('The log file', S.ADVICE.fault)
        self.assertNotIn('Co-op module switch', S.ADVICE.disabled)


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class InputStoppedTest(unittest.TestCase):
    """The input service ended on a fault: co-op stays off until the game restarts."""

    def setUp(self):
        self.env = env = PageEnv()
        self.P, self.F, self.S = env.P, env.flows, env.S
        self.stopped = env.C.enums.boot_flag.INPUT_STOPPED
        env.go_ready()
        self.native = env.lua.table_from({'state': 6, 'stateName': 'READY', 'reason': 17, 'reasonDetail': 0,
                                          'bootFlags': 0, 'coopSwitch': 0, 'appliedSubsystems': 0xFF, 'hudReport': 0,
                                          'acceptedGeneration': 1, 'appliedGeneration': 1})
        env.views.status = env.lua.eval('function(n) return function() return n end end')(self.native)
        env.bridge.poll = env.lua.eval('function() return {status = {}, events = {}} end')
        self.answer = env.lua.eval("""function(bridge)
            local box = {sent = {}}
            bridge.command = function(name, rid, seat, a0)
              box.sent[#box.sent + 1] = name .. ' ' .. a0
              if box.err then return nil, box.err end
              return {}
            end
            return box end""")(env.bridge)
        env.store.pushed = True
        self.P.tick()

    def toggle(self):
        return self.env.menu.getValue(self.env.page_mod.MOD_ID, 'coop')

    def fault(self, switch=2):
        self.native.bootFlags, self.native.coopSwitch = self.stopped, switch
        self.answer.err = 'NOT_READY'
        self.P.tick()

    def test_the_status_says_it_stopped_and_how_it_comes_back(self):
        self.assertTrue(self.P.statusText().startswith('Ready'))
        self.fault()
        self.assertEqual((self.P.view.kind, self.P.statusText()), ('switched_off', self.S.STOPPED_TEXT))
        for text in (self.S.STOPPED_TEXT, self.S.STOPPED_ADVICE):
            self.assertLessEqual(len(text), 84)
            for word in ('topped after an error', 'estart the game', 'hook.log'):
                self.assertIn(word, text)
        self.P.explain()
        note = self.env.last_note()
        self.assertIn(self.S.STOPPED_ADVICE, note)
        self.assertNotIn('turn Co-op back On', note)
        self.assertEqual(self.P.renderOffReason()[1], self.S.STOPPED_ADVICE)

    def test_the_switch_still_reads_as_off_after_a_plain_kill(self):
        self.native.coopSwitch = 2
        self.P.tick()
        self.assertEqual(self.P.statusText(), self.S.SWITCH_TEXT.OFF)
        self.assertEqual(self.toggle(), 0)

    def test_on_is_refused_and_the_toggle_stays_off(self):
        self.fault()
        self.assertEqual(self.toggle(), 0)
        self.env.menu.setValue(self.env.page_mod.MOD_ID, 'coop', 1)
        self.P.onChange(self.env.page_mod.MOD_ID, 'coop', 1)
        self.assertEqual(list(self.answer.sent.values()), ['KILL_SWITCH 0'])
        self.assertEqual(self.env.last_note(), self.S.STOPPED_ADVICE)
        self.P.tick()
        self.assertEqual((self.F.killed, self.toggle()), (True, 0))

    def test_an_on_sent_just_before_the_fault_does_not_leave_the_toggle_on(self):
        self.native.coopSwitch = 2
        self.P.tick()
        self.P.onChange(self.env.page_mod.MOD_ID, 'coop', 1)
        self.P.tick()
        self.assertEqual(self.toggle(), 1, 'instrument: the module took it')
        self.fault()
        self.assertEqual(self.toggle(), 0)

    def test_the_other_refusals_keep_their_text(self):
        self.answer.err = 'BUSY'
        self.P.onChange(self.env.page_mod.MOD_ID, 'coop', 1)
        self.assertIn('busy', self.env.last_note())


class GuestIssueTest(unittest.TestCase):

    def setUp(self):
        self.env = PageEnv()
        self.F, self.st = self.env.flows, self.env.store

    def seat(self, i):
        return self.st.state.seats[i]

    def test_a_default_guest_is_fine_once_it_has_a_pad(self):
        self.seat(2).device = self.env.lt({'kind': 'XINPUT', 'slot': 1})
        self.st.state.keyboardSeat = 0
        self.assertIsNone(self.F.seat_issue(2))

    def test_no_controller(self):
        self.st.state.keyboardSeat = 0
        self.assertEqual(self.F.seat_issue(3), 'No controller: press Controller to pair one')

    def test_the_keyboard_counts_as_a_controller(self):
        self.st.state.keyboardSeat = 2
        self.assertIsNone(self.F.seat_issue(2))

    def test_no_battle_menu_key(self):
        self.seat(2).device = self.env.lt({'kind': 'XINPUT', 'slot': 1})
        self.seat(2).bindings.BATTLE_MENU = self.env.lt([])
        self.assertEqual(self.F.seat_issue(2), "No battle-menu key: reset this player's controls")
        self.seat(2).bindings.BATTLE_MENU = self.env.lt([{'kind': 'KEY', 'code': 70}])    # a key does not help a pad
        self.st.state.keyboardSeat = 0
        self.assertEqual(self.F.seat_issue(2), "No battle-menu key: reset this player's controls")

    def test_the_keyboard_on_a_seat_without_controls(self):
        self.st.state.keyboardSeat = 4
        for action in list(self.seat(4).bindings.keys()):
            self.seat(4).bindings[action] = self.env.lt([])
        self.assertEqual(self.F.seat_issue(4), 'Keyboard is on Player 4, who has no controls')

    def test_a_parked_guest_and_the_host_are_not_flagged(self):
        self.st.state.keyboardSeat = 0
        self.seat(3).parked = True
        self.assertIsNone(self.F.seat_issue(3))
        self.assertIsNone(self.F.seat_issue(1))

    def test_the_player_page_row_and_the_status_press_show_it(self):
        env = self.env
        self.st.state.keyboardSeat = 0
        env.P.refresh()
        self.assertEqual(env.calls.status['seatIssue2'], 'No controller: press Controller to pair one')
        self.seat(2).device = env.lt({'kind': 'XINPUT', 'slot': 1})
        env.P.refresh()
        self.assertEqual(env.calls.status['seatIssue2'], 'OK')
        env.go_ready()
        env.P.view = env.lua.table_from({'kind': 'ok', 'text': 'Ready'})
        env.P.explain()
        note = env.last_note()
        self.assertIn('Player 3 may be silent. No controller: press Controller to pair one.', note)
        self.assertNotIn('Player 2 may be silent', note)


class TimerRefreshTest(unittest.TestCase):

    def setUp(self):
        self.env = PageEnv()
        self.P, self.calls = self.env.P, self.env.calls
        self.refreshes = 0
        real = self.P.refresh
        env = self.env

        def counted():
            self.refreshes += 1
            return real()
        self.P.refresh = counted

    def ticks(self, n):
        for _ in range(n):
            self.P.tick()

    def test_a_quiet_page_redraws_once_a_second(self):
        self.ticks(1)
        before = self.refreshes
        self.ticks(30)
        self.assertEqual(self.refreshes - before, 3, 'every tenth step, not every step')

    def test_a_change_or_a_press_redraws_at_once(self):
        self.ticks(2)
        before = self.refreshes
        self.P.onChange('IvaliceLegacyCoop', 'sharedCamera', 0)
        self.ticks(1)
        self.assertEqual(self.refreshes - before, 1)
        self.ticks(1)
        self.assertEqual(self.refreshes - before, 1, 'and then quiet again')

    def test_a_new_module_state_redraws_at_once(self):
        self.ticks(2)
        before = self.refreshes
        self.P.statusSeen = None
        self.env.S.classify = self.env.lua.eval("function() return {kind = 'ok', text = 'Ready', detail = 'x'} end")
        self.ticks(1)
        self.assertEqual(self.refreshes - before, 1)
        self.ticks(1)
        self.assertEqual(self.refreshes - before, 1)

    def test_a_running_controller_step_redraws_every_step(self):
        self.ticks(2)
        before = self.refreshes
        self.env.flows.pending = self.env.lt({'kind': 'pair', 'deadline': 10 ** 9})
        self.ticks(3)
        self.assertEqual(self.refreshes - before, 3)


VISION = 'scripts/config/TheInsurgentsVisionConfig.json'
MANIFESTO = 'scripts/config/TheInsurgentsManifestoConfig.lua'
COMPANIONS = 'scripts/config/TheInsurgentsCompanionsConfig.lua'
INSIGHT = 'scripts/config/HuntersInsightConfig.lua'
VISION_TEXT = ('{\r\n    "customFieldOfView": {\r\n        "parameter": 60.0,\r\n        "state": true\r\n    },\r\n'
               '    "noCombatLog": {\r\n        "state": %s\r\n    },\r\n    "noMinimap": {\r\n        "state": true\r\n    }\r\n}\r\n')
MANIFESTO_TEXT = ('local configStates = {\r\n  trueInvisibility = true,\r\n  noAutoPause = %s,\r\n  noAutoSave = false\r\n}\r\n\r\n'
                  'local configParameters = {\r\n  customAutoSheatheDelay = 1\r\n}\r\n\r\nreturn configStates, configParameters\r\n')
COMPANIONS_TEXT = ('local configStates = {\r\n  partyInTowns = %s,\r\n  partyEquipmentInTowns = false,\r\n  esperWithFullParty = true,\r\n'
                   '  collectGuestEquipment = %s\r\n}\r\n\r\nlocal configParameters = {\r\n  --0:Leader Only, 1:Full Party\r\n'
                   '  partyInTowns = %s,\r\n\r\n  --0:Hide, 1:Show\r\n  partyEquipmentInTowns = 0\r\n}\r\n\r\n'
                   'return configStates, configParameters\r\n')
INSIGHT_TEXT = ('local config = {\n  x = 0,\n  scale = 0.75,\n  alwaysShowItems = %s\n}\n\nreturn config\n\n--[[ NOTES:\n'
                '  alwaysShowItems = true\n  scale = 1.0\n]]\n')
LOAD = 'function(src) local f = assert(load(src, "=x", "t", {})); return f() end'


def settings_files(vision='false', manifesto='false', towns='true', guest='true', param='1', insight='false'):
    return {VISION: VISION_TEXT % vision, MANIFESTO: MANIFESTO_TEXT % manifesto,
            COMPANIONS: COMPANIONS_TEXT % (towns, guest, param), INSIGHT: INSIGHT_TEXT % insight}


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class SafetyPageTest(unittest.TestCase):

    def make(self, **files):
        env = PageEnv(files=settings_files(**files))
        env.P.readManifesto()                       # what start-up does
        return env

    def settle(self, env, n=3):
        for _ in range(n):
            env.P.refresh()

    def restore(self, env):
        press = env.P.rows.safetyRestore.apply
        press(None)
        press(None)

    def test_no_warning_when_both_options_are_off(self):
        env = self.make()
        self.assertEqual(env.P.visionText(), 'Off')
        self.assertEqual(env.P.manifestoText(), 'Off')
        self.assertEqual(env.P.warnText(), 'None')
        self.settle(env)
        self.assertIs(env.menu.rows['safetyWarn'].visible, False)
        self.assertEqual(len(env.notes), 0)

    def test_vision_no_combat_log_warns_in_plain_words(self):
        env = self.make()
        env.vision_doc.noCombatLog.state = True
        env.P.readVision()
        self.assertEqual(env.P.visionText(), 'On: breaks co-op')
        self.assertEqual(env.P.warnText(), 'Vision No Combat Log is on')
        self.settle(env)
        self.assertIs(env.menu.rows['safetyWarn'].visible, True)
        self.assertEqual(list(env.calls.refusals.values()), [])
        self.assertIn('No Combat Log', env.row('safetyVision').help)
        self.assertIn('co-op cannot work', env.row('safetyVision').help)
        self.assertIn('Safety page', env.row('safetyWarn').help)
        env.vision_doc.noCombatLog.state = False
        env.P.readVision()
        self.settle(env)
        self.assertIs(env.menu.rows['safetyWarn'].visible, False, 'the row hides again once the option is off')

    def test_the_modules_live_report_also_warns(self):
        env = self.make()
        env.go_ready(hudReport=env.C.enums.hud_report.VISION_NO_COMBAT_LOG)
        self.assertEqual(env.P.visionText(), 'On: breaks co-op')

    def test_manifesto_no_auto_pause_warns(self):
        env = self.make(manifesto='true')
        self.assertEqual(env.P.manifestoText(), 'On: breaks co-op')
        self.assertEqual(env.P.warnText(), 'Manifesto No Auto Pause is on')
        self.assertIn('No Auto Pause', env.row('safetyManifesto').help)
        self.assertIn('controllers', env.row('safetyManifesto').help)
        self.assertEqual([p.id for p in env.P.safetyProblems().values()], ['manifesto'])

    def test_both_options_on_say_so(self):
        env = self.make(manifesto='true')
        env.vision_doc.noCombatLog.state = True
        env.P.readVision()
        self.assertEqual(env.P.warnText(), 'Two settings break co-op')
        self.assertEqual([p.id for p in env.P.safetyProblems().values()], ['vision', 'manifesto'])

    def test_missing_files_are_not_a_warning(self):
        env = PageEnv(files={})
        env.P.readManifesto()
        self.assertEqual(env.P.manifestoText(), 'Not found')
        self.assertEqual(env.P.warnText(), 'None')

    def test_a_store_without_a_reader_does_not_break_the_page(self):
        env = PageEnv()                             # no filesystem at all
        env.P.readManifesto()
        self.assertEqual(env.P.manifestoText(), 'Not found')
        self.assertEqual(env.P.safetyText(), 'Not used yet')
        self.restore(env)
        self.assertEqual(env.P.safetyText(), 'Restored. No file needed changing')

    def test_the_restore_asks_twice_and_never_opens_a_window(self):
        env = self.make(manifesto='true', guest='false')
        press = env.P.rows.safetyRestore.apply
        press(None)
        self.assertEqual(env.P.safetyText(), 'Press again to restore')
        self.assertEqual(env.files[MANIFESTO], MANIFESTO_TEXT % 'true', 'one press changes nothing')
        press(None)
        self.assertEqual(env.P.safetyText(), 'Restored. Restart the game to finish')
        self.assertEqual(len(env.notes), 0, 'no dialog: the result is text in a row')
        self.assertEqual(env.dialogs.opened, 0)

    def test_the_confirmation_runs_out(self):
        env = self.make(manifesto='true')
        press = env.P.rows.safetyRestore.apply
        press(None)
        env.P.now = env.page_mod.SAFETY_CONFIRM_MS + 100
        self.assertEqual(env.P.safetyText(), 'Not used yet', 'the arming expired')
        press(None)                                 # a first press again, not a restore
        self.assertEqual(env.files[MANIFESTO], MANIFESTO_TEXT % 'true')
        self.assertEqual(env.P.safetyText(), 'Press again to restore')

    def test_the_restore_writes_only_the_required_keys(self):
        env = self.make(vision='true', manifesto='true', towns='false', guest='false', param='0', insight='true')
        self.restore(env)
        self.assertEqual(env.files[VISION], VISION_TEXT % 'false', 'only noCombatLog changed; the other states stay')
        self.assertEqual(env.files[MANIFESTO], MANIFESTO_TEXT % 'false', 'noAutoSave and the others are untouched')
        self.assertEqual(env.files[COMPANIONS], COMPANIONS_TEXT % ('true', 'true', '1'),
                         'the state and the Full Party parameter; comments and CRLF kept')
        self.assertEqual(env.files[INSIGHT], INSIGHT_TEXT % 'false', 'the key inside the notes comment is not touched')
        self.assertEqual(env.P.safetyText(), 'Restored. Restart the game to finish')

    def test_the_restored_files_still_load_as_lua(self):
        env = self.make(manifesto='true', towns='false', guest='false', param='0', insight='true')
        self.restore(env)
        load = env.lua.eval(LOAD)
        states, params = load(env.files[COMPANIONS])
        self.assertIs(states.partyInTowns, True)
        self.assertIs(states.collectGuestEquipment, True)
        self.assertIs(states.partyEquipmentInTowns, False)
        self.assertEqual(params.partyInTowns, 1)
        self.assertEqual(params.partyEquipmentInTowns, 0)
        self.assertIs(load(env.files[MANIFESTO])[0].noAutoPause, False)
        self.assertIs(load(env.files[INSIGHT]).alwaysShowItems, False)

    def test_settings_already_right_report_no_restart(self):
        env = self.make()
        self.restore(env)
        self.assertEqual(env.P.safetyText(), 'Restored. No file needed changing')
        self.assertEqual(env.files[COMPANIONS], COMPANIONS_TEXT % ('true', 'true', '1'))

    def test_a_missing_mod_is_skipped(self):
        env = PageEnv(files={MANIFESTO: MANIFESTO_TEXT % 'true'})
        env.P.readManifesto()
        self.restore(env)
        self.assertEqual(env.files[MANIFESTO], MANIFESTO_TEXT % 'false')
        self.assertEqual(env.P.safetyText(), 'Restored. Restart the game to finish')
        self.assertIsNone(env.files[VISION])

    def test_a_file_that_does_not_look_right_is_left_alone(self):
        odd = 'return {noAutoSave = false}\n'
        env = PageEnv(files={**settings_files(), MANIFESTO: odd})
        env.P.readManifesto()
        self.restore(env)
        self.assertEqual(env.files[MANIFESTO], odd, 'a key that is not there: nothing is written')
        self.assertEqual(env.P.safetyText(), 'Not fully restored; hook.log has the details')

    def test_a_write_that_does_not_read_back_is_undone(self):
        env = self.make(manifesto='true')
        before = env.files[MANIFESTO]
        env.store.write_text = env.lua.eval('function(p, d) return true end')   # claims success, writes nothing
        self.restore(env)
        self.assertEqual(env.files[MANIFESTO], before)
        self.assertEqual(env.P.safetyText(), 'Not fully restored; hook.log has the details')

    def test_a_write_that_fails_is_reported(self):
        env = self.make(manifesto='true')
        env.store.write_text = env.lua.eval('function(p, d) return false end')
        self.restore(env)
        self.assertEqual(env.P.safetyText(), 'Not fully restored; hook.log has the details')

    def test_the_manifesto_warning_stays_until_the_restart(self):
        env = self.make(manifesto='true')
        self.restore(env)
        self.assertEqual(env.P.manifestoText(), 'On until restart', 'the file is fixed but the running game is not')
        self.assertEqual(env.P.warnText(), 'Manifesto No Auto Pause is on')

    def test_the_restore_clears_developer_options_and_nothing_else(self):
        env = self.make()
        env.store.change(env.lua.eval(
            'function(st) st.module.enabledAtStart = false; st.diagnostics.developer = true; '
            'st.play.sharedCamera = false; st.keepRunning = false end'), None)
        self.restore(env)
        st = env.store.state
        self.assertIs(st.module.enabledAtStart, False, 'whether co-op is on is the player\'s choice')
        self.assertIs(st.diagnostics.developer, False)
        self.assertIs(st.play.sharedCamera, False, 'player choices are not part of the restore')
        self.assertIs(st.keepRunning, False)

    def test_the_restore_leaves_the_coop_switch_and_seats_alone(self):
        env = self.make()
        env.go_ready()
        env.lua.execute('_G.killedTo = nil')
        env.flows.set_killed = env.lua.eval('function(flag) _G.killedTo = flag; return true end')
        env.flows.killed = True
        env.store.change(env.lua.eval(
            'function(st) st.seats[2].parked = true; st.keyboardSeat = 3; st.module.enabledAtStart = false end'), None)
        self.restore(env)
        self.assertIsNone(env.lua.globals().killedTo, 'the on/off switch is not sent')
        self.assertIs(env.flows.killed, True)
        self.assertIs(env.store.state.seats[2].parked, True)
        self.assertEqual(env.store.state.keyboardSeat, 3)
        self.assertIs(env.store.state.module.enabledAtStart, False)
        self.assertNotIn('co-op on', env.page_mod.RESTORE_HELP.replace('Whether co-op is on', ''))

    def test_the_safety_rows_stay_when_the_module_is_blocked(self):
        env = self.make()
        env.P.view = env.lua.table_from({'kind': 'missing', 'text': 'x'})
        self.settle(env)
        self.assertIsNone(env.menu.rows['safety'].visible, 'the Safety page is never hidden')
        self.assertIsNone(env.menu.rows['safetyRestore'].visible)

    def test_the_helpers_read_and_set_values_outside_comments(self):
        mod = PageEnv().page_mod
        text = '-- noAutoPause = true\nlocal t = {\n  noAutoPause = false, other = 3\n}\n--[[\n  noAutoPause = true\n]]\n'
        self.assertIs(mod.lua_get(text, 'noAutoPause'), False)
        self.assertEqual(mod.lua_get(text, 'other'), 3)
        self.assertIsNone(mod.lua_get(text, 'absent'))
        out, matched, changed = mod.lua_set(text, 'noAutoPause', True)
        self.assertEqual((matched, changed), (1, 1))
        self.assertEqual(out, text.replace('  noAutoPause = false,', '  noAutoPause = true,'))
        out, matched, changed = mod.lua_set(text, 'other', False)
        self.assertEqual(matched, 0, 'a boolean is never written over a number')
        self.assertEqual(out, text)
        self.assertEqual(mod.json_get('{"a": {"state": false}, "b": {"x": 1, "state": true}}', 'b'), True)
        out, matched, changed = mod.json_set('{"a": {"state": false}, "b": {"state": true}}', 'b', False)
        self.assertEqual((out, matched, changed), ('{"a": {"state": false}, "b": {"state": false}}', 1, 1))


FRIENDS_HELP = ('Joins the host with the same password in IvaliceLegacy-Password.txt. Load one of your saves first. '
                'You come back to it when you leave.')


@unittest.skipIf(LuaRuntime is None, 'requires lupa')
class OnlinePageTest(unittest.TestCase):
    """The Online page against a faked module."""
    OFF = {'state': 'OFF', 'text': '', 'notice': 0, 'ready': True, 'available': True, 'peers': []}

    def setUp(self):
        self.env = PageEnv()
        self.P, self.rows = self.env.P, self.env.menu.rows
        self.env.go_ready()
        self.sent, self.reads, self.result = [], 0, (True, None)
        self.now = dict(self.OFF)
        self.env.bridge.get_online = self.read
        self.env.bridge.poll = self.env.lua.eval('function() end')
        self.env.bridge.set_settings = self.env.lua.eval('function() return {accepted_generation = 2} end')
        for name in ('host', 'connect', 'close', 'answer', 'rights', 'kick'):
            self.env.bridge[f'online_{name}'] = lambda *args, name=name: self.sent.append((name, *args)) or self.result
        self.env.S.classify = lambda *_: self.env.lua.table_from({'kind': 'ok', 'text': 'Ready'})

    def read(self):
        self.reads += 1
        return self.env.lt(self.now) if self.now else None

    def show(self, **now) -> list[str]:
        """The rows of the page the player sees."""
        self.now = {**self.OFF, **now}
        for _ in range(10):
            self.P.tick()
        self.assertIsNot(self.rows['online'].visible, False)
        self.assertEqual(list(self.env.calls.refusals.values()), [])
        return [i for i in self.env.sub_ids('online') if self.rows[i].visible is not False]

    def press(self, row):
        self.sent.clear()
        self.env.row(row).callback()
        return self.sent

    @staticmethod
    def peer(number, name, present=True, extra=False):
        return {'peer': number, 'name': name, 'present': present, 'extra': extra}

    def test_offline(self):
        self.assertEqual(self.show(), ['onlineStatus', 'onlineRoute', 'onlineHost', 'onlineConnect'])
        self.assertEqual(self.env.calls.status['onlineStatus'], 'You play offline.')
        self.assertEqual(self.press('onlineHost'), [('host', 'STEAM')], 'Steam unless the player says otherwise')
        self.P.onChange('IvaliceLegacyCoop', 'onlineRoute', 1)
        self.assertEqual(self.press('onlineHost'), [('host', 'LAN')])
        self.assertEqual(self.press('onlineConnect'), [('connect', 'LAN')])
        self.assertIs(self.env.store.state.play.sameNetwork, True, 'kept for the title')
        self.show()
        self.assertEqual(self.rows['onlineRoute'].value, 1)
        self.assertEqual(self.show(text='Steam is not running.', notice=1)[0], 'onlineStatus')
        self.assertEqual(self.env.calls.status['onlineStatus'], 'Steam is not running.')
        self.assertEqual(self.show(ready=False, text='Online needs co-op to be on.'), ['onlineStatus'])

    def test_hosting(self):
        for state in ('OPENING', 'HOSTING'):
            self.assertEqual(self.show(state=state), ['onlineStatus', 'onlineStop'])
        self.assertEqual(self.env.calls.status['onlineStatus'], 'Your game is open.')
        self.assertEqual(self.press('onlineStop'), [('close',)])

    def test_somebody_asks(self):
        shown = self.show(state='HOSTING', asks={'peer': 7, 'name': 'Party One', 'waiting': 1})
        self.assertEqual(shown, ['onlineStatus', 'onlineAsks', 'onlineLetPlay', 'onlineLetAll', 'onlineNo', 'onlineStop'])
        self.assertEqual(self.env.calls.status['onlineAsks'], 'Party One wants to join')
        self.assertEqual(self.press('onlineLetPlay'), [('answer', 7, True, False)])
        self.assertEqual(self.press('onlineLetAll'), [('answer', 7, True, True)])
        self.assertEqual(self.press('onlineNo'), [('answer', 7, False, False)])
        self.P.net = self.env.lt({**self.OFF, 'state': 'HOSTING', 'asks': {'peer': 8, 'name': 'Party Two', 'waiting': 1}})
        self.assertEqual(self.press('onlineLetPlay'), [('answer', 7, True, False)], 'the friend whose name is on the screen')

    def test_friends(self):
        peers = [self.peer(4, 'Party One'), self.peer(6, 'Party Two', present=False, extra=True)]
        shown = self.show(state='HOSTING', peers=peers)
        self.assertEqual(shown, ['onlineStatus', 'onlineFriend1', 'onlineExtra1', 'onlineRemove1', 'onlineFriend2', 'onlineExtra2',
                                 'onlineRemove2', 'onlineStop'])
        self.assertEqual([self.env.calls.status[i] for i in ('onlineFriend1', 'onlineFriend2')], ['Party One', 'Party Two (connection lost)'])
        self.assertEqual([self.rows[i].value for i in ('onlineExtra1', 'onlineExtra2')], [0, 1])
        self.assertIs(self.rows['onlineExtra1'].active, True)
        self.sent.clear()
        self.P.onChange('IvaliceLegacyCoop', 'onlineExtra1', 1)
        self.P.onChange('IvaliceLegacyCoop', 'onlineExtra2', 0)
        self.assertEqual(self.sent, [('rights', 4, True), ('rights', 6, False)])
        self.assertEqual(self.show(state='HOSTING', peers=peers[1:])[1:4], ['onlineFriend1', 'onlineExtra1', 'onlineRemove1'])
        self.assertEqual((self.env.calls.status['onlineFriend1'], self.rows['onlineExtra1'].value), ('Party Two (connection lost)', 1))

    def tick(self, ms, **now):
        if now:
            self.now = {**self.OFF, **now}
        for _ in range(ms // 100):
            self.P.tick()

    def test_a_friend_is_removed_by_the_second_press(self):
        peers = [self.peer(4, 'Party One'), self.peer(6, 'Party Two')]
        self.show(state='HOSTING', peers=peers)
        status = self.env.calls.status
        self.assertEqual((status['onlineRemove2'] or '', self.press('onlineRemove2')), ('', []))
        self.tick(100)
        self.assertEqual((status['onlineRemove1'] or '', status['onlineRemove2']), ('', 'Press again to remove Party Two'))
        self.assertEqual(self.press('onlineRemove2'), [('kick', 6)])
        self.tick(100)
        self.assertEqual(status['onlineRemove2'], '')
        self.assertEqual(self.press('onlineRemove1'), [])
        self.assertEqual(self.press('onlineRemove2'), [], 'the second press belongs to one friend')
        self.assertEqual(self.press('onlineRemove1'), [])
        self.tick(5000)
        self.assertEqual(status['onlineRemove1'], 'Press again to remove Party One')
        self.tick(100)
        self.assertEqual(status['onlineRemove1'], '', 'five seconds')
        self.assertEqual(self.press('onlineRemove1'), [])
        self.assertEqual(self.press('onlineRemove1'), [('kick', 4)])

    def test_a_press_never_reaches_the_friend_who_moved_up(self):
        one, two = self.peer(4, 'Party One'), self.peer(6, 'Party Two')
        self.show(state='HOSTING', peers=[one, two])
        self.press('onlineRemove1')
        self.assertEqual(self.press('onlineRemove1'), [('kick', 4)])
        self.tick(100, state='HOSTING', peers=[two])
        for _ in range(4):
            self.assertEqual(self.press('onlineRemove1'), [])
            self.sent.clear()
            self.P.onChange('IvaliceLegacyCoop', 'onlineExtra1', 1)
            self.assertEqual(self.sent, [])
            self.tick(100)
            self.assertEqual(self.env.calls.status['onlineRemove1'], '')
        self.tick(100)
        self.sent.clear()
        self.P.onChange('IvaliceLegacyCoop', 'onlineExtra1', 1)
        self.assertEqual(self.sent, [('rights', 6, True)])
        self.assertEqual(self.press('onlineRemove1'), [])
        self.assertEqual(self.press('onlineRemove1'), [('kick', 6)])

    def test_a_second_answer_does_not_reach_the_next_question(self):
        def asks(peer, name):
            return {'state': 'HOSTING', 'asks': {'peer': peer, 'name': name, 'waiting': 1}}
        self.show(**asks(7, 'Party One'))
        self.assertEqual(self.press('onlineLetAll'), [('answer', 7, True, True)])
        self.tick(100, **asks(8, 'Party Two'))
        for row in ('onlineLetPlay', 'onlineLetAll', 'onlineNo'):
            self.assertEqual(self.press(row), [])
        self.tick(400)
        self.assertEqual(self.press('onlineLetAll'), [])
        self.tick(100)
        self.assertEqual(self.press('onlineLetPlay'), [('answer', 8, True, False)])

    def test_joining(self):
        for state, text in (('FINDING', "Looking for your friend's game."), ('PROVING', 'Checking the password.'),
                            ('ASKING', 'Waiting for the host to let you in.')):
            self.assertEqual(self.show(state=state), ['onlineStatus', 'onlineLeave'])
            self.assertEqual(self.env.calls.status['onlineStatus'], text)
        self.assertEqual(self.show(state='JOINED', peers=[self.peer(0, 'Player One')]), ['onlineStatus', 'onlineLeave'])
        self.assertEqual(self.env.calls.status['onlineStatus'], 'Connected to Player One.')
        self.assertEqual(self.press('onlineLeave'), [('close',)])

    def test_only_with_the_network_module(self):
        self.show()
        for now in (None, {**self.OFF, 'available': False}):
            self.now = now
            for _ in range(11):
                self.P.tick()
            self.assertIs(self.rows['online'].visible, False)
        self.assertIs(PageEnv().menu.rows['online'].visible, False, 'nor before the module answers')

    def test_how_often_the_module_is_asked(self):
        self.show()
        self.reads = 0
        for _ in range(50):
            self.P.tick()
        self.assertEqual(self.reads, 5, 'once a second while nothing is open')
        self.show(state='HOSTING')
        self.reads = 0
        for _ in range(50):
            self.P.tick()
        self.assertEqual(self.reads, 50)
        self.now = None
        for _ in range(11):
            self.P.tick()
        self.reads = 0
        for _ in range(50):
            self.P.tick()
        self.assertEqual(self.reads, 5, 'and without the network module')

    def test_what_a_refusal_says(self):
        self.show()
        for why, text in (('NOT_READY', 'Online needs co-op to be on.'), ('BUSY', 'The game is busy. Try again in a moment.'),
                          ('FAULT', 'That did not work. Try again.')):
            self.result = (None, why)
            self.press('onlineHost')
            self.assertEqual(self.env.last_note(), text)

    def test_names_stay_out_of_the_log(self):
        self.show(state='HOSTING', text='Party One joined.', notice=2, peers=[self.peer(4, 'Party One')])
        self.press('onlineStatus')
        self.assertEqual(self.env.last_note(), 'Online')
        self.assertNotIn('Party One', ' '.join(self.env.notes.values()))

    def test_the_texts(self):
        env, mod = self.env, self.env.page_mod
        self.assertEqual(env.row('onlineRoute').help, 'Steam: friends anywhere. This network: PCs in your home.')
        self.assertEqual(env.row('onlineConnect').help, FRIENDS_HELP)
        sentences = [*mod.ONLINE_STATE_TEXT.values(), *mod.ONLINE_ERRORS.values(), mod.ONLINE_JOINED % ('n' * 24)]
        for i in env.sub_ids('online'):
            row = env.row(i)
            self.assertLessEqual(len(row.label), 45, i)
            sentences += re.findall(r'[^.]+\.', row.help)
            self.assertTrue(row.help.endswith('.'), i)
            if i != 'onlineRoute':
                self.assertNotIn(':', row.help, i)
        native = (LUA.parents[4] / 'native/coop/src/online')
        for file in ('text.cpp', 'online.cpp'):
            sentences += re.findall(r'"([A-Z][^"]+\.)"', (native / file).read_text(encoding='utf-8'))
        self.assertGreater(len(sentences), 50)
        for text in sentences:
            self.assertLessEqual(len(text.strip()), 90 if 'Sharing the world' in text else 84, text)


if __name__ == '__main__':
    unittest.main()