-- SPDX-License-Identifier: MIT
local C=require and require('crest.config') or dofile('crest/config.lua')
local M={}
local function bar(ui,cache,label,current,maximum,color,height)
  if not C.finite(current) or not C.finite(maximum) or maximum<=0 then return end
  local fraction,text
  local saved=cache and cache[label]
  if saved and saved.current==current and saved.maximum==maximum then
    fraction,text=saved.fraction,saved.text
  else
    fraction=math.max(0,math.min(1,current/maximum))
    text=string.format('%s  %.0f / %.0f  (%.0f%%)',label,current,maximum,100*current/maximum)
    if cache then
      if not saved then saved={}; cache[label]=saved end
      saved.current,saved.maximum,saved.fraction,saved.text=current,maximum,fraction,text
    end
  end
  ui.PushStyleColor(ui.Col.PlotHistogram,((color>>16)&255)/255,((color>>8)&255)/255,(color&255)/255,1)
  ui.ProgressBar(fraction,-1,height,text)
  ui.PopStyleColor()
end

function M.draw(ui,s,p,changed,spell,cache)
  if not s.enabled or not s.personal_bar or not p or not p.in_zone or p.game_state~=5 then return end
  local flags=ui.WindowFlags.NoResize|ui.WindowFlags.NoCollapse
  if s.personal_locked then flags=flags|ui.WindowFlags.NoMove end
  ui.SetNextWindowSize(s.personal_width,0,ui.Cond.Always)
  local open,visible=ui.Begin('Crest Personal',true,flags)
  if not open then s.personal_bar=false; changed() end
  if visible then
    bar(ui,cache,'HP',p.cur_hp,p.max_hp,s.player_color,s.personal_height)
    if s.personal_mana then bar(ui,cache,'Mana',p.cur_mana,p.max_mana,s.mana_color,17) end
    if s.personal_endurance then bar(ui,cache,'End',p.cur_endurance,p.max_endurance,s.endurance_color,17) end
    local name=type(spell)=='string' and spell or spell and spell.name
    if name and name~='' then
      local label
      if cache and cache.cast_name==name then
        label=cache.cast_text
      else
        label='Casting: '..C.text(name,80)
        if cache then cache.cast_name,cache.cast_text=name,label end
      end
      ui.Text(label)
    end
  end
  ui.End()
end
return M
