# Script usability in Worker.rb:
# - StudioErrorText: script errors in plain words (the project-script line, Ruby's spelling suggestion and a hint for
#   the common beginner mistakes) while the first line stays "Class: message" for the Issues list.
# - StudioBehaviour#param: Inspector values (SCRIPT id path hex) typed by the default, clamped by the range.
require 'tmpdir'
path=File.expand_path('../Assets/Studio/Worker.rb',__dir__)
source=File.read(path,encoding:'UTF-8')
first=source.index('module StudioScriptHelpers');last=source.index('module StudioScriptLoader',first)
eval(source[first...last],TOPLEVEL_BINDING,path,source[0...first].count("\n")+1)
def need(ok,msg);raise msg unless ok;end
# param: stored text -> the default's type; missing -> default; range clamps; hot reload keeps the current value.
hex=->(text){text.unpack1('H*')}
values=StudioBehaviour.params(hex.("speed=7.5\ncount=3\non=false\nlabel=Hello = world\nmode=fast\nbad=abc"))
need(values=={'speed'=>'7.5','count'=>'3','on'=>'false','label'=>'Hello = world','mode'=>'fast','bad'=>'abc'},"params decode: #{values}")
need(StudioBehaviour.params(nil)=={}&&StudioBehaviour.params('')=={},'empty params')
b=StudioBehaviour.new(nil);b.instance_variable_set(:@__params,values)
need(b.param(:speed,5.0)==7.5&&b.instance_variable_get(:@speed)==7.5,'float param')
need(b.param(:count,1)==3&&b.param(:on,true)==false&&b.param(:label,'x')=='Hello = world'&&b.param(:mode,:slow)==:fast,'typed params')
need(b.param(:bad,4)==4,'unreadable value falls back to the default')
need(b.param(:jump,2.0,0..10)==2.0&&b.param(:power,50,0..10)==10,'default and range clamp')
b.instance_variable_set(:@speed,1.25);need(b.param(:speed,5.0)==1.25,'hot reload keeps the current value')
begin;b.param('Speed',1);need(false,'capital name accepted');rescue ArgumentError;end
# New-script templates (Inspector "New..." / File > New script): header line, valid Ruby, params typed, Rotator runs.
templates=Dir[File.expand_path('../Assets/Studio/ScriptTemplates/*.rb',__dir__)].sort
need(templates.map { |f| File.basename(f) }.include?('Empty.rb')&&templates.size>=4,"templates: #{templates}")
templates.each do |file|
  text=File.read(file,encoding:'UTF-8')
  need(text.lines.first=~/\A# Template: [^|]+\| \S/,"template header: #{file}")
  need(text.include?('__NAME__'),"template name placeholder: #{file}")
  RubyVM::InstructionSequence.compile(text.gsub('__NAME__','Test'),file)
  b=StudioBehaviour.new(nil);b.instance_variable_set(:@__params,{});text.each_line { |line| b.instance_eval(line,file) if line.start_with?('param ') }
end
spinner=Struct.new(:rotation).new([0.0,0.0,0.0])
rotator=StudioBehaviour.new(spinner);rotator.instance_variable_set(:@__params,StudioBehaviour.params('speed=2'.unpack1('H*')))
rotator.instance_eval(File.read(templates.find { |f| f.end_with?('Rotator.rb') },encoding:'UTF-8'))
rotator.update(0.5);need((spinner.rotation[1]-1.0).abs<1e-9,"rotator template: #{spinner.rotation}")
# Behaviour presets (Inspector > Behaviour): header, valid Ruby, params, and the free-fly camera moves forward with W.
behaviours=Dir[File.expand_path('../Assets/Studio/Behaviours/*.rb',__dir__)].sort
need(%w[FreeFlyCamera.rb WalkingCamera.rb Spin.rb Float.rb PhysicsProp.rb Flicker.rb Pulse.rb].all? { |n| behaviours.any? { |f| File.basename(f)==n } },"behaviours: #{behaviours}")
behaviours.each do |file|
  text=File.read(file,encoding:'UTF-8')
  need(text.lines.first=~/\A# Behaviour: [^|]+\| (camera|model|light) \| \S/,"behaviour header: #{file}")
  RubyVM::InstructionSequence.compile(text,file)
end
FakeInput=Struct.new(:keys) do
  def mouse_delta;[0,0];end
  def down?(k);keys.include?(k);end
  def pressed?(k);keys.include?(k);end
  def axis(n,p);(down?(p) ? 1.0 : 0.0)-(down?(n) ? 1.0 : 0.0);end
end
FakeCamera=Struct.new(:look) do
  def look_at(eye,target);self.look=[eye,target];end
end
FakeEntity=Struct.new(:world_position,:position,:rotation,:color)
fly_entity=FakeEntity.new([0.0,2.0,0.0],[0.0,2.0,0.0],[0.0,0.0,0.0],[1.0,1.0,1.0])
fly=StudioBehaviour.new(fly_entity);fly.instance_variable_set(:@__params,{})
fake_input=FakeInput.new([:w]);fake_camera=FakeCamera.new
fly.define_singleton_method(:input){fake_input};fly.define_singleton_method(:camera){fake_camera}
fly.instance_eval(File.read(behaviours.find { |f| f.end_with?('FreeFlyCamera.rb') },encoding:'UTF-8'))
fly.start;fly.update(0.5)
need((fly_entity.position[2]-3.0).abs<1e-9&&fake_camera.look&&fake_camera.look[1][2]>fake_camera.look[0][2],"free-fly camera: #{fly_entity.position} #{fake_camera.look}")
pulse_entity=FakeEntity.new([0,0,0],[0,0,0],[0,0,0],[1.0,0.5,0.25])
pulse=StudioBehaviour.new(pulse_entity);pulse.instance_variable_set(:@__params,{})
pulse.instance_eval(File.read(behaviours.find { |f| f.end_with?('Pulse.rb') },encoding:'UTF-8'))
pulse.start;pulse.update(0.75)
need(pulse_entity.color.all? { |c| c.between?(0,1) }&&pulse_entity.color[0]<1.0,"pulse light: #{pulse_entity.color}")
Dir.mktmpdir do |dir|
  script=File.join(dir,'Player.rb')
  File.write(script,<<~RUBY)
    class Player
      def physics; end
      def start; @speed=3; end
      def nil_value; find_nothing.position; end
      def typo; phisics; end
      def local; start; speed + 1; end
      def args; start(1); end
      def add; 1 + nil; end
      def text; "Score: " + 5; end
      def divide; 1 / 0; end
      def find_nothing; nil; end
    end
  RUBY
  load script
  run=->(name){begin;Player.new.public_send(name);rescue Exception => e;StudioErrorText.describe(e);end}
  text=run.(:nil_value)
  need(text.lines.first.start_with?('NoMethodError: undefined method'),"first line must stay Class: message: #{text}")
  need(text.include?("at #{script}:4 in"),"missing project line: #{text}")
  need(text.include?('is nil (empty)'),"missing nil hint: #{text}")
  text=run.(:typo);need(text.include?('Did you mean: physics?'),"missing spelling suggestion: #{text}")
  text=run.(:local);need(text.include?('Did you mean: @speed?')&&text.include?('@variables'),"missing local variable hint: #{text}")
  need(run.(:args).include?('different number of values'),'missing argument hint')
  need(run.(:add).include?('got nil instead of a number'),'missing nil arithmetic hint')
  need(run.(:text).include?('mixed value types'),'missing conversion hint')
  need(run.(:divide).include?('divided by zero'),'missing division hint')
  begin;eval("def broken\n  if true\n    1\nend\n",TOPLEVEL_BINDING,script,1);rescue SyntaxError => e;text=StudioErrorText.describe(e);end
  need(text.start_with?('SyntaxError:')&&text.include?("missing or extra 'end'"),"missing syntax hint: #{text}")
  # Engine lines are never reported as the project line.
  engine=Struct.new(:message,:backtrace_locations,:backtrace).new('x',caller_locations(0).select { |l| l.path==__FILE__ },[])
  need(StudioErrorText.project_line(engine),'test file should count as a project script')
end
puts 'Script usability: Inspector params typed and clamped; error text with project line, spelling suggestions and hints.'
