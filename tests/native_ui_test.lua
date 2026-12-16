-- SPDX-License-Identifier: MIT
-- Run from the repository root: lua tests/native_ui_test.lua
local Config = require('crest.config')

local function equal(actual, expected)
    assert(actual == expected, tostring(actual) .. ' ~= ' .. tostring(expected))
end

do
    local checked = false
    local env = setmetatable({
        hs = {UI = {Supports = function(group, feature)
            equal(group, "nameplates")
            equal(feature, "Revision")
            checked = true
            return true
        end}},
        dofile = function() error("Crest helpers should not load on a host with the native manager") end,
        ui = {window = function() error("Crest should not register a duplicate window") end},
    }, {__index = _G})
    assert(loadfile("native/ui/crest.lua", "t", env))()
    equal(checked, true)
end

local function fixture(legacy)
    local f = {
        time = 0, calls = {}, windows = {}, labels = {}, wrapped = {}, clicks = {}, inputs = {},
        tab = 'Settings', config = Config.repair(), profiles = {}, attached = true,
        snapshot = {open = false, enabled = true, has_character = true, available = true,
            revision = 1, config_revision = 1, profile_revision = 1, scope_revision = 1},
        player = {in_zone = true, game_state = 5, cur_hp = 12, max_hp = 20, cur_mana = 42,
            max_mana = 50, cur_endurance = 16, max_endurance = 20, cast_name = 'Test Spell'},
    }
    local function call(name)
        f.calls[name] = (f.calls[name] or 0) + 1
    end
    local function click(name)
        local value = f.clicks[name]
        f.clicks[name] = nil
        return value == true
    end
    local function input(name, value)
        local edited = f.inputs[name]
        f.inputs[name] = nil
        if edited == nil then return value, false end
        return edited, true
    end
    local function bump(field)
        f.snapshot.revision = f.snapshot.revision + 1
        f.snapshot[field] = f.snapshot[field] + 1
    end
    local function noop() end
    local ui = setmetatable({
        Cond = {Always = 1}, Col = {PlotHistogram = 2}, InputTextFlags = {ReadOnly = 8},
        WindowFlags = {NoResize = 1, NoCollapse = 2, NoMove = 4},
        GetTime = function() return f.time end,
        GetIO = function() return {width = 1200, height = 800} end,
        window = function(name, draw) equal(name, 'Crest settings'); f.draw = draw end,
        Begin = function(name)
            f.windows[#f.windows+1] = name
            return true, f.close_window ~= name
        end,
        SetNextWindowFocus = function() call('focus') end,
        BeginTabBar = function() return true end,
        BeginTabItem = function(tab) return tab == f.tab end,
        CollapsingHeader = function() return true end,
        Button = click, SmallButton = click, Checkbox = input, SliderFloat = input, InputText = input,
        InputTextWithHint = function(name, _, value) return input(name, value) end,
        InputTextMultiline = function(name, value, capacity, _, _, flags)
            f.multiline = {value = value, capacity = capacity, flags = flags}
            return input(name, value)
        end,
        Text = function(label) f.labels[#f.labels+1] = label end,
        TextWrapped = function(label) f.wrapped[label] = true end,
        ProgressBar = function(_, _, _, label) f.labels[#f.labels+1] = label end,
    }, {__index = function() return noop end})
    local methods = {
        view_flags = function()
            if legacy then return end
            return (f.snapshot.open and 1 or 0) |
                (f.config.personal_bar and f.snapshot.enabled and f.snapshot.has_character and 2 or 0)
        end,
        settings = function()
            local state = {}
            for name, value in pairs(f.snapshot) do state[name] = value end
            if legacy then state.config_revision, state.profile_revision, state.scope_revision = nil, nil, nil end
            return state
        end,
        get_config = function() return Config.export(f.config) end,
        get_profiles = function() return f.profiles end,
        personal = function() return f.player end,
        replace_settings = function(blob)
            f.config = assert(Config.import(blob))
            bump('config_revision')
            return true
        end,
        save_settings = function() return true end,
        set_setting = function(name, value) f.snapshot[name] = value; return true end,
        save_profile = function(name, blob)
            f.profiles[':' .. name] = blob
            bump('profile_revision')
            return true
        end,
        delete_profile = function(name)
            if f.fail_delete then return false end
            f.profiles[':' .. name] = nil
            bump('profile_revision')
            return true
        end,
    }
    local env = setmetatable({ui = ui, hs = {Plugin = function(name)
        equal(name, 'crest')
        call('provider')
        if not f.attached then return end
        return setmetatable({}, {__index = function(_, method)
            call('resolve')
            return function(...)
                call(method)
                if f.attached then return methods[method](...) end
            end
        end})
    end}}, {__index = _G})
    if not legacy then
        env.hs.UI = {plugins = {Get = env.hs.Plugin}}
        env.hs.Plugin = function() error("The catalog owns missing providers too") end
    end
    env.dofile = function(path) return assert(loadfile(path, 't', env))() end
    env.dofile('native/ui/crest.lua')
    function f:frame(delta)
        self.time = self.time + (delta or 0)
        self.windows, self.labels, self.wrapped, self.multiline = {}, {}, {}, nil
        self.draw()
    end
    function f:has_label(label)
        for _, got in ipairs(self.labels) do if got == label then return true end end
        return false
    end
    f.bump = bump
    return f
end

do
    local f = fixture(false)
    f:frame()
    for _ = 1, 4 do f:frame(0.02) end
    equal(f.calls.provider, 1)
    equal(f.calls.view_flags, 1)
    equal(f.calls.settings, nil)
    equal(f.calls.get_config, nil)
    equal(f.calls.get_profiles, nil)
    f.snapshot.open = true
    f:frame(0.03)
    equal(f.windows[1], 'Hailstone Crest')
    equal(f.calls.focus, 1)
    equal(f.calls.settings, 1)
    equal(f.calls.get_config, 1)
    f:frame(0.01)
    equal(f.calls.settings, 1)
    equal(f.calls.focus, 1)
    f.close_window = 'Hailstone Crest'
    f:frame(0.01)
    equal(f.snapshot.open, false)
    f:frame(0.01)
    equal(#f.windows, 0)
    equal(f.calls.resolve, 10)
end

do
    local f = fixture(false)
    f.snapshot.open, f.tab = true, 'Preview & status'
    f:frame()
    assert(f.wrapped['Optional indicators are waiting for supported data.'])
    f.snapshot.server_data, f.snapshot.storage_error = true, 'Unable to save settings.'
    f:frame(0.11)
    assert(f.wrapped['Optional indicators are receiving supported data.'])
    assert(f.wrapped['Unable to save settings.'])
    equal(f.calls.get_config, 1)
    equal(f.calls.get_profiles, nil)
    f.snapshot.storage_error = nil
    f:frame(0.11)
    equal(f.wrapped['Unable to save settings.'], nil)
end

do
    local f = fixture(false)
    f.config.personal_bar, f.config.personal_mana, f.config.personal_endurance = true, true, true
    f:frame()
    equal(f.windows[1], 'Crest Personal')
    equal(f.calls.personal, 1)
    equal(f:has_label('Casting: Test Spell'), true)
    equal(f:has_label('HP  12 / 20  (60%)'), true)
    f.player = {in_zone = true, game_state = 5, cur_hp = 14, max_hp = 20, cast_name = ''}
    f:frame(0.05)
    equal(f.calls.personal, 1)
    equal(f:has_label('HP  12 / 20  (60%)'), true)
    f:frame(0.06)
    equal(f.calls.personal, 2)
    equal(f:has_label('HP  14 / 20  (70%)'), true)
    equal(f:has_label('Casting: Test Spell'), false)
    f.close_window = 'Crest Personal'
    f:frame(0.01)
    equal(f.config.personal_bar, false)
    f:frame(0.01)
    equal(#f.windows, 0)
    equal(f.calls.get_config, 1)
end

do
    local f = fixture(false)
    f.snapshot.open = true
    f.profiles[':Zulu'] = Config.export(f.config)
    f.profiles[':12'] = Config.export(f.config)
    f:frame()
    equal(f.calls.get_profiles, nil)
    f.tab = 'Profiles'
    f:frame(0.01)
    equal(f.calls.get_profiles, 1)
    equal(f.labels[1], '12')
    equal(f.labels[2], 'Zulu')
    equal(f.multiline, nil)
    f.config.width = 248
    f.bump('config_revision')
    f:frame(0.1)
    equal(f.calls.get_config, 2)
    equal(f.calls.get_profiles, 1)
    f.clicks['Export current'] = true
    f:frame(0.01)
    equal(f.multiline.flags, 8)
    equal(f.multiline.capacity, #f.multiline.value)
    equal(assert(Config.import(f.multiline.value)).width, 248)
    f.clicks['Close profile text'] = true
    f:frame(0.01)
    equal(f.multiline, nil)
    local imported = Config.repair({width = 210})
    for i = 1, Config.MAX_RULES do imported.rules[i] = Config.rule({name = string.rep('L', 73) .. i}) end
    local blob = Config.export(imported)
    assert(#blob > 12000 and #blob <= 32768)
    f.clicks['Import profile text'], f.inputs['Profile data'] = true, blob
    f:frame(0.01)
    equal(f.multiline.capacity, 32768)
    f.clicks['Import profile text'] = true
    f:frame(0.01)
    equal(f.config.width, 210)
    equal(#f.config.rules, Config.MAX_RULES)
    equal(f.multiline, nil)
    f.inputs['Profile name'], f.clicks['Save named profile'] = 'Alpha', true
    f:frame(0.01)
    assert(f.profiles[':Alpha'])
    equal(f.labels[2], 'Alpha')
    f.fail_delete, f.clicks.Delete = true, true
    f:frame(0.1)
    assert(f.profiles[':12'])
    f.fail_delete, f.clicks.Delete = false, true
    f:frame(0.01)
    equal(f.profiles[':12'], nil)
    f:frame(0.01)
    equal(f.labels[1], 'Alpha')
    equal(f.calls.get_config, 2)
end

do
    local f = fixture(false)
    f.snapshot.open = true
    f:frame()
    local replacement = Config.repair({width = 208})
    f.config = replacement
    f.bump('scope_revision')
    f.inputs['Bar width'] = 223
    f:frame(0.02)
    equal(f.config.width, 208)
    equal(f.calls.replace_settings, nil)
    f:frame(0.02)
    equal(f.calls.get_config, 2)
    f.snapshot.open = false
    f.snapshot.enabled = false
    f.inputs['Bar width'] = 226
    f:frame(0.02)
    equal(f.calls.replace_settings, nil)
    f:frame(0.02)
    equal(#f.windows, 0)
    f.attached = false
    f:frame(0.12)
    equal(#f.windows, 0)
    f.attached, f.snapshot.open, f.snapshot.enabled = true, true, true
    f:frame(0.12)
    equal(f.calls.provider, 2)
    equal(f.windows[1], 'Hailstone Crest')
end

do
    local f = fixture(true)
    f:frame()
    equal(f.calls.view_flags, 1)
    equal(f.calls.settings, 1)
    equal(f.calls.get_config, 1)
    f.config.personal_bar = true
    f.bump('config_revision')
    f:frame(0.11)
    equal(f.windows[1], 'Crest Personal')
    equal(f.calls.view_flags, 1)
    f.snapshot.open = true
    f:frame(0.11)
    equal(f.windows[1], 'Hailstone Crest')
    equal(f.windows[2], 'Crest Personal')
    equal(f.calls.get_profiles, nil)
end

print('Crest native Lua visibility, personal, profile, scope, and legacy checks passed')
