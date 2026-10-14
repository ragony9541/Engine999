def start
  @controller=character(speed:4,jump:5,radius:0.3,height:1.8,step:0.3,slope:50)
  entity.position=state['player_position'] if state['player_position']
  camera.follow(entity.id,offset:[0,3,-6],target_offset:[0,0.5,0],collision:true)
end
def update(dt)
  @controller.update
  state['player_position']=entity.position
  debug.watch('Grounded',physics.grounded?(entity.id))
end
