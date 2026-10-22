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
  # Mix buses: every sound plays on one (default :sfx); audio.volume(:music, 0.5) scales a whole bus.
  # Reverb applies to :sfx and :voice only.
  BUSES=%i[sfx music voice ui].freeze
  def check_path(path)
    raise 'Audio path must be Assets/... .wav/.ogg/.mp3/.m4a/.wma' unless path.is_a?(String)&&path.start_with?('Assets/')&&path.downcase.end_with?('.wav','.ogg','.mp3','.m4a','.wma')&&!path.match?(/[\\\t\r\n:]/)&&!path.split('/').any? { |p| ['.','..',''].include?(p) }
  end
  def check_seconds(value,name);raise "#{name} must be 0..30 seconds" unless value.is_a?(Numeric)&&value.finite?&&value.between?(0,30);end
  def check_bus(bus);raise "Audio bus must be #{BUSES.map(&:inspect).join(' / ')}" unless BUSES.include?(bus);end
  # stream: nil = automatic (the :music bus and large files stream from disk), true / false to force.
  # fade_in: seconds from silence to volume. Decoding happens off the game thread; audio.preload(path)
  # decodes a clip ahead of time so its first play starts without delay.
  def play(path,volume:1,pitch:1,loop:false,position:nil,bus: :sfx,stream:nil,fade_in:0)
    xyz=position||[0,0,0];validate(volume,pitch,xyz);check_path(path);check_seconds(fade_in,'fade_in');check_bus(bus)
    raise 'Audio stream must be nil, true or false' unless [nil,true,false].include?(stream)
    raise "Audio handle limit is 256" if @voices.size>=256;@next+=1;@voices[@next]=[volume,pitch,xyz.dup]
    @commands<<['AUDIO','play',@next,path,volume,pitch,loop ? 1 : 0,position ? 1 : 0,*xyz,bus.to_s,stream.nil? ? 2 : (stream ? 1 : 0),fade_in];@next
  end
  # Background music on the :music bus (streamed): crossfades from the current track over fade seconds.
  def music(path,volume:1,fade:1.0,loop:true)
    check_seconds(fade,'Music fade');stop(@music,fade:fade) if @music&&@voices.key?(@music)
    @music=play(path,volume:volume,loop:loop,bus: :music,stream:true,fade_in:fade)
  end
  def stop_music(fade:1.0);stop(@music,fade:fade) if @music&&@voices.key?(@music);@music=nil;end
  # Fade a sound to volume (0..4) over seconds; stop: true ends it when the fade completes.
  def fade(id,volume,seconds:1.0,stop:false)
    @voices.fetch(id);raise 'Fade volume must be 0..4' unless volume.is_a?(Numeric)&&volume.finite?&&volume.between?(0,4);check_seconds(seconds,'Fade')
    @commands<<['AUDIO','fade',id,'-',volume,seconds,stop ? 1 : 0,0,0,0,0]
  end
  def volume(bus,value)
    check_bus(bus);raise 'Bus volume must be 0..4' unless value.is_a?(Numeric)&&value.finite?&&value.between?(0,4)
    @commands<<['AUDIO','bus',0,bus.to_s,value,1,0,0,0,0,0];value
  end
  def preload(path);check_path(path);@commands<<['AUDIO','preload',0,path,1,1,0,0,0,0,0];path;end
  def update(id,volume:nil,pitch:nil,position:nil)
    previous=@voices.fetch(id);values=[volume||previous[0],pitch||previous[1],position||previous[2]];validate(*values);@voices[id]=values
    @commands<<['AUDIO','update',id,'-',values[0],values[1],0,0,*values[2]]
  end
  def levels(fields);@meters={};fields.each_slice(3) { |id,value,time| @meters[Integer(id)]=[Float(value),Float(time)] };end
  def level(id);@meters.fetch(id,[0,0])[0];end
  def seconds(id);@meters.fetch(id,[0,0])[1];end
  def playing?(id);@voices.key?(id);end
  def finished(id);@voices.delete(id);@meters.delete(id);end
  # fade: seconds to fade out before stopping (playing? stays true until it has faded).
  def stop(id,fade:0)
    return self.fade(id,0,seconds:fade,stop:true) if fade.is_a?(Numeric)&&fade>0&&@voices.key?(id)
    @voices.delete(id);@commands<<['AUDIO','stop',id,'-',1,1,0,0,0,0,0]
  end
  def stop_all;@voices.clear;@commands<<['AUDIO','stop_all',0,'-',1,1,0,0,0,0,0];end
  # Audio source nodes placed in the editor: Run plays the autoplay ones; audio.source(entity.id) is the
  # sound handle (nil when stopped or not autoplay); audio.start_source(id) (re)starts it from the node.
  BUS_ORDER=%i[sfx music voice ui].freeze
  def add_source(id,path,volume,loop,spatial,autoplay,bus,position)
    (@sources||={})[id]={path:path,volume:volume,loop:loop,spatial:spatial,bus:BUS_ORDER.fetch(bus,:sfx),position:position&.dup,voice:nil}
    start_source(id) if autoplay
  end
  def start_source(id)
    source=(@sources||{}).fetch(id) { raise "Entity #{id} is not an audio source" };stop(source[:voice]) if source[:voice]&&playing?(source[:voice])
    source[:voice]=play(source[:path],volume:source[:volume],loop:source[:loop],position:source[:spatial] ? source[:position] : nil,bus:source[:bus])
  end
  def source(id);voice=(@sources||{}).dig(id,:voice);voice&&playing?(voice) ? voice : nil;end
  # Spatial sources follow their node (called once per frame with the current entities).
  def follow_sources(entities)
    (@sources||{}).each do |id,source|
      next unless source[:spatial]&&(entity=entities[id])&&entity.world_position!=source[:position]
      source[:position]=entity.world_position.dup;update(source[:voice],position:source[:position]) if source[:voice]&&playing?(source[:voice])
    end
  end
  # Room reverb on every sound: audio.reverb(:hall, mix: 0.35). Presets :off :room :hall :cave
  # :forest :underwater (I3DL2), mix 0..1 (wet level).
  REVERBS=%i[off room hall cave forest underwater].freeze
  def reverb(preset,mix:0.3)
    raise "Reverb preset must be #{REVERBS.map(&:inspect).join(' / ')}" unless REVERBS.include?(preset)
    raise 'Reverb mix must be 0..1' unless mix.is_a?(Numeric)&&mix.finite?&&mix.between?(0,1)
    @commands<<['AUDIO','reverb',0,preset.to_s,mix,1,0,0,0,0,0];preset
  end
  # Spatial sounds with level geometry (physics colliders) between them and the camera become
  # quieter and muffled (on by default); sounds behind the listener lose some treble.
  def occlusion=(on);raise 'audio.occlusion must be true or false' unless on==true||on==false;@commands<<['AUDIO','occlusion',0,'-',on ? 1 : 0,1,0,0,0,0,0];end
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
  # Text fields: ui.text_input('name', rect:, placeholder: 'Name', max: 16) draws the field and
  # returns its text. A click focuses it, typing edits it (IME-committed Hangul included), Enter
  # submits (ui.submitted?('name') for that tick) and Escape or a click elsewhere leaves it.
  # Left / Right / Home / End move the caret, Backspace / Delete edit at it, and an IME syllable
  # still being composed is drawn at the caret. ui.typing? is true while a field has focus.
  def text_input(id,rect:[20,170,320,40],placeholder:'',max:64,color:[0.12,0.13,0.16,1],**style)
    id=id.to_s;raise 'UI text_input max must be 1..512' unless max.is_a?(Integer)&&max.between?(1,512)
    field=fields[id]||={value:'',max:max};field[:max]=max;field[:value]=field[:value][0,max]
    value=field[:value];caret=(field[:cursor]||value.size).clamp(0,value.size);field[:cursor]=caret
    focused=@focus==id;composing=focused ? @composition.to_s : '';empty=value.empty?&&composing.empty?
    blink=focused&&((@clock||0)%1.0)<0.55 ? '|' : ''
    shown=empty&&!focused ? placeholder.to_s : value[0,caret].to_s+composing+blink+value[caret..].to_s
    style=style.merge(text_color:[0.55,0.56,0.6,1]) if empty&&!focused
    put(id,'input',shown,rect,focused ? color.each_with_index.map { |c,i| i<3 ? [c+0.07,1.0].min : c } : color,**style);field[:value]
  end
  def input_value(id);fields.fetch(id.to_s,{value:''})[:value];end
  def set_input(id,value);field=fields[id.to_s]||={value:'',max:64};field[:value]=value.to_s[0,field[:max]];field[:cursor]=field[:value].size;end
  def input_cursor(id);field=fields[id.to_s];field ? (field[:cursor]||field[:value].size) : 0;end
  def focus(id);@focus=id&&id.to_s;end
  def focused;@focus;end
  def typing?;!@focus.nil?;end
  def submitted?(id);(@submitted||[]).include?(id.to_s);end
  # Scroll list: shows the items that fit in rect as buttons "<id>-<index>" with a scroll bar.
  # The mouse wheel over the list, or ui.scroll(id, rows) from a gamepad script, moves it;
  # ui.selected(id) is the clicked item index this tick (nil otherwise). Returns the first row.
  def scroll_list(id,items,rect:,item_height:36,spacing:4,color:[0.06,0.06,0.08,1],item_color:[0.15,0.25,0.35,1],**style)
    id=id.to_s;raise 'UI scroll_list id must be 1..40 letters/digits/underscore' unless id.match?(/\A[a-zA-Z0-9_]{1,40}\z/)
    raise 'UI scroll_list item_height must be 8..400 and spacing 0..100' unless item_height.is_a?(Numeric)&&item_height.between?(8,400)&&spacing.is_a?(Numeric)&&spacing.between?(0,100)
    raise 'UI scroll_list items must be an Array' unless items.is_a?(Array)
    x,y,w,h=rect;step=item_height+spacing;rows=[((h-spacing)/step).floor,1].max
    list=lists[id]||={offset:0,wheel:0.0};list[:rect]=rect.dup;list[:count]=items.size;list[:rows]=rows
    list[:offset]=list[:offset].clamp(0,[items.size-rows,0].max)
    (list[:shown]||[]).each { |node| @nodes.delete(node) };list[:shown]=[]
    panel(id,rect:rect,color:color);bar=items.size>rows ? 8 : 0
    items[list[:offset],rows].to_a.each_with_index do |text,row|
      node="#{id}-#{list[:offset]+row}";button(node,text.to_s,rect:[x+spacing,y+spacing+row*step,[w-2*spacing-bar,1].max,item_height],color:item_color,**style);list[:shown]<<node
    end
    if bar>0
      thumb=[h*rows/items.size.to_f,12].max;top=y+(h-thumb)*list[:offset]/(items.size-rows).to_f
      panel("#{id}-bar",rect:[x+w-bar-2,top,bar,thumb],color:[0.5,0.52,0.58,0.8]);list[:shown]<<"#{id}-bar"
    end
    list[:offset]
  end
  def scroll(id,rows);list=lists[id.to_s] or return nil;list[:offset]=(list[:offset]+rows.to_i).clamp(0,[list[:count]-list[:rows],0].max);end
  def selected(id);prefix="#{id}-";hit=@clicked.find { |node| node.start_with?(prefix)&&node[prefix.size..].match?(/\A\d+\z/) };hit&&Integer(hit[prefix.size..]);end
  # Automatic layout: children of ui.stack / ui.grid need no rect:. Stack places them one after
  # another (direction :vertical or :horizontal, each child height:/width: optional);
  # grid fills `columns` equal cells per row. s.space(n) adds a gap in a stack.
  #   ui.stack(x: 40, y: 80, width: 300, height: 44, spacing: 10) { |s| s.label('t','Menu'); s.button('go','Start') }
  def stack(x:,y:,width:,height:40,spacing:8,direction: :vertical,&block)
    raise 'UI stack direction must be :vertical or :horizontal' unless %i[vertical horizontal].include?(direction)
    layout=StudioUiLayout.new(self,x,y,width,height,spacing,direction,nil);block&.call(layout);layout
  end
  def grid(x:,y:,width:,columns:,height:40,spacing:8,&block)
    raise 'UI grid columns must be 1..16' unless columns.is_a?(Integer)&&columns.between?(1,16)
    layout=StudioUiLayout.new(self,x,y,width,height,spacing,:grid,columns);block&.call(layout);layout
  end
  # Gamepad navigation: ui.gamepad_navigation = true lets pad 0 move a highlight between visible
  # buttons and text fields with the D-pad (nearest in that direction) and press it with A
  # (a field gets focus; B leaves it). Mouse clicks keep working. ui.highlighted is the id.
  attr_reader :highlighted
  def gamepad_navigation=(on);@navigation=!!on;@highlighted=nil unless @navigation;end
  # Colour sent to the engine: the gamepad highlight is drawn lighter.
  def shown_color(id,color);return color unless @navigation&&id==@highlighted;color.each_with_index.map { |c,i| i<3 ? [c+0.18,1.0].min : c };end
  def navigate(pad)
    targets=@nodes.select { |_,node| %w[button input].include?(node[0])&&node[5] };return if targets.empty?
    @highlighted=nil unless targets.key?(@highlighted)
    if (direction=%i[dpad_up dpad_down dpad_left dpad_right].find { |button| pad.pressed?(button) })
      if @highlighted.nil? then @highlighted=targets.keys.first
      else
        centre=->(r) { [r[0]+r[2]/2.0,r[1]+r[3]/2.0] };cx,cy=centre.(targets[@highlighted][2]);vertical=%i[dpad_up dpad_down].include?(direction);best=nil
        targets.each do |id,node|
          next if id==@highlighted;x,y=centre.(node[2]);dx=x-cx;dy=y-cy
          next unless {dpad_up:dy< -1,dpad_down:dy>1,dpad_left:dx< -1,dpad_right:dx>1}[direction]
          score=vertical ? dy.abs+dx.abs*2 : dx.abs+dy.abs*2;best=[score,id] if best.nil?||score<best[0]
        end
        @highlighted=best[1] if best
      end
    end
    @clicked=@clicked+[@highlighted] if @highlighted&&pad.pressed?(:a)&&!@clicked.include?(@highlighted)
  end
  # Engine tick: focus, typed text and wheel scrolling (before scripts update).
  def input_tick(input,dt)
    @clock=(@clock||0)+dt;@submitted=[]
    pad=input.respond_to?(:gamepad) ? input.gamepad(0) : nil
    navigate(pad) if @navigation&&pad&&!@focus
    if (hit=@clicked.find { |node| @nodes[node]&.first=='input' }) then @focus=hit
    elsif @focus&&(input.raw_pressed?(:mouse_left)||!@clicked.empty?||input.raw_pressed?(27)||(pad&&pad.pressed?(:b))||!@nodes.key?(@focus)) then @focus=nil
    end
    @composition=input.respond_to?(:composition) ? input.composition : ''
    if @focus&&(field=fields[@focus])
      caret=(field[:cursor]||field[:value].size).clamp(0,field[:value].size)
      # Caret keys (VK_LEFT 37, VK_RIGHT 39, VK_HOME 36, VK_END 35, VK_DELETE 46).
      caret-=1 if input.raw_pressed?(37)&&caret>0;caret+=1 if input.raw_pressed?(39)&&caret<field[:value].size
      caret=0 if input.raw_pressed?(36);caret=field[:value].size if input.raw_pressed?(35)
      field[:value]=field[:value][0,caret].to_s+field[:value][caret+1..].to_s if input.raw_pressed?(46)&&caret<field[:value].size
      input.text.each_char do |ch|
        case ch
        when "\b" then if caret>0 then field[:value]=field[:value][0,caret-1].to_s+field[:value][caret..].to_s;caret-=1;end
        when "\r" then @submitted<<@focus;@focus=nil;break
        else if field[:value].size<field[:max] then field[:value]=field[:value][0,caret].to_s+ch+field[:value][caret..].to_s;caret+=1;end
        end
      end
      field[:cursor]=caret
    end
    if input.wheel!=0&&(point=input.cursor)
      lists.each do |id,list|
        x,y,w,h=list[:rect];next unless point[0].between?(x,x+w)&&point[1].between?(y,y+h)
        list[:wheel]+=input.wheel;rows=list[:wheel].truncate;next if rows==0
        list[:wheel]-=rows;scroll(id,-rows)
      end
    end
    input.typing=!@focus.nil? if input.respond_to?(:typing=)
  end
  private
  def fields;@fields||={};end
  def lists;@lists||={};end
end
class StudioUiLayout
  def initialize(ui,x,y,width,height,spacing,mode,columns);@ui=ui;@x=x;@y=y;@width=width;@height=height;@spacing=spacing;@mode=mode;@columns=columns;@cursor=0;@index=0;end
  def space(amount);@cursor+=amount;self;end
  def label(id,text,width:nil,height:nil,**options);@ui.label(id,text,rect:place(width,height),**options);end
  def button(id,text,width:nil,height:nil,**options);@ui.button(id,text,rect:place(width,height),**options);end
  def progress(id,value,width:nil,height:nil,**options);@ui.progress(id,value,rect:place(width,height),**options);end
  def panel(id,width:nil,height:nil,**options);@ui.panel(id,rect:place(width,height),**options);end
  def image(id,path,width:nil,height:nil,**options);@ui.image(id,path,rect:place(width,height),**options);end
  def text_input(id,width:nil,height:nil,**options);@ui.text_input(id,rect:place(width,height),**options);end
  # Next rect, advancing the layout (also for custom nodes: ui.put(..., layout.place)).
  def place(width=nil,height=nil)
    if @mode==:grid
      cell=(@width-@spacing*(@columns-1))/@columns.to_f;column=@index%@columns;row=@index/@columns;@index+=1
      return [@x+column*(cell+@spacing),@y+row*(@height+@spacing),cell,height||@height]
    end
    if @mode==:vertical then h=height||@height;rect=[@x,@y+@cursor,width||@width,h];@cursor+=h+@spacing
    else w=width||@width;rect=[@x+@cursor,@y,w,height||@height];@cursor+=w+@spacing
    end
    rect
  end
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
