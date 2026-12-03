#include "GraphicsDock.h"
#include "Engine/core/HardwareProbe.h"
#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QStyle>
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace e999 {
namespace {
// configure_graphics body range: [start, end) between the def line and its matching end.
bool ConfigureBody(const QString& source,int& start,int& end,QString& indent){
 QRegularExpression method("(?m)^([ \\t]*)def[ \\t]+configure_graphics[ \\t]*\\r?$");auto match=method.match(source);if(!match.hasMatch())return false;
 start=match.capturedEnd();indent=match.captured(1);QRegularExpression close("(?m)^"+QRegularExpression::escape(indent)+"end[ \\t]*(?:#[^\\r\\n]*)?\\r?$");auto closing=close.match(source,start);if(!closing.hasMatch())return false;end=closing.capturedStart();return true;
}
QString Newline(const QString& source){return source.contains("\r\n")?"\r\n":"\n";}
}
// Preset values per scope, mirrored from Worker.rb StudioGraphics::PRESETS (GraphicsRubyTests compares them).
// "use_rt=" marks the renderer the preset selects.
static const char* const GraphicsPresetTable=R"(ultra raster ssao=false gtao=true ao_samples=32 ssr=true ssr_steps=72 taa=true bloom=true dynamic_probe=false half_fog=false sun_scattering=false local_scattering=false decals=true fluid=false transparency=true transmission=true wind=true lod=true culling=true normal_maps=true local_shadows=true baked_lighting=true
ultra rt use_rt=true gi=true bounces=3 accumulation=true denoise=true nrd=true ray_reconstruction=true restir_di=true regir=false restir_gi=true restir_pt=false gi_pt_temporal=true gi_motion_spatial=true ser=false omm=false omm_level=6 nrc=false sharc=false sharc_scale=64.0 mega_geometry=false character=true texture_filtering=true texture_filter=1 ctf=false advanced_glass=true advanced_volume=false volume_bounces=3 fluid=true fluid_cell_size=0.02 dlss=true dlss_quality=:quality transformer_model=true frame_generation=false frame_multiplier=2
high raster use_rt=false ssao=false gtao=true ao_samples=32 ssr=true ssr_steps=72 taa=true bloom=true dynamic_probe=false half_fog=false sun_scattering=false local_scattering=false decals=true fluid=false transparency=true transmission=true wind=true lod=true culling=true normal_maps=true local_shadows=true baked_lighting=true
high rt gi=true bounces=2 accumulation=true denoise=true nrd=true ray_reconstruction=true restir_di=true regir=false restir_gi=false restir_pt=false gi_pt_temporal=true gi_motion_spatial=true ser=false omm=false omm_level=6 nrc=false sharc=true sharc_scale=64.0 mega_geometry=false character=true texture_filtering=true texture_filter=1 ctf=false advanced_glass=true advanced_volume=false volume_bounces=3 fluid=false fluid_cell_size=0.02 dlss=true dlss_quality=:quality transformer_model=true frame_generation=false frame_multiplier=2
medium raster use_rt=false ssao=false gtao=true ao_samples=16 ssr=true ssr_steps=48 taa=true bloom=true dynamic_probe=false half_fog=true sun_scattering=false local_scattering=false decals=true fluid=false transparency=true transmission=true wind=true lod=true culling=true normal_maps=true local_shadows=true baked_lighting=true
medium rt gi=true bounces=2 accumulation=true denoise=true nrd=true ray_reconstruction=true restir_di=true regir=false restir_gi=false restir_pt=false gi_pt_temporal=true gi_motion_spatial=true ser=false omm=false omm_level=6 nrc=false sharc=true sharc_scale=64.0 mega_geometry=false character=true texture_filtering=true texture_filter=1 ctf=false advanced_glass=false advanced_volume=false volume_bounces=3 fluid=false fluid_cell_size=0.02 dlss=true dlss_quality=:balanced transformer_model=true frame_generation=false frame_multiplier=2
low raster use_rt=false ssao=false gtao=false ao_samples=16 ssr=false ssr_steps=48 taa=true bloom=false dynamic_probe=false half_fog=true sun_scattering=false local_scattering=false decals=true fluid=false transparency=true transmission=false wind=true lod=true culling=true normal_maps=true local_shadows=false baked_lighting=true
low rt gi=true bounces=1 accumulation=true denoise=true nrd=true ray_reconstruction=true restir_di=true regir=false restir_gi=false restir_pt=false gi_pt_temporal=false gi_motion_spatial=false ser=false omm=false omm_level=6 nrc=false sharc=false sharc_scale=64.0 mega_geometry=false character=true texture_filtering=false texture_filter=1 ctf=false advanced_glass=false advanced_volume=false volume_bounces=3 fluid=false fluid_cell_size=0.02 dlss=true dlss_quality=:performance transformer_model=true frame_generation=false frame_multiplier=2)";
const char* GraphicsPresets(){return GraphicsPresetTable;}
QString WritePreset(QString source,const QString& preset){
 if(!QStringList{"auto","ultra","high","medium","low"}.contains(preset))throw std::runtime_error("Unknown graphics preset.");
 int start=0,end=0;QString indent;if(!ConfigureBody(source,start,end,indent))throw std::runtime_error("Add a plain def configure_graphics method in Engine.rb first.");
 QString body=source.mid(start,end-start);QRegularExpression line("(?m)^([ \\t]*graphics\\.preset[ \\t]*=[ \\t]*):[a-z]+");auto found=line.match(body);
 // Scripts that use an active preset line keep it (lines after it still override single options): the default template.
 if(found.hasMatch()){body.replace(found.capturedStart(),found.capturedLength(),found.captured(1)+":"+preset);return source.replace(start,end-start,body);}
 // :auto depends on the PC, so it is always a preset line (older per-line scripts: their option lines still override it).
 // Older per-line scripts (every option written out): other presets write their values into the option lines themselves.
 if(preset=="auto"||!QRegularExpression("(?m)^[ \\t]*graphics\\.(raster|rt)\\.\\w+[ \\t]*=").match(body).hasMatch()){body.prepend(Newline(source)+indent+"  graphics.preset = :"+preset);return source.replace(start,end-start,body);}
 QString renderer;
 for(const auto& row:QString::fromLatin1(GraphicsPresetTable).split('\n')){const auto fields=row.split(' ',Qt::SkipEmptyParts);if(fields.size()<3||fields[0]!=preset)continue;QList<QPair<QString,QString>> values;
  for(int i=2;i<fields.size();++i){const auto pair=fields[i].split('=');if(pair.size()!=2)continue;if(pair[0]=="use_rt")renderer=pair[1];else values.append({pair[0],pair[1]});}
  source=WriteGraphicsLines(source,fields[1],values);}
 if(!renderer.isEmpty()){if(!ConfigureBody(source,start,end,indent))throw std::runtime_error("configure_graphics disappeared.");body=source.mid(start,end-start);
  QRegularExpression rendererLine("(?m)^([ \\t]*graphics\\.use_rt[ \\t]*=[ \\t]*)(true|false)");auto current=rendererLine.match(body);
  if(current.hasMatch())body.replace(current.capturedStart(),current.capturedLength(),current.captured(1)+renderer);else body.prepend(Newline(source)+indent+"  graphics.use_rt = "+renderer);
  source.replace(start,end-start,body);}
 return source;
}
QString WriteGraphicsLines(QString source,const QString& scope,const QList<QPair<QString,QString>>& values){
 int start=0,end=0;QString indent;if(!ConfigureBody(source,start,end,indent))throw std::runtime_error("Add a plain def configure_graphics method in Engine.rb first.");
 QString body=source.mid(start,end-start);const auto newline=Newline(source);
 // Empty scope: a scope-less line (graphics.time_of_day, the shared scene look).
 const QString prefix=scope.isEmpty()?QString("graphics."):"graphics."+scope+".";
 for(const auto& [key,value]:values){
  QRegularExpression line("(?m)^([ \\t]*"+QRegularExpression::escape(prefix)+QRegularExpression::escape(key)+"[ \\t]*=[ \\t]*)([^#\\r\\n]*?)([ \\t]*#[^\\r\\n]*)?(\\r?)$");auto found=line.match(body);
  if(found.hasMatch())body.replace(found.capturedStart(),found.capturedLength(),found.captured(1)+value+found.captured(3)+found.captured(4));
  else{if(!body.endsWith('\n'))body+=newline;body+=indent+"  "+prefix+key+" = "+value+newline;}
 }
 return source.replace(start,end-start,body);
}
QDockWidget* CreateGraphicsDock(QWidget* parent,ProjectDocument& project,EngineControls& controls,std::function<void(const QString&)> report,std::function<void()> savePending,
 std::function<void(const std::filesystem::path&,const QByteArray&,const QByteArray&)> writeFile,std::function<void()> engineScriptChanged){
 auto* dock=new QDockWidget("Graphics",parent);dock->setObjectName("graphicsDock");auto* scroll=new QScrollArea(dock);scroll->setWidgetResizable(true);dock->setWidget(scroll);auto* host=new QWidget(scroll);scroll->setWidget(host);auto* form=new QFormLayout(host);
 auto* note=new QLabel("Engine999 picks the graphics quality for each PC (Auto). Set the scene look here; changes are saved to Scripts/Engine.rb at once (a checkbox when clicked, a number on Enter) and a running game reloads it.",host);note->setWordWrap(true);form->addRow(note);
 // Engine.rb edits shared by preset / save.
 auto edit=[&project,report,savePending,writeFile,engineScriptChanged](const std::function<QString(QString)>& change,const QString& done){
  try{savePending();const auto path=project.root/"Scripts/Engine.rb";QFile file(QString::fromStdWString(path.wstring()));if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("Engine.rb is missing.");const auto original=file.readAll();file.close();
   const auto text=change(QString::fromUtf8(original)).toUtf8();if(text!=original){writeFile(path,original,text);engineScriptChanged();report(done);}}
  catch(const std::exception& error){report(QString("Graphics: ")+error.what());}};
 auto* preset=new QComboBox(host);preset->setObjectName("graphicsPreset");preset->addItems({"Auto (recommended)","Ultra (RT, real-time lighting)","High (raster, baked lighting)","Medium","Low"});
 auto* apply=new QPushButton("Apply",host);apply->setObjectName("graphicsApplyPreset");auto* presetRow=new QHBoxLayout;presetRow->addWidget(preset,1);presetRow->addWidget(apply);form->addRow("Quality",presetRow);
 {static const char* tiers[]{"RTX 40 / 50 class (high)","mid-range discrete GPU (mid)","GPU under 6 GiB (low)","integrated graphics"};static const char* picks[]{"Ultra","High","Medium","Low"};const int tier=ProbeHardwareTier();
  auto* detected=new QLabel(QString("This PC: %1. Auto uses %2 and lowers quality when the frame rate drops.").arg(tiers[tier],picks[tier]),host);detected->setObjectName("graphicsDetected");detected->setWordWrap(true);form->addRow(detected);}
 QObject::connect(apply,&QPushButton::clicked,dock,[preset,edit]{const QString names[]={"auto","ultra","high","medium","low"};const auto name=names[std::clamp(preset->currentIndex(),0,4)];
  edit([name](QString source){return WritePreset(source,name);},"Quality :"+name+" written to Engine.rb"+(name=="auto"?QString(" (option lines below the preset line still override it)."):QString("."))) ;});
 auto* full=new QCheckBox("Final quality in the editor preview (AO, SSR, bloom, fog, TAA, scattering)",host);full->setObjectName("graphicsFullPreview");full->setChecked(controls.fullPreview);form->addRow("Preview",full);
 QObject::connect(full,&QCheckBox::clicked,dock,[full,&controls]{controls.fullPreview=full->isChecked();controls.Changed();});
 // Every setting is saved to its Engine.rb line as soon as it is set. scope: "raster" / "rt"; "both" for the sky and
 // HDRI (each profile has its own line and both should keep the scene look); "active" for keys both profiles carry
 // (bloom, fog): the profile on screen, so the value shown is the value kept. Empty key = editor-only setting.
 // The shared scene look (graphics.sky / time_of_day / ...) is one scope-less line in the default template; older scripts
 // keep a raster and an rt line each. A scope-less line, when present, is the one written.
 auto save=[edit,&controls](const QString& scope,const QString& key,const QString& value){if(key.isEmpty())return;
  const QStringList scopes=scope=="both"?QStringList{"raster","rt"}:scope=="active"?QStringList{controls.renderer==RendererMode::RayTracing?"rt":"raster"}:QStringList{scope};
  edit([scopes,scope,key,value](QString source){auto targets=scopes;
    if(scope=="both"&&QStringList{"sky","time_of_day","sun_azimuth","latitude","sky_haze","clouds"}.contains(key)&&QRegularExpression("(?m)^[ \\t]*graphics\\."+QRegularExpression::escape(key)+"[ \\t]*=").match(source).hasMatch()){
     targets={QString()};for(const auto& s:scopes)if(QRegularExpression("(?m)^[ \\t]*graphics\\."+s+"\\."+QRegularExpression::escape(key)+"[ \\t]*=").match(source).hasMatch())targets<<s;}
    for(const auto& s:targets){
    // Leaving a box without a change must not rewrite "0.0" as "0" (and reload a running game) - skip equal values.
    const auto line=QRegularExpression("(?m)^[ \\t]*graphics\\."+(s.isEmpty()?QString():QRegularExpression::escape(s)+"\\.")+QRegularExpression::escape(key)+"[ \\t]*=[ \\t]*([^#\\r\\n]*?)[ \\t]*(?:#|\\r?$)").match(source);
    if(line.hasMatch()){bool a=false,b=false;const double now=line.captured(1).toDouble(&a),next=value.toDouble(&b);if(line.captured(1)==value||(a&&b&&std::abs(now-next)<1e-6))continue;}
    source=WriteGraphicsLines(source,s,{{key,value}});}return source;},"Engine.rb: graphics."+scopes.join("/")+"."+key+" = "+value);};
 auto check=[&](const char* name,const QString& label,bool& field,const QString& scope={},const QString& key={}){auto* box=new QCheckBox(label,host);box->setObjectName(name);box->setChecked(field);
  QObject::connect(box,&QCheckBox::clicked,dock,[box,&field,&controls,save,scope,key]{field=box->isChecked();controls.Changed();save(scope,key,field?"true":"false");});return box;};
 auto spin=[&](const char* name,double lo,double hi,int decimals,double step,float& field,const QString& scope={},const QString& key={}){auto* box=new QDoubleSpinBox(host);box->setObjectName(name);box->setRange(lo,hi);box->setDecimals(decimals);box->setSingleStep(step);box->setValue(field);
  QObject::connect(box,qOverload<double>(&QDoubleSpinBox::valueChanged),dock,[&field,&controls](double value){field=float(value);controls.Changed();});
  // Enter (or leaving the box) writes the line; arrow / wheel steps preview live and are saved with the next Enter.
  QObject::connect(box,&QDoubleSpinBox::editingFinished,dock,[box,save,scope,key]{save(scope,key,QString::number(box->value(),'g',6));});return box;};
 // Scene look: what each game decides (sky, time of day, exposure, bloom / fog strength, HDRI). Quality is the preset's.
 auto* look=new QLabel("<b>Scene look</b>",host);form->addRow(look);
 form->addRow("Physical sky",check("graphicsSky","Rayleigh / Mie sky, sun follows the time of day",controls.rtSky,"both","sky"));
 form->addRow("Time of day (h)",spin("graphicsTimeOfDay",0,24,2,.25,controls.rtTimeOfDay,"both","time_of_day"));form->addRow("Sun direction (deg)",spin("graphicsSunAzimuth",0,360,1,5,controls.rtSunAzimuth,"both","sun_azimuth"));
 form->addRow("Clouds",spin("graphicsClouds",0,1,2,.05,controls.rtClouds,"both","clouds"));form->addRow("Haze",spin("graphicsHaze",0,10,2,.1,controls.rtSkyHaze,"both","sky_haze"));
 form->addRow("Exposure, raster (EV)",spin("graphicsExposure",-10,10,2,.1,controls.exposure,"raster","exposure"));
 form->addRow("Exposure, RT (EV)",spin("graphicsRtExposure",-10,10,2,.1,controls.rtExposure,"rt","exposure"));
 form->addRow("Bloom strength",spin("graphicsBloomStrength",0,2,3,.01,controls.bloomStrength,"active","bloom_strength"));
 form->addRow("Fog density",spin("graphicsFogDensity",0,.1,5,.0001,controls.fogDensity,"active","fog_density"));
 form->addRow("HDRI lighting",check("graphicsHdri","Environment panorama (raster IBL / RT sky when the physical sky is off)",controls.hdri,"raster","hdri"));
 auto* map=new QComboBox(host);map->setObjectName("graphicsHdriMap");auto refresh=[map,&project,&controls]{const QSignalBlocker block(map);map->clear();map->addItem("Built-in (Studio.hdr)",QString());std::error_code ignored;
  if(std::filesystem::exists(project.root/"Assets",ignored))for(auto& entry:std::filesystem::recursive_directory_iterator(project.root/"Assets",ignored)){auto extension=entry.path().extension().wstring();for(auto& c:extension)c=towlower(c);
   if(entry.is_regular_file()&&(extension==L".hdr"||extension==L".exr")){const auto relative=QString::fromStdWString(entry.path().lexically_relative(project.root).generic_wstring());map->addItem(relative,relative);}}
  const int index=map->findData(QString::fromUtf8(controls.hdriMap.c_str()));map->setCurrentIndex(index<0?0:index);};refresh();
 auto* rescan=new QPushButton("Rescan",host);auto* mapRow=new QHBoxLayout;mapRow->addWidget(map,1);mapRow->addWidget(rescan);form->addRow("HDRI file",mapRow);QObject::connect(rescan,&QPushButton::clicked,dock,refresh);
 QObject::connect(map,qOverload<int>(&QComboBox::activated),dock,[map,&controls,save](int){controls.hdriMap=map->currentData().toString().toStdString();controls.Changed();save("both","hdri_map","\""+map->currentData().toString()+"\"");});
 form->addRow("HDRI intensity",spin("graphicsHdriIntensity",0,10,2,.05,controls.hdriIntensity,"both","hdri_intensity"));form->addRow("HDRI rotation",spin("graphicsHdriRotation",0,360,1,5,controls.hdriRotation,"both","hdri_rotation"));
 // Baked lighting is part of the High / Medium / Low look: baking is a scene task, not a quality tweak.
 auto* baked=new QLabel("<b>Baked lighting</b> (High / Medium / Low)",host);form->addRow(baked);
 form->addRow("Exposure with bake (EV)",spin("graphicsBakedExposure",-10,10,2,.1,controls.bakedExposure,"raster","baked_exposure"));
 form->addRow("Probe spacing (m)",spin("graphicsBakeSpacing",.25,16,2,.25,controls.bakeSpacing));
 auto* bake=new QPushButton("Bake lighting",host);bake->setObjectName("graphicsBake");auto* bakeStatus=new QLabel("Not baked",host);bakeStatus->setObjectName("graphicsBakeStatus");bakeStatus->setWordWrap(true);
 form->addRow(bake);form->addRow(bakeStatus);QObject::connect(bake,&QPushButton::clicked,dock,[&controls]{controls.bakeLighting=true;controls.Changed();});
 // Advanced: single quality options over the preset. Collapsed by default; Docs/GraphicsReference.md lists every option.
 auto* more=new QPushButton("Advanced (not recommended)  ▸",host);more->setObjectName("graphicsAdvancedToggle");more->setCheckable(true);more->setFlat(true);form->addRow(more);
 auto* advanced=new QWidget(host);advanced->setObjectName("graphicsAdvanced");advanced->setVisible(false);auto* adv=new QFormLayout(advanced);adv->setContentsMargins(0,0,0,0);form->addRow(advanced);
 QObject::connect(more,&QPushButton::toggled,dock,[more,advanced](bool open){advanced->setVisible(open);more->setText(open?"Advanced (not recommended)  ▾":"Advanced (not recommended)  ▸");});
 auto* warning=new QLabel("These override the quality preset for every PC that runs the game. Auto quality never goes above them, so weaker PCs can lose frame rate. Prefer the Quality setting above.",advanced);warning->setWordWrap(true);adv->addRow(warning);
 auto* raster=new QLabel("<b>Raster</b>",advanced);adv->addRow(raster);
 adv->addRow("Reflections",check("graphicsSsr","Screen-space reflections",controls.ssr,"raster","ssr"));
 adv->addRow("Ambient occlusion",check("graphicsGtao","GTAO",controls.gtao,"raster","gtao"));
 adv->addRow("Bloom",check("graphicsBloom","Bloom",controls.bloom,"active","bloom"));
 adv->addRow("Fog",check("graphicsFog","Distance fog",controls.fog,"active","fog"));
 adv->addRow("Light shafts",check("graphicsSunScattering","Sun scattering",controls.sunScattering,"raster","sun_scattering"));
 adv->addRow("Local shadows",check("graphicsLocalShadows","Point / spot light shadows",controls.localShadows,"raster","local_shadows"));
 adv->addRow("Environment light",spin("graphicsEnvironment",0,10,3,.05,controls.environment,"raster","environment"));adv->addRow("Sun light",spin("graphicsSun",0,20,2,.1,controls.sun,"raster","sun"));
 adv->addRow("Use baked lighting",check("graphicsBakedLighting","Lighting/<scene>.e999light replaces environment light",controls.bakedLighting,"raster","baked_lighting"));
 // Ray tracing (Ultra): the main real-time lighting / denoising switches. The DLSS dock keeps every RT option.
 auto* rt=new QLabel("<b>Ray tracing</b> (Ultra, RT preview / Run)",advanced);adv->addRow(rt);
 adv->addRow("Global illumination",check("graphicsRtGi","Path-traced indirect light",controls.rtGi,"rt","gi"));
 auto* bounces=new QSpinBox(advanced);bounces->setObjectName("graphicsRtBounces");bounces->setRange(1,8);bounces->setValue(int(controls.rtBounces));adv->addRow("Bounces",bounces);
 QObject::connect(bounces,qOverload<int>(&QSpinBox::valueChanged),dock,[&controls](int value){controls.rtBounces=unsigned(value);controls.Changed();});
 QObject::connect(bounces,&QSpinBox::editingFinished,dock,[bounces,save]{save("rt","bounces",QString::number(bounces->value()));});
 adv->addRow("ReSTIR DI",check("graphicsRtReStirDi","Many-light direct sampling",controls.rtReStirDi,"rt","restir_di"));
 adv->addRow("ReSTIR GI",check("graphicsRtReStirGi","Indirect light reuse",controls.rtReStirGi,"rt","restir_gi"));
 adv->addRow("SHaRC",check("graphicsRtSharc","Radiance cache for extra bounces",controls.rtSharc,"rt","sharc"));
 adv->addRow("Ray Reconstruction",check("graphicsRtRr","DLSS RR denoiser (cleanest; RTX GPUs)",controls.rtRayReconstruction,"rt","ray_reconstruction"));
 adv->addRow("NRD",check("graphicsRtNrd","NRD RELAX denoiser when RR is off",controls.rtNrd,"rt","nrd"));
 adv->addRow("Accumulation",check("graphicsRtAccumulation","Converge a still camera",controls.rtAccumulation,"rt","accumulation"));
 adv->addRow("Advanced glass",check("graphicsRtGlass","Refraction / absorption",controls.rtAdvancedGlass,"rt","advanced_glass"));
 adv->addRow("Volumes",check("graphicsRtVolume","Heterogeneous fog volumes",controls.rtAdvancedVolume,"rt","advanced_volume"));
 adv->addRow("Auto exposure",check("graphicsRtAutoExposure","Meter the screen and adapt (RT exposure becomes the compensation)",controls.rtAutoExposure,"rt","auto_exposure"));
 adv->addRow("Sun / sky brightness",spin("graphicsRtSunIntensity",0,100,2,.1,controls.rtSunIntensity,"rt","sun_intensity"));
 auto* all=new QPushButton("All RT / DLSS options…",advanced);all->setObjectName("graphicsRtAll");adv->addRow(all);
 QObject::connect(all,&QPushButton::clicked,dock,[parent]{if(auto* other=parent->findChild<QDockWidget*>("dlssDock")){other->show();other->raise();}});
 // Picking a quality writes it at once, like every other field (the Apply button stays for re-applying the same value).
 QObject::connect(preset,qOverload<int>(&QComboBox::activated),dock,[apply](int){apply->click();});
 // Fit the dock's width: no sideways scrolling. Long rows put the label above the field, combos shrink, and long
 // checkbox texts clip at the edge (full text in the tooltip) instead of widening the panel.
 scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
 for(auto* layout:{form,adv}){layout->setRowWrapPolicy(QFormLayout::WrapLongRows);layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);}
 for(auto* box:host->findChildren<QCheckBox*>()){box->setToolTip(box->text());box->setSizePolicy(QSizePolicy::Ignored,box->sizePolicy().verticalPolicy());box->setMinimumWidth(box->style()->pixelMetric(QStyle::PM_IndicatorWidth)+8);}
 for(auto* combo:host->findChildren<QComboBox*>()){combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);combo->setMinimumContentsLength(6);}
 return dock;
}
void UpdateGraphicsDock(QDockWidget* dock,const EngineStatus& status,const EngineControls& controls){
 if(!dock)return;
 auto box=[&](const char* name,bool value){if(auto* widget=dock->findChild<QCheckBox*>(name);widget&&widget->isChecked()!=value){const QSignalBlocker block(widget);widget->setChecked(value);}};
 auto number=[&](const char* name,float value){if(auto* widget=dock->findChild<QDoubleSpinBox*>(name);widget&&!widget->hasFocus()&&std::abs(widget->value()-value)>1e-6){const QSignalBlocker block(widget);widget->setValue(value);}};
 box("graphicsFullPreview",controls.fullPreview);box("graphicsSsr",controls.ssr);box("graphicsGtao",controls.gtao);box("graphicsBloom",controls.bloom);box("graphicsFog",controls.fog);box("graphicsSunScattering",controls.sunScattering);
 box("graphicsRtGi",controls.rtGi);box("graphicsRtReStirDi",controls.rtReStirDi);box("graphicsRtReStirGi",controls.rtReStirGi);box("graphicsRtSharc",controls.rtSharc);box("graphicsRtRr",controls.rtRayReconstruction);
 box("graphicsRtNrd",controls.rtNrd);box("graphicsRtAutoExposure",controls.rtAutoExposure);box("graphicsRtAccumulation",controls.rtAccumulation);box("graphicsRtGlass",controls.rtAdvancedGlass);box("graphicsRtVolume",controls.rtAdvancedVolume);
 number("graphicsRtExposure",controls.rtExposure);number("graphicsRtSunIntensity",controls.rtSunIntensity);
 if(auto* widget=dock->findChild<QSpinBox*>("graphicsRtBounces");widget&&!widget->hasFocus()&&widget->value()!=int(controls.rtBounces)){const QSignalBlocker block(widget);widget->setValue(int(controls.rtBounces));}
 box("graphicsLocalShadows",controls.localShadows);box("graphicsSky",controls.rtSky);box("graphicsHdri",controls.hdri);box("graphicsBakedLighting",controls.bakedLighting);
 number("graphicsBloomStrength",controls.bloomStrength);number("graphicsFogDensity",controls.fogDensity);number("graphicsExposure",controls.exposure);number("graphicsBakedExposure",controls.bakedExposure);number("graphicsEnvironment",controls.environment);number("graphicsSun",controls.sun);
 number("graphicsTimeOfDay",controls.rtTimeOfDay);number("graphicsSunAzimuth",controls.rtSunAzimuth);number("graphicsClouds",controls.rtClouds);number("graphicsHaze",controls.rtSkyHaze);number("graphicsHdriIntensity",controls.hdriIntensity);number("graphicsHdriRotation",controls.hdriRotation);number("graphicsBakeSpacing",controls.bakeSpacing);
 if(auto* map=dock->findChild<QComboBox*>("graphicsHdriMap");map&&!map->view()->isVisible()){const int index=map->findData(QString::fromUtf8(controls.hdriMap.c_str()));if(index>=0&&index!=map->currentIndex()){const QSignalBlocker block(map);map->setCurrentIndex(index);}}
 if(auto* label=dock->findChild<QLabel*>("graphicsBakeStatus"))label->setText(status.bakeProgress>=0&&status.bakeProgress<1?QString("Baking... %1%").arg(int(status.bakeProgress*100)):status.bakedLightingActive?"Baked lighting active in the raster renderer.":controls.bakedLighting?"No bake for this scene yet (raster uses environment light).":"Baked lighting off.");
 if(auto* bake=dock->findChild<QPushButton*>("graphicsBake"))bake->setEnabled(!(status.bakeProgress>=0&&status.bakeProgress<1));
}
}
