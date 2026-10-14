require 'json'

# Shared gameplay services. Ruby controls game rules; native physics owns collisions.
class StudioGameplay
  attr_reader :actors, :last_hit, :dialogue_name
  def initialize(entities,physics,input,scene,state,ui,skeletal)
    @entities,@physics,@input,@scene,@state,@ui,@skeletal=entities,physics,input,scene,state,ui,skeletal
    @actors={};@interactions={};@quests={};@dialogues={};@pending=[];@ai={};@time=0;@last_hit=nil
    restore_state
  end
  def restore_state
    candidate=@state && @state['gameplay'] || {};raise 'Invalid gameplay save' unless candidate.is_a?(Hash)
    candidate['inventory']||={};candidate['quests']||={}
    raise 'Invalid inventory save' unless candidate['inventory'].is_a?(Hash)&&candidate['inventory'].all? { |key,count| key.is_a?(String)&&count.is_a?(Integer)&&count.between?(0,999999) }
    raise 'Invalid quest save' unless candidate['quests'].is_a?(Hash)&&candidate['quests'].all? { |key,value| key.is_a?(String)&&value.is_a?(Hash)&&[true,false].include?(value['rewarded'])&&value['progress'].is_a?(Hash)&&value['progress'].all? { |event,count| event.is_a?(String)&&count.is_a?(Integer)&&count.between?(0,999999) } }
    checkpoint=candidate['checkpoint'];raise 'Invalid checkpoint save' if checkpoint&&(!checkpoint.is_a?(Hash)||!checkpoint['position'].is_a?(Array)||checkpoint['position'].size!=3||!checkpoint['position'].all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1_000_000 }||!checkpoint['scene'].is_a?(String)||checkpoint['scene'].match?(/[\t\r\n]/))
    @saved=candidate
  end
  def number(value,lo,hi);raise 'Gameplay parameter outside range' unless value.is_a?(Numeric)&&value.finite?&&value.between?(lo,hi);value.to_f;end
  def name(value);raise 'Gameplay name must contain 1..128 characters' unless value.is_a?(String)&&value.size.between?(1,128)&&!value.match?(/[\t\r\n]/);value;end
  def persist;@state['gameplay']=@saved if @state;end
  def removed(id);@actors.delete(id);@interactions.delete(id);@ai.delete(id);end
  def vitals(id,health:100,stamina:100,faction:'neutral',regen:18,&on_death)
    @entities.fetch(id);health=number(health,1,100000);stamina=number(stamina,1,100000)
    @actors[id]={hp:health,max_hp:health,stamina:stamina,max_stamina:stamina,regen:number(regen,0,10000),faction:name(faction),cooldown:0,invulnerable:0,death:on_death}
  end
  def alive?(id);@actors.key?(id)&&@actors[id][:hp]>0;end
  def health(id);@actors.fetch(id)[:hp];end
  def stamina(id);@actors.fetch(id)[:stamina];end
  def heal(id,amount);actor=@actors.fetch(id);actor[:hp]=[actor[:hp]+number(amount,0,100000),actor[:max_hp]].min;end
  def damage(id,amount,source:nil,grace:0.12)
    actor=@actors.fetch(id);return false unless alive?(id)&&actor[:invulnerable]<=0
    return false if source&&@actors[source]&&@actors[source][:faction]==actor[:faction]
    actor[:hp]=[0,actor[:hp]-number(amount,0,100000)].max;actor[:invulnerable]=number(grace,0,30);@last_hit=[source,id,amount]
    if actor[:hp]==0;@physics.move(id,[0,0,0]) if @physics.dynamic?(id);emit("kill:#{actor[:faction]}");actor[:death]&.call(id,source);end
    true
  end
  def invulnerable(id,seconds);@actors.fetch(id)[:invulnerable]=number(seconds,0,30);end
  def spend(id,cost);actor=@actors.fetch(id);cost=number(cost,0,100000);return false if actor[:stamina]<cost;actor[:stamina]-=cost;true;end
  def position(id);@entities.fetch(id).world_position;end
  def distance(a,b);Math.sqrt(3.times.sum { |i| (position(a)[i]-position(b)[i])**2 });end
  def attack(id,direction:nil,damage:25,range:2.2,radius:0.3,cooldown:0.4,cost:12)
    actor=@actors.fetch(id);damage=number(damage,0,100000);range=number(range,0.1,1000);radius=number(radius,0,2);cooldown=number(cooldown,0.01,30)
    @physics.vector(direction) if direction
    return false unless alive?(id)&&actor[:cooldown]<=0&&!dialogue_active?&&spend(id,cost)
    actor[:cooldown]=cooldown
    yaw=@entities.fetch(id).rotation[1];direction||=[Math.sin(yaw),0,Math.cos(yaw)];origin=position(id).dup;origin[1]+=0.35
    query=@physics.cast(origin,direction,distance:range,radius:radius,ignore:id)
    @pending<<[query,->(hit){target=hit.id;self.damage(target,damage,source:id) if target&&@actors.key?(target)&&alive?(id)}]
    true
  end
  def interactable(id,label:,range:2.5,once:false,event:nil,&action)
    @entities.fetch(id);raise 'Interaction needs an action' unless action
    @interactions[id]={label:name(label),range:number(range,0.1,50),once:once,event:event,action:action}
  end
  def nearby(id)
    @interactions.keys.select { |target| @entities.key?(target)&&distance(id,target)<=@interactions[target][:range] }.min_by { |target| distance(id,target) }
  end
  def interaction_label(id);target=nearby(id);target&&@interactions[target][:label];end
  def interact(id)
    return false if dialogue_active?;target=nearby(id);return false unless target
    item=@interactions[target];origin=position(id).dup;origin[1]+=0.25;destination=position(target).dup;destination[1]+=0.25
    direction=3.times.map { |axis| destination[axis]-origin[axis] };length=Math.sqrt(direction.sum { |v| v*v })
    action=-> {if @entities.key?(target)&&distance(id,target)<=item[:range];item[:action].call(id,target);emit(item[:event]||"interact:#{target}");@interactions.delete(target) if item[:once];end}
    if length<0.01;action.call;else query=@physics.cast(origin,direction,distance:length,ignore:id);@pending<<[query,->(hit){action.call if !hit.id||hit.id==target||hit.distance>=length-0.1}];end
    true
  end
  def item_count(item);@saved['inventory'].fetch(name(item),0);end
  def give(item,count=1);count=Integer(count);raise 'Item count must be 1..999999' unless count.between?(1,999999);key=name(item);@saved['inventory'][key]=[item_count(key)+count,999999].min;emit("item:#{key}",count);persist;end
  def take(item,count=1);count=Integer(count);raise 'Item count must be positive' unless count>0;return false if item_count(item)<count;@saved['inventory'][item]-=count;persist;true;end
  def quest(key,objectives:,reward:nil)
    key=name(key);raise 'Quest needs 1..32 positive objectives' unless objectives.is_a?(Hash)&&objectives.size.between?(1,32)&&objectives.all? { |event,total| event.is_a?(String)&&total.is_a?(Integer)&&total.between?(1,999999) }
    @quests[key]={objectives:objectives,reward:reward};@saved['quests'][key]||={'progress'=>{},'rewarded'=>false};persist
  end
  def quest_complete?(key);definition=@quests.fetch(key);data=@saved['quests'].fetch(key);definition[:objectives].all? { |event,total| data['progress'].fetch(event,0)>=total };end
  def quest_progress(key);@saved['quests'].fetch(key)['progress'].dup;end
  def emit(event,count=1)
    @quests.each do |key,definition|
      next unless definition[:objectives].key?(event)
      data=@saved['quests'][key];data['progress'][event]=[data['progress'].fetch(event,0)+count,definition[:objectives][event]].min
      if quest_complete?(key)&&!data['rewarded'];data['rewarded']=true;definition[:reward]&.call;end
    end;persist
  end
  def dialogue(key,nodes:);name(key);raise 'Dialogue needs a start node' unless nodes.is_a?(Hash)&&nodes.key?('start');@dialogues[key]=nodes;end
  def talk(key);@dialogue_name=name(key);@dialogue_node='start';draw_dialogue;end
  def dialogue_active?;!@dialogue_name.nil?;end
  def end_dialogue;@dialogue_name=nil;@ui.remove('dialogue_text');8.times { |i| @ui.remove("dialogue_choice_#{i}") };end
  def draw_dialogue
    node=@dialogues.fetch(@dialogue_name).fetch(@dialogue_node);choices=node.fetch(:choices,[]);raise 'Dialogue supports up to eight choices' if choices.size>8
    @ui.label('dialogue_text',node.fetch(:text),rect:[40,340,1180,60],color:[0.08,0.1,0.15,0.95]);8.times { |i| @ui.remove("dialogue_choice_#{i}") }
    choices.each_with_index { |choice,i| @ui.button("dialogue_choice_#{i}",choice.fetch(:text),rect:[40,410+i*34,1100,30]) }
    @current_choices=choices
    node[:enter]&.call
  end
  def checkpoint(id,key='checkpoint')
    @saved['checkpoint']={'key'=>name(key),'scene'=>@scene.current,'position'=>@entities.fetch(id).position.dup};persist;@state&.save
  end
  def restore_checkpoint(id)
    data=@saved['checkpoint'];return false unless data
    if data['scene']&&data['scene']!=@scene.current;@scene.load(data['scene']);return true;end
    @physics.teleport(id,data['position']);if @actors[id];@actors[id][:hp]=@actors[id][:max_hp];@actors[id][:stamina]=@actors[id][:max_stamina];end;true
  end
  def enemy(id,target:,patrol:[],speed:2,vision:10,attack_range:1.8,damage:10)
    raise 'Enemy controller limit is 64' if @ai.size>=64&&!@ai.key?(id)
    @entities.fetch(id);@entities.fetch(target);raise 'Patrol needs finite XYZ points' unless patrol.is_a?(Array)&&patrol.size<=128&&patrol.all? { |p| p.is_a?(Array)&&p.size==3&&p.all? { |v| v.is_a?(Numeric)&&v.finite? } }
    @ai[id]={target:target,patrol:patrol,speed:number(speed,0.1,30),vision:number(vision,0.1,100),range:number(attack_range,0.1,10),damage:number(damage,0,10000),index:0,sensor:0,visible:false,state:'patrol',last_seen:0}
  end
  def ai_state(id);@ai.fetch(id)[:state];end
  def update(dt)
    dt=number(dt,0,0.25);@time+=dt;@actors.each_value { |a| a[:cooldown]=[0,a[:cooldown]-dt].max;a[:invulnerable]=[0,a[:invulnerable]-dt].max;a[:stamina]=[a[:max_stamina],a[:stamina]+a[:regen]*dt].min if a[:hp]>0 }
    ready,@pending=@pending.partition { |query,_| query.ready? };ready.each { |query,callback| callback.call(query) }
    if dialogue_active?
      @current_choices.each_with_index do |choice,i|
        next unless @ui.clicked?("dialogue_choice_#{i}");choice[:action]&.call
        if choice[:next];@dialogue_node=choice[:next];draw_dialogue;else end_dialogue;end;break
      end
    end
    sensor_budget=24
    @ai.each do |id,ai|
      next unless @entities.key?(id)&&alive?(id)&&@entities.key?(ai[:target])
      if !alive?(ai[:target])||dialogue_active?;@physics.move(id,[0,0,0]);next;end
      target=ai[:target];dist=distance(id,target);ai[:sensor]-=dt
      if ai[:sensor]<=0&&sensor_budget>0;sensor_budget-=1;ai[:sensor]=0.2;if dist<ai[:vision];origin=position(id).dup;origin[1]+=0.4;delta=3.times.map { |axis| position(target)[axis]-position(id)[axis] };query=@physics.cast(origin,delta,distance:[dist,0.01].max,ignore:id);@pending<<[query,->(hit){ai[:visible]=hit.id==target;ai[:last_seen]=@time if ai[:visible]}];else ai[:visible]=false;end;end
      destination=ai[:visible]||@time-ai[:last_seen]<1.5&&ai[:last_seen]>0 ? position(target) : ai[:patrol][ai[:index]]
      if ai[:visible]&&dist<=ai[:range];ai[:state]='attack';@physics.move(id,[0,0,0]);delta=3.times.map { |axis| position(target)[axis]-position(id)[axis] };attack(id,direction:delta,damage:ai[:damage],range:ai[:range]+0.2,cost:0)
      elsif destination
        ai[:state]=ai[:visible] ? 'chase' : 'patrol';delta=[destination[0]-position(id)[0],0,destination[2]-position(id)[2]];length=Math.sqrt(delta[0]**2+delta[2]**2)
        if length<0.3;ai[:index]=(ai[:index]+1)%[1,ai[:patrol].size].max;@physics.move(id,[0,0,0]);else @entities[id].rotation[1]=Math.atan2(delta[0],delta[2]);@physics.move(id,[delta[0]/length*ai[:speed],0,delta[2]/length*ai[:speed]]);end
      else ai[:state]='idle';@physics.move(id,[0,0,0]);end
    end
  end
end
