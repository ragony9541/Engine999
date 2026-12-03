# Template: Empty object script | start / update hooks and one Inspector value
# __NAME__.rb — attached to an object in the Inspector (Ruby script). `entity` is that object.
# Docs/ScriptGuide.md has every hook and service.

param :speed, 1.0, 0..10   # a value you can tune in the Inspector (Script values); the script reads @speed

def start
  # Runs once when Run starts.
end

def update(dt)
  # Runs every frame; dt = seconds since the last frame.
end
