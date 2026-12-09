# Player: walk, jump with coyote time and a jump buffer, sprite animation from Player.png
# (4 x 2 frames: 0-1 idle, 2 jump, 3 fall, 4-7 run).
param :speed, 6.0, 1..20
param :jump, 9.5, 1..30

def start
  physics.body(entity.id, type: :dynamic, mass: 1, friction: 0, restitution: 0)
  physics.capsule(entity.id, radius: 0.3, height: 0.9, step: 0.2, slope: 50)
  camera.follow(entity.id, offset: [0, 1, -10], target_offset: [0, 1, 0], collision: false)
  @spawn = entity.position.dup
  @coyote = 0
  @buffer = 0
  @state = nil
end

def update(dt)
  x = input.axis(:a, :d)
  x += 1 if input.down?(:right)
  x -= 1 if input.down?(:left)
  x = x.clamp(-1, 1)
  grounded = physics.grounded?(entity.id)
  @coyote = grounded ? 0.1 : [@coyote - dt, 0].max
  jump_key = input.pressed?(:space) || input.pressed?(:w) || input.pressed?(:up)
  @buffer = jump_key ? 0.12 : [@buffer - dt, 0].max
  if @buffer > 0 && @coyote > 0
    physics.jump(entity.id, [0, @jump, 0])
    @buffer = 0
    @coyote = 0
  end
  physics.move(entity.id, [x * @speed, 0, 0])
  physics.teleport(entity.id, @spawn) if entity.position[1] < -12   # fell into a gap
  sprite.flip(entity, x: x < 0) if x != 0
  animate(grounded ? (x != 0 ? :run : :idle) : :air)
end

def animate(state)
  return if state == @state
  @state = state
  case state
  when :idle then sprite.play(entity, first: 0, count: 2, fps: 3)
  when :run  then sprite.play(entity, first: 4, count: 4, fps: 12)
  when :air  then sprite.frame(entity, 2)
  end
end