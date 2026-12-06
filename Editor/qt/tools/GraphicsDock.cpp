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
#include <QToolButton>
#include "Editor/qt/ui/LineIcons.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
namespace e999 {
namespace {
// Line number (1-based) of a character position, for messages.
int LineOf(const QString& source,int at){return int(source.left(at).count('\n'))+1;}
/* configure_graphics body range: [start, end) between the def line and its end. Accepts `def configure_graphics`,
   `def configure_graphics()`, a trailing comment, stray CR / no-break spaces (files that went through other editors),
   and an `end` at another indentation when the body opens no block. Empty problem = not found at all. */
bool FindBody(const QString& source,int& start,int& end,QString& indent,QString& problem){
 static const QString blank="[ \\t\\r\\x{00A0}]*";
 QRegularExpression method("(?m)^([ \\t]*)def[ \\t]+configure_graphics(?:[ \\t]*\\(\\))?"+blank+"(?:#[^\\n]*)?$");auto match=method.match(source);
 if(!match.hasMatch()){auto other=QRegularExpression("(?m)^[ \\t]*def[ \\t]+configure_graphics\\b[^\\n]*").match(source);
  if(other.hasMatch())problem=QString("Engine.rb line %1: `%2` - write it as a plain `def configure_graphics` line (no arguments) so the Graphics panel can edit it.").arg(LineOf(source,other.capturedStart())).arg(other.captured(0).trimmed());
  return false;}
 start=match.capturedEnd();indent=match.captured(1);
 auto closing=QRegularExpression("(?m)^"+QRegularExpression::escape(indent)+"end"+blank+"(?:#[^\\n]*)?$").match(source,start);
 if(!closing.hasMatch()){closing=QRegularExpression("(?m)^[ \\t]*end"+blank+"(?:#[^\\n]*)?$").match(source,start);
  /* Another indentation: only when nothing between opens a block (configure_graphics holds plain assignments). */
  if(closing.hasMatch()&&QRegularExpression("(?m)^[ \\t]*(?:if|unless|case|while|until|begin|def|class|module|for)\\b|\\bdo[ \\t]*(?:\\|[^|\\n]*\\|)?[ \\t\\r]*$").match(source.mid(start,closing.capturedStart()-start)).hasMatch())closing=QRegularExpressionMatch();}
 if(!closing.hasMatch()){problem=QString("Engine.rb line %1: configure_graphics has no matching `end` - add one so the Graphics panel can edit it.").arg(LineOf(source,match.capturedStart()));return false;}
 end=closing.capturedStart();return true;
}
QString Newline(const QString& source){return source.contains("\r\n")?"\r\n":"\n";}
}
/* Engine.rb without a configure_graphics method (deleted or rewritten by hand): the Graphics panel adds an empty one
   at the top instead of refusing to save. Only called from a user's Graphics / DLSS panel change; the rest of the file stays. */
void ConfigureGraphicsBody(QString& source,int& start,int& end,QString& indent){
 QString problem;if(FindBody(source,start,end,indent,problem))return;if(!problem.isEmpty())throw std::runtime_error(problem.toStdString());
 const auto newline=Newline(source);source.insert(source.startsWith(QChar(0xFEFF))?1:0,"def configure_graphics"+newline+"end"+newline+newline);
 if(!FindBody(source,start,end,indent,problem))throw std::runtime_error("configure_graphics could not be added to Engine.rb.");}
namespace {
bool ConfigureBody(QString& source,int& start,int& end,QString& indent){ConfigureGraphicsBody(source,start,end,indent);return true;}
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
 int start=0,end=0;QString indent;if(!ConfigureBody(source,start,end,indent))throw std::runtime_error("Engine.rb: write configure_graphics as a plain `def configure_graphics` line (no arguments) so the Graphics panel can edit it.");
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
 int start=0,end=0;QString indent;if(!ConfigureBody(source,start,end,indent))throw std::runtime_error("Engine.rb: write configure_graphics as a plain `def configure_graphics` line (no arguments) so the Graphics panel can edit it.");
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
    if(scope=="both"&&QStringList{"sky","time_of_day","sun_azimuth","latitude","sky_haze","clouds","day_of_year","moon","stars","day_length","rain","snow","wetness","snow_cover","puddles","lightning"}.contains(key)&&QRegularExpression("(?m)^[ \\t]*graphics\\."+QRegularExpression::escape(key)+"[ \\t]*=").match(source).hasMatch()){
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
 /* 1.4 layout: Quality and the Visual preset stay on top; every detail sits in a folded section (click its header). */
 std::vector<QFormLayout*> sectionForms;
 auto section=[&](const QString& title,const char* icon,const char* name)->QFormLayout*{auto* header=new QToolButton(host);header->setObjectName(QString(name)+"Toggle");header->setText("▸  "+title);header->setIcon(LineIcon(icon));header->setCheckable(true);
  header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);header->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);header->setProperty("section",true);form->addRow(header);
  auto* body=new QWidget(host);body->setObjectName(name);body->setVisible(false);auto* rows=new QFormLayout(body);rows->setContentsMargins(10,2,0,8);form->addRow(body);sectionForms.push_back(rows);
  QObject::connect(header,&QToolButton::toggled,body,[header,body,title](bool open){body->setVisible(open);header->setText((open?"▾  ":"▸  ")+title);});return rows;};
 /* Visual presets (like shader packs): one pick writes the scene look for both renderers - raster filters, RT look / film
    / grading and bloom strength. Every value stays editable in the Filters section afterwards. */
 struct VisualPreset{const char* title;float saturation,contrast,temperature,tint,vignette,grain,aberration,sharpen,bloom;const char* look;const char* film;float filmGrain;};
 static const VisualPreset visualPresets[]{
  {"Natural",1.f,1.f,0.f,0.f,0.f,0.f,0.f,0.f,.09f,"natural","none",0.f},
  {"Cinematic",.95f,1.12f,.08f,0.f,.35f,.12f,.15f,.1f,.12f,"teal_orange","vision3",.12f},
  {"Vivid",1.3f,1.15f,.03f,0.f,.1f,0.f,0.f,.3f,.1f,"vivid","none",0.f},
  {"Golden hour",1.15f,1.05f,.35f,.05f,.25f,0.f,0.f,.1f,.18f,"golden_hour","portra",0.f},
  {"Cold night",.8f,1.1f,-.35f,.05f,.4f,.1f,0.f,.1f,.1f,"natural","eterna",.1f},
  {"Noir",0.f,1.35f,0.f,0.f,.5f,.3f,0.f,.2f,.08f,"bleach_bypass","none",.3f},
  {"Retro film",.85f,.92f,.15f,0.f,.35f,.45f,.35f,0.f,.12f,"cross_process","portra",.4f},
  {"Dreamy",1.1f,.9f,.1f,.1f,.2f,0.f,0.f,0.f,.35f,"summer","provia",0.f},
  {"Game (punchy)",1.2f,1.2f,0.f,0.f,.15f,0.f,0.f,.35f,.1f,"game","none",0.f}};
 auto* visual=new QComboBox(host);visual->setObjectName("graphicsVisualPreset");visual->addItem(LineIcon("filter"),"Custom");for(const auto& v:visualPresets)visual->addItem(LineIcon("filter"),v.title);
 visual->setToolTip("A ready-made look for both renderers (colour, contrast, lens and film). Fine-tune it in Filters below.");form->addRow("Visual preset",visual);
 {int current=0;for(int i=0;i<int(std::size(visualPresets));++i){const auto& v=visualPresets[i];if(controls.rasterGrading&&std::abs(controls.rasterSaturation-v.saturation)<1e-3f&&std::abs(controls.rasterContrast-v.contrast)<1e-3f&&std::abs(controls.rasterTemperature-v.temperature)<1e-3f&&std::abs(controls.vignette-v.vignette)<1e-3f&&std::abs(controls.rasterGrain-v.grain)<1e-3f)current=i+1;}visual->setCurrentIndex(current);}
 QObject::connect(visual,qOverload<int>(&QComboBox::activated),dock,[visual,edit,&controls](int index){if(index<1)return;const auto& v=visualPresets[index-1];auto n=[](float value){return QString::number(value,'f',2);};
  controls.rasterGrading=true;controls.rasterSaturation=v.saturation;controls.rasterContrast=v.contrast;controls.rasterTemperature=v.temperature;controls.rasterTint=v.tint;controls.vignette=v.vignette;controls.rasterGrain=v.grain;controls.chromaticAberration=v.aberration;controls.sharpen=v.sharpen;controls.bloomStrength=v.bloom;controls.Changed();
  edit([&](QString source){source=WriteGraphicsLines(source,"raster",{{"color_grading","true"},{"saturation",n(v.saturation)},{"contrast",n(v.contrast)},{"temperature",n(v.temperature)},{"tint",n(v.tint)},{"vignette",n(v.vignette)},{"film_grain",n(v.grain)},{"chromatic_aberration",n(v.aberration)},{"sharpen",n(v.sharpen)},{"bloom_strength",n(v.bloom)}});
   return WriteGraphicsLines(source,"rt",{{"look",QString(":")+v.look},{"film",QString(":")+v.film},{"film_grain",n(v.filmGrain)},{"bloom_strength",n(v.bloom)}});},QString("Visual preset ")+v.title+" written to Engine.rb.");});
 // Scene look: what each game decides (sky, time of day, exposure, bloom / fog strength, HDRI). Quality is the preset's.
 auto* sky=section("Sky and time of day","sun","graphicsSectionSky");
 sky->addRow("Physical sky",check("graphicsSky","Rayleigh / Mie sky, sun follows the time of day",controls.rtSky,"both","sky"));
 sky->addRow("Time of day (h)",spin("graphicsTimeOfDay",0,24,2,.25,controls.rtTimeOfDay,"both","time_of_day"));sky->addRow("Sun direction (deg)",spin("graphicsSunAzimuth",0,360,1,5,controls.rtSunAzimuth,"both","sun_azimuth"));
 sky->addRow("Day of year",spin("graphicsDayOfYear",1,366,0,1,controls.rtDayOfYear,"both","day_of_year"));
 {auto* season=new QComboBox(host);season->setObjectName("graphicsSeason");season->addItems({"Pick a season...","Spring (day 80)","Summer (day 172)","Autumn (day 266)","Winter (day 355)"});
  season->setToolTip("Sets Day of year: sun height, day length and moon phase follow it (northern hemisphere; a negative latitude flips the seasons).");sky->addRow("Season",season);
  QObject::connect(season,qOverload<int>(&QComboBox::activated),dock,[season,dock,save,&controls](int index){if(index<1)return;const float days[]{80,172,266,355};controls.rtDayOfYear=days[index-1];controls.Changed();
   if(auto* day=dock->findChild<QDoubleSpinBox*>("graphicsDayOfYear")){const QSignalBlocker block(day);day->setValue(controls.rtDayOfYear);}save("both","day_of_year",QString::number(controls.rtDayOfYear,'f',1));const QSignalBlocker block(season);season->setCurrentIndex(0);});}
 sky->addRow("Day length (min)",spin("graphicsDayLength",0,1440,1,1,controls.rtDayLength,"both","day_length"));
 sky->addRow("Night sky",check("graphicsMoon","Moon (lights the night, phase follows the day of year)",controls.rtMoon,"both","moon"));
 sky->addRow("Stars and Milky Way",spin("graphicsStars",0,2,2,.1,controls.rtStars,"both","stars"));
 sky->addRow("Clouds",spin("graphicsClouds",0,1,2,.05,controls.rtClouds,"both","clouds"));sky->addRow("Haze",spin("graphicsHaze",0,10,2,.1,controls.rtSkyHaze,"both","sky_haze"));
 // Weather: falling rain / snow, wet ground with puddles, snow lying on faces turned up. -1 lets the ground follow the sky.
 auto* weatherSection=section("Weather","rain","graphicsSectionWeather");
 {auto* weather=new QComboBox(host);weather->setObjectName("graphicsWeather");weather->addItems({"Pick weather...","Clear","Cloudy","Rain","Storm","Snow","Blizzard"});
  weather->setToolTip("Sets Rain, Snow, Clouds and Lightning together (graphics.weather = :clear / :cloudy / :rain / :storm / :snow / :blizzard).");weatherSection->addRow("Weather",weather);
  QObject::connect(weather,qOverload<int>(&QComboBox::activated),dock,[weather,dock,save,&controls](int index){if(index<1)return;const float presets[6][4]{{0,0,0,0},{0,0,.6f,0},{.6f,0,.85f,0},{1,0,1,.7f},{0,.6f,.8f,0},{0,1,1,0}};const auto& p=presets[index-1];
   controls.rtRain=p[0];controls.rtSnow=p[1];controls.rtClouds=p[2];controls.rtLightning=p[3];controls.Changed();
   for(const auto& [name,value]:{std::pair<const char*,float>{"graphicsRain",p[0]},{"graphicsSnow",p[1]},{"graphicsClouds",p[2]},{"graphicsLightning",p[3]}})if(auto* box=dock->findChild<QDoubleSpinBox*>(name)){const QSignalBlocker block(box);box->setValue(value);}
   save("both","rain",QString::number(p[0],'f',2));save("both","snow",QString::number(p[1],'f',2));save("both","clouds",QString::number(p[2],'f',2));save("both","lightning",QString::number(p[3],'f',2));const QSignalBlocker block(weather);weather->setCurrentIndex(0);});}
 weatherSection->addRow("Rain",spin("graphicsRain",0,1,2,.05,controls.rtRain,"both","rain"));weatherSection->addRow("Snow",spin("graphicsSnow",0,1,2,.05,controls.rtSnow,"both","snow"));
 weatherSection->addRow("Wet ground (-1 auto)",spin("graphicsWetness",-1,1,2,.05,controls.rtWetness,"both","wetness"));weatherSection->addRow("Snow cover (-1 auto)",spin("graphicsSnowCover",-1,1,2,.05,controls.rtSnowCover,"both","snow_cover"));
 weatherSection->addRow("Puddles",spin("graphicsPuddles",0,1,2,.05,controls.rtPuddles,"both","puddles"));weatherSection->addRow("Lightning",spin("graphicsLightning",0,1,2,.05,controls.rtLightning,"both","lightning"));
 auto* light=section("Exposure, bloom and fog","graphics","graphicsSectionExposure");light->addRow("Exposure, raster (EV)",spin("graphicsExposure",-10,10,2,.1,controls.exposure,"raster","exposure"));
 light->addRow("Exposure, RT (EV)",spin("graphicsRtExposure",-10,10,2,.1,controls.rtExposure,"rt","exposure"));
 light->addRow("Bloom strength",spin("graphicsBloomStrength",0,2,3,.01,controls.bloomStrength,"active","bloom_strength"));
 light->addRow("Fog density",spin("graphicsFogDensity",0,.1,5,.0001,controls.fogDensity,"active","fog_density"));
 // Filters: raster colour grading, lens and film effects; the RT look and film stock (RT has its own lens / film system).
 auto* filters=section("Filters and effects","filter","graphicsSectionFilters");
 filters->addRow("Color grading",check("graphicsGrading","Raster: apply saturation / contrast / temperature / tint",controls.rasterGrading,"raster","color_grading"));
 filters->addRow("Saturation",spin("graphicsSaturation",0,2,2,.05,controls.rasterSaturation,"raster","saturation"));filters->addRow("Contrast",spin("graphicsContrast",.5,2,2,.05,controls.rasterContrast,"raster","contrast"));
 filters->addRow("Temperature",spin("graphicsTemperature",-1,1,2,.05,controls.rasterTemperature,"raster","temperature"));filters->addRow("Tint",spin("graphicsTint",-1,1,2,.05,controls.rasterTint,"raster","tint"));
 filters->addRow("Vignette",spin("graphicsVignette",0,1,2,.05,controls.vignette,"raster","vignette"));filters->addRow("Film grain",spin("graphicsGrain",0,1,2,.05,controls.rasterGrain,"raster","film_grain"));
 filters->addRow("Chromatic aberration",spin("graphicsAberration",0,1,2,.05,controls.chromaticAberration,"raster","chromatic_aberration"));filters->addRow("Sharpen",spin("graphicsSharpen",0,1,2,.05,controls.sharpen,"raster","sharpen"));
 {auto pick=[&](const char* name,const std::vector<std::string>& names,unsigned& field,const char* key){auto* combo=new QComboBox(host);combo->setObjectName(name);for(const auto& n:names){auto label=QString::fromStdString(n);label.replace('_',' ');label[0]=label[0].toUpper();combo->addItem(label,QString::fromStdString(n));}combo->setCurrentIndex(int(std::min<std::size_t>(field,names.size()-1)));
   QObject::connect(combo,qOverload<int>(&QComboBox::activated),dock,[combo,&field,&controls,save,key](int index){field=unsigned(index);controls.Changed();save("rt",key,":"+combo->currentData().toString());});return combo;};
  filters->addRow("RT look",pick("graphicsRtLook",RtCinema::Looks(),controls.rtCinema.look,"look"));filters->addRow("RT film stock",pick("graphicsRtFilm",RtCinema::Films(),controls.rtCinema.film,"film"));}
 auto* environment=section("Environment (HDRI)","sun","graphicsSectionHdri");environment->addRow("HDRI lighting",check("graphicsHdri","Environment panorama (raster IBL / RT sky when the physical sky is off)",controls.hdri,"raster","hdri"));
 auto* map=new QComboBox(host);map->setObjectName("graphicsHdriMap");auto refresh=[map,&project,&controls]{const QSignalBlocker block(map);map->clear();map->addItem("Built-in (Studio.hdr)",QString());std::error_code ignored;
  if(std::filesystem::exists(project.root/"Assets",ignored))for(auto& entry:std::filesystem::recursive_directory_iterator(project.root/"Assets",ignored)){auto extension=entry.path().extension().wstring();for(auto& c:extension)c=towlower(c);
   if(entry.is_regular_file()&&(extension==L".hdr"||extension==L".exr")){const auto relative=QString::fromStdWString(entry.path().lexically_relative(project.root).generic_wstring());map->addItem(relative,relative);}}
  const int index=map->findData(QString::fromUtf8(controls.hdriMap.c_str()));map->setCurrentIndex(index<0?0:index);};refresh();
 auto* rescan=new QPushButton("Rescan",host);auto* mapRow=new QHBoxLayout;mapRow->addWidget(map,1);mapRow->addWidget(rescan);environment->addRow("HDRI file",mapRow);QObject::connect(rescan,&QPushButton::clicked,dock,refresh);
 QObject::connect(map,qOverload<int>(&QComboBox::activated),dock,[map,&controls,save](int){controls.hdriMap=map->currentData().toString().toStdString();controls.Changed();save("both","hdri_map","\""+map->currentData().toString()+"\"");});
 environment->addRow("HDRI intensity",spin("graphicsHdriIntensity",0,10,2,.05,controls.hdriIntensity,"both","hdri_intensity"));environment->addRow("HDRI rotation",spin("graphicsHdriRotation",0,360,1,5,controls.hdriRotation,"both","hdri_rotation"));
 // Baked lighting is part of the High / Medium / Low look: baking is a scene task, not a quality tweak.
 auto* baked=section("Baked lighting (High / Medium / Low)","pointLight","graphicsSectionBaked");
 baked->addRow("Exposure with bake (EV)",spin("graphicsBakedExposure",-10,10,2,.1,controls.bakedExposure,"raster","baked_exposure"));
 baked->addRow("Probe spacing (m)",spin("graphicsBakeSpacing",.25,16,2,.25,controls.bakeSpacing));
 auto* bake=new QPushButton("Bake lighting",host);bake->setObjectName("graphicsBake");auto* bakeStatus=new QLabel("Not baked",host);bakeStatus->setObjectName("graphicsBakeStatus");bakeStatus->setWordWrap(true);
 baked->addRow(bake);baked->addRow(bakeStatus);QObject::connect(bake,&QPushButton::clicked,dock,[&controls]{controls.bakeLighting=true;controls.Changed();});
 // Advanced: single quality options over the preset. Collapsed by default; Docs/GraphicsReference.md lists every option.
 auto* adv=section("Advanced quality (not recommended)","settings","graphicsAdvanced");auto* advanced=adv->parentWidget();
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
 sectionForms.push_back(form);for(auto* layout:sectionForms){layout->setRowWrapPolicy(QFormLayout::WrapLongRows);layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);}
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
 box("graphicsGrading",controls.rasterGrading);number("graphicsSaturation",controls.rasterSaturation);number("graphicsContrast",controls.rasterContrast);number("graphicsTemperature",controls.rasterTemperature);number("graphicsTint",controls.rasterTint);number("graphicsVignette",controls.vignette);number("graphicsGrain",controls.rasterGrain);number("graphicsAberration",controls.chromaticAberration);number("graphicsSharpen",controls.sharpen);
 for(auto [name,value]:{std::pair<const char*,unsigned>{"graphicsRtLook",controls.rtCinema.look},{"graphicsRtFilm",controls.rtCinema.film}})if(auto* combo=dock->findChild<QComboBox*>(name);combo&&!combo->view()->isVisible()&&combo->currentIndex()!=int(value)){const QSignalBlocker block(combo);combo->setCurrentIndex(int(value));}
 number("graphicsTimeOfDay",controls.rtTimeOfDay);number("graphicsSunAzimuth",controls.rtSunAzimuth);number("graphicsClouds",controls.rtClouds);number("graphicsDayOfYear",controls.rtDayOfYear);number("graphicsDayLength",controls.rtDayLength);number("graphicsStars",controls.rtStars);number("graphicsRain",controls.rtRain);number("graphicsSnow",controls.rtSnow);number("graphicsWetness",controls.rtWetness);number("graphicsSnowCover",controls.rtSnowCover);number("graphicsPuddles",controls.rtPuddles);number("graphicsLightning",controls.rtLightning);box("graphicsMoon",controls.rtMoon);number("graphicsHaze",controls.rtSkyHaze);number("graphicsHdriIntensity",controls.hdriIntensity);number("graphicsHdriRotation",controls.hdriRotation);number("graphicsBakeSpacing",controls.bakeSpacing);
 if(auto* map=dock->findChild<QComboBox*>("graphicsHdriMap");map&&!map->view()->isVisible()){const int index=map->findData(QString::fromUtf8(controls.hdriMap.c_str()));if(index>=0&&index!=map->currentIndex()){const QSignalBlocker block(map);map->setCurrentIndex(index);}}
 if(auto* label=dock->findChild<QLabel*>("graphicsBakeStatus"))label->setText(status.bakeProgress>=0&&status.bakeProgress<1?QString("Baking... %1%").arg(int(status.bakeProgress*100)):status.bakedLightingActive?"Baked lighting active in the raster renderer.":controls.bakedLighting?"No bake for this scene yet (raster uses environment light).":"Baked lighting off.");
 if(auto* bake=dock->findChild<QPushButton*>("graphicsBake"))bake->setEnabled(!(status.bakeProgress>=0&&status.bakeProgress<1));
}
}
