# 2D platformer: open Platformer2D.e999project in the Editor and Run.
# A/D or the arrow keys walk, Space / W / Up jumps. Collect the coins and reach the flag.
# The level is Assets/Tilemaps/Level.e999tilemap (select the Level node and use Paint tiles in the Inspector).
def configure_graphics
  graphics.preset = :auto
  graphics.resolution = :window
end

def start
  state['coins'] = 0
  state['total'] = (1..99).count { |i| find("Coin#{i}") }   # coins are named Coin1, Coin2, ...
  state['won'] = false
end

def update(dt)
  ui.label('coins', "Coins #{state['coins']} / #{state['total']}", rect: [20, 20, 260, 40])
  ui.label('win', 'Stage clear!', rect: [490, 300, 300, 60]) if state['won']
end