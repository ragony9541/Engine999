# Template: Player character | capsule controller skeleton (hooks and hints, you write the moves)
# __NAME__.rb — attach to the character model. Docs/ScriptGuide.md chapter 3 builds this step by step.

param :walk_speed, 4.0, 0..20
param :jump_speed, 5.0, 0..20

def start
  # 1. Make the controller: character(speed:, jump:) gives WASD + Space movement; keep it in @controller.
  #    .camera_relative(camera) makes W go where the camera looks.
  # 2. Make the camera follow: camera.orbit(entity.id, input: input, distance: 4.5)
end

def update(dt)
  # 3. Call @controller.update(dt) every frame.
  # 4. Ideas: run with input.down?(:shift), play animations with skeletal.play(entity.id, 'Walk').
end
