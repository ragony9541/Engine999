def start
  puts "Ruby started for entity #{entity.id}"
end

def update(dt)
  entity.rotation[1] += dt
end
