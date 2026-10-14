# Open PhysicsDemo.e999project in Editor, then Run.
# Graphics apply in the preview. Physics runs only during Run.
def configure_graphics
  graphics.renderer = :raster # :rt uses the same physics simulation
  graphics.resolution = [1920, 1080]
  graphics.ssao = true
  graphics.gtao = true
  graphics.bloom_strength = 0.06
end

def start
  physics.gravity = [0, -9.81, 0]
  physics.body(1, type: :static, friction: 0.6)
  physics.body(2, type: :dynamic, mass: 1)
  physics.body(3, type: :dynamic, mass: 1, restitution: 0.65)
  physics.impulse(3, [1.5, 0, 0])
end

def on_collision(first_id, second_id)
  puts "Collision: #{first_id} <-> #{second_id}"
end

# In update(dt), use physics.force(id, [x,y,z]) or physics.velocity(id, [x,y,z]).
# physics.teleport(id, [x,y,z]) moves a body without changing its velocity.
