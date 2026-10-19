# Game UI script layer: text fields (focus, typing incl. Hangul, backspace, enter, escape, keyboard
# suppression), scroll lists (rows, wheel over the list, selection, scroll bar) and stack/grid layout.
require_relative '../Assets/Studio/GameServices'
source=File.read(File.expand_path('../Assets/Studio/Worker.rb',__dir__),encoding:'UTF-8')
eval(source[source.index('class StudioInput')...source.index('class StudioNet')])
def need(ok,message);raise message unless ok;end
def tick(ui,input,text:'',wheel:0,cursor:nil,clicked:[],mouse:false,keys:[],composition:'')
  hex=text.empty? ? '-' : text.b.unpack1('H*');composing=composition.empty? ? '-' : composition.b.unpack1('H*')
  input.text_assign([wheel.to_s,(cursor ? cursor[0] : -1).to_s,(cursor ? cursor[1] : -1).to_s,hex,composing])
  fields=['0','0'];256.times { |i| fields+=['0',(i==1&&mouse)||(i==27&&text=="\e")||keys.include?(i) ? '1' : '0'] };input.assign(fields)
  ui.events(clicked);ui.input_tick(input,0.016)
end
ui=StudioUi.new;input=StudioInput.new
# Text field.
need(ui.text_input('name',rect:[20,20,300,40],placeholder:'이름',max:8)=='','New field not empty')
need(ui.nodes['name'][0]=='input'&&ui.nodes['name'][1]=='이름','Placeholder not shown')
tick(ui,input,text:'abc');need(ui.input_value('name')=='','Unfocused field took text')
tick(ui,input,clicked:['name']);need(ui.typing?&&ui.focused=='name','Click did not focus the field')
need(input.down?(:w)==false,'typing flag missing');fields=['0','0'];256.times { |i| fields+=[i==87 ? '1' : '0','0'] };input.assign(fields);need(!input.down?(:w),'Keyboard not suppressed while typing')
tick(ui,input,text:"하늘a");need(ui.input_value('name')=='하늘a','Hangul / ASCII not typed')
tick(ui,input,text:"\b");need(ui.input_value('name')=='하늘','Backspace failed')
tick(ui,input,text:'123456789');need(ui.input_value('name')=='하늘123456','Max length not enforced')
ui.text_input('name',rect:[20,20,300,40],max:8);need(ui.nodes['name'][1].start_with?('하늘123456'),'Field does not show its text')
tick(ui,input,text:"\r");need(ui.submitted?('name')&&!ui.typing?,'Enter did not submit / leave')
tick(ui,input);need(!ui.submitted?('name'),'Submit lasted more than a tick')
tick(ui,input,clicked:['name']);tick(ui,input,mouse:true);need(!ui.typing?,'Click elsewhere did not leave the field')
ui.set_input('name','x');need(ui.input_value('name')=='x','set_input failed')
# Caret keys (Left / Right / Home / End / Delete) and an IME syllable drawn at the caret.
ui.set_input('name','abcd');tick(ui,input,clicked:['name']);tick(ui,input,keys:[37]);tick(ui,input,keys:[37]);tick(ui,input,text:'X');need(ui.input_value('name')=='abXcd','Typing did not insert at the caret')
tick(ui,input,keys:[46]);need(ui.input_value('name')=='abXd','Delete did not remove after the caret')
tick(ui,input,text:"\b");need(ui.input_value('name')=='abd','Backspace did not remove before the caret')
tick(ui,input,keys:[36]);tick(ui,input,text:'0');need(ui.input_value('name')=='0abd','Home did not move the caret')
tick(ui,input,keys:[35]);tick(ui,input,keys:[39]);tick(ui,input,composition:'한');ui.text_input('name',rect:[20,20,300,40],max:8)
need(ui.nodes['name'][1].start_with?('0abd한')&&ui.input_value('name')=='0abd'&&ui.input_cursor('name')==4,'IME composition not shown at the caret (or committed early)')
tick(ui,input,text:'한');need(ui.input_value('name')=='0abd한','Committed syllable missing');tick(ui,input,text:"\r")
# Scroll list.
items=(1..20).map { |i| "Item #{i}" }
need(ui.scroll_list('inv',items,rect:[400,100,300,200],item_height:36,spacing:4)==0,'List did not start at row 0')
shown=ui.nodes.keys.grep(/\Ainv-\d+\z/);need(shown.size==4&&shown.first=='inv-0','Visible rows wrong: '+shown.inspect)
need(ui.nodes.key?('inv-bar'),'Scroll bar missing')
tick(ui,input,wheel:-2,cursor:[500,150]);ui.scroll_list('inv',items,rect:[400,100,300,200]);need(ui.nodes.keys.grep(/\Ainv-\d+\z/).first=='inv-2','Wheel did not scroll the list')
tick(ui,input,wheel:-1,cursor:[50,50]);ui.scroll_list('inv',items,rect:[400,100,300,200]);need(ui.nodes.keys.grep(/\Ainv-\d+\z/).first=='inv-2','Wheel outside the list scrolled it')
ui.scroll('inv',100);need(ui.scroll_list('inv',items,rect:[400,100,300,200])==16,'Scroll not clamped to the end')
ui.events(['inv-17']);need(ui.selected('inv')==17&&ui.selected('other').nil?,'Selection index wrong')
need(ui.nodes.keys.grep(/\Ainv-\d+\z/).size==4,'Old rows were not removed')
# Layout.
ui.clear
ui.stack(x:40,y:80,width:300,height:44,spacing:10) { |s| s.label('title','Menu');s.space(6);s.button('start','Start');s.button('quit','Quit',height:30) }
need(ui.nodes['title'][2]==[40,80,300,44]&&ui.nodes['start'][2]==[40,140,300,44]&&ui.nodes['quit'][2]==[40,194,300,30],'Vertical stack rects wrong')
ui.stack(x:0,y:600,width:100,spacing:5,direction: :horizontal) { |s| s.button('a','A');s.button('b','B',width:50) }
need(ui.nodes['b'][2]==[105,600,50,40],'Horizontal stack rect wrong')
ui.grid(x:100,y:100,width:310,columns:3,height:50,spacing:5) { |g| 4.times { |i| g.button("g#{i}","#{i}") } }
need(ui.nodes['g1'][2]==[205.0,100,100.0,50]&&ui.nodes['g3'][2]==[100.0,155,100.0,50],'Grid rects wrong: '+ui.nodes['g3'][2].inspect)
[->{ui.text_input('bad',max:0)},->{ui.scroll_list('bad id',[],rect:[0,0,10,10])},->{ui.grid(x:0,y:0,width:10,columns:0)},->{ui.stack(x:0,y:0,width:10,direction: :diagonal)}].each { |bad| raised=false;begin;bad.call;rescue RuntimeError;raised=true;end;need(raised,'Invalid UI call accepted') }
# Gamepad navigation: D-pad moves the highlight to the nearest node in that direction, A presses it.
ui.clear;ui.gamepad_navigation=true;pad=input.gamepad(0)
press=->(mask) { pad.assign(['1','0','0','0','0','0','0','0']);pad.assign(['1',mask.to_s,'0','0','0','0','0','0']);ui.events([]);ui.input_tick(input,0.016) }
ui.button('top','Top',rect:[100,100,200,40]);ui.button('mid','Mid',rect:[100,160,200,40]);ui.button('right','Right',rect:[400,160,200,40]);ui.text_input('field',rect:[100,220,200,40])
press.(0x0002);need(ui.highlighted=='top','First D-pad press did not highlight the first node')
press.(0x0002);need(ui.highlighted=='mid','D-pad down did not move to the node below')
press.(0x0008);need(ui.highlighted=='right','D-pad right did not move right')
need(ui.shown_color('right',[0.1,0.1,0.1,1])[0]>0.25&&ui.shown_color('mid',[0.1,0.1,0.1,1])[0]==0.1,'Highlight colour not applied')
pad.assign(['1','0','0','0','0','0','0','0']);pad.assign(['1',0x1000.to_s,'0','0','0','0','0','0']);ui.events([]);ui.input_tick(input,0.016);need(ui.clicked?('right'),'A did not press the highlighted button')
press.(0x0004);press.(0x0002);need(ui.highlighted=='field','D-pad did not reach the text field')
pad.assign(['1','0','0','0','0','0','0','0']);pad.assign(['1',0x1000.to_s,'0','0','0','0','0','0']);ui.events([]);ui.input_tick(input,0.016);need(ui.typing?&&ui.focused=='field','A did not focus the text field')
pad.assign(['1','0','0','0','0','0','0','0']);pad.assign(['1',0x2000.to_s,'0','0','0','0','0','0']);ui.events([]);ui.input_tick(input,0.016);need(!ui.typing?,'B did not leave the text field')
audio=StudioAudio.new;audio.reverb(:hall,mix:0.4);audio.occlusion=false;need(audio.commands==[['AUDIO','reverb',0,'hall',0.4,1,0,0,0,0,0],['AUDIO','occlusion',0,'-',0,1,0,0,0,0,0]],'Audio reverb / occlusion commands wrong')
[->{audio.reverb(:stadium)},->{audio.reverb(:room,mix:2)},->{audio.occlusion=1}].each { |bad| raised=false;begin;bad.call;rescue RuntimeError;raised=true;end;need(raised,'Invalid audio setting accepted') }
puts 'Game UI gamepad navigation, text input (focus, Hangul, backspace, max, enter, escape, keyboard suppression), scroll list (wheel, clamp, selection) and stack/grid layout passed.'
