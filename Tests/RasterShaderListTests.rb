# Every raster shader entry the engine compiles must be in CMakeLists.txt raster_entries: installs ship only the
# precompiled .cso files (no raster .hlsl), so a missing entry breaks the raster preview in the installed editor
# ("Precompiled shader is missing", 1.4.0 PrecipitationPS).
root = File.expand_path('..', __dir__)
cmake = File.read(File.join(root, 'CMakeLists.txt'), encoding: 'UTF-8')
block = cmake[/set\(raster_entries(.*?)\n\s*\)/m, 1] or abort('raster_entries block not found in CMakeLists.txt')
listed = block.scan(/"(\w+):(\w+):(\w+)"/).map { |_, entry, target| "#{entry}:#{target}" }
used = Dir[File.join(root, 'Engine', '**', '*.cpp')].flat_map do |file|
  File.read(file, encoding: 'UTF-8').scan(/(?:CompileShader|LoadRasterShader)\(\s*[^,()]+?\s*,\s*"(\w+)"\s*,\s*"(\w+_5_1)"/).map { |entry, target| ["#{entry}:#{target}", File.basename(file)] }
end
abort('no raster shader loads found (pattern out of date?)') if used.size < 20
missing = used.reject { |key, _| listed.include?(key) }.uniq
unless missing.empty?
  missing.each { |key, file| warn "Raster shader #{key} (#{file}) is not precompiled: add it to raster_entries in CMakeLists.txt" }
  exit 1
end
puts "RasterShaderListTests passed (#{used.map(&:first).uniq.size} entries)"
