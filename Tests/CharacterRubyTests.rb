source=File.read(File.expand_path('../Assets/Studio/Worker.rb',__dir__),encoding:'UTF-8')
first=source.index('class StudioSkeletal');last=source.index('class StudioBehaviour',first)
eval(source[first...last],TOPLEVEL_BINDING,'Worker.rb',source[0...first].count("\n")+1)
def need(value,message);raise message unless value;end
skeletal=StudioSkeletal.new({1=>Object.new})
skeletal.material(1,'Body',type: :skin);skeletal.morph(1,'Smile',0.4)
skeletal.ik(1,'foot',root:'Hip',middle:'Knee',tip:'Foot',ground:true)
skeletal.root_motion(1,'Pelvis');skeletal.ragdoll(1);skeletal.secondary(1,'hair',bones:['A','B','C'])
need(skeletal.commands.map(&:first).include?('CHAR_IK'),'IK protocol absent')
skeletal.tree(1,samples:[[0,'Idle'],[3,'Walk'],[6,'Run']],value:4.5)
need((skeletal.commands.last[3]-0.5).abs<0.001,'Blend tree interpolation failed')
count=skeletal.commands.count { |c| c[0]=='SKELETAL' };skeletal.tree(1,samples:[[0,'Idle'],[3,'Walk'],[6,'Run']],value:5)
need(skeletal.commands.count { |c| c[0]=='SKELETAL' }==count,'Continuous blend tree reset playback')
events=[];skeletal.events(1,'Walk',duration:1,markers:[[0.25,'left'],[0.75,'right']]) { |name,id| events<<name }
skeletal.update(2.1);need(events==%w[left right left right],'Loop event crossings were lost or doubled')
skeletal.blink(1,interval:1,duration:0.2);skeletal.update(1.1)
need(skeletal.commands.last[0]=='MORPH'&&skeletal.commands.last[3]>0.9,'Blink envelope failed')
flag=false;machine=StudioMotionMachine.new(skeletal,1,states:{idle:{clip:'Idle'},walk:{clip:'Walk'}},initial: :idle)
machine.transition(:idle,:walk) { flag };machine.update;need(machine.state==:idle,'Unmet transition fired');flag=true;machine.update;need(machine.state==:walk,'State transition did not fire')
begin;skeletal.secondary(1,'bad',bones:['A']);raise 'Invalid chain accepted';rescue RuntimeError=>e;raise if e.message=='Invalid chain accepted';end
# Two hits in a row keep both limbs physical; each limb returns on its own time, then the ragdoll ends.
limbs=->{ c=skeletal.commands.reverse.find { |x| x[0]=='RAGDOLL' }; c }
skeletal.hit(1,'Head',[0,0,5],seconds:0.5);skeletal.hit(1,'Hand_L',[0,5,0],limb:'UpperArm_L',seconds:1)
need(limbs.().include?('Head')&&limbs.().include?('UpperArm_L'),'Second hit dropped the first limb')
skeletal.hit_tick(0.6);need(!limbs.().include?('Head')&&limbs.().include?('UpperArm_L'),'Expired limb stayed physical')
skeletal.hit_tick(0.5);need(limbs.()[2]==0,'Ragdoll did not end after the last hit')
puts 'Character Ruby morph / materials / IK / GPU physics protocol / blend tree / loop events / blink / state transitions / combined hits passed.'
