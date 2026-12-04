# Behaviour: Float | model | bobs gently up and down (pickups, hovering platforms, buoys)
# Engine999 behaviour preset (Inspector > Behaviour). This copy belongs to your project: change it freely.

param :height, 0.25, 0..5           # metres above and below the start point
param :cycles_per_second, 0.5, 0.01..5

def start
  @base = entity.position[1]
  @time = 0.0
end

def update(dt)
  @time += dt
  entity.position[1] = @base + Math.sin(@time * @cycles_per_second * Math::PI * 2) * @height
end
