require 'json'
require 'fileutils'
# Saves live outside the game package and survive updates / extraction cache changes.
class StudioState
  attr_reader :data
  def initialize(root, identity)
    @directory=File.join(root,'Engine999','Saves',identity.delete('{}'));@data={};@loaded=false
  end
  def [](key);@data[key.to_s];end
  def []=(key,value);@data[key.to_s]=JSON.parse(JSON.generate(value,allow_nan:false,max_nesting:32));end
  def clear;@data.clear;end
  def restore(json);candidate=JSON.parse(json,max_nesting:32);raise 'Invalid state data' unless candidate.is_a?(Hash);@data=candidate;end
  def packet
    json=JSON.generate(@data,allow_nan:false,max_nesting:32);raise 'State limit is 1 MiB' if json.bytesize>1_048_576
    return nil if json==@last_packet;@last_packet=json;json
  end
  def slot_path(slot)
    raise 'Save slot requires 1..48 letters, digits, underscore or dash' unless slot.to_s.match?(/\A[a-zA-Z0-9_-]{1,48}\z/)
    File.join(@directory,"#{slot}.json")
  end
  def save(slot='default')
    path=slot_path(slot);bytes=JSON.generate({'version'=>1,'data'=>@data},allow_nan:false,max_nesting:32)
    raise 'Save limit is 1 MiB' if bytes.bytesize>1_048_576
    FileUtils.mkdir_p(@directory);temporary="#{path}.#{Process.pid}.tmp"
    begin
      File.open(temporary,'wb') { |f| f.write(bytes);f.flush;f.fsync }
      if File.file?(path)
        valid=begin;read(path);true;rescue JSON::ParserError,RuntimeError;false;end
        if valid
          backup="#{path}.bak.#{Process.pid}.tmp"
          begin
            File.open(backup,'wb') { |f| f.write(File.binread(path));f.flush;f.fsync }
            File.rename(backup,"#{path}.bak")
          ensure
            File.delete(backup) if File.exist?(backup)
          end
        end
      end
      File.rename(temporary,path)
    ensure
      File.delete(temporary) if File.exist?(temporary)
    end
    true
  end
  def read(path)
    raise 'Save exceeds 1 MiB' if File.size(path)>1_048_576
    value=JSON.parse(File.read(path,encoding:'UTF-8'),max_nesting:32)
    raise 'Unsupported save format' unless value.is_a?(Hash)&&value['version']==1&&value['data'].is_a?(Hash)
    value['data']
  end
  def load(slot='default')
    path=slot_path(slot);return false unless File.file?(path)
    candidate=begin;read(path);rescue JSON::ParserError,RuntimeError;raise unless File.file?("#{path}.bak");read("#{path}.bak");end
    @data=candidate;true
  end
  def exists?(slot='default');File.file?(slot_path(slot));end
  def delete(slot='default');path=slot_path(slot);[path,"#{path}.bak"].each { |f| File.delete(f) if File.file?(f) };end
end
class StudioAudio
  attr_reader :commands
  def initialize;@next=0;@commands=[];@voices={};@meters={};end
  def validate(volume,pitch,position)
    raise 'Audio volume 0..4, pitch 0.25..4, finite XYZ required' unless [volume,pitch,*position].all? { |v| v.is_a?(Numeric)&&v.finite? }&&volume.between?(0,4)&&pitch.between?(0.25,4)&&position.size==3&&position.all? { |v| v.abs<=1_000_000 }
  end
  def play(path,volume:1,pitch:1,loop:false,position:nil)
    xyz=position||[0,0,0];validate(volume,pitch,xyz)
    raise 'Audio path must be Assets/... .wav/.ogg/.mp3/.m4a/.wma' unless path.is_a?(String)&&path.start_with?('Assets/')&&path.downcase.end_with?('.wav','.ogg','.mp3','.m4a','.wma')&&!path.match?(/[\\\t\r\n:]/)&&!path.split('/').any? { |p| ['.','..',''].include?(p) }
    raise "Audio handle limit is 64" if @voices.size>=64;@next+=1;@voices[@next]=[volume,pitch,xyz.dup];@commands<<['AUDIO','play',@next,path,volume,pitch,loop ? 1 : 0,position ? 1 : 0,*xyz];@next
  end
  def update(id,volume:nil,pitch:nil,position:nil)
    previous=@voices.fetch(id);values=[volume||previous[0],pitch||previous[1],position||previous[2]];validate(*values);@voices[id]=values
    @commands<<['AUDIO','update',id,'-',values[0],values[1],0,0,*values[2]]
  end
  def levels(fields);@meters={};fields.each_slice(3) { |id,value,time| @meters[Integer(id)]=[Float(value),Float(time)] };end
  def level(id);@meters.fetch(id,[0,0])[0];end
  def seconds(id);@meters.fetch(id,[0,0])[1];end
  def playing?(id);@voices.key?(id);end
  def finished(id);@voices.delete(id);@meters.delete(id);end
  def stop(id);@voices.delete(id);@commands<<['AUDIO','stop',id,'-',1,1,0,0,0,0,0];end
  def stop_all;@voices.clear;@commands<<['AUDIO','stop_all',0,'-',1,1,0,0,0,0,0];end
end
# GPU game UI on a 1280x720 canvas (letterboxed). Text nodes take text_color (RGBA 0..1), size
# (0 = 45% of the height, else 6..200 canvas px), align (:left/:center/:right) and font (family
# name: system font or one loaded with ui.load_font('Assets/Fonts/x.ttf')). Korean and other
# scripts fall back to system fonts automatically. ui.image shows PNG/JPG/BMP files from Assets.
# Localisation: ui.locale='ko' reads Assets/Locale/ko.txt (UTF-8 "key = text" lines, # comments);
# ui.tr('menu.start', name: 'Ari') returns the text with {name} replaced (the key when missing).
class StudioUi
  attr_reader :nodes, :fonts, :locale
  attr_accessor :root
  ALIGN={left:0,center:1,right:2}.freeze
  def initialize;@nodes={};@clicked=[];@fonts=[];@fonts_sent=nil;@strings={};@locale=nil;@root=nil;end
  def put(id,kind,text,rect,color,value=0,visible=true,text_color:[0.96,0.96,0.97,1],size:0,align: :left,font:'',image:'')
    id=id.to_s;raise 'UI id must use 1..48 letters/digits/underscore/dash' unless id.match?(/\A[a-zA-Z0-9_-]{1,48}\z/)
    raise 'UI limit is 128' if @nodes.size>=128&&!@nodes.key?(id)
    raise 'UI needs finite rect / RGBA' unless rect.size==4&&color.size==4&&[*rect,*color,value].all? { |n| n.is_a?(Numeric)&&n.finite? }&&rect[0,2].all? { |n| n.between?(-16384,16384) }&&rect[2,2].all? { |n| n.between?(1,16384) }&&color.all? { |n| n.between?(0,1) }&&value.between?(0,1)
    raise 'UI text_color must be RGBA 0..1' unless text_color.is_a?(Array)&&text_color.size==4&&text_color.all? { |n| n.is_a?(Numeric)&&n.finite?&&n.between?(0,1) }
    raise 'UI text size must be 0 (auto) or 6..200' unless size.is_a?(Numeric)&&size.finite?&&(size==0||size.between?(6,200))
    raise 'UI align must be :left, :center or :right' unless ALIGN.key?(align)
    raise 'UI font must be a family name up to 64 characters' unless font.is_a?(String)&&font.size<=64&&!font.match?(/[\t\r\n]/)
    asset!(image,%w[.png .jpg .jpeg .bmp]) unless image.empty?
    @nodes[id]=[kind,text.to_s[0,2048],rect.dup,color.dup,value,!!visible,{text_color:text_color.dup,size:size,align:ALIGN[align],font:font,image:image}];id
  end
  def label(id,text,rect:[20,20,400,40],color:[0.08,0.08,0.1,1],**style);put(id,'label',text,rect,color,**style);end
  def button(id,text,rect:[20,70,200,40],color:[0.15,0.25,0.35,1],**style);put(id,'button',text,rect,color,**style);end
  def panel(id,rect:,color:[0.08,0.08,0.1,1]);put(id,'panel','',rect,color);end
  def progress(id,value,rect:[20,120,200,20],color:[0.2,0.65,0.4,1]);put(id,'progress','',rect,color,value);end
  def image(id,path,rect:,opacity:1);raise 'UI image needs an Assets path' if path.to_s.empty?;put(id,'image','',rect,[1,1,1,opacity],image:path.to_s);end
  def load_font(path);asset!(path,%w[.ttf .otf .ttc]);raise 'Font limit is 16' if @fonts.size>=16&&!@fonts.include?(path);@fonts<<path unless @fonts.include?(path);path;end
  # Engine protocol: returns the font list once after it changes.
  def font_update;return nil if @fonts_sent==@fonts||(@fonts_sent.nil?&&@fonts.empty?);@fonts_sent=@fonts.dup;@fonts;end
  def locale=(name)
    name=name.to_s;raise 'Locale must be 1..16 letters, digits, - or _' unless name.match?(/\A[A-Za-z0-9_-]{1,16}\z/);raise 'Locale needs the project folder' unless @root
    file=File.join(@root,'Assets','Locale',name+'.txt');raise "Missing locale file Assets/Locale/#{name}.txt" unless File.file?(file)
    strings={};File.foreach(file,encoding:'BOM|UTF-8').with_index(1) { |line,number| line=line.chomp;next if line.strip.empty?||line.lstrip.start_with?('#');key,text=line.split('=',2);raise "Locale #{name}.txt line #{number}: expected key = text" unless text&&!key.strip.empty?;strings[key.strip]=text.strip.gsub('\n',"\n") }
    @strings=strings;@locale=name
  end
  def tr(key,**values);text=@strings.fetch(key.to_s,key.to_s).dup;values.each { |name,value| text.gsub!("{#{name}}",value.to_s) };text;end
  def asset!(path,extensions)
    text=path.to_s;raise "UI asset must be a relative Assets/... path (#{extensions.join('/')})" unless text.start_with?('Assets/')&&!text.include?('..')&&!text.include?('\\')&&extensions.include?(File.extname(text).downcase)&&!text.match?(/[\t\r\n]/)
    raise "Missing UI asset #{text}" if @root&&!File.file?(File.join(@root,text))
  end
  def text(id,value);@nodes.fetch(id.to_s)[1]=value.to_s[0,2048];end
  def visible(id,value);@nodes.fetch(id.to_s)[5]=!!value;end
  def remove(id);@nodes.delete(id.to_s);end
  def clear;@nodes.clear;end
  def clicked?(id);@clicked.include?(id.to_s);end
  def events(ids);@clicked=ids;end
  def end_frame;@clicked.clear;end
end
# Node clips support doors, props, grouped characters, cameras and lights.
# Rotations are radians; position/scale are local to the parent, matching the editor.
class StudioAnimation
  CHANNELS=%i[position rotation scale color]
  Track=Struct.new(:id,:channel,:keys)
  Player=Struct.new(:name,:time,:loop,:speed,:weight,:target,:fade,:playing)
  attr_reader :players
  def initialize(entities);@entities=entities;@clips={};@players=[];@base={};@paused=false;end
  def clip(name,duration:,tracks:)
    raise 'Animation duration must be 0..3600 seconds' unless duration.is_a?(Numeric)&&duration.finite?&&duration>0&&duration<=3600
    raise 'Animation track limit is 256' unless tracks.is_a?(Array)&&tracks.size.between?(1,256)
    parsed=tracks.map do |track|
      id=track.fetch(:id);@entities.fetch(id);channel=track.fetch(:channel).to_sym;raise 'Invalid animation channel' unless CHANNELS.include?(channel)
      keys=track.fetch(:keys);raise 'Track needs 1..4096 keys' unless keys.size.between?(1,4096)
      previous=-1;keys=keys.map do |key|
        time,value=key;raise 'Invalid animation key' unless time.is_a?(Numeric)&&time.finite?&&time>=0&&time<=duration&&time>previous&&value.is_a?(Array)&&value.size==3&&value.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1_000_000 }
        raise 'Invalid animation scale' if channel==:scale&&!value.all? { |v| v.between?(0.01,10000) }
        raise 'Invalid animation color' if channel==:color&&!value.all? { |v| v.between?(0,1) }
        previous=time;[time.to_f,value.map(&:to_f)]
      end
      Track.new(id,channel,keys)
    end
    raise 'Duplicate animation channel' unless parsed.map { |t| [t.id,t.channel] }.uniq.size==parsed.size
    raise 'Animation clip limit is 128' if @clips.size>=128&&!@clips.key?(name.to_s)
    @clips[name.to_s]=[duration.to_f,parsed]
  end
  def load(path)
    raise 'Animation path must be Assets/...e999anim' unless path.is_a?(String)&&path.start_with?('Assets/')&&path.end_with?('.e999anim')&&!path.match?(/[\\\t\r\n:]/)&&!path.split('/').any? { |p| ['.','..',''].include?(p) }
    file=File.realpath(path);raise 'Animation escapes project' unless file.start_with?(File.realpath(Dir.pwd)+File::SEPARATOR)
    raise 'Animation file exceeds 2 MiB' if File.size(file)>2_097_152
    data=JSON.parse(File.read(file,encoding:'UTF-8'));raise 'Unsupported animation format' unless data['version']==1
    data.fetch('clips').each { |c| clip(c.fetch('name'),duration:c.fetch('duration'),tracks:c.fetch('tracks').map { |t| {id:t.fetch('id'),channel:t.fetch('channel').to_sym,keys:t.fetch('keys')} }) }
  end
  def play(name,loop:true,speed:1,fade:0.15)
    raise "Animation player limit is 128" if @players.size>=128
    @clips.fetch(name.to_s);raise 'Animation speed/fade invalid' unless [speed,fade].all? { |v| v.is_a?(Numeric)&&v.finite? }&&speed.between?(0.01,16)&&fade.between?(0,30)
    @players.each { |p| p.target=0;p.fade=fade } # crossfade from current clips
    @clips.fetch(name.to_s)[1].each { |t| @base[[t.id,t.channel]]||=@entities.fetch(t.id).public_send(t.channel).dup }
    player=Player.new(name.to_s,0,!!loop,speed,fade>0 ? 0 : 1,1,fade,true);@players<<player;player
  end
  def stop(fade:0.15);raise 'Invalid fade' unless fade.is_a?(Numeric)&&fade.finite?&&fade.between?(0,30);@players.each { |p| p.target=0;p.fade=fade };end
  def pause;@paused=true;end
  def resume;@paused=false;end
  def paused?;@paused;end
  def sample(track,time)
    keys=track.keys;return keys[0][1] if time<=keys[0][0];return keys[-1][1] if time>=keys[-1][0]
    upper=keys.bsearch_index { |k| k[0]>=time };a,b=keys[upper-1],keys[upper];ratio=(time-a[0])/(b[0]-a[0])
    3.times.map { |i| delta=b[1][i]-a[1][i];delta=(delta+Math::PI)%(2*Math::PI)-Math::PI if track.channel==:rotation;a[1][i]+delta*ratio }
  end
  def update(dt)
    return if @paused||@players.empty?;samples=Hash.new { |h,k| h[k]=[] }
    @players.each do |player|
      duration,tracks=@clips.fetch(player.name);player.time+=dt*player.speed if player.playing
      if player.loop;player.time%=duration;else;player.time=[player.time,duration].min;player.playing=false if player.time>=duration;end
      amount=player.fade>0 ? dt/player.fade : 1;player.weight+= [[player.target-player.weight,-amount].max,amount].min
      tracks.each { |t| samples[[t.id,t.channel]]<<[sample(t,player.time),player.weight] if @entities.key?(t.id) }
    end
    samples.each do |key,values|
      id,channel=key;base=@base.fetch(key);total=values.sum { |v| v[1] };normal=[total,1].max
      result=3.times.map do |i|
        base[i]*[1-total,0].max+values.sum { |value,weight| sample=value[i];sample=base[i]+(sample-base[i]+Math::PI)%(2*Math::PI)-Math::PI if channel==:rotation;sample*weight/normal }
      end
      @entities.fetch(id).public_send("#{channel}=",result)
    end
    @players.reject! { |p| p.target==0&&p.weight<=0 }
    @base.clear if @players.empty?
  end
end
# Cutscene sequencer (B-9): one timeline of camera shots (straight moves or Catmull-Rom paths,
# fixed / moving / entity targets, eased), FOV, node animation clips, skeletal clips, sounds,
# subtitles, fades, letterbox bars and timed events. The follow/orbit camera is suspended
# while a sequence plays and restored after it; skip (Escape / gamepad Start when skippable)
# jumps to the end, firing the remaining events in order.
#   sequencer.define('intro', duration: 8) do |s|
#     s.camera(0..4, eye: [[0,2,-8],[4,3,-6]], target: [0,1,0], ease: :in_out)
#     s.camera(4..8, path: [[4,3,-6],[6,2,0],[2,2,6]], target: hero_id)
#     s.subtitle(1..3.5, ui.tr('intro.line1'));s.sound(1, 'Assets/Audio/wind.wav')
#     s.fade(7..8, from: 0, to: 1);s.event(5) { gameplay.emit('intro:door') }
#   end
#   sequencer.play('intro') { puts 'done' }
class StudioSequence
  EASE={linear:->(t){t},in:->(t){t*t},out:->(t){1-(1-t)*(1-t)},in_out:->(t){t*t*(3-2*t)}}.freeze
  attr_reader :duration, :skippable, :letterbox, :shots, :fovs, :cues, :subtitles, :fades
  def initialize(duration,skippable,letterbox);@duration=duration;@skippable=skippable;@letterbox=letterbox;@shots=[];@fovs=[];@cues=[];@subtitles=[];@fades=[];end
  def camera(range,eye:nil,path:nil,target:,ease: :linear)
    range=span(range);raise 'Camera needs eye: [from, to] or path: [3..64 points]' unless (eye&&!path&&eye.is_a?(Array)&&eye.size==2)||(path&&!eye&&path.is_a?(Array)&&path.size.between?(2,64));points=(eye||path).map { |p| vector(p) }
    target=target.is_a?(Integer) ? target : target.is_a?(Array)&&target.size==2&&target.all? { |t| t.is_a?(Array) } ? target.map { |t| vector(t) } : [vector(target),vector(target)]
    @shots<<{range:range,points:points,spline:!!path,target:target,ease:easing(ease)};self
  end
  def fov(range,from:,to:,ease: :linear);range=span(range);raise 'FOV must be 10..120' unless [from,to].all? { |v| v.is_a?(Numeric)&&v.between?(10,120) };@fovs<<{range:range,from:from,to:to,ease:easing(ease)};self;end
  def clip(at,name,loop:false,speed:1);cue(at) { |s| s.animation.play(name,loop:loop,speed:speed) };end
  def skeletal(at,id,clip,loop:false,speed:1,fade:0.2);cue(at) { |s| s.skeletal.play(id,clip,loop:loop,speed:speed,fade:fade) };end
  def sound(at,path,volume:1,position:nil);cue(at) { |s| s.audio.play(path,volume:volume,position:position) };end
  def event(at,&block);raise 'event needs a block' unless block;cue(at) { |_| block.call };end
  def subtitle(range,text);@subtitles<<{range:span(range),text:text.to_s[0,512]};self;end
  def fade(range,from:,to:,color:[0,0,0]);raise 'Fade alpha must be 0..1 and color RGB 0..1' unless [from,to,*color].all? { |v| v.is_a?(Numeric)&&v.between?(0,1) }&&color.size==3;@fades<<{range:span(range),from:from,to:to,color:color};self;end
  def cue(at,&action);raise "Cue time must be 0..#{@duration}" unless at.is_a?(Numeric)&&at.finite?&&at.between?(0,@duration);@cues<<[at.to_f,action];@cues.sort_by!(&:first);self;end
  private
  def span(range);raise "Range must lie inside 0..#{@duration}" unless range.is_a?(Range)&&range.begin.is_a?(Numeric)&&range.end.is_a?(Numeric)&&range.begin>=0&&range.end<=@duration&&range.end>range.begin;range.begin.to_f..range.end.to_f;end
  def vector(v);raise 'Expected [x, y, z]' unless v.is_a?(Array)&&v.size==3&&v.all? { |n| n.is_a?(Numeric)&&n.finite?&&n.abs<=1_000_000 };v.map(&:to_f);end
  def easing(name);EASE.fetch(name) { raise 'ease must be :linear, :in, :out or :in_out' };end
end
class StudioSequencer
  attr_reader :camera, :animation, :skeletal, :audio, :ui, :time, :current
  def initialize(entities,camera,animation,skeletal,audio,ui,input);@entities=entities;@camera=camera;@animation=animation;@skeletal=skeletal;@audio=audio;@ui=ui;@input=input;@sequences={};@current=nil;@time=0;end
  def define(name,duration:,skippable:true,letterbox:true)
    raise 'Sequence duration must be 0.1..3600 s' unless duration.is_a?(Numeric)&&duration.finite?&&duration.between?(0.1,3600);raise 'Sequence limit is 64' if @sequences.size>=64&&!@sequences.key?(name.to_s)
    sequence=StudioSequence.new(duration.to_f,skippable,letterbox);yield sequence if block_given?;@sequences[name.to_s]=sequence
  end
  def play(name,&on_end);stop if @current;@sequence=@sequences.fetch(name.to_s) { raise "Unknown sequence #{name}" };@current=name.to_s;@time=0;@next_cue=0;@on_end=on_end;@camera_state=@camera.suspend;update(0);end
  def playing?;!@current.nil?;end
  def skip;return unless @current;advance(@sequence.duration-@time);end
  def stop;return unless @current;finish(false);end
  def update(dt)
    return unless @current
    if @sequence.skippable&&(@input.pressed?(27)||@input.gamepad(0).pressed?(:start));skip;return;end
    advance(dt)
  end
  private
  def advance(dt)
    @time=[@time+dt,@sequence.duration].min
    while @next_cue<@sequence.cues.size&&@sequence.cues[@next_cue][0]<=@time;action=@sequence.cues[@next_cue][1];@next_cue+=1;action.call(self);return unless @current;end
    apply;finish(true) if @time>=@sequence.duration
  end
  def active(items);items.select { |item| item[:range].cover?(@time) }.max_by { |item| item[:range].begin };end
  def apply
    shot=active(@sequence.shots)
    if shot
      r=shot[:range];t=shot[:ease].call(((@time-r.begin)/(r.end-r.begin)).clamp(0,1));eye=shot[:spline] ? spline(shot[:points],t) : mix(shot[:points][0],shot[:points][1],t)
      target=shot[:target].is_a?(Integer) ? @entities.fetch(shot[:target]).world_position : mix(shot[:target][0],shot[:target][1],t);@camera.look_at(eye,target)
    end
    if (fov=active(@sequence.fovs));r=fov[:range];@camera.fov=fov[:from]+(fov[:to]-fov[:from])*fov[:ease].call(((@time-r.begin)/(r.end-r.begin)).clamp(0,1));end
    if (line=active(@sequence.subtitles));@ui.label('seq_subtitle',line[:text],rect:[140,600,1000,56],color:[0,0,0,0.55],text_color:[1,1,1,1],size:26,align: :center);else @ui.remove('seq_subtitle');end
    if (fade=active(@sequence.fades));r=fade[:range];alpha=fade[:from]+(fade[:to]-fade[:from])*((@time-r.begin)/(r.end-r.begin)).clamp(0,1);@ui.panel('seq_fade',rect:[0,0,1280,720],color:[*fade[:color],alpha]);else @ui.remove('seq_fade');end
    if @sequence.letterbox;bar=72*[[@time/0.5,1].min,[(@sequence.duration-@time)/0.5,1].min].min;if bar>=1;@ui.panel('seq_bar_top',rect:[0,0,1280,bar],color:[0,0,0,1]);@ui.panel('seq_bar_bottom',rect:[0,720-bar,1280,bar],color:[0,0,0,1]);else %w[seq_bar_top seq_bar_bottom].each { |id| @ui.remove(id) };end;end
  end
  def finish(completed)
    %w[seq_subtitle seq_fade seq_bar_top seq_bar_bottom].each { |id| @ui.remove(id) }
    callback=@on_end;@current=nil;@camera.resume(@camera_state);@camera_state=nil;callback&.call(completed)
  end
  def mix(a,b,t);3.times.map { |i| a[i]+(b[i]-a[i])*t };end
  # Uniform Catmull-Rom through the points (end points duplicated).
  def spline(points,t)
    segments=points.size-1;u=t*segments;i=[u.floor,segments-1].min;f=u-i;p0=points[[i-1,0].max];p1=points[i];p2=points[i+1];p3=points[[i+2,points.size-1].min]
    3.times.map { |k| 0.5*((2*p1[k])+(-p0[k]+p2[k])*f+(2*p0[k]-5*p1[k]+4*p2[k]-p3[k])*f*f+(-p0[k]+3*p1[k]-3*p2[k]+p3[k])*f*f*f) }
  end
end
