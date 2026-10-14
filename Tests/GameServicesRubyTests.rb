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
puts 'Save backup / corruption isolation / traversal / delete / animation interpolation / pause / resume / crossfade / stop / validation passed.'
