require 'ripper'
require 'tempfile'
root=File.expand_path('..',__dir__)
worker=File.read(root+'/Assets/Studio/Worker.rb',encoding:'UTF-8')
first=worker.index('class StudioGraphicsGroup');last=worker.index('class StudioPhysicsHit',first)
eval(worker[first...last],TOPLEVEL_BINDING,'Worker.rb')
def need(ok,msg);raise msg unless ok;end
template=File.read(root+'/Assets/Studio/Engine.rb',encoding:'UTF-8')
# Every public graphics wire key must remain documented in the default script.
covered=[]
template.scan(/^\s*(?:#\s*)?graphics\.(?:(raster|rt)\.)?(\w+)\s*=/).each do |scope,key|
  key=key.to_sym
  if scope
    covered<<(scope=='rt' ? StudioGraphics::RT : StudioGraphics::RASTER).fetch(key)
  else
    covered.concat(key==:use_rt ? [:renderer] : key==:resolution ? [:width,:height] : [key])
  end
end
need((StudioGraphics::KEYS-covered).empty?,"Template lacks: #{StudioGraphics::KEYS-covered}")
bridge=File.read(root+'/Engine/scripting/RubyRunner.cpp')
StudioGraphics::KEYS.each { |key| need(bridge.include?('key=="'+key.to_s+'"'),"Bridge lacks #{key}") }
app=File.read(root+'/Editor/qt/QtStudioApplication.cpp')
comparison=app[app.index('static bool SameGraphics')...app.index('static bool SameGraphics')+12000]
bridge.scan(/[bt]=&c\.(\w+)/).flatten.uniq.each { |field| need(comparison.include?("a.#{field}==b.#{field}"),"Preview sync lacks #{field}") }
# Preview must match actual Ruby execution for both profiles without running game code.
[false,true].each do |rt|
  # Every option is an explicit line; the renderer switch alone selects the profile.
  need(template.include?("\n  graphics.use_rt = true ")&&!template.match?(/^\s*graphics\.preset\s*=/),'Template must select options per line, not through an active preset')
  script=template.sub("\n  graphics.use_rt = true ","\n  graphics.use_rt = #{rt} ");need(script!=template||rt,'Template renderer line missing')
  runtime=StudioGraphics.new;context=Object.new;context.define_singleton_method(:graphics){runtime}
  context.instance_eval(script);context.send(:configure_graphics)
  Tempfile.create(['graphics','.rb']) do |f|
    f.write("raise 'game code must not run'\n"+script);f.flush
    preview=StudioGraphics.new;PreviewGraphics.load(f.path,preview)
    need(preview.changes==runtime.changes,"Preview/runtime differ for #{rt}")
  end
  output=runtime.drain
  need(output[:renderer]==(rt ? :rt : :raster),'Wrong renderer')
  need(output[:width]==0&&output[:height]==0,'Template resolution must follow the window')
  need(output[:bloom] && output[:fog],'Default effects missing')
  need(runtime.drain.empty?,'Graphics retransmitted unchanged')
  if rt
    need(output[:rt_character] && !output[:rt_ctf] && !output[:rt_omm] && output[:rt_omm_level]==6 && output[:dlss_quality]==:quality && output[:frame_multiplier]==1 && output[:rt_texture_filter]==1,'Default RT feature aliases failed')
  else
    need(!output.key?(:rt_character),'Inactive RT profile applied')
  end
end
g=StudioGraphics.new;g.raster.bloom=false;g.rt.bloom=true;g.rt.bloom_strength=0.7;g.rt.dlss=true;g.rt.dlss_quality=:balanced;g.rt.transformer_model=false;g.rt.frame_generation=true;g.rt.frame_multiplier=4;g.rt.texture_filtering=true;g.rt.texture_filter=3;g.rt.ctf=true
need(!g.drain[:bloom],'RT contaminated raster')
g.use_rt=true;out=g.drain
need(out[:bloom] && out[:bloom_strength]==0.7 && out[:dlss_quality]==:balanced && out[:dlss_model]==:legacy && out[:frame_multiplier]==4 && out[:rt_texture_filter]==3 && out[:rt_ctf],'RT profile/enable switches failed')
g.use_rt=false;need(!g.drain[:bloom],'Raster profile was lost')
g.preview_scope=:rt;out=g.drain;need(out[:bloom] && !out.key?(:renderer),'Preview override changed Run renderer or ignored RT profile')
g.preview_scope=:raster;need(!g.drain[:bloom],'Raster preview override ignored profile')
[-> { g.rt.dlss=1 },-> { g.rt.omm=1 },-> { g.rt.ctf=1 },-> { g.raster.ssr=1 },-> { g.use_rt=:rt },-> { g.rt.unknown=true }].each do |fn|
  rejected=false;begin;fn.call;rescue StandardError;rejected=true;end;need(rejected,'Invalid toggle accepted')
end
Tempfile.create(['invalid-graphics','.rb']) do |f|
  f.write("def configure_graphics\n graphics.rt.bloom = system('echo unsafe')\nend\n");f.flush
  rejected=false;begin;PreviewGraphics.load(f.path,StudioGraphics.new);rescue StandardError;rejected=true;end
  need(rejected,'Preview allowed arbitrary expression')
end
# NVIDIA Flow fluids: separate Raster/RT switches and cell sizes, boolean switch.
f=StudioGraphics.new;f.raster.fluid=false;f.raster.fluid_cell_size=0.005;f.rt.fluid=true;f.rt.fluid_cell_size=0.02
out=f.drain;need(out[:fluid]==false&&out[:fluid_cell_size]==0.005,'Raster fluid profile failed')
f.use_rt=true;out=f.drain;need(out[:fluid]==true&&out[:fluid_cell_size]==0.02,'RT fluid profile failed')
rejected=false;begin;f.rt.fluid=1;rescue StandardError;rejected=true;end;need(rejected,'Non-boolean fluid switch accepted')
# Presets: renderer, profile contents, later assignments override, invalid names rejected.
p=StudioGraphics.new;p.preset=:ultra;out=p.drain;need(out[:renderer]==:rt&&out[:rt_restir_gi]==true&&out[:dlss_quality]==:quality&&out[:fluid_cell_size]==0.02,'Ultra preset wrong')
p=StudioGraphics.new;p.preset=:high;p.raster.ssr=false;out=p.drain;need(out[:renderer]==:raster&&out[:gtao]==true&&out[:sun_scattering]==false&&out[:baked_lighting]==true&&out[:fluid]==false&&out[:ssr]==false&&!out.key?(:exposure),'High preset / override wrong')
p=StudioGraphics.new;p.preset=:low;out=p.drain;need(out[:gtao]==false&&out[:ssr]==false&&out[:local_shadows]==false,'Low preset wrong')
StudioGraphics::PRESETS.each_value { |preset| [[:raster,StudioGraphics::RASTER],[:rt,StudioGraphics::RT]].each { |scope,map| preset[scope].each_key { |key| need(map.key?(key),"Preset key #{key} unknown") } } }
rejected=false;begin;StudioGraphics.new.preset=:extreme;rescue StandardError;rejected=true;end;need(rejected,'Unknown preset accepted')
# The editor's "Apply preset" writes per-line values from a table mirrored in GraphicsDock.cpp.
dock=File.read(root+'/Editor/qt/tools/GraphicsDock.cpp',encoding:'UTF-8');table=dock[/GraphicsPresetTable=R"\((.*?)\)";/m,1];need(table,'GraphicsDock preset table missing')
expected=StudioGraphics::PRESETS.flat_map { |name,preset| %i[raster rt].map { |scope| "#{name} #{scope} #{preset[:renderer]==scope ? "use_rt=#{scope==:rt} " : ''}"+preset[scope].map { |key,value| "#{key}=#{value.inspect}" }.join(' ') } }
need(table.split("\n")==expected,'GraphicsDock preset table differs from Worker.rb PRESETS')
# Resolution: :window follows the output (0 x 0 on the wire), arrays fix it, anything else is rejected.
r=StudioGraphics.new;r.resolution=:window;out=r.drain;need(out[:width]==0&&out[:height]==0,'resolution :window failed')
r.resolution=[2560,1440];out=r.drain;need(out[:width]==2560&&out[:height]==1440,'Fixed resolution failed')
[:full,[1920],'1920x1080'].each { |bad| rejected=false;begin;StudioGraphics.new.resolution=bad;rescue StandardError;rejected=true;end;need(rejected,"Invalid resolution #{bad.inspect} accepted") }
puts 'Graphics presets,Graphics template coverage, boolean toggles, renderer isolation, preview/runtime parity and history drain, fluid profiles passed.'
