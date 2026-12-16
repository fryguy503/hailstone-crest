-- SPDX-License-Identifier: MIT
local ok, native_manager = pcall(function() return hs.UI.Supports("nameplates", "Revision") end)
if ok and native_manager == true then return end

local Config = dofile("crest/config.lua")
local Panel = dofile("crest/panel.lua")
local Personal = dofile("crest/personal.lua")

-- The shared widgets take MQ's Begin return order. Hailstone's pack UI reports visibility first.
local panel_ui = setmetatable({
    Begin = function(...)
        local visible, open = ui.Begin(...)
        return open, visible
    end,
    SetNextWindowSize = function(width, height, condition)
        local viewport = ui.GetIO()
        ui.SetNextWindowSize(math.min(width, math.max(1, viewport.width - 24)),
            math.min(height, math.max(0, viewport.height - 24)), condition)
    end,
}, {__index = ui})

local poll_interval = 0.1
local settings_visible, personal_visible = 1, 2
local crest, state, flags_supported, panel
local visible, next_poll = 0, 0
local settings_stamp, profiles_stamp
local settings, saved_settings
local profiles, profile_names
local player, personal_labels = nil, {}
local settings_changed = false
local notice = ""

local function bind_bridge()
    local plugins = hs.UI and hs.UI.plugins
    local get = plugins and plugins.Get or hs.Plugin
    if type(get) ~= "function" then return end
    local plugin = get("crest")
    if not plugin then return end
    crest = {
        view_flags = plugin.view_flags,
        settings = plugin.settings,
        get_config = plugin.get_config,
        get_profiles = plugin.get_profiles,
        replace_settings = plugin.replace_settings,
        save_settings = plugin.save_settings,
        save_profile = plugin.save_profile,
        delete_profile = plugin.delete_profile,
        set_setting = plugin.set_setting,
        personal = plugin.personal,
    }
end

local function config_stamp(snapshot)
    return snapshot.config_revision or snapshot.revision
end

local function profile_stamp(snapshot)
    return snapshot.profile_revision or snapshot.revision
end

local function accept_state(snapshot)
    if not snapshot or not state or state.scope_revision ~= snapshot.scope_revision then
        settings, saved_settings, settings_stamp, settings_changed = nil, nil, nil, false
        profiles, profile_names, profiles_stamp = nil, nil, nil
        player = nil
        notice = ""
        panel.profile_name, panel.profile_text, panel.profile_transfer, panel.message = "", "", nil, ""
    end
    state = snapshot
end

local function mark_changed()
    settings_changed = true
end

local function refresh_settings()
    local stamp = config_stamp(state)
    if settings and settings_stamp == stamp then return end
    settings_stamp = stamp
    local text = crest.get_config()
    if settings and text == saved_settings then return end
    local decoded, error_message = Config.import(text)
    settings = decoded or Config.repair()
    saved_settings = Config.export(settings)
    if not decoded then notice = error_message or "Crest settings could not be read." end
end

local function refresh_profiles()
    if not state then return {} end
    local stamp = profile_stamp(state)
    if profiles and profiles_stamp == stamp then return profiles end
    profiles, profile_names, profiles_stamp = {}, nil, stamp
    for key, text in pairs(crest.get_profiles() or {}) do
        if type(key) == "string" and key:sub(1, 1) == ":" then
            local profile = Config.import(text)
            if profile then profiles[key:sub(2)] = profile end
        end
    end
    return profiles
end

local function sorted_profile_names()
    local loaded = refresh_profiles()
    if not profile_names then
        profile_names = {}
        for name in pairs(loaded) do profile_names[#profile_names + 1] = name end
        table.sort(profile_names)
    end
    return profile_names
end

local function action_state(stamp)
    local current = crest.settings()
    local matches = current and state and current.scope_revision == state.scope_revision and
        current.enabled == state.enabled and (not state.open or current.open) and
        (not stamp or stamp(current) == stamp(state))
    accept_state(current)
    next_poll = 0
    return matches
end

local function apply_settings()
    if not settings_changed then return true end
    settings_changed = false
    local text = Config.export(settings)
    if text == saved_settings then return true end
    if not action_state(config_stamp) then
        settings = nil
        notice = "Crest settings changed. Review the current settings and try again."
        return false
    end
    if not crest.replace_settings(text) then
        settings = Config.import(saved_settings)
        notice = "Crest could not apply these settings."
        return false
    end
    saved_settings = text
    local applied = crest.settings()
    if applied and applied.scope_revision == state.scope_revision then
        state = applied
        settings_stamp = config_stamp(applied)
    end
    notice = ""
    return true
end

local function save_profile(name)
    name = Config.text(name, 32):match("^%s*(.-)%s*$")
    if name == "" then return "Enter a profile name." end
    if not action_state(config_stamp) then return "Crest settings changed. Try saving the profile again." end
    if not state.has_character then return "Enter a zone to save a named profile." end
    refresh_profiles()
    if not profiles[name] and #sorted_profile_names() >= Config.MAX_PROFILES then return "Profile limit reached." end

    local profile = Config.repair(settings)
    if not crest.save_profile(name, Config.export(profile)) then return "Crest could not save this profile." end
    if not profiles[name] then profile_names = nil end
    profiles[name] = profile
    return "Saved " .. name .. "."
end

local function delete_profile(name)
    if not action_state(profile_stamp) or not crest.delete_profile(name) then
        return "Crest could not delete this profile."
    end
    profiles[name], profile_names = nil, nil
    return "Deleted " .. name .. "."
end

local lines = {"Crest native nameplates"}
local function status_lines()
    lines[2] = state.has_character and "Character settings loaded." or "Waiting for a character in a zone."
    lines[3] = state.server_data and "Optional indicators are receiving supported data." or
        "Optional indicators are waiting for supported data."
    lines[4], lines[5] = nil, nil
    if type(state.storage_error) == "string" and state.storage_error ~= "" then
        lines[#lines + 1] = state.storage_error
    end
    if notice ~= "" then lines[#lines + 1] = notice end
    return lines
end

panel = Panel.new(panel_ui, {
    labels = {short_names = "Use short names for NPCs and corpses"},
    settings = function() return settings end,
    profiles = refresh_profiles,
    profile_names = sorted_profile_names,
    profile_delete = delete_profile,
    profile_transfer_on_demand = true,
    api_version = function() return state.available and 1 or 0 end,
    changed = mark_changed,
    replace = function(replacement)
        settings = Config.repair(replacement)
        settings_changed = true
    end,
    save = function()
        if not apply_settings() then return false end
        if not action_state(config_stamp) then
            notice = "Crest settings changed. Review the current settings and try again."
            return false
        end
        local saved = crest.save_settings()
        notice = saved and "Settings saved." or "Crest could not save these settings."
        return saved
    end,
    profile_save = save_profile,
    status = status_lines,
})

local function poll()
    if not crest then bind_bridge() end
    local flags = crest and flags_supported ~= false and crest.view_flags and crest.view_flags()
    if math.type(flags) == "integer" then
        flags_supported = true
        visible = flags
        if visible == 0 then return end
    end

    local snapshot = crest and crest.settings()
    if not snapshot then
        crest, flags_supported, visible = nil, nil, 0
        accept_state(nil)
        panel.open = false
        return
    end
    accept_state(snapshot)

    if math.type(flags) ~= "integer" then
        flags_supported = false
        visible = snapshot.open and settings_visible or 0
        if snapshot.has_character and snapshot.enabled then
            refresh_settings()
            if settings.personal_bar then visible = visible | personal_visible end
        end
    end
    if visible ~= 0 then refresh_settings() end
    player = visible & personal_visible ~= 0 and crest.personal() or nil
end

ui.window("Crest settings", function()
    local now = ui.GetTime()
    if now >= next_poll then
        next_poll = now + poll_interval
        poll()
    end

    if visible & settings_visible ~= 0 then
        if not panel.open then ui.SetNextWindowFocus() end
        panel.open = true
        panel:draw()
        if not panel.open then
            crest.set_setting("open", false)
            visible = visible & ~settings_visible
        end
    else
        panel.open = false
    end

    if visible & personal_visible ~= 0 and player and settings then
        Personal.draw(panel_ui, settings, player, mark_changed, player.cast_name, personal_labels)
    end
    apply_settings()
end)
