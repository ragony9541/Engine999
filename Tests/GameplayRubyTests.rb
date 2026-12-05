require 'tmpdir'
require_relative '../Assets/Studio/GameServices'
require_relative '../Assets/Studio/Gameplay'
source=File.read(File.expand_path('../Assets/Studio/Worker.rb',__dir__),encoding:'UTF-8')
eval(source[source.index('class StudioEntity')...source.index('class StudioGraphics')])
eval(source[source.index('class StudioPhysicsHit')...source.index('class StudioSpawn')])
eval(source[source.index('class StudioSkeletal')...source.index('class StudioBehaviour')])
def need(ok,message);raise message unless ok;end
entities={};[[1,[0,1,0]],[2,[0,1,1]],[3,[0,1,0.5]]].each { |id,p| entities[id]=StudioEntity.new(id,p+[0,0,0]+[1,1,1]+[1,1,1]) }
physics=StudioPhysics.new(entities);input=StudioInput.new;ui=StudioUi.new;audio=StudioAudio.new;skeletal=StudioSkeletal.new(entities,audio)
scene=Struct.new(:current).new('Main');def scene.load(name);self.current=name;end
Dir.mktmpdir do |folder|
 state=StudioState.new(folder,'test');game=StudioGameplay.new(entities,physics,input,scene,state,ui,skeletal)
 game.vitals(1,faction:'player');dead=0;game.vitals(2,health:50,faction:'enemy') { dead+=1 };game.vitals(3,faction:'player')
 need(!game.damage(3,20,source:1),'Friendly fire enabled');game.quest('battle',objectives:{'kill:enemy'=>1},reward:-> { game.give('reward') })
 game.attack(1);query=physics.commands.last;physics.cast_result([query[1].to_s,'3','0.4','0','1','0.4','0','0','-1']);game.update(0.1);need(game.health(2)==50,'Cast hit damaged another actor')
 need(!game.attack(1),'Cooldown bypass');game.update(0.25);game.update(0.1);game.attack(1);query=physics.commands.last;physics.cast_result([query[1].to_s,'2','1','0','1','1','0','0','-1']);game.update(0);need(game.health(2)==25,'Cast damage absent')
 need(!game.damage(2,25,source:1),'Damage grace ignored');game.update(0.2);game.damage(2,25,source:1);need(dead==1&&game.quest_complete?('battle')&&game.item_count('reward')==1,'Kill / reward failed');game.emit('kill:enemy');need(game.item_count('reward')==1,'Reward repeated')
 game.give('crystal',2);need(game.take('crystal')&&game.item_count('crystal')==1,'Inventory failed');state.save;state.clear;state.load;game.restore_state;need(game.item_count('crystal')==1,'Saved inventory lost')
 game.interactable(2,label:'blocked',once:true) { game.give('interacted') };game.interact(1);query=physics.commands.last;physics.cast_result([query[1].to_s,'3','0.4','0','1','0.4','0','0','-1']);game.update(0);need(game.item_count('interacted')==0,'Interaction passed through wall')
 game.interact(1);query=physics.commands.last;physics.cast_result([query[1].to_s,'2','1','0','1','1','0','0','-1']);game.update(0);need(game.item_count('interacted')==1&&game.nearby(1).nil?,'One-shot interaction failed')
 game.dialogue('test',nodes:{'start'=>{text:'Hello',choices:[{text:'Continue',next:'end'}]},'end'=>{text:'Done',choices:[{text:'Close'}]}});game.talk('test');ui.events(['dialogue_choice_0']);game.update(0);need(game.dialogue_active?,'Dialogue branch closed');game.update(0);need(!game.dialogue_active?,'Dialogue close failed');ui.events([])
 game.dialogue('eight',nodes:{'start'=>{text:'Choices',choices:Array.new(8) { |i| {text:i.to_s} }}});game.talk('eight');need(ui.nodes['dialogue_choice_7'][2][1]+ui.nodes['dialogue_choice_7'][2][3]<=720,'Dialogue choices outside viewport');game.end_dialogue
 game.checkpoint(1);entities[1].position=[4,1,4];need(game.restore_checkpoint(1)&&physics.commands.last[1]==:teleport,'Checkpoint failed')
 game.vitals(2,faction:'enemy');game.enemy(2,target:1,patrol:[[0,1,2]]);game.update(0.2);query=physics.commands.find { |c| c[0]=='PHYSICS_RAY'&&c[1]==physics.commands.select { |v| v[0]=='PHYSICS_RAY' }.last[1] };physics.cast_result([query[1].to_s,'3','0.2','0','1','0','0','0','1']);game.update(0.01);need(game.ai_state(2)=='patrol','AI saw through blocker')
 controller=StudioCharacter.new(1,physics,input,speed:3,jump:5);physics.grounds(['1','1']);def input.axis(a,b);b==:w ? 1.0 : 0.0;end;controller.update(1.0/60);need(physics.commands.last[-1]>0&&physics.commands.last[-1]<3,'Acceleration snapped');need(controller.dodge&&!controller.dodge,'Dodge spam bypass')
 camera=StudioCamera.new(entities);camera.orbit(1,input:input);camera.update(0.016);need(camera.commands.last[0]=='CAMERA','Orbit missing')
 voice=audio.play('Assets/test.wav');skeletal.lips_from_audio(1,voice);audio.levels([voice.to_s,'0.2','0.1']);skeletal.update(0.1);need(skeletal.commands.last[3]>0.5,'Audio envelope lips missing');audio.finished(voice);skeletal.update(0.2);need(skeletal.commands.last[3]<0.1,'Finished voice left mouth open')
 voice=audio.play('Assets/test.wav');skeletal.visemes(1,voice,cues:[[0,{'MouthWide'=>0}],[1,{'MouthWide'=>1}]]);audio.levels([voice.to_s,'0.2','0.5']);skeletal.update(0);need(skeletal.commands.last[2]=='MouthWide'&&skeletal.commands.last[3]==0.5,'Timed visemes failed')
 skeletal.knockdown(1,seconds:0.1);skeletal.update(0.2);need(skeletal.commands.any? { |c| c[0]=='RAGDOLL'&&c[2]==0 },'Auto recovery did not request standing');skeletal.ragdoll_states(['1','0']);skeletal.update(0.01);need(!skeletal.ragdoll_active?(1),'Native recovery status ignored')
end
pad=input.gamepad(0);need(!pad.connected?&&!pad.down?(:a),'Gamepad default state')
input.gamepad_assign(%w[0 1 4096 0.5 -0.25 0 0 0.75 0]);need(pad.connected?&&pad.down?(:a)&&pad.pressed?(:a)&&pad.left_stick==[0.5,-0.25]&&pad.left_trigger==0.75,'Gamepad state was not assigned')
input.gamepad_assign(%w[0 1 4096 0 0 0 0 0 0]);need(pad.down?(:a)&&!pad.pressed?(:a),'Gamepad press edge repeated')
input.rumble(0,0.5,1);need(input.commands.last==['RUMBLE',0,0.5,1],'Rumble command missing');bad=false;begin;input.rumble(0,2,0);rescue RuntimeError;bad=true;end;need(bad,'Rumble range not validated')
bad=false;begin;pad.down?(:turbo);rescue RuntimeError;bad=true;end;need(bad,'Unknown gamepad button accepted')
puts 'Gamepad state / edges / rumble passed.'
physics.commands.clear;physics.particle_system('water',capacity:8000,radius:0.04,color:[0.2,0.4,0.9],fluid:true,lifetime:20)
physics.emit_particles('water',position:[0,3,0],count:500,spread:0.2);physics.clear_particles('water')
need(physics.commands.map(&:first)==%w[PARTICLE_SYSTEM PARTICLE_EMIT PARTICLE_CLEAR]&&physics.commands[0].size==15&&physics.commands[1].size==10,'Particle commands malformed')
physics.commands.clear;physics.particle_system('blood',preset: :blood,capacity:2048);physics.splash('blood',position:[0,1,0],direction:[0,2,0],speed:4,count:30);physics.clear_stains
need(physics.commands.map(&:first)==%w[PARTICLE_SYSTEM PARTICLE_EMIT PARTICLE_STAINS_CLEAR]&&physics.commands[0][2]==2048&&physics.commands[0][14]==1&&physics.commands[1][5..7]==[0.0,4.0,0.0],'Particle preset / splash / stains malformed')
physics.commands.clear;physics.water(height:1,visible:true,area:[-5,-5,5,5],waves:1.0)
need(physics.commands[0].size==16&&physics.commands[0][5]==1&&physics.commands[0][7..10]==[-5,-5,5,5],'Visible water command malformed')
[->{physics.particle_system('x',preset: :lava)},->{physics.particle_system('x',bogus:1)},->{physics.water(area:[1,0,0,1])},->{physics.water(waves:3)},->{physics.splash('x',position:[0,0,0],direction:[0,0,0])}].each { |bad| rejected=false;begin;bad.call;rescue RuntimeError,ArgumentError;rejected=true;end;need(rejected,'Invalid fluid / water request accepted') }
[->{physics.particle_system('x',capacity:10)},->{physics.particle_system('x',radius:2)},->{physics.particle_system('x',color:[2,0,0])},->{physics.emit_particles('x',position:[0,0,0],count:0)},->{physics.emit_particles("a\tb",position:[0,0,0])}].each { |bad| rejected=false;begin;bad.call;rescue RuntimeError;rejected=true;end;need(rejected,'Invalid particle request accepted') }
physics.commands.clear;puts 'Particle commands and validation passed.'
fluid=physics.fluid;fluid.emitter('torch',position:[0,1,0],radius:0.2,velocity:[0,2,0],fuel:1.5,smoke:0.5,rate:4);fluid.emitter('torch',position:[0,1,0],enabled:false);fluid.remove('torch');fluid.clear
need(physics.commands.map(&:first)==%w[FLUID_EMITTER FLUID_EMITTER FLUID_REMOVE FLUID_CLEAR]&&physics.commands[0].size==14&&physics.commands[0][13]==1&&physics.commands[1][13]==0&&fluid.emitters.empty?,'Fluid commands malformed')
[->{fluid.emitter('x',position:[0,0,0],radius:0)},->{fluid.emitter('x',position:[0,0,0],fuel:11)},->{fluid.emitter('x',position:[0,0,0],velocity:[0,2000,0])},->{fluid.emitter('x',position:[0,0])},->{fluid.emitter('a b',position:[0,0,0])},->{fluid.emitter('x',position:[0,0,0],enabled:1)}].each { |bad| rejected=false;begin;bad.call;rescue RuntimeError;rejected=true;end;need(rejected,'Invalid fluid request accepted') }
physics.commands.clear;33.times { |i| fluid.emitter("e#{i}",position:[i,0,0]) rescue (need(i==32,'Fluid emitter limit is not 32');break) };need(fluid.emitters.size==32,'Fluid emitter limit not enforced');physics.commands.clear;puts 'Fluid commands and validation passed.'
net=StudioNet.new;net.host(7777,max_peers:4,bind:'127.0.0.1');net.connect('example.com',7000);net.send_message(2,"a\tb\n".b+[0,255].pack('C*'),reliable:false);net.broadcast('all');net.disconnect(2);net.close
need(net.commands==[['NET','host',7777,4,'127.0.0.1'],['NET','connect','example.com',7000],['NET','send',2,0,'6109620a00ff'],['NET','send','all',1,'616c6c'],['NET','disconnect',2],['NET','close']],'Network commands malformed')
[->{net.host(70000)},->{net.host(1,max_peers:33)},->{net.host(1,bind:'any')},->{net.connect('a b',1)},->{net.connect('x',0)},->{net.send_message(1,'x'*1201)},->{net.send_message(-1,'x')}].each { |bad| rejected=false;begin;bad.call;rescue RuntimeError,ArgumentError,TypeError;rejected=true;end;need(rejected,'Invalid network request accepted') }
net.state_assign(%w[1 0 7777 1,2]);net.event(%w[connected 2]);net.event(['message','2','6869']);net.event(%w[disconnected 2])
need(net.host?&&net.connected?&&net.id==0&&net.port==7777&&net.peers==[1,2]&&net.poll==[[:connected,2],[:message,2,'hi'],[:disconnected,2]]&&net.poll.empty?,'Network state/events not assigned')
net.state_assign(%w[2 _ 0].map { |v| v=='_' ? '' : v });need(net.mode==:connecting&&net.id.nil?&&!net.connected?,'Connecting state wrong')
puts 'Network commands, validation and events passed.'
seq_ui=StudioUi.new;seq_camera=StudioCamera.new(entities);seq_input=StudioInput.new;skip_now=false;seq_input.define_singleton_method(:pressed?) { |k| k==27&&skip_now };fired=[];ended=nil
sequencer=StudioSequencer.new(entities,seq_camera,StudioAnimation.new(entities),skeletal,audio,seq_ui,seq_input)
sequencer.define('intro',duration:4) { |s| s.camera(0..2,eye:[[0,0,0],[2,0,0]],target:[0,0,5]);s.camera(2..4,path:[[2,0,0],[2,2,0],[0,2,0]],target:1,ease: :in_out);s.fov(0..4,from:45,to:30);s.subtitle(1..3,'hello');s.fade(3..4,from:0,to:1);s.event(1.5) { fired<<:a };s.event(3.5) { fired<<:b } }
seq_camera.follow(1);seq_camera.commands.clear;sequencer.play('intro') { |done| ended=done };sequencer.send(:update,1.0)
look=seq_camera.commands.select { |c| c[0..1]==['CAMERA','look'] }.last;need(look[2..4].map { |v| v.round(6) }==[1,0,0]&&look[5..7]==[0,0,5],'Sequence camera move wrong');need(seq_ui.nodes['seq_subtitle']&&seq_ui.nodes['seq_bar_top'],'Subtitle / letterbox missing')
sequencer.update(0.6);need(fired==[:a]&&sequencer.playing?,'Sequence event timing wrong')
sequencer.update(0.9);look=seq_camera.commands.select { |c| c[0..1]==['CAMERA','look'] }.last;need((look[2..4].zip([2,0.5,0]).all? { |a,b| (a-b).abs<0.6 })&&look[5..7]==entities[1].world_position,'Spline shot / entity target wrong')
skip_now=true;sequencer.update(0.01);need(fired==[:a,:b]&&ended==true&&!sequencer.playing?,'Skip did not finish the sequence');need(%w[seq_subtitle seq_fade seq_bar_top seq_bar_bottom].none? { |id| seq_ui.nodes.key?(id) },'Sequence UI left behind')
seq_camera.commands.clear;seq_camera.update(0.016);need(seq_camera.commands.any? { |c| c[0..1]==['CAMERA','look'] },'Follow camera not restored')
[->{sequencer.define('bad',duration:0)},->{sequencer.define('bad',duration:2) { |s| s.camera(0..3,eye:[[0,0,0],[1,1,1]],target:[0,0,0]) }},->{sequencer.play('missing')},->{sequencer.define('bad',duration:2) { |s| s.fade(0..1,from:0,to:2) }}].each { |bad| rejected=false;begin;bad.call;rescue RuntimeError,KeyError;rejected=true;end;need(rejected,'Invalid sequence accepted') }
puts 'Sequencer shots / spline / FOV / subtitles / letterbox / events / skip / camera restore passed.'
puts 'Combat obstruction / factions / cooldown / death / reward once / inventory persistence / interaction LOS / dialogue / checkpoint / AI obstruction / smooth movement / dodge / orbit / audio lips / visemes passed.'
