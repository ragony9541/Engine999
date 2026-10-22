require 'tmpdir'
require_relative '../Assets/Studio/GameServices'
def need(ok,message);raise message unless ok;end
Dir.mktmpdir('Engine999-ruby-services') do |root|
 state=StudioState.new(root,'unit');state['checkpoint']={'scene'=>'Second','position'=>[1,2,3]};state.save;state['checkpoint']['position']=[4,5,6];state.save
 path=state.slot_path('default');File.write(path,'corrupt');need(state.load&&state['checkpoint']['position']==[1,2,3],'Backup recovery failed')
 state.save;need(JSON.parse(File.read("#{path}.bak"))['data']['checkpoint']['position']==[1,2,3],'Recovery save destroyed valid backup')
 File.write(path,'corrupt');before=state.data.dup;File.write("#{path}.bak",'corrupt');begin;state.load;raise 'Corrupt saves accepted';rescue JSON::ParserError;end;need(state.data==before,'Failed load replaced state')
 begin;state.save('../escape');raise 'Traversal accepted';rescue RuntimeError=>e;raise if e.message=='Traversal accepted';end
 state.delete;need(!state.exists?,'Save delete failed')
end
Entity=Struct.new(:position,:rotation,:scale,:color)
entity=Entity.new([0,0,0],[0,0,0],[1,1,1],[1,1,1]);animation=StudioAnimation.new({1=>entity})
animation.clip('a',duration:1,tracks:[{id:1,channel: :position,keys:[[0,[0,0,0]],[1,[10,0,0]]]}]);animation.play('a',loop:false,fade:0);animation.update(0.5);need((entity.position[0]-5).abs<0.0001,'Interpolation failed')
animation.pause;animation.update(0.2);need(entity.position[0]==5,'Pause advanced clip');animation.resume;animation.update(0.1);need((entity.position[0]-6).abs<0.001,'Resume failed')
animation.clip('b',duration:1,tracks:[{id:1,channel: :position,keys:[[0,[20,0,0]],[1,[20,0,0]]]}]);animation.play('b',fade:0.4);animation.update(0.2);need(entity.position[0]>8&&entity.position[0]<20,'Crossfade popped');animation.update(0.2);need(entity.position[0]==20,'Crossfade target failed')
animation.stop(fade:0);animation.update(0);need(entity.position[0]==0,'Stop did not restore base')
begin;animation.clip('bad',duration:1,tracks:[{id:1,channel: :scale,keys:[[0,[0,1,1]]]}]);raise 'Invalid scale accepted';rescue RuntimeError=>e;raise if e.message=='Invalid scale accepted';end
# Audio source nodes: autoplay plays at the node (looping, chosen bus); spatial sources follow it.
audio=StudioAudio.new;Placed=Struct.new(:world_position)
audio.add_source(7,'Assets/Audio/Fountain.ogg',0.5,true,true,true,1,[1,2,3])
play=audio.commands.find { |c| c[1]=='play' };need(play&&play[3]=='Assets/Audio/Fountain.ogg'&&play[4]==0.5&&play[6]==1&&play[7]==1&&play[8..10]==[1,2,3]&&play[11]=='music','Autoplay source command wrong')
need(audio.source(7)==play[2],'audio.source did not return the playing handle');audio.commands.clear
audio.follow_sources({7=>Placed.new([4,5,6])});moved=audio.commands.find { |c| c[1]=='update' };need(moved&&moved[8..10]==[4,5,6],'Spatial source did not follow its node')
audio.commands.clear;audio.follow_sources({7=>Placed.new([4,5,6])});need(audio.commands.empty?,'Unmoved source sent an update')
audio.add_source(8,'Assets/Audio/Click.wav',1,false,false,false,0,[0,0,0]);need(audio.source(8).nil?&&audio.commands.none? { |c| c[1]=='play' },'Non-autoplay source played')
audio.start_source(8);flat=audio.commands.find { |c| c[1]=='play' };need(flat&&flat[7]==0&&flat[6]==0,'Non-spatial source start wrong')
puts 'Save backup / corruption isolation / traversal / delete / animation interpolation / pause / resume / crossfade / stop / validation / audio sources passed.'
