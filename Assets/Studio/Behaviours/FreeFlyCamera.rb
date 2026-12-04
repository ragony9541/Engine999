# Behaviour: Free-fly camera | camera | WASD flies, Q / E down / up, hold the right mouse button to look, Shift is faster
# Engine999 behaviour preset (Inspector > Behaviour). This copy belongs to your project: change it freely.
# Rotation convention: entity.rotation = [pitch, yaw, roll] in radians (positive pitch looks down).

param :speed, 6.0, 0.5..50          # metres per second
param :boost, 3.0, 1..10            # speed multiplier while Shift is held
param :look_speed, 0.003, 0.0005..0.02
param :hold_right_to_look, true     # false: the mouse always turns the view

def start
  @eye = entity.world_position.dup
  @pitch = -entity.rotation[0]
  @yaw = entity.rotation[1]
end

def update(dt)
  dx, dy = input.mouse_delta
  if !@hold_right_to_look || input.down?(:mouse_right)
    @yaw += dx * @look_speed
    @pitch = (@pitch - dy * @look_speed).clamp(-1.5, 1.5)
  end
  forward = [Math.sin(@yaw) * Math.cos(@pitch), Math.sin(@pitch), Math.cos(@yaw) * Math.cos(@pitch)]
  right = [Math.cos(@yaw), 0.0, -Math.sin(@yaw)]
  move = input.axis(:s, :w)
  side = input.axis(:a, :d)
  lift = input.axis(:q, :e)
  speed = @speed * (input.down?(:shift) ? @boost : 1.0)
  3.times { |i| @eye[i] += (forward[i] * move + right[i] * side + (i == 1 ? lift : 0.0)) * speed * dt }
  entity.position = @eye.dup
  entity.rotation = [-@pitch, @yaw, 0.0]
  camera.look_at(@eye, 3.times.map { |i| @eye[i] + forward[i] })
end
