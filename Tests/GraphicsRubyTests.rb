require 'ripper'
require 'tempfile'
root=File.expand_path('..',__dir__)
worker=File.read(root+'/Assets/Studio/Worker.rb',encoding:'UTF-8')
first=worker.index('class StudioGraphicsGroup');last=worker.index('class StudioPhysicsHit',first)
eval(worker[first...last],TOPLEVEL_BINDING,'Worker.rb')
def need(ok,msg);raise msg unless ok;end
template=File.read(root+'/Assets/Studio/Engine.rb',encoding:'UTF-8')
# The default script is closed: one preset line plus the scene look. Every option lives in the reference doc,
# whose block is the former full template (the engine's standard values).
reference=File.read(root+'/Docs/GraphicsReference.md',encoding:'UTF-8')
full=reference[/```ruby\r?\n(def configure_graphics\r?\n.*?\r?\nend)\r?\n```/m,1];need(full,'GraphicsReference.md lacks the full configure_graphics block')
need(template.match?(/^  graphics\.preset = :auto /)&&!template.match?(/^\s*graphics\.use_rt\s*=/),'Template must use graphics.preset = :auto')
need(template.scan(/^\s*graphics\./).size<=20,'Template must stay short (advanced options belong in Docs/GraphicsReference.md)')
covered=[]
full.scan(/^\s*(?:#\s*)?graphics\.(?:(raster|rt)\.)?(\w+)\s*=/).each do |scope,key|
  key=key.to_sym
  if scope
    covered<<(scope=='rt' ? StudioGraphics::RT : StudioGraphics::RASTER).fetch(key)
  else
    covered.concat(key==:use_rt ? [:renderer] : key==:resolution ? [:width,:height] : [key])
  end
end
need((StudioGraphics::KEYS-covered).empty?,"GraphicsReference.md lacks: #{StudioGraphics::KEYS-covered}")
# The standard values are exactly the reference lines (so a preset-only script looks like the old full template).
{raster:StudioGraphics::STANDARD_RASTER,rt:StudioGraphics::STANDARD_RT}.each do |scope,standard|
  lines=full.scan(/^\s*graphics\.#{scope}\.(\w+)\s*=\s*([^#\r\n]*?)\s*(?:#|\r?$)/).to_h { |k,v| [k.to_sym,PreviewGraphics.value(Ripper.sexp(v)[1][0])] }
  need(lines==standard,"STANDARD_#{scope.upcase} differs from GraphicsReference.md: #{(lines.to_a-standard.to_a)+(standard.to_a-lines.to_a)}")
end
bridge=File.read(root+'/Engine/scripting/RubyRunner.cpp')
StudioGraphics::KEYS.each { |key| need(bridge.include?('key=="'+key.to_s+'"'),"Bridge lacks #{key}") }
app=File.read(root+'/Editor/qt/QtStudioApplication.cpp')
comparison=app[app.index('static bool SameGraphics')...app.index('static bool SameGraphics')+12000]
bridge.scan(/[bt]=&c\.(\w+)/).flatten.uniq.each { |field| need(comparison.include?("a.#{field}==b.#{field}"),"Preview sync lacks #{field}") }
run_script=lambda do |script|
  runtime=StudioGraphics.new;context=Object.new;context.define_singleton_method(:graphics){runtime}
  context.instance_eval(script);context.send(:configure_graphics)
  Tempfile.create(['graphics','.rb']) do |f|
    f.write("raise 'game code must not run'\n"+script);f.flush
    preview=StudioGraphics.new;PreviewGraphics.load(f.path,preview)
    need(preview.changes==runtime.changes,'Preview/runtime differ')
  end
  runtime
end
# :auto follows the hardware tier the engine publishes. A 5090 (tier 0) gets exactly the former full RT template,
# a mid-tier PC the former template's Raster profile (high preset), weaker PCs medium / low.
{'0'=>:ultra,'1'=>:high,'2'=>:medium,'3'=>:low,'4'=>:low,'5'=>:high,'x'=>:high}.each do |tier,name|
  ENV['E999_HARDWARE_TIER']=tier;need(StudioGraphics.auto_preset==name,"Tier #{tier} did not pick #{name}")
end
[['0',true],['1',false]].each do |tier,rt|
  ENV['E999_HARDWARE_TIER']=tier
  closed=run_script.(template).drain;old=run_script.(full.sub(/^(  graphics\.use_rt = )true/){"#{$1}#{rt}"}).drain
  need(closed[:auto_quality]==true&&closed==old,"Tier #{tier}: preset template differs from the full template: #{(closed.to_a-old.to_a)+(old.to_a-closed.to_a)}")
end
ENV['E999_HARDWARE_TIER']='3';low=run_script.(template).drain;need(low[:renderer]==:raster&&low[:gtao]==false&&low[:ssr]==false&&low[:exposure]==-0.3&&low[:rt_sky]==true,'Integrated tier did not get the low preset with the scene look')
s=StudioGraphics.new;s.preset=:ultra;s.time_of_day=18.5;out=s.drain;need(out[:rt_time_of_day]==18.5,'graphics.time_of_day did not reach the RT profile');s.use_rt=false;need(s.drain[:rt_time_of_day]==18.5,'graphics.time_of_day did not reach the Raster profile')
# Preview must match actual Ruby execution for both profiles without running game code (former full template).
[false,true].each do |rt|
  script=full.sub(/^(  graphics\.use_rt = )true/){"#{$1}#{rt}"};need(script!=full||rt,'Reference renderer line missing')
  runtime=run_script.(script)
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
m=StudioGraphics.new;m.renderer=:rt;m.rt.transformer_model=true;need(m.drain[:dlss_model]==:auto,'transformer_model true must pick the DLSS model by GPU (:auto)')
m=StudioGraphics.new;m.renderer=:rt;m.rt.transformer_model=true;m.rt.dlss_model=:dlss4;need(m.drain[:dlss_model]==:dlss4,'rt.dlss_model must win over transformer_model')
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
p=StudioGraphics.new;p.preset=:high;p.raster.ssr=false;out=p.drain;need(out[:renderer]==:raster&&out[:gtao]==true&&out[:sun_scattering]==false&&out[:baked_lighting]==true&&out[:fluid]==false&&out[:ssr]==false&&out[:exposure]==-0.3,'High preset / override wrong (presets apply the standard look)')
p=StudioGraphics.new;p.preset=:low;out=p.drain;need(out[:gtao]==false&&out[:ssr]==false&&out[:local_shadows]==false,'Low preset wrong')
StudioGraphics::PRESETS.each_value { |preset| [[:raster,StudioGraphics::RASTER],[:rt,StudioGraphics::RT]].each { |scope,map| preset[scope].each_key { |key| need(map.key?(key),"Preset key #{key} unknown") } } }
ENV['E999_HARDWARE_TIER']='1';a=StudioGraphics.new;a.preset=:auto;need(a.preset==:auto&&a.drain[:auto_quality]==true,'Auto preset did not enable auto quality')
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
