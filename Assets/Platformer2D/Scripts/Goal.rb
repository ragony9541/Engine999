# Goal flag: reaching it ends the stage.
def start
  physics.body(entity.id, type: :static, trigger: true)
end

def on_trigger_enter(other)
  state['won'] = true if other == find('Player')&.id
end