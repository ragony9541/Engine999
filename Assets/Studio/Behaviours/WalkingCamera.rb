# Behaviour: Walking camera | camera | first-person walk: gravity, floors and walls stop you, Space jumps, Shift runs
# Engine999 behaviour preset (Inspector > Behaviour). This copy belongs to your project: change it freely.
# The camera has no physics body, so it feels the world with physics.cast rays; their answers arrive one frame later.

param :walk_speed, 4.0, 0.5..20     # metres per second
param :run_speed, 8.0, 0.5..30      # while Shift is held
param :jump_speed, 5.0, 0..20       # upward speed of a jump
param :gravity, 18.0, 0..60         # metres per second squared
param :eye_height, 1.7, 0.3..3      # eye above the floor
param :radius, 0.3, 0.1..1          # body radius for walls
param :look_speed, 0.003, 0.0005..0.02
param :hold_right_to_look, true     # false: the mouse always turns the view

def start
  @eye = entity.world_position.dup
  @pitch = -entity.rotation[0]
  @yaw = entity.rotation[1]
  @fall = 0.0
  @grounded = false
  @ground = nil
  @wall = nil
end

def update(dt)
  dx, dy = input.mouse_delta
  if !@hold_right_to_look || input.down?(:mouse_right)
    @yaw += dx * @look_speed
    @pitch = (@pitch - dy * @look_speed).clamp(-1.5, 1.5)
  end
  forward = [Math.sin(@yaw), 0.0, Math.cos(@yaw)]
  right = [Math.cos(@yaw), 0.0, -Math.sin(@yaw)]

  # Floor: last frame's ray down from the eye. Close enough while falling = stand on it (also steps up small ledges).
  if @ground && @ground.ready?
    if @ground.id && @fall <= 0 && @ground.distance <= @eye_height + 0.05
      @eye[1] += @eye_height - @ground.distance
      @fall = 0.0
      @grounded = true
    else
      @grounded = false
    end
  end
  if @grounded && input.pressed?(:space)
    @fall = @jump_speed
    @grounded = false
  end
  unless @grounded
    @fall = [@fall - @gravity * dt, -50.0].max
    @eye[1] += @fall * dt
  end

  # Walls: last frame's sphere cast along the walk direction; the part of the step into the wall is removed (slide).
  speed = input.down?(:shift) ? @run_speed : @walk_speed
  wish = 3.times.map { |i| forward[i] * input.axis(:s, :w) + right[i] * input.axis(:a, :d) }
  length = Math.sqrt(wish[0]**2 + wish[2]**2)
  wish = wish.map { |v| v / length } if length > 1
  if @wall && @wall.ready? && @wall.id && @wall.normal
    n = [@wall.normal[0], 0.0, @wall.normal[2]]
    into = wish[0] * n[0] + wish[2] * n[2]
    wish = 3.times.map { |i| wish[i] - n[i] * into } if into < 0
  end
  step = speed * dt
  @eye[0] += wish[0] * step
  @eye[2] += wish[2] * step

  chest = [@eye[0], @eye[1] - @eye_height * 0.5, @eye[2]]
  @wall = length > 0.01 ? physics.cast(chest, wish, distance: step + 0.05, radius: @radius) : nil
  @ground = physics.cast(@eye, [0, -1, 0], distance: @eye_height + 0.6)

  look = [Math.sin(@yaw) * Math.cos(@pitch), Math.sin(@pitch), Math.cos(@yaw) * Math.cos(@pitch)]
  entity.position = @eye.dup
  entity.rotation = [-@pitch, @yaw, 0.0]
  camera.look_at(@eye, 3.times.map { |i| @eye[i] + look[i] })
end
