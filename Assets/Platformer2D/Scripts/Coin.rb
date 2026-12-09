# Coin: a trigger that counts itself and disappears when the player touches it.
def start
  physics.body(entity.id, type: :static, trigger: true)
  sprite.play(entity, first: 0, count: 4, fps: 8)
end

def on_trigger_enter(other)
  return unless other == find('Player')&.id
  state['coins'] += 1
  scene.destroy(entity.id)
end