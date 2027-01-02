require 'ripper'
# The offline exporter replays from frame zero when rendering a range or resuming.
srand(999) if ENV.delete('E999_CINEMA_SEED') == '999'
require_relative 'GameServices'
require_relative 'Gameplay'
# Ruby runs in a persistent child process. Protocol goes to the original stdout.
protocol = STDOUT
class StudioOutput
  def initialize(logs); @logs = logs; end
  def write(text); @logs << text.to_s.byteslice(0, 4096); text.to_s.bytesize; end
  def flush; self; end
end
class StudioEntity
  attr_reader :id
  attr_accessor :world_position
  attr_accessor :position, :rotation, :scale, :color
  attr_accessor :name # Scene objects name from the editor; find('Door') looks it up.
  def initialize(id, values)
    @id=id; assign(values);@world_position=position.dup
  end
  # Values from the engine are what it already knows; only script changes are sent back.
  def assign(v); @position=v[0,3]; @rotation=v[3,3]; @scale=v[6,3]; @color=v[9,3]; mark_sent; end
  # Scripts mutate the arrays in place (entity.position[0]+=1), so compare with a snapshot.
  def changed?; @position!=@sent_position || @rotation!=@sent_rotation || @scale!=@sent_scale || @color!=@sent_color; end
  def mark_sent; @sent_position=@position.dup; @sent_rotation=@rotation.dup; @sent_scale=@scale.dup; @sent_color=@color.dup; end
  def validate
    values=position+rotation+scale+color
    raise 'Entity values must be finite numbers' unless values.size==12 && values.all? { |v| v.is_a?(Numeric) && v.finite? }
    raise 'Scale must be 0.01..10000' unless scale.all? { |v| v>=0.01 && v<=10000 }
    raise 'Position and rotation exceed limits' unless (position+rotation).all? { |v| v.abs<=1_000_000 }
    raise 'Color must be 0..1' unless color.all? { |v| v>=0 && v<=1 }
    values
  end
end
class StudioGraphicsGroup
  attr_reader :scope
  def initialize(owner, scope); @owner=owner; @scope=scope; end
  def assign(key, value)
    map=@scope==:raster ? StudioGraphics::RASTER : StudioGraphics::RT
    raise "Unknown #{@scope} graphics property: #{key}" unless map.key?(key.to_sym)
    @owner.profile(@scope, key.to_sym, value)
  end
  def method_missing(name, *args)
    return assign(name.to_s.delete_suffix('='), args.fetch(0)) if name.to_s.end_with?('=') && args.size==1
    super
  end
  def respond_to_missing?(name, _private=false)
    map=@scope==:raster ? StudioGraphics::RASTER : StudioGraphics::RT
    map.key?(name.to_s.delete_suffix('=').to_sym) || super
  end
end
class StudioGraphics
  KEYS=%i[ssao gtao ssr bloom taa fog vsync dynamic_probe auto_exposure renderer width height bloom_strength exposure fog_density fog_start environment sun rt_character rt_ntc rt_native_hair rt_hair_reconstruction rt_ctf rt_skin_random_walk rt_skin_mean_free_path rt_skin_anisotropy rt_skin_steps rt_texture_filter rt_gi_pt_temporal rt_gi_motion_spatial rt_omm rt_omm_level rt_ser rt_nrc rt_nrc_bounds rt_nrc_threshold rt_nrc_iterations rt_nrc_learning_rate rt_sharc rt_sharc_scale rt_nrd rt_regir rt_restir_pt rt_mega_geometry rt_dof rt_focus_distance rt_lens_radius rt_motion_blur rt_shutter_fraction rt_advanced_glass rt_glass_dispersion rt_advanced_volume rt_volume_height_falloff rt_volume_noise rt_volume_anisotropy rt_volume_bounces rt_restir_di rt_restir_gi rt_ray_reconstruction rt_gi rt_denoise rt_bounces dlss_quality dlss_model frame_multiplier half_fog sun_scattering local_scattering hdri filmic decals transparency lod culling wind transmission normal_maps local_shadows point_light flashlight gpu_profiling auto_quality target_fps ao_debug motion_debug cascade_debug ao_samples ssr_steps normal_strength preserve_aspect rt_accumulation rt_exposure rt_auto_exposure rt_auto_exposure_speed rt_color_grading rt_saturation rt_contrast rt_temperature rt_local_exposure rt_local_exposure_strength rt_sky rt_time_of_day rt_sun_azimuth rt_latitude rt_sun_intensity rt_sky_haze rt_sun_size rt_clouds rt_day_of_year rt_moon rt_stars rt_day_length rt_rain rt_snow rt_wetness rt_snow_cover rt_puddles rt_lightning rt_look rt_film rt_film_strength rt_film_grain rt_camera rt_aperture rt_shutter_speed rt_iso rt_focal_length rt_aperture_blades rt_lens rt_lens_flare rt_volumetric_clouds rt_cloud_density rt_cloud_wind rt_cloud_shadow rt_hdr rt_hdr_paper_white rt_hdr_peak rt_mega_geometry_error fluid fluid_cell_size fluid_emission rt_neural_shading hdri_map hdri_intensity hdri_rotation baked_lighting baked_exposure raster_color_grading raster_saturation raster_contrast raster_temperature raster_tint vignette raster_film_grain chromatic_aberration sharpen raster_hybrid]
  BOOLEAN_KEYS=%i[ssao gtao ssr bloom taa fog vsync dynamic_probe auto_exposure rt_character rt_ntc rt_native_hair rt_hair_reconstruction rt_ctf rt_skin_random_walk rt_gi_pt_temporal rt_gi_motion_spatial rt_omm rt_ser rt_nrc rt_sharc rt_nrd rt_regir rt_restir_pt rt_mega_geometry rt_dof rt_motion_blur rt_advanced_glass rt_advanced_volume rt_restir_di rt_restir_gi rt_ray_reconstruction rt_gi rt_denoise half_fog sun_scattering local_scattering hdri filmic decals transparency lod culling wind transmission normal_maps local_shadows point_light flashlight gpu_profiling auto_quality ao_debug motion_debug cascade_debug preserve_aspect rt_accumulation rt_auto_exposure rt_color_grading rt_local_exposure rt_sky rt_moon rt_hdr fluid rt_neural_shading baked_lighting rt_camera rt_volumetric_clouds raster_color_grading raster_hybrid].freeze
  RASTER=%i[ssao gtao ssr bloom taa fog dynamic_probe auto_exposure half_fog sun_scattering local_scattering hdri filmic decals transparency lod culling wind transmission normal_maps local_shadows point_light flashlight ao_debug motion_debug cascade_debug ao_samples ssr_steps bloom_strength exposure fog_density fog_start environment sun normal_strength fluid fluid_cell_size fluid_emission hdri_map hdri_intensity hdri_rotation baked_lighting baked_exposure vignette chromatic_aberration sharpen].to_h { |k| [k,k] }.merge(hybrid: :raster_hybrid,color_grading: :raster_color_grading,saturation: :raster_saturation,contrast: :raster_contrast,temperature: :raster_temperature,tint: :raster_tint,film_grain: :raster_film_grain,sky: :rt_sky,time_of_day: :rt_time_of_day,sun_azimuth: :rt_sun_azimuth,latitude: :rt_latitude,sky_haze: :rt_sky_haze,clouds: :rt_clouds,day_of_year: :rt_day_of_year,moon: :rt_moon,stars: :rt_stars,day_length: :rt_day_length,rain: :rt_rain,snow: :rt_snow,wetness: :rt_wetness,snow_cover: :rt_snow_cover,puddles: :rt_puddles,lightning: :rt_lightning).freeze
  RT=KEYS.select { |k| k.to_s.start_with?('rt_') }.to_h { |k| [k.to_s.delete_prefix('rt_').to_sym,k] }.merge(%i[bloom bloom_strength fog fog_density fog_start wind fluid fluid_cell_size fluid_emission dlss_quality dlss_model frame_multiplier hdri_map hdri_intensity hdri_rotation].to_h { |k| [k,k] }).merge(dlss: :dlss_quality, frame_generation: :frame_multiplier, texture_filtering: :rt_texture_filter, transformer_model: :dlss_model).freeze
  def initialize; @changes={}; @profiles={raster:{},rt:{}}; @renderer=:raster; @profile_dirty=false; end
  KEYS.each { |key| define_method("#{key}=") { |value| validate_bool(key,value); @changes[key]=value; if key==:renderer; @renderer=value; @profile_dirty=true; end } }
  def use_rt=(value); raise 'use_rt must be true or false' unless value==true || value==false; self.renderer=value ? :rt : :raster; end
  # Quality presets: graphics.preset = :ultra / :high / :medium / :low sets the renderer and both
  # profiles; assignments after it override single options. Ultra: path-traced lighting in real
  # time with reduced fluid physics. High: every raster feature on with precomputed lighting (no
  # real-time GI or simulation). Medium / low trade raster effects for speed.
  # Presets set quality options only; scene look (exposure, sky, HDRI, fog density, bloom strength...) stays in the script.
  RT_BASE={gi:true,bounces:3,accumulation:true,denoise:true,nrd:true,ray_reconstruction:true,restir_di:true,regir:false,restir_gi:true,restir_pt:false,gi_pt_temporal:true,gi_motion_spatial:true,ser:false,omm:false,omm_level:6,
   nrc:false,sharc:false,sharc_scale:64.0,mega_geometry:false,character:true,texture_filtering:true,texture_filter:1,ctf:false,advanced_glass:true,advanced_volume:false,volume_bounces:3,fluid:true,fluid_cell_size:0.02,
   dlss:true,dlss_quality: :quality,transformer_model:true,frame_generation:false,frame_multiplier:2}.freeze
  RASTER_BASE={ssao:false,gtao:true,ao_samples:32,ssr:true,ssr_steps:72,taa:true,bloom:true,dynamic_probe:false,half_fog:false,sun_scattering:false,local_scattering:false,decals:true,
   fluid:false,transparency:true,transmission:true,wind:true,lod:true,culling:true,normal_maps:true,local_shadows:true,baked_lighting:true}.freeze
  PRESETS={
   ultra:{renderer: :rt,rt:RT_BASE,raster:RASTER_BASE},
   high:{renderer: :raster,raster:RASTER_BASE,rt:RT_BASE.merge(bounces:2,restir_gi:false,sharc:true,fluid:false)},
   medium:{renderer: :raster,raster:RASTER_BASE.merge(ao_samples:16,ssr_steps:48,half_fog:true),rt:RT_BASE.merge(bounces:2,restir_gi:false,sharc:true,fluid:false,dlss_quality: :balanced,advanced_glass:false)},
   low:{renderer: :raster,raster:RASTER_BASE.merge(gtao:false,ssr:false,ao_samples:16,ssr_steps:48,half_fog:true,transmission:false,local_shadows:false,bloom:false),rt:RT_BASE.merge(bounces:1,restir_gi:false,gi_pt_temporal:false,gi_motion_spatial:false,fluid:false,dlss_quality: :performance,advanced_glass:false,texture_filtering:false)}
  }.freeze
  # Engine999 standard graphics: every option's engine-defined value (the look the default template had when
  # it listed all ~140 lines; Docs/GraphicsReference.md documents each one). Every preset applies this first
  # and then its quality values, so a project script only needs the preset and its scene look.
  # Offline --cinema bypasses STANDARD_RASTER (including raster AA). Engine.exe applies its native PT overrides
  # after script startup, without editing project presets (see Docs/GraphicsReference.md).
  STANDARD_RASTER={ssao:false,gtao:true,ao_samples:32,ssr:true,ssr_steps:72,taa:true,bloom:true,bloom_strength:0.09,auto_exposure:false,exposure:-0.3,filmic:true,hdri:true,environment:3.0,sun:1.5,
   hdri_map:'',hdri_intensity:1.0,hdri_rotation:0.0,baked_lighting:true,baked_exposure:0.0,sky:true,time_of_day:10.0,sun_azimuth:0.0,latitude:40.0,sky_haze:1.0,clouds:0.0,day_of_year:125.0,moon:true,stars:1.0,day_length:0.0,rain:0.0,snow:0.0,wetness:-1.0,snow_cover:-1.0,puddles:0.6,lightning:0.0,dynamic_probe:false,
   fog:true,fog_density:0.0008,fog_start:6.0,half_fog:false,sun_scattering:false,local_scattering:false,decals:true,fluid:false,fluid_cell_size:0.01,fluid_emission:1.0,transparency:true,
   transmission:true,wind:true,lod:true,culling:true,normal_maps:true,normal_strength:0.6,local_shadows:true,point_light:true,flashlight:true,ao_debug:false,motion_debug:false,cascade_debug:false,
    color_grading:true,saturation:1.0,contrast:1.0,temperature:0.0,tint:0.0,vignette:0.0,film_grain:0.0,chromatic_aberration:0.0,sharpen:0.0,hybrid:true}.freeze
  # STANDARD_RT is the interactive profile. CinemaJob overrides sampling only on export (1..65536, default 4096; native --rr for PNG/EXR or PNG-only --dlaa).
  STANDARD_RT={gi:true,bounces:3,accumulation:true,denoise:true,nrd:true,ray_reconstruction:true,restir_di:true,regir:false,restir_gi:true,restir_pt:false,gi_pt_temporal:true,gi_motion_spatial:true,
   ser:false,omm:false,omm_level:6,nrc:false,nrc_bounds:1024.0,nrc_threshold:0.1,nrc_iterations:4,nrc_learning_rate:0.01,sharc:false,sharc_scale:64.0,mega_geometry:false,mega_geometry_error:1.0,
   neural_shading:false,hair_reconstruction:false,native_hair:false,skin_random_walk:false,skin_mean_free_path:0.003,skin_anisotropy:0.0,skin_steps:128,character:true,texture_filtering:true,
   texture_filter:1,ntc:false,ctf:false,dof:false,focus_distance:6.0,lens_radius:0.03,motion_blur:false,shutter_fraction:0.5,advanced_glass:true,glass_dispersion:0.0,fog:true,fog_density:0.0008,
   fog_start:6.0,advanced_volume:false,volume_height_falloff:0.1,volume_noise:0.4,volume_anisotropy:0.3,volume_bounces:3,fluid:true,fluid_cell_size:0.02,fluid_emission:1.0,bloom:true,
   bloom_strength:0.09,exposure:0.0,auto_exposure:true,auto_exposure_speed:1.5,color_grading:true,saturation:1.1,contrast:1.1,temperature:0.05,local_exposure:true,local_exposure_strength:0.4,
   wind:true,sky:true,time_of_day:10.0,sun_azimuth:0.0,latitude:40.0,sun_intensity:1.0,sky_haze:1.0,sun_size:0.53,clouds:0.0,day_of_year:125.0,moon:true,stars:1.0,day_length:0.0,rain:0.0,snow:0.0,wetness:-1.0,snow_cover:-1.0,puddles:0.6,lightning:0.0,volumetric_clouds:true,cloud_density:1.0,cloud_wind:8.0,cloud_shadow:0.8,look: :natural,film: :none,film_strength:1.0,film_grain:0.0,
   camera:false,aperture:2.8,shutter_speed:0.0166667,iso:100.0,focal_length:35.0,aperture_blades:0,lens: :none,lens_flare:1.0,hdri_map:'',hdri_intensity:1.0,hdri_rotation:0.0,hdr:false,
   hdr_paper_white:200.0,hdr_peak:1000.0,dlss:true,dlss_quality: :quality,transformer_model:true,dlss_model: :auto,frame_generation:false,frame_multiplier:2}.freeze
  # graphics.preset = :auto: the preset for this PC's hardware tier (Engine/core/AutoQuality.h, published by the
  # engine as E999_HARDWARE_TIER): RTX 40 / 50 -> :ultra (RT), RTX 20 / 30 and other discrete GPUs -> :high,
  # under 6 GiB -> :medium, integrated graphics and GPUs without D3D12 feature level 12_0 (D3D11 renderer) -> :low.
  # It also turns graphics.auto_quality on.
  AUTO_PRESETS=%i[ultra high medium low low].freeze
  def self.auto_preset
    tier=ENV.fetch('E999_HARDWARE_TIER','1');AUTO_PRESETS.fetch(tier.match?(/\A[0-4]\z/) ? tier.to_i : 1)
  end
  attr_reader :preset
  def preset=(name)
    raise "graphics.preset must be :auto / #{PRESETS.keys.map(&:inspect).join(' / ')}" unless name==:auto || PRESETS.key?(name)
    resolved=name==:auto ? StudioGraphics.auto_preset : name
    @preset=name;values=PRESETS.fetch(resolved);self.renderer=values[:renderer];self.auto_quality=true if name==:auto
    STANDARD_RASTER.each { |key,value| raster.assign(key,value) };STANDARD_RT.each { |key,value| rt.assign(key,value) }
    values[:raster].each { |key,value| raster.assign(key,value) };values[:rt].each { |key,value| rt.assign(key,value) }
  end
  # Scene look shared by both renderers: graphics.sky / time_of_day / sun_azimuth / latitude / sky_haze / clouds
  # set the Raster and RT lines together (the same as writing graphics.raster.x and graphics.rt.x).
  SHARED_LOOK=%i[sky time_of_day sun_azimuth latitude sky_haze clouds day_of_year moon stars day_length rain snow wetness snow_cover puddles lightning].freeze
  SHARED_LOOK.each { |key| define_method("#{key}=") { |value| raster.assign(key,value);rt.assign(key,value) } }
  # graphics.season = :spring / :summer / :autumn / :winter picks the middle of that season (northern hemisphere) as day_of_year.
  # graphics.weather = :clear / :cloudy / :rain / :storm / :snow / :blizzard sets rain, snow, clouds and lightning together
  # (wetness / snow_cover follow by themselves: ground gets wet and snow settles over time).
  WEATHERS={clear:[0.0,0.0,0.0,0.0],cloudy:[0.0,0.0,0.6,0.0],rain:[0.6,0.0,0.85,0.0],storm:[1.0,0.0,1.0,0.7],snow:[0.0,0.6,0.8,0.0],blizzard:[0.0,1.0,1.0,0.0]}.freeze
  def weather=(name)
    raise "graphics.weather must be #{WEATHERS.keys.map(&:inspect).join(' / ')}" unless WEATHERS.key?(name)
    rain_amount,snow_amount,cloud_amount,lightning_amount=WEATHERS.fetch(name);self.rain=rain_amount;self.snow=snow_amount;self.clouds=cloud_amount;self.lightning=lightning_amount
  end
  SEASONS={spring:80.0,summer:172.0,autumn:266.0,fall:266.0,winter:355.0}.freeze
  def season=(name)
    raise "graphics.season must be #{SEASONS.keys.map(&:inspect).join(' / ')}" unless SEASONS.key?(name)
    self.day_of_year=SEASONS.fetch(name)
  end
  # [w, h] fixes the internal render size; :window follows the game window / editor viewport (0 x 0 on the wire).
  def resolution=(size)
    if size==:window then self.width=0; self.height=0; return; end
    raise 'graphics.resolution must be [width, height] or :window' unless size.is_a?(Array) && size.size==2
    self.width=size.fetch(0); self.height=size.fetch(1)
  end
  def raster; @raster ||= StudioGraphicsGroup.new(self,:raster); end
  def rt; @rt ||= StudioGraphicsGroup.new(self,:rt); end
  def validate_bool(key,value)
    raise "#{key} must be true or false" if BOOLEAN_KEYS.include?(key) && value!=true && value!=false
    raise 'hdri_map must be "" or an Assets/....hdr / .exr path' if key==:hdri_map && !(value.is_a?(String) && (value.empty? || (value.start_with?('Assets/') && !value.include?('..') && !value.include?('\\') && !value.match?(/[\t\r\n]/) && value.downcase.end_with?('.hdr','.exr'))))
  end
  def profile(scope,key,value)
    map=scope==:raster ? RASTER : RT; validate_bool(map.fetch(key),value) unless %i[dlss frame_generation texture_filtering transformer_model].include?(key)
    if %i[dlss frame_generation texture_filtering transformer_model].include?(key)
      raise "#{key} must be true or false" unless value==true || value==false
    end
    @profiles[scope][key]=value; @profile_dirty=true
  end
  # Preview override selects a profile without changing the project's Run renderer.
  def preview_scope=(scope)
    raise 'Invalid preview graphics scope' unless scope.nil? || %i[raster rt].include?(scope)
    @preview_scope=scope; @profile_dirty=true
  end
  def changes
    result=@changes.dup
    if @profile_dirty
      scope=@preview_scope || (@renderer==:rt ? :rt : :raster); map=scope==:rt ? RT : RASTER; values=@profiles[scope]
      values.each { |k,v| result[map.fetch(k)]=v unless %i[dlss frame_generation texture_filtering transformer_model].include?(k) }
      if scope==:rt
        result[:dlss_quality]=values[:dlss] ? (values[:dlss_quality]==:off ? :quality : values.fetch(:dlss_quality,:quality)) : :off if values.key?(:dlss)
        result[:frame_multiplier]=values[:frame_generation] ? [values.fetch(:frame_multiplier,2),2].max : 1 if values.key?(:frame_generation)
        result[:rt_texture_filter]=values[:texture_filtering] ? [values.fetch(:texture_filter,1),1].max : 0 if values.key?(:texture_filtering)
        # rt.dlss_model (:auto / :dlss45 / :dlss4 / :dlss3) wins over the older rt.transformer_model switch (true = :auto).
        result[:dlss_model]=values[:transformer_model] ? :auto : :legacy if values.key?(:transformer_model) && !values.key?(:dlss_model)
      end
    end
    result
  end
  def drain; result=changes; @changes.clear; @profile_dirty=false; result; end
end
# Preview reads graphics expressions without invoking game methods or evaluating the file.
class PreviewGraphics
  def self.value(node)
    raise 'Unsupported preview graphics expression' unless node.is_a?(Array)
    case node[0]
    when :@int then Integer(node[1].delete('_'))
    when :@float then Float(node[1].delete('_'))
    when :var_ref
      return true if node[1][1]=='true'
      return false if node[1][1]=='false'
      raise 'Use literal values in preview graphics settings'
    when :symbol_literal then node[1][1][1].to_sym
    when :string_literal
      parts=node[1][1..]||[];raise 'Use plain string literals in preview graphics settings' unless parts.all? { |part| part[0]==:@tstring_content };parts.map { |part| part[1] }.join
    when :array then (node[1]||[]).map { |v| value(v) }
    when :unary
      v=value(node[2]); return -v if node[1]==:-@; return +v if node[1]==:+@
      raise 'Unsupported unary graphics expression'
    when :binary
      a=value(node[1]); b=value(node[3]); raise 'Graphics arithmetic must be numeric' unless a.is_a?(Numeric) && b.is_a?(Numeric)
      case node[2]; when :+ then a+b; when :- then a-b; when :* then a*b; when :/ then a.to_f/b; else raise 'Unsupported graphics arithmetic'; end
    when :paren then value(node[1].fetch(0))
    else raise 'Use literals or numeric arithmetic in preview graphics settings'
    end
  end
  def self.load(path, graphics)
    tree=Ripper.sexp(File.read(path,encoding:'BOM|UTF-8')); raise 'Ruby syntax error in Engine.rb' unless tree
    statements=tree[1]||[]
    method=statements.find { |s| s[0]==:def && s[1][1]=='configure_graphics' }
    method ||= statements.find { |s| s[0]==:def && s[1][1]=='start' }
    selected=statements.reject { |s| s[0]==:def }
    selected+=(method[3][1]||[]) if method
    selected.each do |statement|
      next unless statement[0]==:assign
      field=statement[1]
      next unless field[0]==:field
      receiver=field[1]; target=nil
      if receiver[0]==:vcall && receiver[1][1]=='graphics'
        target=graphics
      elsif receiver[0]==:call && receiver[1][0]==:vcall && receiver[1][1][1]=='graphics'
        scope=receiver[3][1]; raise "Unknown graphics group: #{scope}" unless %w[raster rt].include?(scope)
        target=graphics.public_send(scope)
      end
      next unless target
      key=field[3][1]; raise "Unknown graphics property: #{key}" unless target.respond_to?("#{key}=")
      target.public_send("#{key}=",value(statement[2]))
    end
  end
end
class StudioPhysicsHit
  attr_reader :id,:distance,:position,:normal
  def ready?;@ready==true;end
  def resolve(id,distance,position,normal);@id=id==0 ? nil : id;@distance=distance;@position=position;@normal=normal;@ready=true;end
end
class StudioPhysicsOverlap
  def ready?;@ready==true;end
  def ids;@ids||[];end
  def resolve(ids);@ids=ids;@ready=true;end
end
# Collision details for on_collision(other, contact): first contact point, normal pointing from the other body
# towards this one, and the impulse in N s (how hard they hit).
StudioContact=Struct.new(:point,:normal,:impulse) do
  def flipped;StudioContact.new(point,normal.map { |v| -v },impulse);end
end
# Navigation (B-3): nav.build bakes a Recast navmesh from the static colliders (static bodies,
# mesh colliders, terrain); nav.path asks Detour for a path. Both answer on a later tick.
class StudioNavPath
  attr_reader :points
  def ready?;@ready==true;end
  def found?;@status==1;end
  def partial?;@status==2;end
  def resolve(status,points);@status=status;@points=points;@ready=true;end
end
class StudioNav
  attr_reader :polygons,:error
  def initialize(entities,commands);@entities=entities;@commands=commands;@paths={};@next=0;@walkers={};@ready=false;@building=false;end
  def ready?;@ready;end
  def building?;@building;end
  def build(radius: 0.4,height: 1.8,climb: 0.4,slope: 45,cell: 0.2)
    values=[radius,height,climb,slope,cell];raise 'Navmesh settings must be finite numbers' unless values.all? { |v| v.is_a?(Numeric)&&v.finite? }
    raise 'Navmesh radius 0..10, height 0.1..20, climb 0..5, slope 0..89, cell 0.05..4' unless radius.between?(0,10)&&height.between?(0.1,20)&&climb.between?(0,5)&&slope.between?(0,89)&&cell.between?(0.05,4)
    @next+=1;@building=true;@commands<<['NAV_BUILD',@next,*values];self
  end
  def built(fields);@building=false;@ready=fields[1]=='1';@polygons=Integer(fields[2]);@error=@ready ? nil : fields[4..].to_a.join(" ");puts "Navmesh: #{@error}" unless @ready;end
  def path(from,to)
    [from,to].each { |p| raise 'Path points must be [x, y, z]' unless p.is_a?(Array)&&p.size==3&&p.all? { |v| v.is_a?(Numeric)&&v.finite? } };raise 'Navmesh path limit is 128 pending queries' if @paths.size>=128
    result=StudioNavPath.new;@next+=1;@paths[@next]=result;@commands<<['NAV_PATH',@next,*from,*to];result
  end
  def result(fields);token=Integer(fields[0]);status=Integer(fields[1]);count=Integer(fields[2]);values=fields[3,count*3].map { |v| Float(v) };@paths.delete(token)&.resolve(status,values.each_slice(3).to_a);end
  # Moves an entity (without a dynamic body) along a navmesh path at speed m/s; returns the path request.
  def walk(id,target,speed: 3)
    entity=@entities.fetch(id);raise 'Walk speed must be 0..100 m/s' unless speed.is_a?(Numeric)&&speed.finite?&&speed>0&&speed<=100
    request=path(entity.position.dup,target);@walkers[id]={request: request,speed: speed,index: 1};request
  end
  def stop(id);@walkers.delete(id);end
  def walking?(id);@walkers.key?(id);end
  def update(dt)
    @walkers.delete_if do |id,walker|
      entity=@entities[id];next true unless entity;request=walker[:request];next false unless request.ready?
      points=request.points;next true if points.nil?||points.size<2&&!request.found?
      budget=walker[:speed]*dt
      while budget>0&&walker[:index]<points.size
        target=points[walker[:index]];delta=(0..2).map { |k| target[k]-entity.position[k] };distance=Math.sqrt(delta.sum { |v| v*v })
        if distance<=budget;3.times { |k| entity.position[k]=target[k] };budget-=distance;walker[:index]+=1
        else;3.times { |k| entity.position[k]+=delta[k]/distance*budget };budget=0;end
      end
      walker[:index]>=points.size
    end
  end
end
# Fluids (NVIDIA Flow smoke and fire, D3D12): named sphere emitters in metres; shown while
# graphics.raster.fluid / graphics.rt.fluid is true. Up to 32 emitters.
#   fluid.emitter('torch', position: [0,1,0], radius: 0.15, velocity: [0,2,0], temperature: 0.5, fuel: 0.8, smoke: 0, rate: 2)
#   fluid.emitter('torch', ..., enabled: false)   fluid.remove('torch')   fluid.clear (drops all smoke and fire)
class StudioFluid
  def initialize(commands);@commands=commands;@emitters={};end
  def emitters;@emitters.keys;end
  def emitter(name,position:,radius:0.15,velocity:[0,2,0],temperature:0.5,fuel:0.8,smoke:0,rate:2,enabled:true)
    name=fluid_name(name);[position,velocity].each { |v| raise 'Fluid position/velocity must be [x, y, z]' unless v.is_a?(Array)&&v.size==3&&v.all? { |c| c.is_a?(Numeric)&&c.finite?&&c.abs<=1_000_000 } }
    raise 'Fluid velocity components must be within 1000 m/s' unless velocity.all? { |c| c.abs<=1000 }
    raise 'Fluid emitter radius 0.01..10, temperature/fuel/smoke 0..10, rate 0..100' unless [[radius,0.01,10],[temperature,0,10],[fuel,0,10],[smoke,0,10],[rate,0,100]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) }
    raise 'enabled must be true or false' unless enabled==true||enabled==false
    raise 'At most 32 fluid emitters' if !@emitters.key?(name)&&@emitters.size>=32
    @emitters[name]=true;@commands<<['FLUID_EMITTER',name,*position,*velocity,radius,temperature,fuel,smoke,rate,enabled ? 1 : 0];self
  end
  def remove(name);name=fluid_name(name);@emitters.delete(name);@commands<<['FLUID_REMOVE',name];self;end
  def clear;@commands<<['FLUID_CLEAR'];self;end
  def fluid_name(name);text=name.to_s;raise 'Fluid emitter name must be 1..64 characters without spaces or tabs' unless text.size.between?(1,64)&&!text.match?(/[\t\r\n ]/);text;end
end
# Cloth (P5): XPBD cloth on one part of a model node (static, moving or skinned; Raster and RT draw the simulated part).
#   cloth.attach(id, part: 0, pin: 0.05, pin_strength: 1, strength: 0, max_stretch: 1.2, stiffness: 1e-6, bend: 1e-3,
#                damping: 0.02, thickness: 0.01, friction: 0.3, ground: true, bones: {}, self_collision: 0)
#   self_collision: distance (m) non-neighbouring particles keep apart, e.g. 0.01; 0 = off.
#   skin_depth: how far (m) cloth may sink behind its modelled place (keeps clothes outside the skin); nil = 3 mm on skinned models, 0 = off.
#   soft_bones: [bone names] = only vertices skinned to these bones (and children) move (strength soft_stiffness x weight), the rest follow the skin.
#   pressure: > 0 holds a closed mesh at pressure x its rest volume (volume_compliance 0 = stiff; soft bodies).
#   cloth.jiggle(id, bones: ['J_Sec_L_Bust1'], stiffness: 0.25) / cloth.soft(id, pressure: 1) are presets of attach.
#   tear: 1.5 = an edge stretched past 1.5 x its length rips (0 = never; CPU). collide_cloth: other cloths push this one out.
#   pin_uv: 0.05 = pin particles with UV v <= 0.05 (hair strand / rope roots); -0.05 = v >= 0.95.
#   anchors: [{at: [x,y,z], to: other_id, radius: 0.03}] = particles near that world point (at attach time) follow node other_id
#            (nil = stay there): a rope tied between two bodies, a flag on a moving pole.
#   cloth.hair(id, part:, root: 0.05, bones: {'Head' => 0.1}) / cloth.rope(id, from: [id, [x,y,z]], to: [id, [x,y,z]]) are presets.
#   gpu: true = cloths of 8192+ particles run on the graphics card when available (smaller ones are faster on the CPU);
#        there only boxes, spheres and capsules collide. false = always CPU (also collides with convex hulls and meshes).
#   bones: {'LeftUpperLeg' => 0.06} = capsules (bone to its first child, radius m) on skinned models that push the cloth out.
#   cloth.grab_mouse(id, radius: 0.05) / cloth.drag_mouse(id): pick and pull the particle under the game cursor.
#   cloth.grab_ray(id, origin, direction, radius: 0.05) / cloth.drag_ray(id, origin, direction): the same along any ray.
#   cloth.grab(id, [x,y,z], radius: 0.2)  cloth.drag(id, [x,y,z])  cloth.release(id)  cloth.remove(id)
class StudioCloth
  def initialize(entities,commands);@entities=entities;@commands=commands;end
  def attach(id,part:0,pin:0.05,pin_strength:1,strength:0,max_stretch:1.2,stiffness:1e-6,bend:1e-3,damping:0.02,thickness:0.01,friction:0.3,ground:true,bones:{},self_collision:0,skin_depth:nil,gpu:true,soft_bones:[],soft_stiffness:0.3,pressure:0,volume_compliance:0,pin_uv:0,anchors:[],tear:0,collide_cloth:true)
    @entities.fetch(id);raise 'Cloth part must be an Integer 0..65535' unless part.is_a?(Integer)&&part.between?(0,65535)
    raise 'Cloth pin / pin_strength / strength / damping / thickness / friction must be 0..1, max_stretch 1..10, stiffness 0..1, bend 0..10' unless [[pin,0,1],[pin_strength,0,1],[strength,0,1],[max_stretch,1,10],[stiffness,0,1],[bend,0,10],[damping,0,1],[thickness,0,1],[friction,0,1]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) }
    raise 'ground must be true or false' unless ground==true||ground==false
    raise 'bones must be a Hash of bone name => radius (0..2 m), at most 64' unless bones.is_a?(Hash)&&bones.size<=64&&bones.all? { |name,radius| (name.is_a?(String)||name.is_a?(Symbol))&&!name.to_s.empty?&&!name.to_s.include?("\t")&&!name.to_s.include?("\n")&&radius.is_a?(Numeric)&&radius.finite?&&radius>0&&radius<=2 }
    raise 'self_collision must be 0..1 m (0 = off)' unless self_collision.is_a?(Numeric)&&self_collision.finite?&&self_collision.between?(0,1)
    raise 'skin_depth must be nil (auto) or 0..1 m' unless skin_depth.nil?||(skin_depth.is_a?(Numeric)&&skin_depth.finite?&&skin_depth.between?(0,1))
    raise 'gpu must be true or false' unless gpu==true||gpu==false
    raise 'tear must be 0 (never) or 1.01..100' unless tear.is_a?(Numeric)&&tear.finite?&&(tear==0||tear.between?(1.01,100))
    raise 'collide_cloth must be true or false' unless collide_cloth==true||collide_cloth==false
    raise 'pin_uv must be -1..1 (0 = off)' unless pin_uv.is_a?(Numeric)&&pin_uv.finite?&&pin_uv.between?(-1,1)
    raise 'anchors must be an Array of {at: [x,y,z], to: id or nil, radius: 0..10} (at most 64)' unless anchors.is_a?(Array)&&anchors.size<=64&&anchors.all? { |a| a.is_a?(Hash)&&a[:at].is_a?(Array)&&a[:at].size==3&&a[:at].all? { |v| v.is_a?(Numeric)&&v.finite? }&&(a[:to].nil?||a[:to].is_a?(Integer))&&(a.fetch(:radius,0.03).is_a?(Numeric))&&a.fetch(:radius,0.03).between?(1e-6,10) }
    raise 'soft_bones must be an Array of bone names (at most 64), soft_stiffness 0..1, pressure 0..10, volume_compliance 0..1' unless soft_bones.is_a?(Array)&&soft_bones.size<=64&&soft_bones.all? { |n| (n.is_a?(String)||n.is_a?(Symbol))&&!n.to_s.empty?&&!n.to_s.match?(/[\t\n]/) }&&[[soft_stiffness,0,1],[pressure,0,10],[volume_compliance,0,1]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) }
    @commands<<['CLOTH',id,part,pin,pin_strength,strength,max_stretch,stiffness,bend,damping,thickness,friction,ground ? 1 : 0,self_collision,skin_depth.nil? ? -1 : skin_depth,gpu ? 1 : 0,pressure,volume_compliance,soft_stiffness,tear,collide_cloth ? 1 : 0,pin_uv,anchors.size,*anchors.flat_map { |a| [*a[:at],a.fetch(:radius,0.03),a[:to]||0] },soft_bones.size,*soft_bones.map(&:to_s),*(bones.empty? ? [] : [bones.size,*bones.flat_map { |name,radius| [name.to_s,radius] }])];self
  end
  # Hair strands / hair cards: roots (UV v <= root) stay on the head, the strands swing and collide with the bone capsules.
  def hair(id,part:0,root:0.05,bones:{},stiffness:1e-6,bend:5e-3,damping:0.05,self_collision:0,gpu:true);attach(id,part:part,pin:0,strength:0,max_stretch:1.05,stiffness:stiffness,bend:bend,damping:damping,ground:false,bones:bones,pin_uv:root,self_collision:self_collision,skin_depth:0,gpu:gpu);end
  # Rope (a long tube model): its ends tie to bodies or world points ([node_id or nil, [x,y,z] world at attach]); it sags, swings and wraps.
  def rope(id,from:,to:,part:0,radius:0.05,stiffness:1e-6,bend:1e-3,damping:0.02,ground:true);ends=[from,to].map { |n,at| {at:at,to:n,radius:radius} };attach(id,part:part,pin:0,strength:0,max_stretch:1.05,stiffness:stiffness,bend:bend,damping:damping,ground:ground,anchors:ends,skin_depth:0);end
  # Jiggle (chest, belly, cheeks): only the vertices skinned to these bones (and their children) move, on a springy tether.
  def jiggle(id,bones:,part:0,stiffness:0.25,damping:0.03,max_stretch:1.4,gpu:true);raise 'jiggle bones must be a non-empty Array' unless bones.is_a?(Array)&&!bones.empty?;attach(id,part:part,pin:0,strength:0,max_stretch:max_stretch,stiffness:1e-5,bend:1e-2,damping:damping,ground:false,soft_bones:bones,soft_stiffness:stiffness,skin_depth:0,gpu:gpu);end
  # Soft body (slime, jelly, cushion): a closed mesh that falls, squashes and springs back to pressure x its volume.
  def soft(id,part:0,pressure:1,stiffness:0,squish:1e-4,damping:0.02,ground:true);attach(id,part:part,pin:0,strength:stiffness,max_stretch:2,stiffness:squish,bend:1e-2,damping:damping,ground:ground,pressure:pressure,skin_depth:0);end
  def grab(id,point,radius:0.2);point(point);raise 'Grab radius must be 0..100' unless radius.is_a?(Numeric)&&radius.finite?&&radius>0&&radius<=100;@commands<<['CLOTH_GRAB',id,0,*point,radius];self;end
  def drag(id,point);point(point);@commands<<['CLOTH_GRAB',id,1,*point,1];self;end
  def release(id);@commands<<['CLOTH_GRAB',id,2,0,0,0,1];self;end
  def grab_ray(id,origin,direction,radius:0.05);point(origin);point(direction);raise 'Grab radius must be 0..100' unless radius.is_a?(Numeric)&&radius.finite?&&radius>0&&radius<=100;raise 'Ray direction must not be zero' if direction.all?(&:zero?);@commands<<['CLOTH_GRAB',id,3,*origin,radius,*direction];self;end
  def drag_ray(id,origin,direction);point(origin);point(direction);raise 'Ray direction must not be zero' if direction.all?(&:zero?);@commands<<['CLOTH_GRAB',id,4,*origin,1,*direction];self;end
  def grab_mouse(id,radius:0.05);raise 'Grab radius must be 0..100' unless radius.is_a?(Numeric)&&radius.finite?&&radius>0&&radius<=100;@commands<<['CLOTH_GRAB',id,5,0,0,0,radius];self;end
  def drag_mouse(id);@commands<<['CLOTH_GRAB',id,6,0,0,0,1];self;end
  def remove(id);@commands<<['CLOTH_REMOVE',id];self;end
  def point(value);raise 'Cloth point must be [x, y, z]' unless value.is_a?(Array)&&value.size==3&&value.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1_000_000 };value;end
end
class StudioPhysics
  attr_reader :commands,:nav,:fluid,:entities,:cloth
  def capsule(id,radius:0.35,height:1.8,step:0.3,slope:50)
    @entities.fetch(id);raise "Invalid capsule settings" unless [radius,height,step,slope].all? { |v| v.is_a?(Numeric)&&v.finite? }&&radius.between?(0.05,10)&&height.between?(radius*2,30)&&step.between?(0,1)&&slope.between?(1,80)
    @commands<<["COLLIDER",id,radius,height,step,slope]
  end
  def mesh(id);@entities.fetch(id);@commands<<["MESH_COLLIDER",id];end
  def dynamic?(id);@bodies[id]==:dynamic;end
  def grounded?(id);@grounded.fetch(id,false);end
  def grounds(fields);@grounded={};fields.each_slice(2) { |id,value| @grounded[Integer(id)]=value=="1" };end
  def initialize(entities);@bodies={};@casts={};@overlaps={};@options={};@next_cast=0;@next_joint=0;@broken=[];@grounded={};@time_scale=1.0; @entities=entities; @commands=[];@nav=StudioNav.new(entities,@commands);@fluid=StudioFluid.new(@commands);@cloth=StudioCloth.new(entities,@commands); end
  # layers: nil = every layer, or an Array of layer numbers 0..31 (also a single Integer).
  def layer_mask(layers)
    return 4294967295 if layers.nil?
    list=Array(layers);raise 'Layers must be numbers 0..31' unless list.all? { |l| l.is_a?(Integer)&&l.between?(0,31) }
    list.sum(0) { |l| 1<<l }
  end
  def cast(origin,direction,distance:100,radius:0,ignore:0,layers:nil,shape:nil,size:nil,height:nil,rotation:[0,0,0])
    vector(origin);vector(direction);raise 'Invalid cast range / radius' unless [distance,radius].all? { |v| v.is_a?(Numeric)&&v.finite? }&&distance.between?(0.001,10000)&&radius.between?(0,2);raise 'Physics cast limit is 128 pending queries' if @casts.size>=128
    hit=StudioPhysicsHit.new;length=Math.sqrt(direction.sum { |v| v*v });if length<1e-6;hit.resolve(0,distance,origin,[0,0,0]);return hit;end
    @next_cast+=1;@casts[@next_cast]=hit;@commands<<['PHYSICS_RAY',@next_cast,*origin,*direction.map { |v| v/length },distance,radius,ignore,layer_mask(layers),*query_shape(shape,radius,size,height,rotation)];hit
  end
  # Every body touching a sphere (triggers excluded). Result arrives next frame: ready? / ids.
  # Query shape tokens: [] for a sphere / ray, else kind (1 box, 2 capsule), half extents x y z, rotation (degrees -> radians).
  def query_shape(shape,radius,size,height,rotation)
    return [] if shape.nil?||shape==:sphere
    raise 'Query rotation must be [x, y, z] degrees' unless rotation.is_a?(Array)&&rotation.size==3&&rotation.all? { |v| v.is_a?(Numeric)&&v.finite? }
    rad=rotation.map { |v| v*Math::PI/180 }
    case shape
    when :box then raise 'Box query needs size: [x, y, z] (0..200 m)' unless size.is_a?(Array)&&size.size==3&&size.all? { |v| v.is_a?(Numeric)&&v.finite?&&v>0&&v<=200 };[1,*size.map { |v| v*0.5 },*rad]
    when :capsule then raise 'Capsule query needs radius > 0 and height (0..200 m, end to end)' unless radius.is_a?(Numeric)&&radius>0&&height.is_a?(Numeric)&&height.finite?&&height>2*radius&&height<=200;[2,radius,height*0.5-radius,radius,*rad]
    else raise 'Query shape must be :sphere, :box or :capsule'
    end
  end
  def overlap(center,radius=0.5,layers:nil,ignore:0,shape:nil,size:nil,height:nil,rotation:[0,0,0])
    vector(center);raise 'Overlap radius must be 0..1000' unless radius.is_a?(Numeric)&&radius.finite?&&radius>0&&radius<=1000;raise 'Physics overlap limit is 128 pending queries' if @overlaps.size>=128
    @next_cast+=1;result=StudioPhysicsOverlap.new;@overlaps[@next_cast]=result;@commands<<['PHYSICS_OVERLAP',@next_cast,*center,radius,layer_mask(layers),ignore,*query_shape(shape,radius,size,height,rotation)];result
  end
  def overlap_result(fields);token=Integer(fields.shift);@overlaps.delete(token)&.resolve(fields.map { |v| Integer(v) });end
  # Body options (the collider is rebuilt when they change). Unity-style helpers below set one at a time.
  #   physics.body(id, type: :dynamic, layer: 2, trigger: false, shape: :convex, damping: 0.1, angular_damping: 0.05,
  #                lock_position: [false,false,false], lock_rotation: [true,false,true], ccd: true, sleep: true)
  BODY_OPTION_DEFAULTS={layer:0,shape: :auto,trigger:false,ccd:true,sleep:true,damping:0.0,angular_damping:0.05,lock_position:[false,false,false],lock_rotation:[false,false,false]}.freeze
  def body_options(id,**changes)
    @entities.fetch(id);unknown=changes.keys-BODY_OPTION_DEFAULTS.keys;raise "Unknown body option: #{unknown.first}" unless unknown.empty?
    o=(@options[id]||BODY_OPTION_DEFAULTS).merge(changes)
    raise 'layer must be 0..31' unless o[:layer].is_a?(Integer)&&o[:layer].between?(0,31)
    raise 'shape must be :auto or :convex' unless %i[auto convex].include?(o[:shape])
    %i[trigger ccd sleep].each { |k| raise "#{k} must be true or false" unless o[k]==true||o[k]==false }
    %i[damping angular_damping].each { |k| raise "#{k} must be 0..1000" unless o[k].is_a?(Numeric)&&o[k].finite?&&o[k].between?(0,1000) }
    %i[lock_position lock_rotation].each { |k| raise "#{k} must be [x, y, z] of true / false" unless o[k].is_a?(Array)&&o[k].size==3&&o[k].all? { |v| v==true||v==false } }
    @options[id]=o;bit=->(v){v ? 1 : 0}
    @commands<<['BODY_OPTIONS',id,o[:layer],o[:shape]==:convex ? 1 : 0,bit.(o[:trigger]),bit.(o[:ccd]),bit.(o[:sleep]),o[:damping],o[:angular_damping],*o[:lock_position].map(&bit),*o[:lock_rotation].map(&bit)];self
  end
  def layer(id,value=nil);return (@options[id]||BODY_OPTION_DEFAULTS)[:layer] if value.nil?;body_options(id,layer:value);end
  def trigger(id,enabled=true);body_options(id,trigger:enabled);end
  def convex(id);body_options(id,shape: :convex);end
  def damping(id,linear:nil,angular:nil);changes={};changes[:damping]=linear unless linear.nil?;changes[:angular_damping]=angular unless angular.nil?;body_options(id,**changes);end
  def lock(id,position:nil,rotation:nil);changes={};changes[:lock_position]=position unless position.nil?;changes[:lock_rotation]=rotation unless rotation.nil?;body_options(id,**changes);end
  # Layers a and b collide (true) or pass through each other (false). Every pair collides by default.
  def collide_layers(a,b,enabled=true)
    raise 'Layers must be 0..31' unless [a,b].all? { |l| l.is_a?(Integer)&&l.between?(0,31) };raise 'enabled must be true or false' unless enabled==true||enabled==false
    @commands<<['LAYER_COLLIDE',a,b,enabled ? 1 : 0];self
  end
  # 1 = normal, 0.2 = slow motion, 0 = frozen, up to 4.
  attr_reader :time_scale
  def time_scale=(value);raise 'Physics time scale must be 0..4' unless value.is_a?(Numeric)&&value.finite?&&value.between?(0,4);@time_scale=value.to_f;@commands<<['PHYSICS_TIME',@time_scale];end
  # Environment: an explosion pushes dynamic bodies away from center (impulse in N s, linear falloff to 0 at radius, plus up
  # times that upwards); water floats bodies below height (density kg/m^3, drag 1/s); wind (m/s) blows cloth.
  def explode(center,radius:5,impulse:50,up:0.3)
    vector(center);raise 'Explosion radius 0..10000, impulse within 1e7, up 0..10' unless [radius,impulse,up].all? { |v| v.is_a?(Numeric)&&v.finite? }&&radius>0&&radius<=10000&&impulse.abs<=1e7&&up.between?(0,10)
    @commands<<['PHYSICS_EXPLODE',*center,radius,impulse,up];self
  end
  # visible: true draws the surface in both renderers (refraction, reflection, waves 0..2, colour seen over clarity metres) over
  # area [x0, z0, x1, z1]; bodies float only inside it, leave rings when they cross it and throw spray when they fall in fast.
  def water(height:0,density:1000,drag:1,enabled:true,visible:false,area:[-1000,-1000,1000,1000],color:[0.1,0.42,0.45],clarity:4.0,waves:0.5,splash:true)
    raise 'Water height must be finite, density 0..100000, drag 0..1000' unless [height,density,drag].all? { |v| v.is_a?(Numeric)&&v.finite? }&&density>0&&density<=100_000&&drag.between?(0,1000)&&(enabled==true||enabled==false)
    raise 'Water area must be [x0, z0, x1, z1] with x0 < x1 and z0 < z1' unless area.is_a?(Array)&&area.size==4&&area.all? { |v| v.is_a?(Numeric)&&v.finite? }&&area[0]<area[2]&&area[1]<area[3]
    raise 'Water color must be three values 0..1, clarity 0.1..100, waves 0..2' unless color.is_a?(Array)&&color.size==3&&color.all? { |v| v.is_a?(Numeric)&&v.between?(0,1) }&&clarity.is_a?(Numeric)&&clarity.between?(0.1,100)&&waves.is_a?(Numeric)&&waves.between?(0,2)&&[visible,splash].all? { |v| v==true||v==false }
    @commands<<['PHYSICS_WATER',enabled ? 1 : 0,height,density,drag,visible ? 1 : 0,splash ? 1 : 0,*area,*color,clarity,waves];self
  end
  def wind=(value);vector(value);raise 'Wind components must be within 1000 m/s' unless value.all? { |v| v.abs<=1000 };@wind=value.dup;@commands<<['PHYSICS_WIND',*value];end
  def wind;@wind||[0,0,0];end
  # type: :tank steers by driving its sides apart, :bike balances and leans into turns (lean 0..1). torque > 0 (N m) uses an
  # engine + automatic gearbox (gears ratios, final_drive, max_rpm, idle_rpm) instead of the flat engine force; anti_roll N/m.
  # physics.vehicle_state(id) => {rpm:, gear:, speed:, grounded:}.
  # Vehicles: a raycast car on a dynamic body. wheels are mount points in the body's local space (forward = +Z; wheels
  # with z > 0 steer). physics.drive each frame: throttle -1..1 (reverse), steer -1..1 (+1 = right), brake 0..1.
  def vehicle(id,wheels:,radius:0.35,suspension:0.3,stiffness:30000,damping:3000,engine:4000,brake:8000,steer:0.6,grip:1.2,drive: :all,type: :car,torque:0,gears:[],final_drive:3.6,max_rpm:6500,idle_rpm:900,anti_roll:0,lean:0.5)
    @entities.fetch(id);raise 'Vehicle wheels must be 1..16 [x, y, z] points' unless wheels.is_a?(Array)&&wheels.size.between?(1,16);wheels.each { |w| vector(w) }
    kind={rear:0,front:1,all:2}.fetch(drive) { raise 'drive must be :rear, :front or :all' }
    raise 'Invalid vehicle settings' unless [radius,suspension,stiffness,damping,engine,brake,steer,grip].all? { |v| v.is_a?(Numeric)&&v.finite?&&v>=0 }&&radius>=0.01&&steer<=1.5
    body={car:0,tank:1,bike:2}.fetch(type) { raise 'type must be :car, :tank or :bike' }
    raise 'torque 0..1e6 N m, gears up to 8 ratios 0..20, final_drive 0.1..50, max_rpm 500..30000, idle_rpm below it, anti_roll >= 0, lean 0..1' unless [torque,final_drive,max_rpm,idle_rpm,anti_roll,lean].all? { |v| v.is_a?(Numeric)&&v.finite?&&v>=0 }&&torque<=1e6&&gears.is_a?(Array)&&gears.size<=8&&gears.all? { |g| g.is_a?(Numeric)&&g>0&&g<=20 }&&final_drive.between?(0.1,50)&&max_rpm.between?(500,30000)&&idle_rpm<max_rpm&&lean<=1
    @commands<<['VEHICLE',id,wheels.size,*wheels.flatten,radius,suspension,stiffness,damping,engine,brake,steer,grip,kind,body,torque,final_drive,max_rpm,idle_rpm,anti_roll,lean,gears.size,*gears];self
  end
  def drive(id,throttle:0,steer:0,brake:0)
    raise 'throttle / steer must be -1..1 and brake 0..1' unless [throttle,steer,brake].all? { |v| v.is_a?(Numeric)&&v.finite? }&&throttle.abs<=1&&steer.abs<=1&&brake.between?(0,1)
    @commands<<['VEHICLE_INPUT',id,throttle,steer,brake];self
  end
  def remove_vehicle(id);@commands<<['VEHICLE_REMOVE',id];self;end
  # Engine rpm, gear (-1 reverse), speed (m/s forward) and grounded wheel count of the last physics step (nil before it).
  def vehicle_state(id);(@vehicle_states||={})[id];end
  def vehicle_states_update(fields);id=Integer(fields[0]);(@vehicle_states||={})[id]={rpm:Float(fields[1]),gear:Integer(fields[2]),speed:Float(fields[3]),grounded:Integer(fields[4])};end
  # Destruction: a contact on id of at least `impulse` (N s) destroys it and spawns `prefab` (pre-fractured pieces with
  # their own bodies, e.g. from Blender's Cell Fracture) at its position; on_break(id, pieces) follows (pieces is the spawn
  # handle). The pieces start at rest and axis-aligned with the prefab.
  attr_reader :breakables
  def breakable(id,prefab:nil,impulse:20,pieces:nil,seed:0)
    @entities.fetch(id);raise 'Breakable needs prefab: (an Assets/... .e999prefab path) or pieces: 2..64 (runtime fracture)' unless (prefab.is_a?(String)&&prefab.end_with?('.e999prefab'))||(prefab.nil?&&pieces.is_a?(Integer)&&pieces.between?(2,64))
    raise 'Fracture seed must be an Integer 0..2^31' unless seed.is_a?(Integer)&&seed.between?(0,2**31)
    raise 'Break impulse must be 0..1e7' unless impulse.is_a?(Numeric)&&impulse.finite?&&impulse.between?(0,1e7)
    (@breakables||={})[id]={prefab:prefab,impulse:impulse,pieces:pieces,seed:seed};self
  end
  def unbreakable(id);@breakables&.delete(id);self;end
  # Joints between body a and body b (b = nil: the world). anchor (world point, default a's position) and axis are taken
  # when the joint is made. Returns a handle for remove_joint / joint_broken?. on_joint_break(handle) reports a break.
  JOINT_TYPES={fixed:0,hinge:1,slider:2,ball:3,rope:4,spring:5}.freeze
  def joint(type,a,b=nil,anchor:nil,axis:[0,1,0],limits:nil,motor:nil,motor_force:100,stiffness:0,damping:0,break_force:nil,break_torque:nil,collide:false)
    kind=JOINT_TYPES.fetch(type) { raise "Joint type must be one of #{JOINT_TYPES.keys.join(', ')}" }
    @entities.fetch(a);@entities.fetch(b) if b;raise 'A joint needs two different bodies' if b==a
    anchor||=(@entities[a].world_position||@entities[a].position).dup;vector(anchor);vector(axis);raise 'Joint axis must not be zero' if axis.all?(&:zero?)
    low,high,limited=0,0,0
    unless limits.nil?
      list=limits.is_a?(Array) ? limits : [limits];raise 'limits must be [low, high] (one angle for :ball)' unless list.size.between?(1,2)&&list.all? { |v| v.is_a?(Numeric)&&v.finite? }
      low,high=list.size==1 ? [0,list[0]] : list;raise 'Joint limit low must not exceed high' if low>high;limited=1
    end
    numbers=[motor||0,motor_force,stiffness,damping,break_force||0,break_torque||0];raise 'Joint motor / force / stiffness / damping / break values must be finite (forces >= 0)' unless numbers.all? { |v| v.is_a?(Numeric)&&v.finite? }&&numbers.drop(1).all? { |v| v>=0 }
    raise 'collide must be true or false' unless collide==true||collide==false
    @next_joint+=1;@commands<<['JOINT',@next_joint,kind,a,b||0,*anchor,*axis,low,high,limited,motor||0,motor ? motor_force : 0,stiffness,damping,break_force||0,break_torque||0,collide ? 1 : 0];@next_joint
  end
  def hinge(a,b=nil,anchor:nil,axis:[0,1,0],limits:nil,motor:nil,motor_force:100,break_force:nil,break_torque:nil);joint(:hinge,a,b,anchor:anchor,axis:axis,limits:limits,motor:motor,motor_force:motor_force,break_force:break_force,break_torque:break_torque);end
  def fixed(a,b=nil,anchor:nil,break_force:nil,break_torque:nil);joint(:fixed,a,b,anchor:anchor,break_force:break_force,break_torque:break_torque);end
  def rope(a,b=nil,anchor:nil,length:,min:0,break_force:nil);joint(:rope,a,b,anchor:anchor,limits:[min,length],break_force:break_force);end
  def spring(a,b=nil,anchor:nil,length:0,stiffness:100,damping:5,break_force:nil);joint(:spring,a,b,anchor:anchor,limits:[length,length],stiffness:stiffness,damping:damping,break_force:break_force);end
  def slider(a,b=nil,anchor:nil,axis:[1,0,0],limits:nil,motor:nil,motor_force:100,break_force:nil);joint(:slider,a,b,anchor:anchor,axis:axis,limits:limits,motor:motor,motor_force:motor_force,break_force:break_force);end
  def ball(a,b=nil,anchor:nil,cone:nil,break_force:nil);joint(:ball,a,b,anchor:anchor,limits:cone,break_force:break_force);end
  def remove_joint(handle);@broken.delete(handle);@commands<<['JOINT_REMOVE',Integer(handle)];nil;end
  def joint_broken?(handle);@broken.include?(handle);end
  def joint_broke(handle);@broken<<handle unless @broken.include?(handle);end
  def cast_result(fields);token,id=fields.shift(2).map { |v| Integer(v) };values=fields.map { |v| Float(v) };@casts.delete(token)&.resolve(id,values[0],values[1,3],values[4,3]);end
  def body(id,type: :dynamic,mass: 1,friction: 0.5,restitution: 0.1,**options)
    @entities.fetch(id)
    kind={none:0,static:1,dynamic:2,kinematic:3}.fetch(type);@bodies[id]=type
    raise 'Invalid body mass/friction/restitution' unless [mass,friction,restitution].all? { |v| v.is_a?(Numeric)&&v.finite? } && mass>0 && mass<=1_000_000 && friction>=0 && friction<=10 && restitution>=0 && restitution<=1
    @commands << ['BODY',id,kind,mass,friction,restitution]
    body_options(id,**options) unless options.empty?
    @commands
  end
  def vector(value)
    raise 'Physics vector must contain three finite numbers' unless value.is_a?(Array)&&value.size==3&&value.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1_000_000 }
    value
  end
  %i[force impulse velocity teleport move jump].each do |kind|
    define_method(kind) do |id,value|
      @entities.fetch(id)
      @commands << ['PHYSICS',kind,id,*vector(value)]
    end
  end
  def gravity=(value); @commands << ['PHYSICS','gravity',0,*vector(value)]; end
  # Navigation (Recast/Detour) from the static colliders; results arrive on a later tick.
  #   nav.build(radius: 0.4, height: 1.8, climb: 0.4, slope: 45, cell: 0.2)   nav.ready? / nav.error
  #   path = nav.path([0,0,0], [10,0,4])   path.ready? / path.found? / path.partial? / path.points
  #   nav.walk(id, [10,0,4], speed: 3)     nav.walking?(id) / nav.stop(id)
  # Particles (PhysX GPU PBD; CPU ballistic fallback). Up to 8 systems / 65536 particles.
  #   physics.particle_system('water', capacity: 8000, radius: 0.04, color: [0.2,0.4,0.9], fluid: true, lifetime: 20)
  #   physics.emit_particles('water', position: [0,3,0], velocity: [0,0,0], count: 500, spread: 0.2)
  #   physics.clear_particles('water')
  # Presets fill the settings (any keyword given still wins): :blood / :paint / :mud are viscous fluids that leave stains where
  # they land, :water a thin fluid, :sparks / :dust small short-lived grains.
  #   physics.particle_system('blood', preset: :blood)      physics.splash('blood', position: p, direction: [0,1,0], speed: 3)
  #   physics.clear_stains
  PARTICLE_PRESETS={
    blood:{capacity:4096,radius:0.012,color:[0.36,0.015,0.02],roughness:0.12,fluid:true,lifetime:30,viscosity:3.0,cohesion:0.6,stains:true},
    paint:{capacity:4096,radius:0.012,color:[0.85,0.85,0.8],roughness:0.2,fluid:true,lifetime:30,viscosity:2.0,cohesion:0.5,stains:true},
    mud:{capacity:4096,radius:0.02,color:[0.2,0.14,0.08],roughness:0.6,fluid:true,lifetime:30,viscosity:6.0,cohesion:1.5,stains:true},
    water:{capacity:8192,radius:0.03,color:[0.7,0.8,0.85],roughness:0.04,fluid:true,lifetime:20,viscosity:0.01,cohesion:0.02},
    sparks:{capacity:1024,radius:0.008,color:[1.0,0.55,0.2],emissive:40,lifetime:1.2},
    dust:{capacity:2048,radius:0.02,color:[0.55,0.5,0.45],roughness:0.9,lifetime:4}
  }.freeze
  def particle_system(name,preset:nil,**options)
    raise "Particle preset must be #{PARTICLE_PRESETS.keys.map(&:inspect).join(' / ')}" unless preset.nil?||PARTICLE_PRESETS.key?(preset)
    unknown=options.keys-%i[capacity radius color emissive roughness metallic fluid lifetime viscosity cohesion stains];raise "Unknown particle setting: #{unknown.first}" unless unknown.empty?
    settings={capacity:4096,radius:0.05,color:[1,1,1],emissive:0,roughness:0.4,metallic:0,fluid:false,lifetime:5,viscosity:0.01,cohesion:0.01,stains:false}.merge(preset ? PARTICLE_PRESETS.fetch(preset) : {}).merge(options)
    particle_system_settings(name,**settings)
  end
  def splash(name,position:,direction:[0,1,0],speed:3,count:60,spread:0.3)
    vector(direction);raise 'Splash speed 0..100' unless speed.is_a?(Numeric)&&speed.finite?&&speed.between?(0,100)
    length=Math.sqrt(direction.sum { |v| v*v });raise 'Splash direction must not be zero' if length<1e-6
    emit_particles(name,position:position,velocity:direction.map { |v| v/length*speed },count:count,spread:spread)
  end
  def clear_stains;@commands << ['PARTICLE_STAINS_CLEAR','*'];end
  def particle_system_settings(name,capacity:,radius:,color:,emissive:,roughness:,metallic:,fluid:,lifetime:,viscosity:,cohesion:,stains:)
    name=particle_name(name);raise 'Particle stains must be true or false' unless stains==true||stains==false;raise 'Particle color must be three values 0..1' unless color.is_a?(Array)&&color.size==3&&color.all? { |v| v.is_a?(Numeric)&&v.between?(0,1) }
    raise 'Invalid particle system settings (capacity 16..65536, radius 0.005..1, emissive 0..1000, roughness/metallic 0..1, lifetime 0.05..600, viscosity/cohesion 0..10)' unless capacity.is_a?(Integer)&&capacity.between?(16,65536)&&[[radius,0.005,1],[emissive,0,1000],[roughness,0,1],[metallic,0,1],[lifetime,0.05,600],[viscosity,0,10],[cohesion,0,10]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) }
    @commands << ['PARTICLE_SYSTEM',name,capacity,radius,*color,emissive,roughness,metallic,fluid ? 1 : 0,lifetime,viscosity,cohesion,stains ? 1 : 0]
  end
  def emit_particles(name,position:,velocity:[0,0,0],count:1,spread:0.2)
    raise 'Particle count must be 1..65536 and spread 0..100' unless count.is_a?(Integer)&&count.between?(1,65536)&&spread.is_a?(Numeric)&&spread.finite?&&spread.between?(0,100)
    @commands << ['PARTICLE_EMIT',particle_name(name),*vector(position),*vector(velocity),count,spread]
  end
  def clear_particles(name);@commands << ['PARTICLE_CLEAR',particle_name(name)];end
  def particle_name(name);text=name.to_s;raise 'Particle system name must be 1..64 characters without tabs' unless text.size.between?(1,64)&&!text.match?(/[\t\r\n]/);text;end
end
class StudioInput
  KEYS={space:32,shift:16,ctrl:17,alt:18,enter:13,escape:27,tab:9,backspace:8,delete:46,insert:45,home:36,end:35,page_up:33,page_down:34,left:37,up:38,right:39,down:40,mouse_left:1,mouse_right:2,mouse_middle:4}.merge((1..12).to_h { |n| [:"f#{n}",111+n] }).freeze
  attr_reader :mouse_delta
  def initialize; @down=Array.new(256,false);@pressed=Array.new(256,false);@mouse_delta=[0,0];end
  def assign(fields);@mouse_delta=fields.shift(2).map { |v| Float(v) };256.times { |i| @down[i]=fields.shift=='1';@pressed[i]=fields.shift=='1' };end
  def code(key); return key if key.is_a?(Integer)&&key.between?(0,255);return KEYS.fetch(key) if key.is_a?(Symbol)&&KEYS.key?(key);text=key.to_s.upcase;raise "Unknown input key: #{key.inspect} (letters, digits or #{KEYS.keys.map(&:inspect).join(' ')})" unless text.size==1&&text.ord.between?(48,90);text.ord;end
  # While a UI text field has focus (ui.typing?), keyboard keys read as up for scripts; mouse buttons stay.
  attr_accessor :typing
  def down?(key);c=code(key);return false if @typing&&!MOUSE.include?(c);@down[c];end
  def pressed?(key);c=code(key);return false if @typing&&!MOUSE.include?(c);@pressed[c];end
  def raw_pressed?(key);@pressed[code(key)];end
  MOUSE=[1,2,4].freeze
  def axis(negative,positive);(down?(positive) ? 1.0 : 0.0)-(down?(negative) ? 1.0 : 0.0);end
  # Typed text this tick (UTF-8, IME-committed Hangul included; "\b" backspace, "\r" enter),
  # mouse wheel steps (+ away from the user) and the cursor on the 1280x720 UI canvas (nil outside).
  def text;@text||='';end
  # IME composition being typed (e.g. an unfinished Hangul syllable); '' when none.
  def composition;@composition||='';end
  def wheel;@wheel||=0.0;end
  def cursor;@cursor;end
  def text_assign(fields)
    @wheel=Float(fields[0]);x,y=Float(fields[1]),Float(fields[2]);@cursor=x>=0&&y>=0 ? [x,y] : nil
    @text=fields[3].nil?||fields[3]=='-' ? '' : [fields[3]].pack('H*').force_encoding('UTF-8').scrub('')
    @composition=fields[4].nil?||fields[4]=='-' ? '' : [fields[4]].pack('H*').force_encoding('UTF-8').scrub('')
  end
  # XInput pads 0..3: input.gamepad(0).down?(:a), .pressed?(:start), .left_stick => [x,y] (-1..1),
  # .left_trigger (0..1); input.rumble(0, low, high) with motor speeds 0..1 (0,0 stops).
  def commands;@commands||=[];end
  def gamepad(index=0);raise 'Gamepad index must be 0..3' unless index.is_a?(Integer)&&index.between?(0,3);(@pads||=Array.new(4) { StudioGamepad.new })[index];end
  def gamepad_assign(fields);gamepad(Integer(fields[0])).assign(fields.drop(1));end
  def rumble(index,low,high);gamepad(index);raise 'Rumble speeds must be 0..1' unless [low,high].all? { |v| v.is_a?(Numeric)&&v.finite?&&v.between?(0,1) };commands<<['RUMBLE',index,low,high];end
end
class StudioGamepad
  BUTTONS={dpad_up:0x0001,dpad_down:0x0002,dpad_left:0x0004,dpad_right:0x0008,start:0x0010,back:0x0020,left_thumb:0x0040,right_thumb:0x0080,left_shoulder:0x0100,right_shoulder:0x0200,a:0x1000,b:0x2000,x:0x4000,y:0x8000}.freeze
  attr_reader :left_stick, :right_stick, :left_trigger, :right_trigger
  def initialize;@connected=false;@buttons=0;@previous=0;@left_stick=[0.0,0.0];@right_stick=[0.0,0.0];@left_trigger=0.0;@right_trigger=0.0;end
  def assign(fields);@previous=@buttons;@connected=fields[0]=='1';@buttons=Integer(fields[1]);axes=fields[2,6].map { |v| Float(v) };@left_stick=axes[0,2];@right_stick=axes[2,2];@left_trigger,@right_trigger=axes[4,2];end
  def connected?;@connected;end
  def bit(button);BUTTONS.fetch(button) { raise "Unknown gamepad button: #{button}" };end
  def down?(button);@buttons&bit(button)!=0;end
  def pressed?(button);mask=bit(button);@buttons&mask!=0&&@previous&mask==0;end
end
# UDP networking (Docs/GameSystems.md): one host and up to 32 clients; the host relays.
#   net.host(7777, max_peers: 8)          net.connect('192.168.0.10', 7777)
#   net.send_message(peer, 'text', reliable: true)   net.broadcast('text', reliable: false)
#   net.poll.each { |kind, peer, data| ... }  # kind :connected / :disconnected / :message / :error
# Messages are strings up to 1200 bytes (binary safe). The host is peer 0; clients get 1, 2, ...
class StudioNet
  attr_reader :commands, :mode, :id, :port, :peers
  def initialize;@commands=[];@events=[];@mode=:none;@id=nil;@port=0;@peers=[];end
  def host(port=7777,max_peers:8,bind:'0.0.0.0');check_port(port,true);raise 'max_peers must be 1..32' unless max_peers.is_a?(Integer)&&max_peers.between?(1,32);raise 'bind must be an IPv4 address' unless bind.is_a?(String)&&bind.match?(/\A\d{1,3}(\.\d{1,3}){3}\z/);@commands<<['NET','host',port,max_peers,bind];end
  def connect(address,port=7777);raise 'Address must be a host name or IPv4 address' unless address.is_a?(String)&&address.size.between?(1,253)&&!address.match?(/[\s]/);check_port(port,false);@commands<<['NET','connect',address,port];end
  def send_message(peer,data,reliable:true);target=peer==:all ? 'all' : Integer(peer);raise 'Network peer must be :all or 0..4294967294' if target.is_a?(Integer)&&!target.between?(0,4294967294);bytes=data.to_s.b;raise 'Network messages are limited to 1200 bytes' if bytes.bytesize>1200;@commands<<['NET','send',target,reliable ? 1 : 0,bytes.unpack1('H*')];end
  def broadcast(data,reliable:true);send_message(:all,data,reliable:reliable);end
  def disconnect(peer);@commands<<['NET','disconnect',Integer(peer)];end
  def close;@commands<<['NET','close'];end
  def host?;@mode==:host;end
  def connected?;@mode==:host||@mode==:client;end
  def poll;events=@events;@events=[];events;end
  def state_assign(fields);@mode=%i[none host connecting client].fetch(Integer(fields[0]));@id=fields[1]=='' ? nil : Integer(fields[1]);@port=Integer(fields[2]);@peers=(fields[3]||'').split(',').map { |v| Integer(v) };end
  def event(fields);kind=fields[0].to_sym;raise 'Unknown network event' unless %i[connected disconnected message error].include?(kind);data=[fields[2]||''].pack('H*');@events<<(kind==:connected||kind==:disconnected ? [kind,Integer(fields[1])] : [kind,Integer(fields[1]),data.force_encoding('UTF-8')]);end
  private def check_port(port,allow_zero);raise 'Port must be 1..65535' unless port.is_a?(Integer)&&port.between?(allow_zero ? 0 : 1,65535);end
end
class StudioCamera
  attr_reader :commands, :yaw
  def initialize(entities);@entities=entities;@commands=[];@follow=nil;@orbit=nil;@yaw=0;end
  def vector(value);raise 'Camera needs three finite numbers' unless value.is_a?(Array)&&value.size==3&&value.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1_000_000 };value;end
  def look_at(eye,target);@follow=nil;@orbit=nil;@commands<<['CAMERA','look',*vector(eye),*vector(target)];end
  def follow(id,offset: [0,3,-6],target_offset: [0,0.5,0],collision:true,radius:0.2);raise "Camera radius must be 0.05..2" unless radius.is_a?(Numeric)&&radius.finite?&&radius.between?(0.05,2);@commands<<["CAMERA","collision",collision ? 1 : 0,radius,id];@entities.fetch(id);@orbit=nil;@eye=nil;@follow=[id,vector(offset).dup,vector(target_offset).dup];end
  # 2D scenes: half the view height in world units (zoom); 0 goes back to the camera object's Ortho size.
  def size=(value);raise 'Camera size must be 0 or 0.01..100000' unless value.is_a?(Numeric)&&value.finite?&&(value==0||value.between?(0.01,100000));@commands<<['CAMERA','size',value];end
  def fov=(value);raise 'Camera FOV must be 10..120' unless value.is_a?(Numeric)&&value.finite?&&value>=10&&value<=120;@commands<<['CAMERA','fov',value];end
  # Depth of field focus distance in metres for RT (needs graphics.rt.dof = true); 0 goes back to graphics.rt.focus_distance.
  def focus=(value);raise 'Camera focus must be 0 or 0.05..10000 m' unless value.is_a?(Numeric)&&value.finite?&&(value==0||value.between?(0.05,10000));@commands<<['CAMERA','focus',value];end
  # Shakes the script camera (look_at / follow / sequencer): amplitude in metres, fading out over duration seconds.
  def shake(amplitude=0.2,frequency:18,duration:0.5)
    raise 'Camera shake: amplitude 0..2 m, frequency 0.5..60 Hz, duration 0..30 s' unless [[amplitude,0,2],[frequency,0.5,60],[duration,0,30]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) }
    @commands<<['CAMERA','shake',amplitude,frequency,duration];self
  end
  def removed(id);release if @follow&&@follow[0]==id;end
  def release;@follow=nil;@orbit=nil;@commands<<['CAMERA','free'];end
  # Sequencer: hand the camera to a cutscene and give it back (free camera if none was set).
  def suspend;state=[@follow,@orbit,@eye];@follow=nil;@orbit=nil;state;end
  def resume(state);@follow,@orbit,@eye=state||[nil,nil,nil];@commands<<['CAMERA','free'] unless @follow;end
  def orbit(id,input:,distance:5,height:0.6,sensitivity:0.003,smoothing:12)
    raise 'Invalid orbit camera settings' unless [[distance,0.5,30],[height,-5,10],[sensitivity,0.0001,0.05],[smoothing,0.1,100]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) }
    follow(id);@orbit={input:input,distance:distance,height:height,sensitivity:sensitivity,smoothing:smoothing,pitch:0.2};@eye=nil
  end
  def update(dt=1.0/60)
    return unless @follow;id,offset,target=@follow;position=@entities.fetch(id).world_position
    if @orbit
      o=@orbit;dx,dy=o[:input].mouse_delta;@yaw+=dx*o[:sensitivity] if o[:input].down?(:mouse_right);o[:pitch]=(o[:pitch]+dy*o[:sensitivity]).clamp(-0.4,1.2) if o[:input].down?(:mouse_right)
      target=[0,o[:height],0];offset=[-Math.sin(@yaw)*Math.cos(o[:pitch])*o[:distance],o[:height]+Math.sin(o[:pitch])*o[:distance],-Math.cos(@yaw)*Math.cos(o[:pitch])*o[:distance]]
      desired=3.times.map { |i| position[i]+offset[i] };@eye||=desired;factor=1-Math.exp(-o[:smoothing]*dt);@eye=3.times.map { |i| @eye[i]+(desired[i]-@eye[i])*factor };eye=@eye
    else eye=3.times.map { |i| position[i]+offset[i] };end
    @commands<<['CAMERA','look',*eye,*3.times.map { |i| position[i]+target[i] }]
  end
end
# Basic rigid-body controller, world axes; GPU solver retains gravity and contacts.
class StudioCharacter
  def speed=(value);raise "Character speed must be 0.01..100" unless value.is_a?(Numeric)&&value.finite?&&value>0&&value<=100;@speed=value;end
  def initialize(id,physics,input,speed:,jump:,radius:0.35,height:1.8,step:0.3,slope:50);raise 'Invalid character speed / jump' unless [speed,jump].all? { |v| v.is_a?(Numeric)&&v.finite?&&v>0&&v<=100 };@id=id;@physics=physics;@input=input;@speed=speed;@jump=jump;@radius=radius;@height=height;@step=step;@slope=slope;@velocity=[0,0];@coyote=0;@buffer=0;@dodge=0;@camera=nil;end
  attr_reader :heading, :moving
  def camera_relative(camera);@camera=camera;self;end
  # Crouch: the capsule shrinks to height (feet stay put) and speed drops; standing up waits until nothing is overhead.
  def crouch(on=true,height:1.0,speed:0.5);raise 'Crouch height must be 0.3..3 m and speed 0..1' unless height.is_a?(Numeric)&&height.finite?&&height.between?(0.3,3)&&speed.is_a?(Numeric)&&speed.between?(0,1);@crouch_height=height;@crouch_speed=speed;on ? (@crouched||(@physics.capsule(@id,radius:@radius,height:height,step:@step,slope:@slope);@crouched=true)) : (@stand_wanted=true if @crouched);self;end
  def crouched?;@crouched==true;end
  def dodge(direction:nil,speed:10,duration:0.18)
    raise 'Invalid dodge tuning' unless [speed,duration].all? { |v| v.is_a?(Numeric)&&v.finite? }&&speed.between?(1,30)&&duration.between?(0.05,0.6)
    return false if @dodge>0;@dodge=duration;@dodge_direction=direction||[Math.sin(@heading||0),Math.cos(@heading||0)];raise 'Dodge needs a nonzero XZ direction' unless @dodge_direction.size==2&&@dodge_direction.all? { |v| v.is_a?(Numeric)&&v.finite? }&&(length=Math.sqrt(@dodge_direction.sum { |v| v*v }))>0;@dodge_direction=@dodge_direction.map { |v| v/length*speed };true
  end
  def update(dt=nil)
    dt=1.0/60 unless dt;raise 'Invalid controller delta time' unless dt.is_a?(Numeric)&&dt.finite?&&dt.between?(0,0.25)
    if @stand_wanted&&@crouched&&!@stand_query;e=@physics.entities[@id];p=e&&e.world_position;if p;head=[p[0],p[1]+@height-@crouch_height*0.5,p[2]];@stand_query=@physics.overlap(head,@radius*0.9,ignore:@id);else;@stand_wanted=false;end;end
    if @stand_query&&@stand_query.ready?;if @stand_query.ids.empty?;@physics.capsule(@id,radius:@radius,height:@height,step:@step,slope:@slope);@crouched=false;@stand_wanted=false;end;@stand_query=nil;end
    x=@input.axis(:a,:d);z=@input.axis(:s,:w);length=Math.sqrt(x*x+z*z);if length>1;x/=length;z/=length;end
    if @crouched;x*=@crouch_speed;z*=@crouch_speed;end
    if @camera;yaw=@camera.yaw;x,z=x*Math.cos(yaw)+z*Math.sin(yaw),z*Math.cos(yaw)-x*Math.sin(yaw);end
    @moving=length>0;@heading=Math.atan2(x,z) if @moving
    @coyote=@physics.grounded?(@id) ? 0.1 : [0,@coyote-dt].max;@buffer=@input.pressed?(:space) ? 0.12 : [0,@buffer-dt].max
    if @buffer>0&&@coyote>0;@physics.jump(@id,[0,@jump,0]);@buffer=0;@coyote=0;end
    factor=1-Math.exp(-(@moving ? 18 : 24)*dt);@velocity[0]+=(x*@speed-@velocity[0])*factor;@velocity[1]+=(z*@speed-@velocity[1])*factor
    @dodge=[0,@dodge-dt].max;vx,vz=@dodge>0 ? @dodge_direction : @velocity;@physics.move(@id,[vx,0,vz])
  end
end
class StudioSpawn
  attr_accessor :id
  def ready?; !@id.nil?;end
end
# 2D scenes: sprite nodes at run time (frames, animation, flipping, fading, draw order). Ids are object ids or entities.
class StudioSprite
  def initialize(commands);@commands=commands;end
  def node(id);id=id.id if id.respond_to?(:id);raise 'Sprite needs an object id' unless id.is_a?(Integer)&&id>0;id;end
  # Shows frame n (0-based, row-major from the top left of the sheet) and stops any animation.
  def frame(id,n);raise 'Sprite frame must be an Integer 0..1048575' unless n.is_a?(Integer)&&n.between?(0,1048575);@commands<<['SPRITE','frame',node(id),n];self;end
  # Plays count frames from first at fps from the start; loop: false holds the last frame.
  def play(id,first: 0,count:,fps: 12,loop: true)
    raise 'Sprite play: first 0..1048575, count >= 1, fps 0..240' unless first.is_a?(Integer)&&first.between?(0,1048575)&&count.is_a?(Integer)&&count.between?(1,1048575)&&fps.is_a?(Numeric)&&fps.finite?&&fps>0&&fps<=240
    @commands<<['SPRITE','play',node(id),first,count,fps,loop ? 1 : 0];self
  end
  # Stops the animation on the frame it shows.
  def stop(id);@commands<<['SPRITE','stop',node(id)];self;end
  # Mirrors the image (nil leaves that axis as it is).
  def flip(id,x: nil,y: nil);flags=[x,y].map { |v| v.nil? ? -1 : (v ? 1 : 0) };@commands<<['SPRITE','flip',node(id),*flags];self;end
  def alpha(id,value);raise 'Sprite alpha must be 0..1' unless value.is_a?(Numeric)&&value.finite?&&value.between?(0,1);@commands<<['SPRITE','alpha',node(id),value];self;end
  # Draw order: a higher layer (-1000..1000), then a higher order, is drawn on top.
  def layer(id,layer,order=0);raise 'Sprite layer must be -1000..1000 and order -1000000..1000000' unless layer.is_a?(Integer)&&layer.between?(-1000,1000)&&order.is_a?(Integer)&&order.between?(-1_000_000,1_000_000);@commands<<['SPRITE','layer',node(id),layer,order];self;end
end
# 2D scenes: tilemap cells at run time (tile -1 = empty). Solid tiles of a tilemap with a Static body collide.
class StudioTilemap
  def initialize(commands);@commands=commands;end
  def set(id,column,row,tile)
    id=id.id if id.respond_to?(:id)
    raise 'Tilemap set needs an object id, column and row >= 0 and a tile -1..1048575' unless id.is_a?(Integer)&&id>0&&[column,row].all? { |v| v.is_a?(Integer)&&v>=0 }&&tile.is_a?(Integer)&&tile.between?(-1,1048575)
    @commands<<['TILE',id,column,row,tile];self
  end
  # The cell under a world point for a tilemap at origin (its top-left corner) with tiles of size [w, h].
  def cell(point,origin: [0,0],size: [1,1]);[((point[0]-origin[0])/size[0].to_f).floor,((origin[1]-point[1])/size[1].to_f).floor];end
end
class StudioScene
  attr_accessor :current
  attr_reader :commands
  def initialize;@commands=[];@next=0;@pending={};end
  def sprite;@sprite||=StudioSprite.new(@commands);end
  def tilemap;@tilemap||=StudioTilemap.new(@commands);end
  def load(name);@commands<<['SCENE',name];end
  # Light objects at run time: intensity (and colour via the object's entity.color). The editor value comes back on Stop.
  def light(id,intensity:);raise 'Light intensity must be 0..100000' unless intensity.is_a?(Numeric)&&intensity.finite?&&intensity.between?(0,100000);raise 'Light needs an object id' unless id.is_a?(Integer)&&id>0;@commands<<['LIGHT',id,intensity];self;end
  # A point light that fades out (explosions, muzzle flashes): colour 0..1, intensity, range in metres, duration in seconds.
  def flash(position,color:[1,0.8,0.6],intensity:200,range:8,duration:0.3)
    raise 'Flash needs finite XYZ' unless position.is_a?(Array)&&position.size==3&&position.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1_000_000 }
    raise 'Flash: colour 0..1, intensity 0..100000, range 0.1..1000 m, duration 0.01..30 s' unless color.is_a?(Array)&&color.size==3&&color.all? { |v| v.is_a?(Numeric)&&v.between?(0,1) }&&[[intensity,0,100000],[range,0.1,1000],[duration,0.01,30]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) }
    @commands<<['FLASH',*position,*color,intensity,range,duration];self
  end
  # from: id gives the spawned bodies that object's rotation and current motion (breakables use it for their pieces).
  def spawn(prefab,position: [0,0,0],from: nil);raise 'Spawn requires finite XYZ' unless position.size==3&&position.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1_000_000 };raise 'Spawn from: needs an object id' unless from.nil?||(from.is_a?(Integer)&&from>0);@next+=1;handle=StudioSpawn.new;@pending[@next]=handle;@commands<<['SPAWN',@next,prefab,*position,*(from ? [from] : [])];handle;end
  def resolve(token,id);handle=@pending.delete(token);handle.id=id if handle;end
  def destroy(id);id=id.id if id.is_a?(StudioSpawn);raise 'Spawn is not ready' unless id;@commands<<['DESTROY',id];end
  # Runtime fracture: splits model node id into pieces (2..64) dynamic convex bodies under a new group (a StudioSpawn; the node is removed).
  def fracture(id,pieces=8,seed:0);raise 'Fracture pieces must be 2..64' unless pieces.is_a?(Integer)&&pieces.between?(2,64);raise 'Fracture seed must be an Integer 0..2^31' unless seed.is_a?(Integer)&&seed.between?(0,2**31);@next+=1;handle=StudioSpawn.new;@pending[@next]=handle;@commands<<['FRACTURE',@next,id,pieces,seed];handle;end
end
class StudioDebug
  attr_reader :values
  def initialize;@values={};end
  def watch(name,value);raise 'Watch limit is 128' if @values.size>=128&&!@values.key?(name);@values[name.to_s[0,128]]=value.inspect[0,1024];end
end
class StudioSkeletal
  attr_reader :commands
  def initialize(entities,audio=nil);@entities=entities;@audio=audio;@commands=[];@tracks={};@trees={};@blink={};@lip_audio={};@visemes={};@recoveries={};@ragdolls={};end
  def play(id,clip,loop:true,speed:1,fade:0.15)
    @entities.fetch(id);raise 'Invalid skeletal clip / speed / fade' unless clip.is_a?(String)&&clip.size<=128&&!clip.match?(/[\t\r\n]/)&&[speed,fade].all? { |v| v.is_a?(Numeric)&&v.finite? }&&speed.between?(0.01,16)&&fade.between?(0,30)
    if @tracks[id];if @tracks[id][:clip]==clip;@tracks[id][:time]=0;else @tracks.delete(id);end;end
    @commands<<['SKELETAL',id,clip,loop ? 1 : 0,speed,fade]
  end
  # type :toon (anime, Raster): shade 0..1 = how bright the shadowed side stays, softness 0..1 = ramp edge, rim 0..1, outline 0..0.02 m,
  # face: true = anime face (no cast shadows; the shadow edge sweeps across the face with the light around the head bone),
  # hair: true = toon angel-ring highlight along the hair strands. type :sheer (stockings): denier 5..200, skin: [r,g,b] 0..1 under it.
  # Any type: wet 0..1 (darker, glossier; Raster and RT), detail :weave (fabric) / :pores (skin) procedural micro normal, detail_scale repeats per UV unit, detail_strength 0..1 (Raster).
  def material(id,name="*",type: :skin,scatter:0.5,wetness:0.4,anisotropy:0.8,shade:nil,softness:nil,rim:nil,outline:0,face:false,face_sdf:nil,hair:false,denier:20,skin:[0.85,0.62,0.52],wet:0,detail:nil,detail_scale:300,detail_strength:0.3,detail_map:nil,detail_map_scale:8,detail_map_strength:0.5,wrinkle_map:nil,wrinkle_morph:nil,wrinkle:1);@entities.fetch(id);kind={generic:0,skin:1,eye:2,hair:3,toon:4,sheer:5}.fetch(type);if kind==4;scatter=shade||0.55;wetness=softness||0.06;anisotropy=rim||0.25;end;if kind==5;raise "denier must be 5..200" unless denier.is_a?(Numeric)&&denier.finite?&&denier.between?(5,200);scatter=1-Math.exp(-denier/25.0);end;raise "Invalid material parameters" unless name.is_a?(String)&&!name.empty?&&!name.match?(/[\t\n\r]/)&&[scatter,wetness,anisotropy,wet,detail_strength].all? { |v| v.is_a?(Numeric)&&v.finite?&&v.between?(0,1) };raise "Toon outline must be 0..0.02 m" unless outline.is_a?(Numeric)&&outline.finite?&&outline.between?(0,0.02);raise "face / hair must be true or false" unless [face,hair].all? { |v| v==true||v==false };raise "face_sdf must be nil or a project Assets path (String) and needs face: true" unless face_sdf.nil?||(face_sdf.is_a?(String)&&!face_sdf.empty?&&face_sdf.size<=1024&&!face_sdf.match?(/[\t\r\n]/)&&face);raise "skin must be [r, g, b] 0..1" unless skin.is_a?(Array)&&skin.size==3&&skin.all? { |c| c.is_a?(Numeric)&&c.finite?&&c.between?(0,1) };raise "detail must be nil, :weave or :pores" unless [nil,:weave,:pores].include?(detail);raise "detail_scale must be 1..10000 repeats per UV unit" unless detail_scale.is_a?(Numeric)&&detail_scale.finite?&&detail_scale.between?(1,10000);extras=[];extras<<"outline=#{outline}" if outline>0;extras<<"face=1" if face;extras<<"face_sdf=#{face_sdf}" if face_sdf;asset=->(v,what) { raise "#{what} must be nil or a project Assets path (String)" unless v.nil?||(v.is_a?(String)&&!v.empty?&&v.size<=1024&&!v.match?(/[\t\r\n]/)) };asset.(detail_map,"detail_map");asset.(wrinkle_map,"wrinkle_map");raise "detail_map_scale must be 0.01..10000, detail_map_strength / wrinkle 0..1" unless detail_map_scale.is_a?(Numeric)&&detail_map_scale.finite?&&detail_map_scale.between?(0.01,10000)&&[detail_map_strength,wrinkle].all? { |v| v.is_a?(Numeric)&&v.finite?&&v.between?(0,1) };raise "wrinkle_morph must be nil or a morph name" unless wrinkle_morph.nil?||(wrinkle_morph.is_a?(String)&&!wrinkle_morph.empty?&&wrinkle_morph.size<=256&&!wrinkle_morph.match?(/[\t\r\n]/));extras.push("detail_map=#{detail_map}","detail_map_scale=#{detail_map_scale}","detail_map_strength=#{detail_map_strength}") if detail_map;if wrinkle_map;extras.push("wrinkle_map=#{wrinkle_map}","wrinkle=#{wrinkle}");extras<<"wrinkle_morph=#{wrinkle_morph}" if wrinkle_morph;end;extras<<"hair=1" if hair;extras<<"skin=#{skin.join(',')}" if kind==5;extras<<"wet=#{wet}" if wet>0;extras.push("detail=#{detail==:weave ? 1 : 2}","detail_scale=#{detail_scale}","detail_strength=#{detail_strength}") if detail;@commands<<["CHAR_MATERIAL",id,name,kind,scatter,wetness,anisotropy,*extras];end
  def morph(id,name,value);@entities.fetch(id);raise "Morph requires a name and finite -2..2 weight" unless name.is_a?(String)&&!name.empty?&&!name.match?(/[\t\r\n]/)&&value.is_a?(Numeric)&&value.finite?&&value.between?(-2,2);@commands<<["MORPH",id,name,value];end
  def removed(id);@tracks.delete(id);@trees.delete(id);@blink.delete(id);@lip_audio.delete(id);@visemes.delete(id);@recoveries.delete(id);@ragdolls.delete(id);@hits&.delete(id);end
  def name!(name);raise 'Expected nonempty bone / chain name' unless name.is_a?(String)&&!name.empty?&&name.size<=128&&!name.match?(/[\t\r\n]/);name;end
  def root_motion(id,bone=nil);@entities.fetch(id);@commands<<['ROOT_MOTION',id,bone ? name!(bone) : ''];end
  # Active ragdoll: drive 0..1 = joint motors toward the playing animation (0 = limp), follow 0..1 = pull toward the animated pose
  # (stays standing while pushed). bones: only these bones and their children go physical (partial; the rest animates).
  def ragdoll(id,enabled:true,mass:70,drive:0,follow:0,bones:nil);@entities.fetch(id);raise 'Ragdoll mass must be 1..500' unless mass.is_a?(Numeric)&&mass.finite?&&mass.between?(1,500);raise 'Ragdoll drive / follow must be 0..1' unless [drive,follow].all? { |v| v.is_a?(Numeric)&&v.finite?&&v.between?(0,1) };list=(bones||[]).map(&:to_s);list.each { |b| name!(b) };raise 'At most 64 ragdoll bones' if list.size>64;@ragdolls[id]=true if enabled&&list.empty?;@commands<<['RAGDOLL',id,enabled ? 1 : 0,mass,drive,follow,list.size,*list];end
  # Hit reaction: the struck limb (bone and its children) goes physical with motors back to the animation, takes the impulse
  # and settles; after seconds it animates again. The character keeps walking on its capsule.
  # Several hits at once (head, then an arm) keep every struck limb physical until its own time runs out.
  def hit(id,bone,impulse,limb:nil,seconds:0.6,drive:0.5);h=((@hits||={})[id]||={limbs:{},drive:drive});h[:drive]=drive;h[:limbs][(limb||bone).to_s]=[h[:limbs].fetch((limb||bone).to_s,0),seconds.to_f].max;ragdoll(id,mass:70,drive:drive,follow:0.2,bones:h[:limbs].keys);bone_impulse(id,bone,impulse);self;end
  def hit_tick(dt);(@hits||={}).keys.each { |id| h=@hits[id];before=h[:limbs].size;h[:limbs].each_key { |b| h[:limbs][b]-=dt };h[:limbs].delete_if { |_,t| t<=0 };if h[:limbs].empty?;@hits.delete(id);ragdoll(id,enabled:false);elsif h[:limbs].size<before;ragdoll(id,mass:70,drive:h[:drive],follow:0.2,bones:h[:limbs].keys);end };end
  def joint_limit(id,bone,twist:[-0.6,0.6],swing:[0.8,0.8])
    @entities.fetch(id);name!(bone);raise 'Invalid joint limits (radians)' unless twist.is_a?(Array)&&swing.is_a?(Array)&&twist.size==2&&swing.size==2&&twist.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.between?(-3.13,3.13) }&&twist[0]<twist[1]&&swing.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.between?(0.01,3.13) };@commands<<['JOINT_LIMIT',id,bone,*twist,*swing]
  end
  def bone_impulse(id,bone,value)
    @entities.fetch(id);name!(bone);raise 'Invalid bone impulse' unless value.is_a?(Array)&&value.size==3&&value.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=1000 };@commands<<['BONE_IMPULSE',id,bone,*value]
  end
  def ragdoll_states(fields);fields.each_slice(2) { |id,active| @ragdolls[Integer(id)]=active=='1' };end
  def ragdoll_active?(id);@ragdolls.fetch(id,false);end
  def knockdown(id,seconds:2,clip:'Idle',mass:70)
    raise 'Invalid knockdown duration' unless seconds.is_a?(Numeric)&&seconds.finite?&&seconds.between?(0.1,60);name!(clip);ragdoll(id,mass:mass);@recoveries[id]={time:seconds,clip:clip,fade:0.6,requested:false}
  end
  def recover(id,clip:'Idle',fade:0.6)
    play(id,clip,loop:false,fade:fade);ragdoll(id,enabled:false);@recoveries[id]={time:0,clip:clip,fade:fade,requested:true}
  end
  def secondary(id,name,bones:,stiffness:15,damping:5,radius:0.035)
    @entities.fetch(id);name!(name);raise 'Secondary chain needs 2..32 bones' unless bones.is_a?(Array)&&bones.size.between?(2,32);bones.each { |bone| name!(bone) };raise 'Invalid secondary parameters' unless [[stiffness,0,500],[damping,0,100],[radius,0.005,0.3]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) };@commands<<['SECONDARY',id,name,stiffness,damping,radius,bones.size,*bones]
  end
  def remove_secondary(id,name);@commands<<['SECONDARY_REMOVE',id,name!(name)];end
  def ik(id,name,root:,middle:,tip:,target:[0,0,0],pole:[0,0,1],weight:1,ground:false,plant:true,sole:0.04,reach:0.6)
    @entities.fetch(id);[name,root,middle,tip].each { |v| name!(v) };raise 'Invalid IK target / pole' unless [target,pole].all? { |a| a.is_a?(Array)&&a.size==3&&a.all? { |v| v.is_a?(Numeric)&&v.finite?&&v.abs<=100000 } };raise 'Invalid IK tuning' unless [[weight,0,1],[sole,0,0.5],[reach,0.05,2]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) };@commands<<['CHAR_IK',id,name,root,middle,tip,*target,*pole,weight,ground ? 1 : 0,plant ? 1 : 0,sole,reach]
  end
  def remove_ik(id,name);@commands<<['IK_REMOVE',id,name!(name)];end
  def blend(id,clip,weight,mask:nil)
    @entities.fetch(id);name!(clip);raise 'Blend weight must be 0..1' unless weight.is_a?(Numeric)&&weight.finite?&&weight.between?(0,1);name!(mask) if mask;@commands<<['SKELETAL_BLEND',id,clip,weight,mask||'']
  end
  def blink(id,morph:'Blink',interval:4,duration:0.16);@entities.fetch(id);name!(morph);raise 'Invalid blink timing' unless interval.is_a?(Numeric)&&interval.finite?&&interval.between?(0.5,30)&&duration.is_a?(Numeric)&&duration.finite?&&duration.between?(0.06,0.5);@blink[id]={name:morph,time:0,interval:interval,duration:duration,next:interval};end
  def lips(id,weight,morph:'MouthOpen');morph(id,morph,weight);end
  def lips_from_audio(id,voice,morph:'MouthOpen',gain:3,attack:0.03,release:0.1)
    @entities.fetch(id);name!(morph);raise 'Audio lips require audio and finite tuning' unless @audio&&[[gain,0.1,20],[attack,0.005,1],[release,0.005,2]].all? { |v,lo,hi| v.is_a?(Numeric)&&v.finite?&&v.between?(lo,hi) };@lip_audio[id]={voice:voice,morph:morph,gain:gain,attack:attack,release:release,value:0}
  end
  def visemes(id,voice,cues:)
    @entities.fetch(id);raise 'Visemes need 1..10000 timed morph maps and audio' unless @audio&&cues.is_a?(Array)&&cues.size.between?(1,10000);previous=-1;cues.each { |time,weights| raise 'Invalid viseme cue' unless time.is_a?(Numeric)&&time.finite?&&time>=0&&time>previous&&weights.is_a?(Hash)&&weights.size<=12;previous=time;weights.each { |key,value| name!(key);raise 'Invalid viseme weight' unless value.is_a?(Numeric)&&value.finite?&&value.between?(-2,2) } };@visemes[id]={voice:voice,cues:cues,names:cues.flat_map { |cue| cue[1].keys }.uniq}
  end
  def stop_blink(id);@blink.delete(id);end
  def events(id,clip,duration:,markers:,loop:true,speed:1,&block)
    raise 'Events need a callback, positive duration and valid markers' unless block&&duration.is_a?(Numeric)&&duration.finite?&&duration>0&&speed.is_a?(Numeric)&&speed.finite?&&speed>0&&markers.is_a?(Array)&&markers.size<=128
    markers.each { |m| raise 'Invalid event marker' unless m.is_a?(Array)&&m.size==2&&m[0].is_a?(Numeric)&&m[0].finite?&&m[0].between?(0,duration)&&m[1].is_a?(String) }
    @tracks[id]={clip:clip,duration:duration,markers:markers.sort_by(&:first),loop:loop,speed:speed,time:0,callback:block}
  end
  def tree(id,samples:,value:,fade:0.15)
    raise 'A 1D blend tree needs sorted numeric thresholds / clip names' unless samples.is_a?(Array)&&samples.size.between?(2,16)&&samples.all? { |pair| pair.is_a?(Array)&&pair.size==2&&pair[0].is_a?(Numeric)&&pair[0].finite?&&pair[1].is_a?(String) }&&samples.each_cons(2).all? { |a,b| a[0]<b[0] }&&value.is_a?(Numeric)&&value.finite?
    lower=samples.each_cons(2).find { |a,b| value<=b[0] }||samples.last(2);a,b=lower;weight=((value-a[0])/(b[0]-a[0])).clamp(0,1);play(id,a[1],fade:fade) if @trees[id]!=a[1];@trees[id]=a[1];blend(id,b[1],weight)
  end
  def update(dt)
    hit_tick(dt)
    @recoveries.keys.each do |id|
      recovery=@recoveries[id];recovery[:time]-=dt;next if recovery[:time]>0
      if recovery[:requested]&&!ragdoll_active?(id);@recoveries.delete(id)
      else play(id,recovery[:clip],loop:false,fade:recovery[:fade]) unless recovery[:requested];recovery[:requested]=true;ragdoll(id,enabled:false);end
    end
    @lip_audio.each do |id,lip|
      target=@audio.playing?(lip[:voice]) ? (@audio.level(lip[:voice])*lip[:gain]).clamp(0,1) : 0;rate=target>lip[:value] ? lip[:attack] : lip[:release];lip[:value]+=(target-lip[:value])*(1-Math.exp(-dt/rate));morph(id,lip[:morph],lip[:value])
    end
    @visemes.each do |id,track|
      time=@audio.seconds(track[:voice]);cues=track[:cues];upper=cues.index { |cue| cue[0]>time };before=upper ? upper==0 ? [0,{}] : cues[upper-1] : cues[-1];after=upper ? cues[upper] : before;factor=after[0]>before[0] ? ((time-before[0])/(after[0]-before[0])).clamp(0,1) : 0
      track[:names].each { |key| value=@audio.playing?(track[:voice]) ? before[1].fetch(key,0)*(1-factor)+after[1].fetch(key,0)*factor : 0;morph(id,key,value) }
    end
    @tracks.each do |id,track|
      old=track[:time];current=old+dt*track[:speed];duration=track[:duration];current=[current,duration].min unless track[:loop]
      (old/duration).floor.upto((current/duration).floor) { |cycle| track[:markers].each { |at,name| absolute=cycle*duration+at;track[:callback].call(name,id) if absolute>old&&absolute<=current&&(track[:loop]||cycle==0) } };track[:time]=current
    end
    @blink.each do |id,blink|
      blink[:time]+=dt;time=blink[:time];value=0
      if time>=blink[:next];phase=(time-blink[:next])/blink[:duration];if phase>=1;blink[:next]=time+blink[:interval]*(0.8+rand*0.4);else value=Math.sin(phase*Math::PI)**2;end;end
      morph(id,blink[:name],value) if @entities.key?(id)
    end
  end
  def stop(id,fade:0.15);@tracks.delete(id);@trees.delete(id);play(id,'',fade:fade);end
end
class StudioMotionMachine
  attr_reader :state
  def initialize(skeletal,id,states:,initial:)
    @skeletal=skeletal;@id=id;@states=states;@transitions=[];@state=nil;change(initial)
  end
  def transition(from,to,&condition);raise 'Transition needs a condition and valid states' unless condition&&@states.key?(from)&&@states.key?(to);@transitions<<[from,to,condition];self;end
  def change(name);settings=@states.fetch(name);@state=name;@skeletal.play(@id,settings.fetch(:clip),loop:settings.fetch(:loop,true),speed:settings.fetch(:speed,1),fade:settings.fetch(:fade,0.15));end
  def update;@transitions.each { |from,to,condition| if from==@state&&condition.call;change(to);break;end };end
end
# Script conveniences (Docs/ScriptGuide.md). Positions are [x, y, z] arrays, and Array#+ joins
# arrays instead of adding them, so vector math goes through these. A script's own method of the
# same name takes priority, so existing projects keep working.
module StudioScriptHelpers
  def add(a,b);a.zip(b).map { |x,y| x+y };end
  def sub(a,b);a.zip(b).map { |x,y| x-y };end
  def mul(a,scale);a.map { |x| x*scale };end
  def length(a);Math.sqrt(a.sum { |x| x*x });end
  def distance(a,b);length(sub(a,b));end
  def normalize(a);size=length(a);size<1e-6 ? a.map { 0.0 } : mul(a,1.0/size);end
  def direction(from,to);normalize(sub(to,from));end
  def lerp(a,b,t);a.is_a?(Array) ? a.zip(b).map { |x,y| x+(y-x)*t } : a+(b-a)*t;end
  # Moves at most step toward target, without overshooting (numbers or [x, y, z]).
  def move_towards(current,target,step)
    return current+(target-current).clamp(-step,step) unless current.is_a?(Array)
    gap=distance(current,target);gap<=step ? target.dup : lerp(current,target,step/gap)
  end
  def radians(degrees);degrees*Math::PI/180;end
  def degrees(radians);radians*180/Math::PI;end
  # Scene objects by the name shown in the editor: find is the first match or nil.
  def find(name);physics.entities.each_value { |e| return e if e.name==name };nil;end
  def find_all(name);physics.entities.values.select { |e| e.name==name };end
  def entity_by_id(id);physics.entities[id];end
end
class StudioBehaviour
  include StudioScriptHelpers
  attr_reader :entity, :graphics, :physics, :input, :camera, :scene, :debug, :state, :audio, :ui, :animation, :skeletal, :gameplay, :net, :sequencer, :fx
  def initialize(entity,graphics=nil,physics=nil,input=nil,camera=nil,scene=nil,debug=nil,state=nil,audio=nil,ui=nil,animation=nil,skeletal=nil,gameplay=nil,net=nil,sequencer=nil,fx=nil); @net=net;@sequencer=sequencer;@fx=fx;@gameplay=gameplay;@entity=entity; @graphics=graphics; @physics=physics;@input=input;@camera=camera;@scene=scene;@debug=debug;@state=state;@audio=audio;@ui=ui;@animation=animation;@skeletal=skeletal; end
  def nav;physics&.nav;end
  def sprite;scene&.sprite;end
  def tilemap;scene&.tilemap;end
  def fluid;physics&.fluid;end
  def cloth;physics&.cloth;end
  def character(speed: 4,jump: 5,radius:0.35,height:1.8,step:0.3,slope:50);physics.body(entity.id,type: :dynamic,mass:80,friction:0,restitution:0) if entity;physics.capsule(entity.id,radius:radius,height:height,step:step,slope:slope) if entity;raise 'Character script needs an entity' unless entity;StudioCharacter.new(entity.id,physics,input,speed: speed,jump: jump,radius: radius,height: height,step: step,slope: slope);end
  # Inspector value: `param :speed, 5.0, 0..20` at the top of an object script shows Speed in the editor Inspector
  # and sets @speed to the value typed there (or the default). The type follows the default: Integer, Float,
  # true / false or String. A range clamps numbers and gives the Inspector its limits. Hot reload keeps the
  # current @speed. Returns the value.
  def param(name,default,range=nil)
    name=name.to_s;raise ArgumentError,"param name must be a lowercase word like :speed, got #{name.inspect}" unless name.match?(/\A[a-z_]\w*\z/)
    variable="@#{name}";return instance_variable_get(variable) if instance_variable_defined?(variable)
    raw=(@__params||{})[name];value=raw.nil? ? default : StudioBehaviour.param_value(raw,default)
    value=value.clamp(range.begin,range.end) if range.is_a?(Range)&&value.is_a?(Numeric)&&range.begin&&range.end
    instance_variable_set(variable,value)
  end
  def self.param_value(raw,default)
    case default
    when Integer then Integer(raw,10) rescue Float(raw).round
    when Float then Float(raw)
    when true,false then raw=='true'
    when Symbol then raw.to_sym
    else raw
    end
  rescue ArgumentError,TypeError
    default
  end
  def self.params(hex)=hex.to_s.empty? ? {} : [hex].pack('H*').force_encoding('UTF-8').scrub('').split("\n").filter_map { |line| line.split('=',2) if line.include?('=') }.to_h
  def configure_graphics; end
  def start; end
  def update(dt); end
  def on_collision(*ids); end
  def on_collision_end(*ids); end
  def on_trigger_enter(*ids); end
  def on_trigger_exit(*ids); end
  def on_joint_break(*handles); end
  # sequencer s.signal(t, 'name'): every script's on_cue('name') runs at that time.
  def on_cue(name); end
  def on_break(*args); end
end
# Script errors in plain words: the message, the project-script line that raised it (clicking the issue opens it in
# VS Code), a hint for the common beginner mistakes and Ruby's spelling suggestion (did_you_mean corrections).
module StudioErrorText
  ENGINE=__dir__ ? File.expand_path(__dir__).tr('\\','/').downcase : "\0" # nil when tests eval this without a file
  def self.project_line(error)
    (error.backtrace_locations||[]).find do |location|
      path=(location.absolute_path||location.path).to_s
      path.end_with?('.rb')&&!File.expand_path(path).tr('\\','/').downcase.start_with?(ENGINE+'/')
    end
  end
  def self.hint(error)
    message=error.message.to_s;name=error.respond_to?(:name) ? error.name : nil
    case error
    when NoMethodError
      if message.include?('for nil')
        "Hint: the value before .#{name} is nil (empty). Usually find('Name') found no object (check the name in the Hierarchy), a variable was not set yet (set @variables in start), or an @variable name is misspelled."
      else
        "Hint: '#{name}' is not a method of this object. Check the spelling; in VS Code, Ctrl+Space lists the Engine999 API."
      end
    when NameError
      if message.start_with?('uninitialized constant')
        "Hint: #{name} is not defined. Class and constant names start with a capital letter and must be spelled exactly."
      else
        "Hint: '#{name}' is unknown here. A local variable lives only inside its method; keep values between start and update in @variables (for example @speed)."
      end
    when ArgumentError
      "Hint: the method got a different number of values than it takes. Hover the method in VS Code to see its parameters." if message.start_with?('wrong number of arguments')
    when TypeError
      if message.start_with?('nil ')
        "Hint: a calculation got nil instead of a number. Check that every variable used on this line has a value."
      elsif message.start_with?('no implicit conversion')
        "Hint: mixed value types, for example text + number. Use \"Score: \#{score}\" or .to_s / .to_f."
      end
    when ZeroDivisionError
      "Hint: divided by zero. Check the divisor first (if count > 0) or use floats (1.0 / x)."
    when KeyError
      "Hint: the Hash has no such key. Use hash[key] (nil when missing) or hash.fetch(key, default)."
    when SyntaxError
      "Hint: usually a missing or extra 'end', or an unclosed ( [ { or quote. The real mistake can be a few lines above the marked one."
    end
  end
  def self.describe(error)
    message=error.message.to_s;message=message.lines.first.to_s.chomp unless error.is_a?(SyntaxError)
    text=["#{error.class}: #{message}"]
    if (where=project_line(error));text<<"at #{where.absolute_path||where.path}:#{where.lineno}#{where.label ? " in #{where.label}" : ''}";end
    corrections=error.respond_to?(:corrections) ? (error.corrections rescue []) : []
    # A bare name that matches an instance variable (speed used for @speed): suggest the @ form.
    if error.instance_of?(NameError)&&error.name&&(corrections.nil?||corrections.empty?)
      begin
        names=error.receiver.instance_variables.map(&:to_s)
        corrections=defined?(DidYouMean::SpellChecker) ? DidYouMean::SpellChecker.new(dictionary:names).correct("@#{error.name}") : names.select { |n| n=="@#{error.name}" }
      rescue StandardError
      end
    end
    text<<"Did you mean: #{corrections.first(3).join(', ')}?" unless corrections.nil?||corrections.empty?
    if (help=hint(error));text<<help;end
    text+=Array(error.backtrace).first(6)
    text.join("\n")
  end
end
# Project scripts are evaluated here, not in the worker loop: a string instance_eval sees the caller's local variables,
# so top-level script code saw the loop's entity / ields instead of its own entity.
module StudioScriptLoader
  def self.run(studio_script_target,studio_script_source,studio_script_path);studio_script_target.instance_eval(studio_script_source,studio_script_path,1);end
end
# on_collision(other) or on_collision(other, contact): the contact details go only to scripts that take them.
contact_call=->(behaviour,other,contact){next unless behaviour;arity=behaviour.method(:on_collision).arity;(arity>=2||arity<=-3||(arity==-2&&contact)) ? behaviour.on_collision(other,contact) : behaviour.on_collision(other)}
entities={}; behaviours={}; logs=[]; graphics=StudioGraphics.new; config=nil; physics=StudioPhysics.new(entities);input=StudioInput.new;camera=StudioCamera.new(entities);scene=StudioScene.new;debug=StudioDebug.new;state=nil;gameplay=nil;audio=StudioAudio.new;ui=StudioUi.new;animation=StudioAnimation.new(entities);skeletal=StudioSkeletal.new(entities,audio);net=StudioNet.new;fx=StudioFx.new(physics,camera,scene,audio);sequencer=StudioSequencer.new(entities,camera,animation,skeletal,audio,ui,input,fx,scene);sequencer.cue_handler=->(name) { config&.on_cue(name);behaviours.each_value { |b| b.on_cue(name) } };autoplay=ENV.delete('E999_AUTOPLAY')&.split('|');autoplay_fx=nil
$stdout=StudioOutput.new(logs)
escape=->(value){value.to_s.gsub(/[\\\t\n\r]/) { |c| {"\\"=>"\\\\", "\t"=>"\\t", "\n"=>"\\n", "\r"=>""}[c] }}
# Editor breakpoints (F9): when a script reaches a marked line the worker reports its local and
# instance variables (BREAK ... 1) and suspends on that line until the editor sends DEBUG continue /
# next (step over) / step (into) / out. Stepping stops only in project scripts (Engine.rb and the
# object scripts), never inside the engine services. Each breakpoint reports once per tick.
breakpoints={};break_hits={};break_paths={};script_paths={};config_path=nil;debug_step=nil;debug_depth=0
normal_path=->(path){break_paths[path]||=File.expand_path(path.to_s).tr('\\','/').downcase}
safe_inspect=->(value){begin;value.inspect[0,200];rescue StandardError;'?';end}
user_script=->(path){target=normal_path.(path);(config_path&&normal_path.(config_path)==target)||script_paths.each_value.any? { |s| normal_path.(s)==target }}
tracer=TracePoint.new(:line) do |tp|
  depth=caller_locations.size;lines=breakpoints[normal_path.(tp.path)];hit=lines&&lines.include?(tp.lineno)
  stepping=debug_step&&user_script.(tp.path)&&(debug_step==:step||(debug_step==:next&&depth<=debug_depth)||(debug_step==:out&&depth<debug_depth))
  next unless hit||stepping
  unless stepping;key=[tp.path,tp.lineno];next if break_hits[key];break_hits[key]=true;end
  values=tp.binding.local_variables.first(40).map { |name| "#{name} = #{safe_inspect.(tp.binding.local_variable_get(name))}" }
  values+=tp.self.instance_variables.reject { |name| name.start_with?('@__')||tp.self.instance_variable_get(name).class.name.to_s.start_with?('Studio') }.first(40).map { |name| "#{name} = #{safe_inspect.(tp.self.instance_variable_get(name))}" } # engine services omitted
  protocol.puts("BREAK\t#{escape.call(tp.path)}\t#{tp.lineno}\t#{escape.call(values.join("\n"))}\t1");protocol.flush
  # Suspended: only debugger commands are expected while the engine waits for this tick.
  debug_step=nil
  while (command=STDIN.gets)
    name,mode=command.chomp.split("\t");next unless name=='DEBUG'
    debug_step={'next'=>:next,'step'=>:step,'out'=>:out}[mode];debug_depth=depth;break
  end
  tracer.disable if breakpoints.empty?&&!debug_step
end
while (line=STDIN.gets)
  command, *fields = line.chomp.split("\t")
  begin
    case command
    when 'RESET'
      debug_step=nil
      entities={};behaviours={};script_paths={};config_path=nil;logs.clear;graphics=StudioGraphics.new;config=nil;physics=StudioPhysics.new(entities);input=StudioInput.new;camera=StudioCamera.new(entities);scene=StudioScene.new;debug=StudioDebug.new;state=nil;gameplay=nil;audio=StudioAudio.new;ui=StudioUi.new;animation=StudioAnimation.new(entities);skeletal=StudioSkeletal.new(entities,audio);net=StudioNet.new;fx=StudioFx.new(physics,camera,scene,audio);sequencer=StudioSequencer.new(entities,camera,animation,skeletal,audio,ui,input,fx,scene);sequencer.cue_handler=->(name) { config&.on_cue(name);behaviours.each_value { |b| b.on_cue(name) } }
    when 'SERVICES'
      state=StudioState.new(fields[0],fields[1]);state.load;gameplay=StudioGameplay.new(entities,physics,input,scene,state,ui,skeletal)
    when 'STATE_RESTORE'
      state.restore(fields.join("\t"));gameplay&.restore_state
    when 'RAY_RESULT'
      physics.cast_result(fields)
    when 'NAV_BUILT'
      physics.nav.built(fields)
    when 'NAV_RESULT'
      physics.nav.result(fields)
    when 'RAGDOLL_STATES'
      skeletal.ragdoll_states(fields)
    when 'GROUND'
      physics.grounds(fields)
    when 'UI_EVENTS'
      ui.events(fields)
    when 'AUDIO_LEVELS'
      audio.levels(fields)
    when 'AUDIO_FINISHED'
      fields.each { |id| audio.finished(Integer(id)) }
    when 'SCENE_NAME'
      scene.current=fields[0]
    when 'REMOVE'
      id=Integer(fields[0]);entities.delete(id);behaviours.delete(id);camera.removed(id);skeletal.removed(id);gameplay&.removed(id)
    when 'SPAWNED'
      scene.resolve(Integer(fields[0]),Integer(fields[1]))
    when 'WORLD'
      entities.fetch(Integer(fields[0])).world_position=fields.drop(1).map { |v| Float(v) }
    when 'NAME'
      entity=entities[Integer(fields[0])];entity.name=[fields[1]||''].pack('H*').force_encoding('UTF-8').scrub('') if entity
    when 'AUDIO_SOURCE'
      id=Integer(fields[0]);audio.add_source(id,fields[1],Float(fields[2]),fields[3]=='1',fields[4]=='1',fields[5]=='1',Integer(fields[6]),entities[id]&.world_position)
    when 'INPUT'
      input.assign(fields)
    when 'TEXT'
      input.text_assign(fields)
    when 'RELOAD'
      # Hot reload (editor save during Run): re-evaluate the file in the existing objects, so
      # methods change and instance variables / state stay. Engine.rb also re-applies graphics.
      target=normal_path.(fields[0]);reloaded=[]
      begin
        if config&&config_path&&normal_path.(config_path)==target
          StudioScriptLoader.run(config,File.read(config_path,encoding:'BOM|UTF-8'),config_path);config.configure_graphics;reloaded<<File.basename(config_path)
        end
        behaviours.each { |id,behaviour| next unless script_paths[id]&&normal_path.(script_paths[id])==target;StudioScriptLoader.run(behaviour,File.read(script_paths[id],encoding:'UTF-8'),script_paths[id]);reloaded<<"#{File.basename(script_paths[id])} (entity #{id})" }
        logs<<"Hot reload: #{reloaded.empty? ? "#{File.basename(fields[0].to_s)} is not running" : reloaded.join(', ')}\n"
      rescue SyntaxError,StandardError => error
        logs<<"Hot reload failed (previous code kept): #{StudioErrorText.describe(error)}\n"
      end
    when 'BREAKPOINTS'
      # BREAKPOINTS <path> <line,line,...> per file; an empty line list clears that file.
      lines=(fields[1]||'').split(',').map { |v| Integer(v) }.select(&:positive?)
      if lines.empty? then breakpoints.delete(normal_path.(fields[0])) else breakpoints[normal_path.(fields[0])]=lines end
      if breakpoints.empty?&&!debug_step then tracer.disable if tracer.enabled? else tracer.enable unless tracer.enabled? end
    when 'GAMEPAD'
      input.gamepad_assign(fields)
    when 'NET_STATE'
      net.state_assign(fields)
    when 'NET_EVENT'
      net.event(fields)
    when 'ENTITY'
      id=fields.shift.to_i; values=fields.map { |v| Float(v) }
      if entities[id]; entities[id].assign(values); else entities[id]=StudioEntity.new(id,values); end
    when 'PREVIEW_CONFIG'
      PreviewGraphics.load(fields[0],graphics)
      graphics.preview_scope=fields[1]=='2' ? :rt : fields[1]=='1' ? :raster : nil
    when 'CONFIG'
      path=fields[0]; config_path=path; config=StudioBehaviour.new(nil,graphics,physics,input,camera,scene,debug,state,audio,ui,animation,skeletal,gameplay,net,sequencer,fx)
      ui.root=File.dirname(File.dirname(File.expand_path(path)))
      StudioScriptLoader.run(config,File.read(path,encoding:'BOM|UTF-8'),path); config.configure_graphics; config.start
    when 'SCRIPT' 
      id=fields[0].to_i; path=fields[1]
      behaviour=StudioBehaviour.new(entities.fetch(id),graphics,physics,input,camera,scene,debug,state,audio,ui,animation,skeletal,gameplay,net,sequencer,fx)
      behaviour.instance_variable_set(:@__params,StudioBehaviour.params(fields[2]))
      StudioScriptLoader.run(behaviour,File.read(path,encoding:'UTF-8'),path)
      behaviour.start
      behaviours[id]=behaviour;script_paths[id]=path
    when 'CONTACT'
      a=Integer(fields[0]); b=Integer(fields[1]); values=fields.drop(2).map { |v| Float(v) };contact=values.size==7 ? StudioContact.new(values[0,3],values[3,3],values[6]) : nil
      config&.on_collision(a,b); contact_call.(behaviours[a],b,contact); contact_call.(behaviours[b],a,contact&.flipped)
      if contact&&physics.breakables
        [a,b].each do |id|
          rule=physics.breakables[id];next unless rule&&contact.impulse>=rule[:impulse]&&entities[id]
          physics.breakables.delete(id);where=(entities[id].world_position||entities[id].position).dup
          if rule[:pieces];pieces=scene.fracture(id,rule[:pieces],seed:rule[:seed]);else;pieces=scene.spawn(rule[:prefab],position:where,from:id);end;behaviours[id]&.on_break(pieces);config&.on_break(id,pieces);scene.destroy(id) unless rule[:pieces]
        end
      end
    when 'CONTACT_END'
      a=Integer(fields[0]); b=Integer(fields[1]); config&.on_collision_end(a,b); behaviours[a]&.on_collision_end(b); behaviours[b]&.on_collision_end(a)
    when 'TRIGGER_ENTER','TRIGGER_EXIT'
      # Engine.rb: on_trigger_enter(trigger, other). The trigger's script and the other body's script get the other id.
      t=Integer(fields[0]); o=Integer(fields[1]); name=command=='TRIGGER_ENTER' ? :on_trigger_enter : :on_trigger_exit
      config&.public_send(name,t,o); behaviours[t]&.public_send(name,o); behaviours[o]&.public_send(name,t)
    when 'OVERLAP_RESULT'
      physics.overlap_result(fields)
    when 'VEHICLE_STATE'
      physics.vehicle_states_update(fields)
    when 'JOINT_BREAK'
      h=Integer(fields[0]); a=Integer(fields[1]); b=Integer(fields[2]); physics.joint_broke(h)
      config&.on_joint_break(h); behaviours[a]&.on_joint_break(h); behaviours[b]&.on_joint_break(h) if b!=0&&b!=a
    when 'TICK'
      dt=Float(fields[0]);break_hits.clear;ui.input_tick(input,dt);gameplay&.update(dt); config&.update(dt); behaviours.each_value { |b| b.update(dt) };physics.nav.update(dt)
      # Editor "Run in game" (Sequencer) / "Preview in game" (effect editor): E999_AUTOPLAY = sequence|<name> or fx|<path>|x|y|z.
      if autoplay&&state;kind,*args=autoplay;autoplay=nil;begin;case kind;when 'sequence' then sequencer.play(args[0]);when 'fx' then autoplay_fx={path:args[0],at:args[1,3].map { |v| Float(v) },next:0.0,time:0.0};end;rescue StandardError=>e;logs<<"Autoplay failed: #{e.message}\n";end;end
      if autoplay_fx;autoplay_fx[:time]+=dt;if autoplay_fx[:time]>=autoplay_fx[:next];begin;fx.play(autoplay_fx[:path],position:autoplay_fx[:at]);autoplay_fx[:next]=autoplay_fx[:time]+[fx.load(autoplay_fx[:path]).fetch('duration',1),0.5].max+1;rescue StandardError=>e;logs<<"Effect preview failed: #{e.message}\n";autoplay_fx=nil;end;end;end
      sequencer.update(dt);fx.update(dt);animation.update(dt);skeletal.update(dt);camera.update(dt);camera.commands.each { |command| protocol.puts(command.join("\t")) };camera.commands.clear
      entities.each_value { |e| next unless e.changed?; protocol.puts(['ENTITY',e.id,*e.validate].join("\t")); e.mark_sent }
      unless logs.empty?; protocol.puts("LOG\t#{escape.call(logs.join)}"); end; logs.clear
      graphics.drain.each { |key,value| protocol.puts(['GRAPHICS',key,value=='' ? '-' : value].join("\t")) }
      physics.commands.each { |command| protocol.puts(command.join("\t")) }; physics.commands.clear
      input.commands.each { |command| protocol.puts(command.join("\t")) }; input.commands.clear
      net.commands.each { |command| protocol.puts(command.join("\t")) }; net.commands.clear
      scene.commands.each { |command| protocol.puts(command.join("\t")) };scene.commands.clear
      debug.values.each { |name,value| protocol.puts("WATCH\t#{escape.call(name)}\t#{escape.call(value)}") }
      skeletal.commands.each { |command| protocol.puts(command.join("\t")) };skeletal.commands.clear
      audio.follow_sources(entities);audio.commands.each { |command| protocol.puts(command.join("\t")) };audio.commands.clear
      if state&&(json=state.packet);protocol.puts("STATE_DATA\t#{json}");end
      protocol.puts('UI_BEGIN')
      if (fonts=ui.font_update);protocol.puts(['UI_FONTS',*fonts].join("\t"));end
      ui.nodes.each_with_index { |(id,node),order| kind,text,rect,color,value,visible,style=node;style||={text_color:[0.96,0.96,0.97,1],size:0,align:0,font:'',image:''};protocol.puts(['UI',id,kind,order,*rect,*ui.shown_color(id,color),value,visible ? 1 : 0,*style[:text_color],style[:size],style[:align],style[:font].empty? ? '-' : style[:font],style[:image].empty? ? '-' : style[:image],escape.call(text)].join("\t")) }
      protocol.puts('UI_END');ui.end_frame
      protocol.puts('DONE');protocol.flush
    when 'EXIT' 
      break
    end
  rescue Exception => error
    protocol.puts("ERROR\t#{escape.call(StudioErrorText.describe(error))}")
    protocol.puts('DONE');protocol.flush
  end
end




