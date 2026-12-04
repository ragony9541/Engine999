# Behaviour: Physics prop | model | falls, rolls and gets pushed around (crates, barrels, balls)
# Engine999 behaviour preset (Inspector > Behaviour). This copy belongs to your project: change it freely.

param :mass, 10.0, 0.1..10000       # kilograms
param :bounciness, 0.2, 0..1
param :friction, 0.6, 0..2
param :exact_shape, false           # true: the model's convex hull collides instead of its bounding box

def start
  physics.body(entity.id, type: :dynamic, mass: @mass, friction: @friction, restitution: @bounciness)
  physics.convex(entity.id) if @exact_shape
end
