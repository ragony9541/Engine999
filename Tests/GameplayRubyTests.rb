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
need(physics.commands.map(&:first)==%w[PARTICLE_SYSTEM PARTICLE_EMIT PARTICLE_CLEAR]&&physics.commands[0].size==14&&physics.commands[1].size==10,'Particle commands malformed')
[->{physics.particle_system('x',capacity:10)},->{physics.particle_system('x',radius:2)},->{physics.particle_system('x',color:[2,0,0])},->{physics.emit_particles('x',position:[0,0,0],count:0)},->{physics.emit_particles("a\tb",position:[0,0,0])}].each { |bad| rejected=false;begin;bad.call;rescue RuntimeError;rejected=true;end;need(rejected,'Invalid particle request accepted') }
physics.commands.clear;puts 'Particle commands and validation passed.'
puts 'Combat obstruction / factions / cooldown / death / reward once / inventory persistence / interaction LOS / dialogue / checkpoint / AI obstruction / smooth movement / dodge / orbit / audio lips / visemes passed.'
