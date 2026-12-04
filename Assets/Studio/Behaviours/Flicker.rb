# Behaviour: Flicker | light | an unsteady light (fire, a failing lamp, torches)
# Engine999 behaviour preset (Inspector > Behaviour). This copy belongs to your project: change it freely.
# A light's colour scales its brightness, so the flicker dims the colour you set in the Inspector.

param :strength, 0.4, 0..1          # how far it dims (0 = steady)
param :speed, 12.0, 0.5..60         # changes per second

def start
  @base = entity.color.dup
  @level = 1.0
  @target = 1.0
  @wait = 0.0
end

def update(dt)
  @wait -= dt
  if @wait <= 0
    @target = 1.0 - rand * @strength
    @wait = 1.0 / @speed
  end
  @level += (@target - @level) * [dt * @speed * 2, 1.0].min
  entity.color = @base.map { |c| (c * @level).clamp(0.0, 1.0) }
end
