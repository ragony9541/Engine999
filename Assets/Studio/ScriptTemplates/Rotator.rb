# Template: Rotator | spins the object around its Y axis (speed in the Inspector)
# __NAME__.rb — attach to any object; change Speed in the Inspector while you watch it in Run.

param :speed, 1.0, -10..10   # radians per second

def update(dt)
  entity.rotation[1] += @speed * dt
end
