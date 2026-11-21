# Physics showcase: open PhysicsShowcase.e999project in the Editor and Run.
# A rope hanging from a post, a soft ball, a crate smashed into runtime pieces, a flag in the wind,
# and a car (engine + gearbox), a tank (skid steering) and a motorcycle (balance) driving circles.
def configure_graphics
  graphics.use_rt = false
  graphics.resolution = :window
  graphics.raster.sky = true
  graphics.raster.sun = 1.5
end

def start
  @car, @tank, @bike = find('Car').id, find('Tank').id, find('Motorcycle').id
  cloth.hair(find('Rope').id, root: 0.01)                       # rope: the end at the post stays, the rest swings
  cloth.soft(find('SoftBall').id, pressure: 1)                  # soft body: squashes and rounds out again
  physics.body(find('Crate').id, type: :dynamic, mass: 20)
  physics.breakable(find('Crate').id, pieces: 10, impulse: 8)   # runtime fracture when the hammer lands
  physics.body(find('Hammer').id, type: :dynamic, mass: 60)
  cloth.attach(find('Flag').id, pin_uv: 0.01, ground: false)   # flag: the pole edge stays
  physics.wind = [6, 0, 2]
  wheels = [[-0.9, -0.3, 1.4], [0.9, -0.3, 1.4], [-0.9, -0.3, -1.4], [0.9, -0.3, -1.4]]
  physics.body(@car, type: :dynamic, mass: 1200)
  physics.vehicle(@car, wheels: wheels, suspension: 0.35, torque: 350, anti_roll: 8000)
  physics.body(@tank, type: :dynamic, mass: 8000)
  physics.vehicle(@tank, type: :tank, wheels: [-1.5, -0.5, 0.5, 1.5].flat_map { |z| [[-1.1, -0.3, z], [1.1, -0.3, z]] },
                  engine: 40000, stiffness: 150000, damping: 15000, grip: 1.5)
  physics.body(@bike, type: :dynamic, mass: 250)
  physics.vehicle(@bike, type: :bike, wheels: [[0, -0.3, 0.8], [0, -0.3, -0.8]], engine: 2000, stiffness: 20000, damping: 2000)
  camera.look_at([0, 7, -17], [0, 1, 2])
end

def update(dt)
  physics.drive(@car, throttle: 0.4, steer: 0.35)
  physics.drive(@tank, steer: 1)
  physics.drive(@bike, throttle: 0.6, steer: 0.3)
end

def on_break(id, pieces)
  puts "Crate broke into pieces (group #{pieces.id})" if pieces.respond_to?(:id)
end