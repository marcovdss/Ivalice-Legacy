-- Co-op settings page and the Lua side of the co-op module bridge. Every part is guarded.
local DIR = 'scripts/IvaliceLegacy/coop/'

local function load(name)
  local chunk, err = loadfile(DIR .. name .. '.lua', 't', _ENV)
  if not chunk then error('co-op: ' .. name .. ' not loaded (' .. tostring(err) .. ')') end
  return chunk()
end

-- First run only: is Ivalice Together installed? Then the co-op module starts Off, as native decides at init.
-- Paths are relative to x64, the loader's working directory.
local TOGETHER_PATHS = {'modules/ivalice-together-autostart.dll', 'IvaliceTogetherRuntime/IvaliceTogetherRuntime.exe',
                        'IvaliceTogetherConfig.exe'}
local function togetherPresent()
  local fs = rawget(_G, 'filesystem')
  if not (fs and fs.exists) then return false end
  for _, p in ipairs(TOGETHER_PATHS) do
    local ok, found = pcall(fs.exists, p)
    if ok and found == true then return true end
  end
  return false
end

local ok, why = pcall(function()
  local schema = load('schema_data')
  local codec = load('codec').new(schema)
  local views = load('views').new(codec)
  local bridge = load('bridge').create({codec = codec, after = event.executeAfterMs})
  -- Legacy's MP economy parameters (absent without Legacy's mp_economy.lua): the co-op menus show what a cast costs.
  local economy = load('economy').provider(loadfile, _ENV)
  local store = load('store').create({
    codec = codec, config = config, io = io,
    fs = rawget(_G, 'filesystem'), log = print, together = togetherPresent, economy = economy,
  })
  store.load()
  local dialogs = load('dialogs').create({dialog = rawget(_G, 'dialog'), log = print})
  local flows = load('flows').create({store = store, bridge = bridge, codec = codec, views = views, dialogs = dialogs,
                                      log = print})
  local shared, world = pcall(function() return assert(loadfile('scripts/IvaliceLegacy/world_share.lua', 't', _ENV))() end)
  if not shared then world = nil end
  local pages, others = load('page'), load('host_settings')
  local settings = world and others.create({config = config, read = store.read_text, write = store.write_text, text = pages, log = print,
                                            rule = world.rule, live = others.live(loadfile, memory)})
  local page = pages.create({
    world = world, settings = settings,
    modmenu = modmenu, store = store, bridge = bridge, codec = codec, views = views, flows = flows, dialogs = dialogs,
    statusview = load('statusview'), after = event.executeAfterMs, log = print,
    -- Insurgent's Vision's settings, read only: its No Combat Log breaks the co-op HUD
    vision = function()
      local path, fs = 'scripts/config/TheInsurgentsVisionConfig.json', rawget(_G, 'filesystem')
      if fs and fs.exists and fs.exists(path) ~= true then return nil end   -- not installed: no read at all
      return config.loadJson(path)
    end,
  })
  page.start()
  -- HUD states: the Forge script's Lua state publishes them at symbol ilc_hud_share; this state reads them every
  -- 250 ms and pushes them through the bridge.
  local clock = function() return type(event.getClock) == 'function' and event.getClock() or 0 end
  local hudModule = load('hud_states')
  local hudStates = hudModule.create({
    bridge = bridge, codec = codec, after = event.executeAfterMs, log = print, clock = clock,
    view = hudModule.share_reader({memory = memory, clock = clock, codec = codec}),
  })
  local keep
  if world then
    keep = load('visit_keep').create({memory = memory, world = world, log = print, after = event.executeAfterMs})
  end
  local skills = load('class_skills').create({
    bridge = bridge, codec = codec, memory = memory, event = event, after = event.executeAfterMs, clock = clock, log = print,
    away = world and world.away,
  })
  -- Job growth's per-save history: the loader's save and load handlers carry it to and from the module.
  local grown, growth = pcall(function()
    local g = load('growth').create({bridge = bridge, codec = codec, after = event.executeAfterMs, log = print})
    g.register(event)
    return g
  end)
  if not grown then
    print('Legacy job growth: not started (' .. tostring(growth) .. '); the history is not kept with saves')
    growth = nil
  end
  event.registerEventAsync('onInitDone', function()
    bridge.start()
    if bridge.is_ready() then store.sync(bridge) end
    hudStates.start()
    skills.start()
    if world then
      world.offer(bridge)
      keep.share()
      -- While friends are here, their games hear this one's settings once a second.
      local function tell()
        pcall(function()
          if not world.rulesWanted() then return end
          local all, own = settings.here(), {jobGrowth = store.state.play.jobGrowth and 1 or 0}
          for key in pairs(pages.RULES) do own[key] = pages.ruleValue(key) end
          own.classSkills, own.allies = pages.skillsValue('enabled'), pages.skillsValue('allies')
          for key, v in pairs(own) do all[world.RULE[key]] = v end
          world.tellRules(all)
        end)
        event.executeAfterMs(1000, tell)
      end
      tell()
    end
  end)
  event.registerEventAsync('exit', function()
    flows.cancel()
    store.flush()
  end)
  -- The page timer alone is not documented to keep a script alive; event definitions do (loader docs, event.defineEvent).
  if event.defineEvent then pcall(event.defineEvent, 'IvaliceLegacyCoop.alive', 'async') end
  rawset(_G, 'IvaliceLegacyCoop', {bridge = bridge, store = store, page = page, flows = flows, hud_states = hudStates,
                                   growth = growth, skills = skills})
end)
if not ok then print('Legacy co-op page: not started (' .. tostring(why) .. ')') end
