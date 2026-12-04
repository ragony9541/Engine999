# Behaviour: Pulse | light | smoothly fades in and out (alarms, beacons, magic)
# Engine999 behaviour preset (Inspector > Behaviour). This copy belongs to your project: change it freely.

param :low, 0.2, 0..1               # dimmest level (1 = the Inspector colour)
param :cycles_per_second, 1.0, 0.05..10

def start
  @base = entity.color.dup
  @time = 0.0
end

def update(dt)
  @time += dt
  level = @low + (1.0 - @low) * (0.5 + 0.5 * Math.sin(@time * @cycles_per_second * Math::PI * 2))
  entity.color = @base.map { |c| (c * level).clamp(0.0, 1.0) }
end
