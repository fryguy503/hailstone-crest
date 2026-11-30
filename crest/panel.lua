-- SPDX-License-Identifier: MIT
local C=require and require('crest.config') or dofile('crest/config.lua')
local Colors=require and require('crest.colors') or dofile('crest/colors.lua')
local M={}
local sections={
  {'general','Visibility'}, {'layout','Layout'}, {'appearance','Texture, anchors & stacking'},
  {'combat','Combat & target'}, {'text','Text'}, {'bars','Health & resources'},
  {'casts','Cast bars'}, {'indicators','Indicators'}, {'auras','Auras'}, {'personal','Personal window'}, {'colors','Colors'},
}
local section_names, unit_sections, settings_by_section = {}, {}, {}
for _, section in ipairs(sections) do section_names[section[1]] = section[2] end
for _, unit in ipairs(C.units) do
  local key = 'unit_'..unit[1]
  unit_sections[unit[1]] = key
  section_names[key] = unit[2]
end
for _, descriptor in ipairs(C.schema) do
  local key = descriptor[1]
  if not settings_by_section[key] then settings_by_section[key] = {} end
  local entries = settings_by_section[key]
  entries[#entries+1] = descriptor
end
local empty = {}
local rule_kinds = {'any','npc','player','pet'}
local function sample(ui,s,label,n,c)
  ui.PushStyleColor(ui.Col.PlotHistogram,((c>>16)&255)/255,((c>>8)&255)/255,(c&255)/255,1)
  ui.ProgressBar(n,math.min(380,s.width*2),math.max(14,s.height),label)
  ui.PopStyleColor()
end
local function help(ui,text) if ui.IsItemHovered() then ui.SetTooltip(text) end end
local function combo(ui,label,value,values)
  local changed=false
  if ui.BeginCombo(label,tostring(value)) then
    for _,v in ipairs(values) do if ui.Selectable(v,v==value) then value=v; changed=true end end
    ui.EndCombo()
  end
  return value,changed
end
local color=Colors.draw
function M.new(ui,app)
  local self={open=false,preview=true,profile_name='',profile_text='',message='',rule_name='',rule_kind='any',rule_exact=false,search='',unit='npc'}
  local function setting_label(d)
    return app.labels and app.labels[d[2]] or d[3]
  end
  local search_index, previous_search, results
  local function matching_settings(query)
    if query == previous_search then return results end
    if not search_index then
      search_index = {}
      for _, d in ipairs(C.schema) do
        local key = d[1]
        local label = key:sub(1,5) == 'unit_' and d[3] or setting_label(d)
        search_index[d] = ((section_names[key] or '')..' '..label..' '..d[2]):lower()
      end
    end
    previous_search = query
    local needle = query:lower()
    results = {}
    for _, d in ipairs(C.schema) do
      if search_index[d]:find(needle,1,true) then
        local entries = results[d[1]]
        if not entries then entries = {}; results[d[1]] = entries end
        entries[#entries+1] = d
      end
    end
    return results
  end
  local function setting(s,d)
    local value,changed=s[d[2]],false
    local label=setting_label(d)
    ui.SetNextItemWidth(260)
    if d[4]=='bool' then value,changed=ui.Checkbox(label,value)
    elseif d[4]=='number' then value,changed=ui.SliderFloat(label,value,d[6],d[7])
    elseif d[4]=='enum' then value,changed=combo(ui,label,value,d[6])
    elseif d[4]=='color' then value,changed=color(ui,label,value)
    else value,changed=ui.InputText(label,value,d[6]+1) end
    if changed then s[d[2]]=C.value(d[2],value); app.changed() end
  end
  function self:draw()
    if not self.open then return end
    ui.SetNextWindowSize(690,710)
    local opened,visible=ui.Begin('Hailstone Crest',self.open)
    self.open=opened
    if visible then
      local s=app.settings()
      ui.TextColored(0.4,0.8,1,1,'CREST  |  World nameplate replacement')
      if app.api_version()<1 then
        ui.TextColored(1,0.65,0.3,1,'The generic nameplate canvas UI API is unavailable.')
        ui.TextWrapped('Update Hailstone to enable addon-drawn world plates. Your ordinary nameplates remain active.')
      end
      if ui.BeginTabBar('crest_tabs') then
        if ui.BeginTabItem('Settings') then
          if ui.Button(s.enabled and 'Disable replacement' or 'Enable replacement') then s.enabled=not s.enabled; app.changed() end
          ui.SameLine()
          if ui.Button('Save now') then app.save() end
          ui.TextDisabled('Saved per character. Host name switches and the 250-unit visibility limit still apply.')
          self.search=ui.InputTextWithHint('Search','Find a setting...',self.search,81)
          local searching=self.search~=''
          local entries=searching and matching_settings(self.search) or settings_by_section
          for _,section in ipairs(sections) do
            if searching or ui.CollapsingHeader(section[2]) then
              if section[1]=='bars' then ui.TextWrapped('Remote HP is a percentage. Mana and endurance appear only when the server supplies them. Actual HP labels apply to yourself.') end
              if section[1]=='general' then ui.TextWrapped('Clicking plates targets the unit with a normal left click. Dragging or interacting with other windows does not target a plate. Show through walls is an explicit display option; invisibility and server targeting rules still apply.') end
              if section[1]=='casts' then ui.TextWrapped('Casts use observed server events. A cast bar does not imply that a spell can be interrupted.') end
              if section[1]=='indicators' then
                ui.TextWrapped('INV means invisible, IVU means invisible to undead, and HID means the concealment type is unknown. Tags follow Indicator placement under Texture, anchors & stacking.')
                ui.TextWrapped('The eye means an NPC detects your current concealment or is already engaged. Pacify, mez and shared symbols require matching server support. Status expires after five seconds without a complete refresh.')
              end
              if section[1]=='auras' then ui.TextWrapped('Aura badges use known self or current-target buffs only. Servers may restrict target buff inspection. Whitelist matches literal names or name fragments.') end
              if section[1]=='colors' then ui.TextDisabled('Click a color swatch for the hue wheel, RGB values, hexadecimal input and quick colors.') end
              for _,d in ipairs(entries[section[1]] or empty) do setting(s,d) end
            end
          end
          if searching then
            for _,unit in ipairs(C.units) do
              for _,d in ipairs(entries[unit_sections[unit[1]]] or empty) do
                ui.PushID(d[2]); ui.TextDisabled(unit[2]); setting(s,d); ui.PopID()
              end
            end
          end
          ui.EndTabItem()
        end
        if ui.BeginTabItem('Unit types') then
          ui.TextWrapped('Each unit type can inherit global appearance or have independent bars, color, scale, opacity, resources and casts. Combat and target multipliers apply afterward.')
          for _,unit in ipairs(C.units) do
            if ui.Selectable(unit[2],self.unit==unit[1]) then self.unit=unit[1] end
          end
          ui.Separator()
          ui.PushID(self.unit)
          local override=self.unit..'_override'
          for _,d in ipairs(settings_by_section[unit_sections[self.unit]] or empty) do
            if d[2]~=override then ui.BeginDisabled(not s[override]) end
            setting(s,d)
            if d[2]~=override then ui.EndDisabled() end
          end
          ui.PopID()
          ui.EndTabItem()
        end
        if ui.BeginTabItem('Name rules') then
          ui.TextWrapped('First matching rule wins. Names are literal text: there is no Lua or pattern execution. Rules can recolor, resize or hide matching plates.')
          self.rule_name=ui.InputText('Name or fragment',self.rule_name,81)
          self.rule_kind=combo(ui,'Entity kind',self.rule_kind,rule_kinds)
          self.rule_exact=ui.Checkbox('Exact name',self.rule_exact)
          if ui.Button('Add rule') then
            local rule=C.rule{name=self.rule_name,kind=self.rule_kind,exact=self.rule_exact}
            if rule and #s.rules<C.MAX_RULES then s.rules[#s.rules+1]=rule; self.rule_name=''; app.changed() end
          end
          ui.TextDisabled(tostring(#s.rules)..' / '..C.MAX_RULES..' rules')
          local remove,up,down
          for i,r in ipairs(s.rules) do
            ui.PushID(i)
            if ui.TreeNode(tostring(i)..'. '..r.name) then
              local changed,v=false,nil
              v,changed=ui.Checkbox('Enabled',r.enabled); if changed then r.enabled=v; app.changed() end
              v,changed=ui.Checkbox('Hide matching plates',r.hide); if changed then r.hide=v; app.changed() end
              v,changed=color(ui,'Health color',r.color); if changed then r.color=v; app.changed() end
              v,changed=ui.SliderFloat('Scale multiplier',r.scale,0.5,2); if changed then r.scale=v; app.changed() end
              if ui.Button('Move up') and i>1 then up=i end; ui.SameLine()
              if ui.Button('Move down') and i<#s.rules then down=i end; ui.SameLine()
              if ui.Button('Remove') then remove=i end
              ui.TreePop()
            end
            ui.PopID()
          end
          if remove then table.remove(s.rules,remove); app.changed() end
          if up then s.rules[up],s.rules[up-1]=s.rules[up-1],s.rules[up]; app.changed() end
          if down then s.rules[down],s.rules[down+1]=s.rules[down+1],s.rules[down]; app.changed() end
          ui.EndTabItem()
        end
        if ui.BeginTabItem('Profiles') then
          ui.TextWrapped('Choose a complete visual design. Frames, fills, label positions, target decorations, indicators and cast layouts change together. Named profiles and text exports also include name rules.')
          for i,name in ipairs(C.presets) do
            if ui.Button(name) then app.replace(C.preset(name)); self.message='Applied '..name..'.' end
            if ui.IsItemHovered() then ui.SetTooltip(C.descriptions[name] or '') end
            if i%5~=0 then ui.SameLine() end
          end
          ui.NewLine()
          self.profile_name=ui.InputText('Profile name',self.profile_name,33)
          if ui.Button('Save named profile') then self.message=app.profile_save(self.profile_name) end
          local profiles=app.profiles()
          local names
          if app.profile_names then
            names=app.profile_names()
          else
            names={}; for name in pairs(profiles) do names[#names+1]=name end; table.sort(names)
          end
          for _,name in ipairs(names) do
            ui.PushID(name)
            if ui.SmallButton('Load') then app.replace(profiles[name]); self.message='Loaded '..name..'.' end
            ui.SameLine()
            if ui.SmallButton('Delete') then
              if app.profile_delete then self.message=app.profile_delete(name)
              else profiles[name]=nil; app.changed(); self.message='Deleted '..name..'.' end
            end
            ui.SameLine(); ui.Text(name); ui.PopID()
          end
          ui.Separator()
          if ui.Button('Export current') then
            self.profile_text=C.export(app.settings())
            self.profile_transfer='export'
            self.message='Profile text is ready to select and copy.'
          end
          ui.SameLine()
          if ui.Button('Import profile text') then
            if app.profile_transfer_on_demand and self.profile_transfer~='import' then
              self.profile_text=''
              self.profile_transfer='import'
              self.message='Paste profile text, then select Import profile text again.'
            else
              local imported,why=C.import(self.profile_text)
              if imported then
                app.replace(imported); self.message='Imported profile.'; self.profile_transfer=nil
              else self.message=why end
            end
          end
          if not app.profile_transfer_on_demand then
            self.profile_text=ui.InputTextMultiline('Profile data',self.profile_text,32769,-1,260)
          elseif self.profile_transfer then
            ui.SameLine()
            if ui.Button('Close profile text') then self.profile_transfer=nil; self.profile_text='' end
            if self.profile_transfer=='export' then
              local flags=ui.InputTextFlags
              ui.InputTextMultiline('Profile data',self.profile_text,#self.profile_text,-1,260,flags and flags.ReadOnly)
            elseif self.profile_transfer=='import' then
              self.profile_text=ui.InputTextMultiline('Profile data',self.profile_text,32768,-1,260)
            end
          end
          ui.TextWrapped(self.message)
          ui.EndTabItem()
        end
        if ui.BeginTabItem('Preview & status') then
          ui.TextWrapped('These sample bars demonstrate colors and labels. World plates use the host renderer with scene depth and your normal name visibility settings.')
          ui.Text('Sample: Lv 65 Named guardian')
          sample(ui,s,'Health  62%',0.62,s.npc_color); sample(ui,s,'Mana  40%',0.4,s.mana_color); sample(ui,s,'Casting  1.8s',0.7,s.cast_color)
          ui.Separator()
          local status=app.status()
          for _,text in ipairs(status) do ui.TextWrapped(text) end
          ui.TextWrapped('Left-click plates to target when enabled. Through-wall display is optional; dragging and open windows keep their normal input behavior.')
          ui.TextWrapped('Stopping Crest restores ordinary plates automatically. No combat actions, packet sends, game-folder writes, arbitrary profile code or shared-mark commands are used.')
          ui.EndTabItem()
        end
        ui.EndTabBar()
      end
    end
    ui.End()
  end
  return self
end
return M
