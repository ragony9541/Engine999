# Behaviour: Spin | model | turns around its own up axis (coins, fans, display stands)
# Engine999 behaviour preset (Inspector > Behaviour). This copy belongs to your project: change it freely.

param :turns_per_second, 0.25, -5..5

def update(dt)
  entity.rotation[1] += @turns_per_second * Math::PI * 2 * dt
end
