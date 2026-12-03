# Template: Trigger zone | an invisible area that reports who walks in and out (goal, door, checkpoint)
# __NAME__.rb — attach to a box placed where the zone should be.

param :target, 'Player'   # name of the object the zone reacts to

def start
  physics.body(entity.id, type: :static, trigger: true)   # no collision, only enter / exit events
end

def on_trigger_enter(other)
  # `other` is an id. Compare it with find(@target)&.id, then do something (open a door, add a point, ...).
end

def on_trigger_exit(other)
end
