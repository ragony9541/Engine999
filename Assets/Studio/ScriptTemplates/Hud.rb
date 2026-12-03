# Template: HUD (screen UI) | labels and a button on the 1280x720 UI canvas
# __NAME__.rb — attach to any object (or copy the methods into Scripts/Engine.rb).
# Turn on View > Game UI preview (Ctrl+U) in the editor to see the layout without Run.

param :title, 'Score'

def update(dt)
  ui.label('hud_title', "#{@title}: #{state['score'] || 0}", rect: [20, 20, 300, 40])
  # ui.button('hud_pause', 'Pause', rect: [1140, 20, 120, 40])
  # if ui.clicked?('hud_pause') then ... end
end
