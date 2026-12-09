# Docs/ScriptGuide.md stays true: every Ruby block parses, every service call and key exists, and the
# blocks marked <!-- run --> run start and update against the real script services. Also covers the
# script helpers (find, vector math, key names).
require 'ripper'
require 'tmpdir'
require_relative '../Assets/Studio/GameServices'
require_relative '../Assets/Studio/Gameplay'
source=File.read(File.expand_path('../Assets/Studio/Worker.rb',__dir__),encoding:'UTF-8')
eval(source[source.index('class StudioEntity')...source.index('entities={}; behaviours')])
def need(ok,message);raise message unless ok;end
guide=File.read(File.expand_path('../Docs/ScriptGuide.md',__dir__),encoding:'UTF-8')
blocks=guide.scan(/^(<!-- run -->\n)?```ruby\n(.*?)^```/m)
need(blocks.size>=10,'Guide lost its examples')
blocks.each { |_,code| need(Ripper.sexp(code),"Guide example does not parse:\n#{code}") }

services={'graphics'=>StudioGraphics,'physics'=>StudioPhysics,'input'=>StudioInput,'camera'=>StudioCamera,'scene'=>StudioScene,'debug'=>StudioDebug,'state'=>StudioState,'audio'=>StudioAudio,'ui'=>StudioUi,'animation'=>StudioAnimation,'skeletal'=>StudioSkeletal,'gameplay'=>StudioGameplay,'net'=>StudioNet,'sequencer'=>StudioSequencer,'nav'=>StudioNav,'fluid'=>StudioFluid,'sprite'=>StudioSprite,'tilemap'=>StudioTilemap}
guide.scan(/\b(#{services.keys.join('|')})\.([a-z_]+[?!]?)/).uniq.each do |service,name|
  klass=services[service]
  need(klass.method_defined?(name)||klass.method_defined?("#{name}="),"Guide names a missing call: #{service}.#{name}")
end
guide.scan(/graphics\.(raster|rt)\.([a-z_]+)/).uniq.each do |scope,name|
  need((scope=='raster' ? StudioGraphics::RASTER : StudioGraphics::RT).key?(name.to_sym),"Guide names a missing option: graphics.#{scope}.#{name}")
end
keys=StudioInput.new;guide.scan(/input\.(?:down|pressed)\?\(:([a-z0-9_]+)\)/).uniq.each { |(key)| keys.code(key.to_sym) }

# Helpers.
need(keys.code(:f5)==116&&keys.code(:f12)==123&&keys.code(:escape)==27&&keys.code(:enter)==13&&keys.code(:e)==69&&keys.code('e')==69&&keys.code(:mouse_middle)==4,'Key names wrong')
bad=begin;keys.code(:nope);false;rescue RuntimeError => error;error.message.include?(':f5');end;need(bad,'Unknown key message lacks the key list')
Dir.mktmpdir do |folder|
  entities={};physics=StudioPhysics.new(entities);input=StudioInput.new;camera=StudioCamera.new(entities);scene=StudioScene.new;debug=StudioDebug.new;state=StudioState.new(folder,'guide');audio=StudioAudio.new;ui=StudioUi.new;animation=StudioAnimation.new(entities);skeletal=StudioSkeletal.new(entities,audio);net=StudioNet.new;fx=StudioFx.new(physics,camera,scene,audio);sequencer=StudioSequencer.new(entities,camera,animation,skeletal,audio,ui,input,fx,scene);graphics=StudioGraphics.new
  gameplay=StudioGameplay.new(entities,physics,input,scene,state,ui,skeletal)
  {'Player'=>[0,1,0],'Door'=>[1,1,0],'Crystal'=>[0,1,1],'Coin'=>[3,1,0]}.each_with_index { |(name,at),i| e=StudioEntity.new(i+1,at+[0,0,0]+[1,1,1]+[1,1,1]);e.name=name;entities[i+1]=e }
  extra=StudioEntity.new(9,[5,1,0]+[0,0,0]+[1,1,1]+[1,1,1]);extra.name='Coin';entities[9]=extra
  make=->(entity) { StudioBehaviour.new(entity,graphics,physics,input,camera,scene,debug,state,audio,ui,animation,skeletal,gameplay,net,sequencer,fx) }
  host=make.(nil)
  need(host.find('Door').id==2&&host.find('None').nil?&&host.find_all('Coin').map(&:id)==[4,9]&&host.entity_by_id(3).name=='Crystal','find failed')
  need(host.add([1,2,3],[1,1,1])==[2,3,4]&&host.sub([1,2,3],[1,1,1])==[0,1,2]&&host.mul([1,2,3],2)==[2,4,6]&&host.length([3,4,0])==5&&host.distance([0,0,0],[0,3,4])==5,'Vector math wrong')
  need(host.normalize([0,0,2])==[0,0,1]&&host.normalize([0,0,0])==[0,0,0]&&host.direction([0,0,0],[2,0,0])==[1,0,0]&&host.lerp(0,10,0.5)==5&&host.lerp([0,0,0],[2,4,6],0.5)==[1,2,3],'Vector helpers wrong')
  need(host.move_towards(0,10,3)==3&&host.move_towards(9,10,3)==10&&host.move_towards([0,0,0],[10,0,0],4)==[4,0,0]&&host.move_towards([9,0,0],[10,0,0],4)==[10,0,0],'move_towards overshoots')
  need((host.radians(180)-Math::PI).abs<1e-9&&(host.degrees(Math::PI)-180).abs<1e-9,'Angle conversion wrong')
  # A script's own method wins over a helper.
  own=make.(nil);own.instance_eval('def add(a,b);:mine;end');need(own.add(1,2)==:mine,'Helper overrode a script method')

  # Guide examples run: start, then a few frames with every key pressed once.
  runs=blocks.select { |marker,_| marker }.map(&:last);need(runs.size>=3,'Guide lost its runnable examples')
  ran=runs.map do |code|
    target=code.lines.first.include?('Engine.rb') ? nil : entities[code.lines.first.include?('Door') ? 2 : 1]
    script=make.(target);script.instance_eval(code,'ScriptGuide.md',1)
    script.configure_graphics;script.start
    physics.grounds(['1','1']);input.assign([0,0]+Array.new(512) { '0' })
    script.update(1.0/60);ui.input_tick(input,1.0/60);gameplay.update(1.0/60);script.update(1.0/60)
    input.assign([0,0]+Array.new(256) { |i| ['1','1'] }.flatten);script.update(1.0/60)
    input.assign([0,0]+Array.new(512) { '0' });10.times { script.update(1.0/60) };script
  end
  need(ran.size==runs.size,'Guide examples did not run')
end
puts 'Script guide examples, service names, keys and script helpers passed.'
