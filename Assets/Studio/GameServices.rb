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
    raise 'Audio path must be Assets/... .wav/.mp3/.m4a/.wma' unless path.is_a?(String)&&path.start_with?('Assets/')&&path.downcase.end_with?('.wav','.mp3','.m4a','.wma')&&!path.match?(/[\\\t\r\n:]/)&&!path.split('/').any? { |p| ['.','..',''].include?(p) }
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
class StudioUi
  attr_reader :nodes
  def initialize;@nodes={};@clicked=[];end
  def put(id,kind,text,rect,color,value=0,visible=true)
    id=id.to_s;raise 'UI id must use 1..48 letters/digits/underscore/dash' unless id.match?(/\A[a-zA-Z0-9_-]{1,48}\z/)
    raise 'UI limit is 128' if @nodes.size>=128&&!@nodes.key?(id)
    raise 'UI needs finite rect / RGBA' unless rect.size==4&&color.size==4&&[*rect,*color,value].all? { |n| n.is_a?(Numeric)&&n.finite? }&&rect[0,2].all? { |n| n.between?(-16384,16384) }&&rect[2,2].all? { |n| n.between?(1,16384) }&&color.all? { |n| n.between?(0,1) }&&value.between?(0,1)
    @nodes[id]=[kind,text.to_s[0,2048],rect.dup,color.dup,value,!!visible];id
  end
  def label(id,text,rect:[20,20,400,40],color:[0.08,0.08,0.1,1]);put(id,'label',text,rect,color);end
  def button(id,text,rect:[20,70,200,40],color:[0.15,0.25,0.35,1]);put(id,'button',text,rect,color);end
  def panel(id,rect:,color:[0.08,0.08,0.1,1]);put(id,'panel','',rect,color);end
  def progress(id,value,rect:[20,120,200,20],color:[0.2,0.65,0.4,1]);put(id,'progress','',rect,color,value);end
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
