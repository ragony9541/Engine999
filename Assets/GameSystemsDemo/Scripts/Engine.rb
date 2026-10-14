def configure_graphics
  graphics.renderer = :raster
  graphics.resolution = [1920, 1080]
  graphics.taa = true
  graphics.bloom_strength = 0.09
end
def start
  state['health'] ||= 100
  state['inventory'] ||= ['key']
  ui.label('help','WASD move / Space jump / E door / F5 save',rect:[20,20,550,38])
  ui.button('save','Save checkpoint',rect:[20,65,210,38])
  ui.button('door','Open / close door',rect:[20,110,210,38])
  ui.progress('health',state['health']/100.0,rect:[20,160,210,20])
  ui.label('status','Checkpoint ready',rect:[20,190,420,34])
  animation.clip('open',duration:0.6,tracks:[{id:4,channel: :rotation,keys:[[0,[0,0,0]],[0.6,[0,Math::PI/2,0]]]}])
  animation.clip('close',duration:0.6,tracks:[{id:4,channel: :rotation,keys:[[0,[0,Math::PI/2,0]],[0.6,[0,0,0]]]}])
  @open=false
end
def update(dt)
  if ui.clicked?('save') || input.pressed?(116) # F5
    state.save
    audio.play('Assets/Audio/checkpoint.wav',volume:0.3)
    ui.text('status','Checkpoint saved. Stop and Run to restore.')
  end
  if ui.clicked?('door') || input.pressed?(:e)
    @open=!@open
    animation.play(@open ? 'open' : 'close',loop:false,fade:0.12)
    audio.play('Assets/Audio/checkpoint.wav',volume:0.25,position:[-2,1,3])
  end
  debug.watch('Inventory',state['inventory'])
end
