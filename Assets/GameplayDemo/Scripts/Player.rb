def start
  physics.body(entity.id, type: :dynamic, mass: 75, friction: 0.5)
  @controller = character(speed: 4, jump: 5)
  camera.follow(entity.id, offset: [0, 3, -6], target_offset: [0, 0.5, 0])
end

def update(dt)
  @controller.update
end
