#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include "Engine/core/BackgroundMode.h"
#include "Editor/qt/scene/SceneTools.h"
#include "Editor/qt/tools/GraphicsDock.h"
#include "Editor/qt/tools/CommandPalette.h"
#include "Editor/qt/scene/ScenePick.h"
#include <QKeyEvent>
#include "Editor/qt/scene/ViewportGizmo.h"
#include "Editor/qt/scene/ViewportDropTarget.h"
#include "Engine/assets/E999File.h"
#include "Engine/assets/MaterialGraph.h"
#include "Editor/qt/material/MaterialGraphEditor.h"
#include "Editor/qt/character/CharacterCreator.h"
#include "Editor/qt/tools/SequenceEditor.h"
#include "Editor/qt/tools/VfxEditor.h"
#include "Editor/qt/assets/AssetsWindow.h"
#include "Editor/qt/assets/BuiltInAssets.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <map>
#include <QSlider>
#include <QTabWidget>
#include <QListWidget>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QComboBox>
#include <QGraphicsView>
#include <QPushButton>
#include <QToolButton>
#include "Engine/renderer/scene/Camera.h"
#include <QApplication>
#include <QDoubleSpinBox>
#include <QTreeWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QTemporaryDir>
#include <shlobj.h>
#include <QCheckBox>
#include <QSpinBox>
#include <QLineEdit>
#include <QTreeWidgetItemIterator>
#include <QIcon>
#include <QImage>
#include <QPixmap>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace e999;
static void Require(bool v,const char* text){if(!v)throw std::runtime_error(text);}
int main(int argc,char** argv){QApplication app(argc,argv);try{
 {// Command palette: fuzzy ranking, prefixes, recent entries, keyboard choice.
  Require(PaletteScore("gup","Game UI preview")>0&&PaletteScore("xyz","Game UI preview")<0,"Palette subsequence match failed");
  Require(PaletteScore("preview","Game UI preview")>PaletteScore("gup","Game UI preview"),"Substring must outrank a scattered match");
  Require(PaletteScore("ui prev","Game UI preview")>0&&PaletteScore("ui zz","Game UI preview")<0,"Every query word must match");
  Require(PaletteScore("save","Save")>PaletteScore("save","Save project as..."),"Shorter exact text must rank first");
  int ran=-1;std::vector<PaletteEntry> entries{{"Command","Save","File",[&]{ran=0;}},{"Command","Save project as...","File",[&]{ran=1;}},{"Object","Player","Mesh   Player.rb",[&]{ran=2;}},{"Script","Player.rb","Scripts/Player.rb",[&]{ran=3;}},{"Command","Game UI preview","View   Ctrl+U",[&]{ran=4;}}};
  auto rank=PaletteRank(entries,"player");Require(rank.size()==2&&rank[0]==2,"Palette did not find objects and scripts");
  Require(PaletteRank(entries,"@player")==std::vector<int>{2},"@ must keep objects only");Require(PaletteRank(entries,">player").empty()&&PaletteRank(entries,">save").size()==2,"> must keep commands only");
  Require(PaletteRank(entries,"mesh").size()==1,"Detail text must match too");
  Require(PaletteRank(entries,"").size()==3,"Empty query must list commands");Require(PaletteRank(entries,"",{PaletteKey(entries[3])})[0]==3,"Recent entry must come first");
  Require(PaletteRank(entries,"save",{PaletteKey(entries[1])})[0]==1,"Recent entry must win a close match");
  QWidget host;host.resize(800,600);CommandPalette palette(&host,entries,{});palette.Edit()->setText("gui pre");Require(palette.Rows()==1,"Palette list did not filter");
  palette.Choose();Require(palette.Chosen()==4,"Palette chose the wrong row");palette.Entry(palette.Chosen()).run();Require(ran==4,"Palette entry did not run");
  CommandPalette arrows(&host,entries,{});arrows.Edit()->setText("save");QKeyEvent down(QEvent::KeyPress,Qt::Key_Down,Qt::NoModifier);QApplication::sendEvent(arrows.Edit(),&down);
  QKeyEvent enter(QEvent::KeyPress,Qt::Key_Return,Qt::NoModifier);QApplication::sendEvent(arrows.Edit(),&enter);Require(arrows.Chosen()==1,"Arrow + Enter did not choose the second row");}
 QTemporaryDir directory;Require(directory.isValid(),"Temporary project directory failed");ProjectDocument project;project.Empty();project.root=directory.path().toStdWString();project.file=project.root/"Test.e999project";project.session.assetRoot=project.root;std::filesystem::create_directories(project.root/"Assets");project.Add(0);auto original=project.Selected()->position;
 QWidget owner;owner.resize(1000,700);QWidget hierarchy(&owner),inspector(&owner),assets(&owner);SceneTools tools(project,&hierarchy,&inspector,&assets);tools.Sync(false,true);
 auto* x=inspector.findChild<QDoubleSpinBox*>("Position0");Require(x,"Position field missing");x->setValue(3);Require(project.Selected()->position[0]==3,"Inspector must apply before editingFinished or Apply button");x->setValue(4);Require(project.Selected()->position[0]==4,"Continuous inspector editing failed");QMetaObject::invokeMethod(x,"editingFinished",Qt::DirectConnection);tools.Undo();Require(project.Selected()->position==original,"One inspector edit must be one undo");tools.Redo();Require(project.Selected()->position[0]==4,"Inspector redo failed");
 auto* tree=hierarchy.findChild<QTreeWidget*>("sceneObjects");auto* stableItem=tree->currentItem();auto structure=project.session.structure;project.Selected()->position[0]=5;project.session.Changed();tools.Sync(false);Require(tree->currentItem()==stableItem&&x->value()==5,"Transform sync must retain hierarchy and immediately refresh inspector");project.Commit();Require(project.session.structure==structure,"Transform commit must not rebuild GPU scene");
 auto plane=project.root/"Assets/Primitives/BasicFloor.E999";Require(std::filesystem::exists(plane),"Basic floor asset missing");auto model=E999File::Load(plane);Require(model.meshes.size()==1&&model.meshes[0].vertices.size()==4&&model.meshes[0].indices.size()==6,"Floor must be a real two-triangle E999 plane");for(auto& v:model.meshes[0].vertices)Require(v.position[1]==0&&v.normal[1]==1,"Floor must lie on XZ with Y-up normals");
 auto* browser=assets.findChild<QTreeWidget*>("assetBrowser");QModelIndex index;for(int i=0;i<browser->topLevelItemCount();++i)if(browser->topLevelItem(i)->data(0,Qt::UserRole).toString()=="Assets/Primitives/BasicFloor.E999")index=browser->model()->index(i,0);Require(index.isValid(),"Floor must appear in Assets");std::unique_ptr<QMimeData> mime(browser->model()->mimeData({index}));Require(mime->hasUrls()&&mime->urls()[0].isLocalFile(),"Asset browser drag must provide native file URLs");
 auto count=project.session.objects.size();tools.PlaceAt("Assets/Primitives/BasicFloor.E999",{2,0,3});Require(project.session.objects.size()==count+1&&project.Selected()->position==std::array<float,3>{2,0,3},"Viewport placement must use the drop point");tools.Undo();Require(project.session.objects.size()==count,"Asset placement must be one undo");tools.Redo();Require(project.Selected()->position==std::array<float,3>{2,0,3},"Placement redo failed");
 project.AddNode(4);project.AddNode(5);project.AddNode(6);if(e999::BackgroundMode()){owner.setAttribute(Qt::WA_ShowWithoutActivating);e999::SendToBottom(reinterpret_cast<HWND>(owner.winId()));}owner.show();if(e999::BackgroundMode())e999::SendToBottom(reinterpret_cast<HWND>(owner.winId()));else{owner.activateWindow();SetForegroundWindow(reinterpret_cast<HWND>(owner.winId()));}QApplication::processEvents();HWND dropWindow=CreateWindowExW(0,L"STATIC",L"Native viewport",WS_CHILD,0,0,100,100,reinterpret_cast<HWND>(owner.winId()),nullptr,GetModuleHandleW(nullptr),nullptr);Require(dropWindow!=nullptr,"Native viewport window creation failed");QStringList received;QPoint receivedPoint;bool allowed=true;ViewportDropTarget native(dropWindow,[&]{return allowed;},[&](const QStringList& files,QPoint point){received=files;receivedPoint=point;});
 IDataObject* data=nullptr;Require(SUCCEEDED(SHCreateDataObject(nullptr,0,nullptr,nullptr,IID_IDataObject,reinterpret_cast<void**>(&data))),"OLE file data object creation failed");auto filename=plane.wstring();auto memory=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,sizeof(DROPFILES)+(filename.size()+2)*sizeof(wchar_t));Require(memory!=nullptr,"OLE drop memory allocation failed");auto* fileDrop=static_cast<DROPFILES*>(GlobalLock(memory));fileDrop->pFiles=sizeof(DROPFILES);fileDrop->fWide=TRUE;std::copy(filename.begin(),filename.end(),reinterpret_cast<wchar_t*>(reinterpret_cast<char*>(fileDrop)+sizeof(DROPFILES)));GlobalUnlock(memory);FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};STGMEDIUM medium{};medium.tymed=TYMED_HGLOBAL;medium.hGlobal=memory;Require(SUCCEEDED(data->SetData(&format,&medium,TRUE)),"OLE file format publication failed");POINT point{37,29};ClientToScreen(dropWindow,&point);POINTL screen{point.x,point.y};DWORD effect=DROPEFFECT_COPY;Require(SUCCEEDED(native.NativeReceiver()->DragEnter(data,0,screen,&effect))&&effect==DROPEFFECT_COPY,"Native viewport must accept file URL drag");effect=DROPEFFECT_COPY;Require(SUCCEEDED(native.NativeReceiver()->Drop(data,0,screen,&effect))&&effect==DROPEFFECT_COPY&&received.size()==1&&received[0].toStdWString()==filename&&receivedPoint==QPoint(37,29),"Native OLE drop must deliver the exact asset path and viewport client position");allowed=false;effect=DROPEFFECT_COPY;native.NativeReceiver()->DragEnter(data,0,screen,&effect);Require(effect==DROPEFFECT_NONE,"Run/export must reject native viewport drops");data->Release();
 ViewportGizmo gizmo(project,&owner);Camera camera;camera.LookAt({8,5,-10},{0,1,0});EngineStatus status;status.renderWidth=1920;status.renderHeight=1080;auto matrix=camera.GetViewProjection(1920.f/1080);std::copy(&matrix.m[0][0],&matrix.m[0][0]+16,status.viewProjection.begin());auto eye=camera.GetPosition(),f=camera.GetForward();status.cameraPosition={eye.x,eye.y,eye.z};status.cameraForward={f.x,f.y,f.z};status.cameraFov=camera.GetFov();gizmo.Update(status,&owner,true);Require(gizmo.SymbolCount()==3,"Point/spot/camera shapes missing");project.session.selected=0;gizmo.Update(status,&owner,true);Require(gizmo.isVisible()&&gizmo.SymbolCount()==3,"Node shapes must stay visible with no selection");std::array<float,3> position;Require(gizmo.Placement({500,500},position)&&std::abs(position[1])<.001f,"Viewport drop must intersect Y=0 floor");
 // B-5 material graph: editor link edits, cycle rejection, add node, save; the inspector field assigns the graph.
 {const auto file=project.root/"Assets"/"Materials"/"Test.e999matgraph";std::filesystem::create_directories(file.parent_path());MaterialGraph::Starter().Save(file);int saves=0;
  {MaterialGraphEditor editor(file,project.root,&owner);editor.saved=[&]{++saves;};
   Require(editor.Edit([](MaterialGraph& g){g.Node(14)->values["metallic"]="3";}),"Graph link edit failed");
   const auto before=editor.Graph();Require(!editor.Edit([](MaterialGraph& g){g.Node(3)->values["uv"]="12";})&&editor.Graph()==before,"Graph cycle was not rejected");
   QApplication::processEvents();auto* view=editor.findChild<QGraphicsView*>("graphView");Require(view&&view->scene()->items().size()>14*3,"Graph view did not draw the nodes");
   auto* type=editor.findChild<QComboBox*>("graphNodeType");auto* add=editor.findChild<QPushButton*>("graphAddNode");Require(type&&add,"Graph editor controls missing");type->setCurrentText("checker");add->click();QApplication::processEvents();
   Require(editor.Graph().nodes.size()==15&&editor.Graph().nodes.back().type=="checker","Add node failed");Require(editor.Save()&&saves==1&&!editor.Dirty()&&MaterialGraph::Load(file)==editor.Graph(),"Graph save failed");}
  project.Add(0);tools.Sync(false,true);auto* field=inspector.findChild<QComboBox*>("materialGraph");Require(field,"Material graph field missing");const int index=field->findData(QString("Assets/Materials/Test.e999matgraph"));Require(index>0,"Graph asset not listed");
  field->setCurrentIndex(index);field->activated(index);Require(project.Selected()->materialGraph=="Assets/Materials/Test.e999matgraph","Inspector did not assign the graph");}
 // Script values (project format 13): `param` lines become Inspector rows; an edit stores only the changed value on every
 // selected object with the same script, typing the default clears it, stale values offer Clear; hierarchy search filters.
 {const auto parsed=ParseScriptParams("param :speed, 5.0, 0..20 # m/s\n  param(:lives, 3)\nparam :god, false\nparam :title, 'Hero'\nparam :mode, :fast\nparam :speed, 9\n# param :off, 1\nx = param :inline, 2\n");
  Require(parsed.size()==5&&parsed[0].kind==ScriptParam::Float&&parsed[0].ranged&&parsed[0].max==20&&parsed[1].kind==ScriptParam::Integer&&parsed[2].kind==ScriptParam::Bool&&parsed[3].kind==ScriptParam::Text&&parsed[3].defaultValue=="Hero"&&parsed[4].defaultValue=="fast","Script param parsing failed");
  std::filesystem::create_directories(project.root/"Scripts");{std::ofstream(project.root/"Scripts"/"Mover.rb")<<"param :speed, 5.0, 0..20\nparam :lives, 3\n";}
  project.Add(0);const auto first=project.Selected()->id;project.Selected()->script="Mover.rb";project.Selected()->name="MoverA";project.Add(0);const auto second=project.Selected()->id;project.Selected()->script="Mover.rb";project.Commit();
  project.session.selected=first;tools.Sync(false,true);auto* objects=hierarchy.findChild<QTreeWidget*>("sceneObjects");for(auto* item:objects->findItems("*",Qt::MatchWildcard|Qt::MatchRecursive))if(item->data(0,Qt::UserRole).toULongLong()==second)item->setSelected(true);
  auto* speed=inspector.findChild<QDoubleSpinBox*>("param_speed");Require(speed&&speed->maximum()==20&&speed->value()==5&&inspector.findChild<QSpinBox*>("param_lives"),"Script value rows missing");
  speed->setValue(7.5);QMetaObject::invokeMethod(speed,"editingFinished",Qt::DirectConnection);Require(project.Find(first)->scriptParams=="speed=7.5"&&project.Find(second)->scriptParams=="speed=7.5","Script value was not stored on the selection");
  QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);speed=inspector.findChild<QDoubleSpinBox*>("param_speed");Require(speed&&speed->value()==7.5,"Script value row did not show the stored value");
  const auto text=project.Serialize();Require(text.rfind("E999STUDIO 13",0)==0,"Script values did not select format 13");{ProjectDocument loaded;loaded.LoadText(text,project.file);Require(loaded.session.objects==project.session.objects,"Format 13 round trip changed objects");}
  tools.Undo();Require(project.Find(first)->scriptParams.empty(),"Script value edit must be one undo");tools.Redo();
  QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);speed=inspector.findChild<QDoubleSpinBox*>("param_speed");speed->setValue(5);QMetaObject::invokeMethod(speed,"editingFinished",Qt::DirectConnection);Require(project.Find(first)->scriptParams.empty(),"Typing the default must clear the stored value");
  project.Find(first)->scriptParams="gone=1\nspeed=2";tools.RefreshScriptParams();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);auto* clear=inspector.findChild<QPushButton*>("clearUnusedParams");Require(clear,"Stale script values not offered for clearing");clear->click();Require(project.Find(first)->scriptParams=="speed=2","Clear unused removed the wrong values");
  auto* search=hierarchy.findChild<QLineEdit*>("sceneSearch");Require(search,"Hierarchy search missing");search->setText("movera");int shown=0;for(auto* item:objects->findItems("*",Qt::MatchWildcard|Qt::MatchRecursive))if(!item->isHidden())++shown;Require(shown==1,"Hierarchy search did not filter");search->setText("mover.rb");shown=0;for(auto* item:objects->findItems("*",Qt::MatchWildcard|Qt::MatchRecursive))if(!item->isHidden())++shown;Require(shown==2,"Hierarchy search must match the script name");search->clear();
  for(auto id:{first,second})project.Find(id)->scriptParams.clear();project.Commit();tools.Sync(false,true);} // later checks expect older formats
 // Character creator stage 1: category pages, a slider edit rebuilds the skeleton, save, export model.
 {const auto file=project.root/"Assets"/"Characters"/"Hero.e999body";std::filesystem::create_directories(file.parent_path());HumanBody hero;hero.name="Hero";hero.Save(file);int saves=0;
  {CharacterCreator creator(file,project.root,&owner);creator.saved=[&]{++saves;};
   auto* categories=creator.findChild<QListWidget*>("characterCategories");auto* pages=creator.findChild<QStackedWidget*>("characterPages");auto* bones=creator.findChild<QTreeWidget*>("characterBones");
   Require(categories&&pages&&bones&&categories->count()==int(BodyCategories().size())&&pages->count()==categories->count(),"Character creator pages missing");
   categories->setCurrentRow(3);Require(pages->currentIndex()==3,"Category list did not switch the page");
   auto* stature=creator.findChild<QSlider*>("characterSlider_stature");Require(stature,"Stature slider missing");stature->setValue(stature->maximum());
   Require(std::abs(creator.Body().Value("stature")-2.10f)<1e-4f&&creator.Dirty(),"Stature slider did not change the body");
   Require(!creator.Set("stature",5)&&std::abs(creator.Body().Value("stature")-2.10f)<1e-4f,"Out-of-range value was not refused");
   Require(bones->topLevelItemCount()==1&&bones->topLevelItem(0)->text(0)=="pelvis","Skeleton tree not built");
   // presets, parts slots, colours and the generated 3D preview
   auto* presets=creator.findChild<QListWidget*>("characterPresets");auto* apply=creator.findChild<QPushButton*>("characterPresetApply");Require(presets&&apply&&presets->count()>=int(BodyPresets().size()),"Preset list missing");
   presets->setCurrentRow(1);apply->click();Require(std::abs(creator.Body().Value("sex")-BodyPresets()[1].body.Value("sex"))<1e-5f&&creator.Body().name=="Hero","Preset did not apply (or renamed the body)");
   auto* top=creator.findChild<QComboBox*>("characterSlot_top");Require(top,"Top slot missing");top->setCurrentIndex(top->findData(QString("top_tshirt")));
   Require(std::any_of(creator.Body().parts.begin(),creator.Body().parts.end(),[](const BodyPart& p){return p.id=="top_tshirt";}),"Top slot did not add the part");
   Require(creator.SetColor("iris",{.1f,.4f,.6f})&&creator.Body().Color("iris")[2]>.59f,"Iris colour not set");
   const auto& preview=creator.Preview();Require(preview.triangles>8000&&preview.model.objects.size()>=6,"3D preview not generated");
   Require(creator.SavePreset("Hero look")&&std::filesystem::exists(project.root/"Assets/Characters/Presets/Hero look.e999body"),"Preset save failed");
   if(const char* capture=std::getenv("E999_CAPTURE_DIR")){creator.resize(1500,900);creator.show();categories->setCurrentRow(1);QApplication::processEvents();creator.grab().save(QString::fromUtf8(capture)+"/character-creator.png");
    categories->setCurrentRow(0);if(auto* views=creator.findChild<QTabWidget*>("characterViews"))views->setCurrentIndex(1);QApplication::processEvents();creator.grab().save(QString::fromUtf8(capture)+"/character-creator-skeleton.png");}
   Require(creator.Save()&&saves>=1&&!creator.Dirty()&&HumanBody::Load(file).parts==creator.Body().parts,"Character save failed");
   const auto model=creator.ExportModel();Require(!model.empty()&&std::filesystem::exists(model),"Character model export failed");
   const auto exported=E999File::Load(model);Require(exported.bones.size()==BuildSkeleton(creator.Body()).bones.size()&&exported.objects.size()>=6,"Exported character incomplete");
   const auto glb=creator.ExportGlb();Require(!glb.empty()&&std::filesystem::file_size(glb)>100000&&glb.parent_path().filename()=="Blender","Blender export failed");}}
 // Audio source node: inspector clip / volume / bus, project format 11 round trip.
 {std::filesystem::create_directories(project.root/"Assets/Audio");{std::ofstream wav(project.root/"Assets/Audio/Tone.wav",std::ios::binary);wav<<"RIFF";}
  project.AddNode(8);tools.Sync(false,true);Require(project.Selected()->primitive==8&&project.Selected()->name=="Audio source","Audio source node not added");
  auto* clip=inspector.findChild<QComboBox*>("audioClip");Require(clip,"Audio clip field missing");const int index=clip->findData(QString("Assets/Audio/Tone.wav"));Require(index>0,"Audio asset not listed");clip->setCurrentIndex(index);clip->activated(index);
  auto* volume=inspector.findChild<QDoubleSpinBox*>("audioVolume");volume->setValue(.5);QMetaObject::invokeMethod(volume,"editingFinished",Qt::DirectConnection);auto* bus=inspector.findChild<QComboBox*>("audioBus");bus->setCurrentIndex(1);bus->activated(1);
  const auto& node=*project.Selected();Require(node.audio=="Assets/Audio/Tone.wav"&&node.audioVolume==.5f&&node.audioBus==1&&node.audioLoop&&node.audioAutoplay,"Audio inspector values not applied");
  const auto text=project.Serialize();Require(text.rfind("E999STUDIO 11",0)==0,"Audio source did not select format 11");ProjectDocument loaded;loaded.LoadText(text,project.file);Require(loaded.session.objects==project.session.objects,"Format 11 round trip changed objects");
  Require(project.UsesAsset("Assets/Audio/Tone.wav"),"Audio clip not tracked as a used asset");tools.Remove();}
 // Multi-selection: the changed field reaches every selected node; one undo restores them all.
 {project.Add(0);const auto a=project.Selected()->id;project.Add(0);const auto b=project.Selected()->id;project.session.selected=a;tools.Sync(false,true);
  auto* tree=hierarchy.findChild<QTreeWidget*>("sceneObjects");QTreeWidgetItem *itemA=nullptr,*itemB=nullptr;for(QTreeWidgetItemIterator it(tree);*it;++it){const auto id=(*it)->data(0,Qt::UserRole).toULongLong();if(id==a)itemA=*it;if(id==b)itemB=*it;}
  Require(itemA&&itemB,"Multi-selection items missing");tree->setCurrentItem(itemA);itemB->setSelected(true);Require(project.session.selected==a&&tree->selectedItems().size()==2,"Two nodes not selected");
  const auto bBefore=*project.Find(b);auto* rough=inspector.findChild<QDoubleSpinBox*>("roughness");rough->setValue(.8);QMetaObject::invokeMethod(rough,"editingFinished",Qt::DirectConnection);
  auto* px=inspector.findChild<QDoubleSpinBox*>("Position0");px->setValue(7);QMetaObject::invokeMethod(px,"editingFinished",Qt::DirectConnection);
  Require(std::abs(project.Find(a)->roughness-.8f)<1e-5f&&std::abs(project.Find(b)->roughness-.8f)<1e-5f&&project.Find(b)->position[0]==7&&project.Find(b)->position[1]==bBefore.position[1],"Multi-selection edit did not reach both nodes");
  tools.Undo();tools.Undo();Require(project.Find(b)->roughness==bBefore.roughness&&project.Find(b)->position==bBefore.position,"Multi-selection undo did not restore the other node");}
 // Asset browser icons: models get a kind icon, images a thumbnail.
 {std::filesystem::create_directories(project.root/"Assets/Textures");QImage red(64,32,QImage::Format_RGB32);red.fill(Qt::red);Require(red.save(QString::fromStdWString((project.root/"Assets/Textures/Red.png").wstring())),"Test image save failed");tools.RefreshAssets();
  auto* browser=assets.findChild<QTreeWidget*>("assetBrowser");QIcon floorIcon,imageIcon;for(int i=0;i<browser->topLevelItemCount();++i){auto* item=browser->topLevelItem(i);const auto path=item->data(0,Qt::UserRole).toString();if(path=="Assets/Primitives/BasicFloor.E999")floorIcon=item->icon(0);if(path=="Assets/Textures/Red.png")imageIcon=item->icon(0);}
  Require(!floorIcon.isNull()&&!imageIcon.isNull(),"Asset browser icons missing");const auto thumbnail=imageIcon.pixmap(32,32).toImage();Require(!thumbnail.isNull()&&qRed(thumbnail.pixel(thumbnail.width()/2,thumbnail.height()/2))>200,"Image thumbnail does not show the image");}
 // Material extras: inspector fields reach the project, project format 10 round-trips them and files
 // without extras keep the older format.
 {project.Add(0);tools.Sync(false,true);const auto before=project.Serialize();Require(before.rfind("E999STUDIO 9",0)==0,"Project without extras must stay format 9");
  auto spin=[&](const char* name){auto* s=inspector.findChild<QDoubleSpinBox*>(name);Require(s,(std::string("Inspector field missing: ")+name).c_str());return s;};
  auto check=[&](const char* name){auto* c=inspector.findChild<QCheckBox*>(name);Require(c,(std::string("Inspector check missing: ")+name).c_str());return c;};
  spin("Emissive RGB0")->setValue(4);spin("normalStrength")->setValue(.5);spin("alphaCutoff")->setValue(.3);spin("uvScale1")->setValue(3);
  {auto* mode=inspector.findChild<QComboBox*>("alphaMode");Require(mode,"Alpha mode field missing");mode->setCurrentIndex(2);mode->activated(2);}check("doubleSided")->setChecked(true);check("doubleSided")->clicked(true);check("meshShadow")->setChecked(false);check("meshShadow")->clicked(false);
  const auto& o=*project.Selected();Require(o.emissive[0]==4&&o.normalStrength==.5f&&std::abs(o.alphaCutoff-.3f)<1e-6f&&o.uvScale[1]==3&&o.alphaBlend&&!o.alphaMask&&o.doubleSided&&!o.castsShadow,"Inspector material extras not applied");
  const auto text=project.Serialize();Require(text.rfind("E999STUDIO 10",0)==0,"Material extras did not select format 10");
  ProjectDocument loaded;loaded.LoadText(text,project.file);Require(loaded.session.objects==project.session.objects,"Format 10 round trip changed objects");
  tools.Undo();tools.Undo();tools.Undo();tools.Undo();tools.Undo();tools.Undo();tools.Undo();tools.Undo();Require(!project.Selected()||!project.Selected()->MaterialExtras(),"Material extras undo failed");}
 {QString source="def configure_graphics\n  graphics.resolution = [1920, 1080]\n  # graphics.raster.ssr = false # note\nend\n";source=e999::WritePreset(source,"high");Require(source.contains("  graphics.preset = :high\n")&&source.indexOf("preset")<source.indexOf("resolution"),"Preset line not inserted first");
  source=e999::WritePreset(source,"low");Require(source.count("graphics.preset")==1&&source.contains(":low"),"Preset line not replaced");
  source=e999::WriteGraphicsLines(source,"raster",{{"ssr","true"},{"hdri_map","\"Assets/Sky.hdr\""}});source=e999::WriteGraphicsLines(source,"raster",{{"ssr","false"}});
  Require(source.contains("  graphics.raster.ssr = false\n")&&source.contains("# graphics.raster.ssr = false # note")&&source.contains("graphics.raster.hdri_map = \"Assets/Sky.hdr\"")&&source.endsWith("end\n"),"Graphics lines not written inside configure_graphics");
  /* No configure_graphics: the panel adds one at the top; `def configure_graphics()` and a trailing comment count; other forms are refused. */
  {const auto added=e999::WritePreset("def start\nend\n","high");Require(added.startsWith("def configure_graphics\n  graphics.preset = :high\nend\n")&&added.endsWith("def start\nend\n"),"configure_graphics not added");
   const auto parens=e999::WritePreset("def configure_graphics() # look\r\n  graphics.preset = :auto\r\nend\r\n","low");Require(parens.contains("graphics.preset = :low\r\n")&&parens.count("configure_graphics")==1,"def configure_graphics() not edited");
   QString why;try{e999::WritePreset("# note\ndef configure_graphics(scale)\nend\n","high");}catch(const std::exception& e){why=e.what();}Require(why.contains("line 2")&&why.contains("configure_graphics(scale)"),"configure_graphics with arguments was rewritten or not named");
   /* Files from other editors: doubled CR, a no-break space after the name, `end` at another indentation. */
   const auto doubled=e999::WritePreset(QString("def configure_graphics\r\r\n  graphics.preset = :auto\r\r\n  end\r\r\n"),"low");Require(doubled.contains(":low")&&doubled.count("configure_graphics")==1,"Doubled-CR Engine.rb not edited");
   const auto nbsp=e999::WritePreset(QString("def configure_graphics")+QChar(0xA0)+"\nend\n","medium");Require(nbsp.contains(":medium")&&nbsp.count("configure_graphics")==1,"No-break space after configure_graphics not accepted");
   why.clear();try{e999::WritePreset("def configure_graphics\n  if true\n    graphics.preset = :auto\n  end\n","high");}catch(const std::exception& e){why=e.what();}Require(why.contains("no matching `end`"),"Unclosed configure_graphics not reported");}
  /* The shipped template is CRLF with Korean comments. */
  {QFile shipped(QCoreApplication::applicationDirPath()+"/Assets/Studio/Engine.rb");Require(shipped.open(QIODevice::ReadOnly),"Assets/Studio/Engine.rb missing");const auto text=e999::WritePreset(QString::fromUtf8(shipped.readAll()),"low");Require(text.contains("graphics.preset = :low")&&text.count("def configure_graphics")==1,"Shipped Engine.rb preset not written");}
  // Per-line template: the preset rewrites each option line and the renderer switch, adds no preset line.
  QString lines="def configure_graphics\n  # graphics.preset = :ultra # note\n  graphics.use_rt = true # renderer\n  graphics.raster.ssr = true # reflections\n  graphics.rt.bounces = 3 # depth\n  graphics.rt.dlss_quality = :quality\nend\n";lines=e999::WritePreset(lines,"low");
  {// Graphics panel: a click / Enter writes the line at once (both profiles for the sky), an unchanged Enter writes nothing.
   const auto dockRoot=std::filesystem::temp_directory_path()/(L"GraphicsDock-"+std::to_wstring(GetCurrentProcessId()));std::filesystem::create_directories(dockRoot/"Scripts");
   {std::ofstream script(dockRoot/"Scripts/Engine.rb",std::ios::binary);script<<"def configure_graphics\n  graphics.raster.sky = false # note\n  graphics.rt.sky = false\n  graphics.rt.exposure = 0.0 # ev\nend\n";}
   e999::ProjectDocument dockProject;dockProject.root=dockRoot;e999::EngineControls dockControls;dockControls.renderer=e999::RendererMode::RayTracing;int writes=0,reloads=0;
   auto readScript=[&]{std::ifstream in(dockRoot/"Scripts/Engine.rb",std::ios::binary);return std::string((std::istreambuf_iterator<char>(in)),{});};
   QWidget dockParent;auto* graphicsDock=e999::CreateGraphicsDock(&dockParent,dockProject,dockControls,[](const QString&){},[]{},[&](const std::filesystem::path& path,const QByteArray&,const QByteArray& text){std::ofstream out(path,std::ios::binary);out.write(text.constData(),text.size());++writes;},[&]{++reloads;});
   graphicsDock->findChild<QCheckBox*>("graphicsSky")->click();auto text=readScript();Require(dockControls.rtSky&&text.find("graphics.raster.sky = true # note")!=std::string::npos&&text.find("graphics.rt.sky = true")!=std::string::npos&&writes==1&&reloads==1,"Sky checkbox was not saved to both profiles at once");
   auto* exposureBox=graphicsDock->findChild<QDoubleSpinBox*>("graphicsRtExposure");emit exposureBox->editingFinished();Require(writes==1,"Unchanged value rewrote Engine.rb");
   exposureBox->setValue(1.5);Require(dockControls.rtExposure==1.5f,"Spin box did not apply live");emit exposureBox->editingFinished();Require(readScript().find("graphics.rt.exposure = 1.5 # ev")!=std::string::npos&&writes==2,"Enter did not save the number");
   std::filesystem::remove_all(dockRoot);}
  Require(lines.contains("  graphics.use_rt = false # renderer\n")&&lines.contains("  graphics.raster.ssr = false # reflections\n")&&lines.contains("  graphics.rt.bounces = 1 # depth\n")&&lines.contains("  graphics.rt.dlss_quality = :performance\n")&&lines.contains("  # graphics.preset = :ultra # note\n")&&lines.count("graphics.preset")==1&&lines.endsWith("end\n"),"Per-line preset values not written");}
 {// Scene picking (viewport click, drop point, Drop to ground): primitives, a model, groups, skips.
  ProjectDocument scene;scene.Empty();scene.root=project.root;scene.file=project.root/"Pick.e999project";scene.session.assetRoot=project.root;scene.session.objects.clear();
  auto add=[&](std::uint64_t id,unsigned primitive,std::array<float,3> position,std::array<float,3> scale,std::uint64_t parent=0,std::string model={}){AuthoringObject o;o.id=id;o.primitive=primitive;o.position=position;o.scale=scale;o.parent=parent;o.model=model;o.name="N"+std::to_string(id);o.color={1,1,1};scene.session.objects.push_back(o);};
  add(1,0,{0,0,0},{8,1,8});add(2,1,{0,3,0},{1,1,1});add(3,3,{2,0,0},{1,1,1});add(4,0,{0,2,0},{1,1,1},3);add(5,2,{-20,1,0},{1,1,1},0,"Assets/Primitives/BasicFloor.E999");
  ScenePicker picker(scene);
  auto hit=picker.Cast({0,10,0},{0,-1,0});Require(hit&&hit->id==2&&std::abs(hit->point[1]-3.5f)<1e-4f&&hit->normal[1]>.99f,"Ray must hit the sphere top");
  hit=picker.Cast({0,10,0},{0,-2,0},100000,[](std::uint64_t id){return id==2;});Require(hit&&hit->id==1&&std::abs(hit->point[1]-.5f)<1e-4f&&std::abs(hit->distance-9.5f)<1e-4f,"Skip + unnormalised direction failed");
  hit=picker.Cast({0,-10,0},{0,1,0});Require(hit&&hit->id==1&&std::abs(hit->point[1]+.5f)<1e-4f&&hit->normal[1]<-.99f,"Normal must face the ray");
  Require(!picker.Cast({100,10,0},{0,-1,0}),"Empty space must miss");Require(!picker.Cast({0,10,0},{0,-1,0},3),"Max distance ignored");
  hit=picker.Cast({-20,5,0},{0,-1,0});Require(hit&&hit->id==5&&std::abs(hit->point[1]-1)<1e-4f,"Model triangles not hit");
  hit=picker.Cast({2,10,0},{0,-1,0});Require(hit&&hit->id==4&&std::abs(hit->point[1]-2.5f)<1e-4f,"Child of a moved group not hit in world space");
  Require(picker.ClickTarget(4,0)==3&&picker.ClickTarget(4,3)==4&&picker.ClickTarget(4,4)==4&&picker.ClickTarget(2,3)==2,"Click must pick the group first, then the child");
  auto box=picker.Bounds(3);Require(box&&std::abs(box->lo[1]-1.5f)<1e-4f&&std::abs(box->hi[0]-2.5f)<1e-4f,"Group bounds must cover its children");Require(!picker.Bounds(99),"Unknown id has no bounds");
  // Drop to ground: the group's cube and the raised sphere land on the floor top (0.5); the model floor has nothing below and drops to y = 0.
  scene.session.objects[1].position={0,7,0};auto moved=picker.DropToGround({3,2,5});Require(moved.size()==3,"Drop to ground moved the wrong count");
  Require(std::abs(picker.Bounds(3)->lo[1]-.5f)<1e-4f&&std::abs(scene.session.objects[2].position[1]+1)<1e-4f,"Group must rest on the floor");
  Require(std::abs(scene.session.objects[1].position[1]-1)<1e-4f,"Sphere must rest on the floor");Require(std::abs(picker.Bounds(5)->lo[1])<1e-4f,"Object above empty space drops to y = 0");
  Require(picker.DropToGround({2}).empty(),"Resting object moved again");
  scene.session.objects[3].rotation={0,0,0};scene.session.objects[2].scale={2,2,2};scene.session.objects[2].position={2,4,0};moved=picker.DropToGround({4});Require(moved.size()==1&&std::abs(picker.Bounds(4)->lo[1]-.5f)<1e-4f&&scene.session.objects[2].position[1]==4,"Child must drop alone in world space under a scaled parent");} std::cout<<"Command palette / Scene picking / Audio source node + format 11 / Multi-selection edit / Asset icons / Material extras inspector + format 10 / Material graph editor / inspector graph / Immediate inspector / grouped undo redo / real plane asset / native URL drag / positioned placement / OLE target / point spot camera shapes / deselected helper visibility / ground ray passed\n";return 0;
 {// Sequencer (.e999seq): shots, blends, rails, object keys, preview hooks, save checks.
  QTemporaryDir seqDir;Require(seqDir.isValid(),"Temporary folder for the sequencer test");const auto seqRoot=std::filesystem::path(seqDir.path().toStdWString());
  std::filesystem::create_directories(seqRoot/"Assets"/"Cutscenes");std::filesystem::create_directories(seqRoot/"Assets"/"FX");const auto seqFile=seqRoot/"Assets"/"Cutscenes"/"Intro.e999seq";
  {std::ofstream out(seqFile,std::ios::binary);out<<QJsonDocument(SequenceEditor::Starter(12)).toJson().toStdString();}
  auto* seq=new SequenceEditor(seqFile,nullptr);std::array<float,9> door{1,0,0,0,0,0,1,1,1};int cameraCalls=0;std::map<std::uint64_t,std::array<float,9>> previewed;bool restored=false;
  seq->viewPose=[]{return std::optional<std::array<float,6>>(std::array<float,6>{0,2,-10,0,2,-5});};
  seq->previewCamera=[&](const std::array<float,3>&,const std::array<float,3>&){++cameraCalls;};
  seq->object=[&](std::uint64_t id)->std::optional<std::array<float,9>>{if(id!=7)return std::nullopt;return door;};
  seq->selectedObject=[]{return std::uint64_t(7);};seq->objectName=[](std::uint64_t){return QString("Door");};
  seq->previewObjects=[&](const std::map<std::uint64_t,std::array<float,9>>& poses){if(poses.empty())restored=true;else previewed=poses;};
  seq->SetTime(0);seq->Add("shot");auto shot=seq->Item({"shots",0,-1});Require(shot.value("end").toDouble()==3&&cameraCalls>0,"New shot must span 3 s and preview the camera");
  for(const QString& field:{QString("focus"),QString("fov")}){
   auto* add=seq->findChild<QPushButton*>("sequenceToggle_"+field);
   Require(add,"Missing shot lens control");add->click();
   auto* end=seq->findChild<QDoubleSpinBox*>("sequenceField_"+field+"1");
   Require(end,"Missing lens end key");end->setValue(field=="focus"?4.:45.);
   QMetaObject::invokeMethod(end,"editingFinished",Qt::DirectConnection);
   Require(seq->Item({"shots",0,-1}).value(field).toArray().at(1).toDouble()==end->value(),"Shot lens key not saved");
  }
  shot["eye"]=QJsonArray{QJsonArray{0,2,-10},QJsonArray{10,2,-10}};shot["ease"]="linear";seq->SetItem({"shots",0,-1},shot);
  auto pose=seq->CameraAt(1.5);Require(pose&&std::abs(pose->first[0]-5)<1e-4f&&std::abs(pose->second[2]+5)<1e-4f,"Straight shot midpoint wrong");
  seq->SetTime(3,false);seq->Add("shot");auto second=seq->Item({"shots",1,-1});second["eye"]=QJsonArray{QJsonArray{0,5,0},QJsonArray{0,5,0}};second["blend"]=1.0;second["ease"]="linear";seq->SetItem({"shots",1,-1},second);
  pose=seq->CameraAt(3.5);Require(pose&&std::abs(pose->first[0]-5)<1e-3f&&std::abs(pose->first[1]-3.5f)<1e-3f,"Blend must start from the previous shot");
  pose=seq->CameraAt(5);Require(pose&&std::abs(pose->first[1]-5)<1e-4f&&std::abs(pose->first[0])<1e-4f,"Blend must end at the shot's own pose");Require(!seq->CameraAt(6.5),"Gap between shots must have no camera");
  seq->SetTime(7,false);seq->Add("rail");pose=seq->CameraAt(9);Require(pose&&pose->second[2]>pose->first[2]&&pose->first[2]>-10&&pose->first[2]<-6,"Rail must move forward and look along the path");
  seq->SetTime(0,false);seq->Add("key");door={1,4,0,0,0,0,1,1,1};seq->SetTime(2,false);seq->Add("key");
  Require(seq->Data().value("keys").toArray().size()==1&&seq->Data().value("keys").toArray()[0].toObject().value("keys").toArray().size()==2,"Two keys on one object expected");
  door={1,0,0,0,0,0,1,1,1};seq->SetTime(1);Require(previewed.count(7)&&std::abs(previewed[7][1]-2)<1e-4f,"Eased key midpoint wrong");
  seq->Add("signal");seq->Add("fx");seq->Add("shake");Require(seq->Save()&&!seq->Dirty(),"Valid sequence must save");
  {std::ifstream in(seqFile,std::ios::binary);std::string text((std::istreambuf_iterator<char>(in)),{});const auto saved=QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
   Require(saved.value("version").toInt()==1&&saved.value("shots").toArray().size()==3&&saved.value("signals").toArray().size()==1&&saved.value("fx").toArray()[0].toObject().value("effect").toString()=="explosion","Saved sequence content wrong");}
  auto signal=seq->Item({"signals",0,-1});signal["t"]=50.0;seq->SetItem({"signals",0,-1},signal);seq->Changed();Require(!seq->Save(),"Signal past the end must not save");
  signal["t"]=1.0;seq->SetItem({"signals",0,-1},signal);Require(seq->Save(),"Fixed sequence must save");seq->close();Require(restored,"Closing the sequencer must restore previewed objects");
  // Effect editor (.e999fx): presets, particle sources, fields, preview reference, save checks.
  Require(VfxEditor::Presets().size()==5&&VfxEditor::Preset("explosion").value("particles").toArray().size()==2,"Effect presets missing");
  const auto fxFile=seqRoot/"Assets"/"FX"/"Boom.e999fx";{std::ofstream out(fxFile,std::ios::binary);out<<QJsonDocument(VfxEditor::Preset("sparks")).toJson().toStdString();}
  auto* fx=new VfxEditor(fxFile,nullptr);QString played;fx->preview=[&](const QString& path){played=path;};
  fx->ApplyPreset("magic");Require(fx->Dirty()&&fx->Data().value("particles").toArray()[0].toObject().contains("system")&&fx->Data().contains("flash"),"Magic preset not applied");
  fx->AddParticles();Require(fx->Data().value("particles").toArray().size()==3,"Particle entry not added");fx->Show("particles:2");
  fx->findChild<QComboBox*>("vfxParticleSource")->setCurrentText("blood");Require(fx->Data().value("particles").toArray()[2].toObject().value("preset").toString()=="blood","Particle source not changed");
  auto* countField=fx->findChild<QSpinBox*>("vfxField_count");Require(countField,"Count field missing");countField->setValue(300);emit countField->editingFinished();Require(fx->Data().value("particles").toArray()[2].toObject().value("count").toInt()==300,"Count not stored");
  fx->findChild<QPushButton*>("vfxPreview")->click();Require(played=="Assets/FX/Boom.e999fx"&&!fx->Dirty(),"Preview must save and pass the Assets reference");
  fx->Data()["sound"]=QJsonObject{{"path","C:/x.wav"}};Require(!fx->Save(),"Sound outside Assets must not save");fx->Data().remove("sound");Require(fx->Save(),"Effect must save");fx->close();
 }
 {// 1.4 Assets window: folder tree, thumbnail grid, shared selection, drag URLs, search, Materials and Import tabs.
  QImage red(8,8,QImage::Format_RGB32);red.fill(Qt::red);std::filesystem::create_directories(project.root/"Assets"/"Textures");red.save(QString::fromStdWString((project.root/"Assets"/"Textures"/"Red.png").wstring()));
  std::filesystem::create_directories(project.root/"Assets"/"FX"/"Deep");{std::ofstream boom(project.root/"Assets"/"FX"/"Deep"/"Boom.e999fx");boom<<"{\"version\":1}";}
  std::filesystem::create_directories(project.root/"Assets"/"Materials");MaterialGraph::Starter().Save(project.root/"Assets"/"Materials"/"Window.e999matgraph");
  QWidget windowOwner;auto* hostH=new QWidget(&windowOwner);auto* hostI=new QWidget(&windowOwner);auto* hostA=new QWidget(&windowOwner);SceneTools windowTools(project,hostH,hostI,hostA);windowTools.Sync(false,true);windowTools.RefreshAssets();
  auto* assetsWindow=new AssetsWindow(windowTools,project,hostA,&windowOwner);
  auto* folders=assetsWindow->findChild<QTreeWidget*>("assetFolders");Require(folders&&folders->topLevelItemCount()==2&&folders->topLevelItem(0)->data(0,Qt::UserRole).toString()=="Assets","Folder tree root must be Assets");
  Require(folders->topLevelItem(0)->isExpanded()&&folders->topLevelItem(0)->childCount()>0&&!folders->topLevelItem(0)->child(0)->isExpanded(),"Top-level folders must start collapsed");
  auto* grid=assetsWindow->findChild<QListWidget*>("assetGrid");Require(grid,"Asset grid missing");
  auto listed=[&]{QStringList out;for(int i=0;i<grid->count();++i)out<<grid->item(i)->data(Qt::UserRole).toString();return out;};
  Require(listed().contains("Assets/Textures")&&listed().contains("Assets/Primitives"),"Root grid must list the folders");
  assetsWindow->ShowFolder("Assets/Primitives");Require(listed().contains("Assets/Primitives/BasicFloor.E999")&&!listed().contains("Assets/Textures/Red.png"),"Folder grid must list only its files");
  for(int i=0;i<grid->count();++i)if(grid->item(i)->data(Qt::UserRole).toString()=="Assets/Primitives/BasicFloor.E999")grid->setCurrentRow(i);
  auto* source=hostA->findChild<QTreeWidget*>("assetBrowser");Require(source&&source->isHidden()&&source->currentItem()&&source->currentItem()->data(0,Qt::UserRole).toString()=="Assets/Primitives/BasicFloor.E999","Grid selection must select the asset");
  Require(assetsWindow->Select("Assets/FX/Deep/Boom.e999fx")&&assetsWindow->Folder()=="Assets/FX/Deep"&&grid->currentItem()&&grid->currentItem()->data(Qt::UserRole).toString()=="Assets/FX/Deep/Boom.e999fx","Selecting an asset must open its folder");
  std::unique_ptr<QMimeData> dragged(grid->model()->mimeData({grid->model()->index(grid->currentRow(),0)}));Require(dragged&&dragged->urls().size()==1&&dragged->urls()[0].toLocalFile().endsWith("Boom.e999fx"),"Grid drag must carry the file");
  auto* filter=assetsWindow->findChild<QLineEdit*>("assetFilter");Require(filter,"Filter missing");filter->setText("Red.png");Require(grid->count()==1&&grid->item(0)->data(Qt::UserRole).toString()=="Assets/Textures/Red.png","Filter must show search results");
  filter->clear();Require(folders->topLevelItemCount()==2&&grid->count()>0,"Clearing the filter must restore the folder view");
  assetsWindow->Tabs()->setCurrentIndex(2);auto* textures=assetsWindow->findChild<QListWidget*>("materialTextures");auto* graphs=assetsWindow->findChild<QListWidget*>("materialGraphList");
  Require(textures&&graphs&&textures->count()>=1&&graphs->count()>=1,"Materials tab must list textures and graphs");
  textures->setCurrentRow(0);Require(source->currentItem()&&source->currentItem()->data(0,Qt::UserRole).toString().endsWith(".png"),"Texture pick must select it");
  Require(assetsWindow->findChild<QWidget*>("assetDropZone")&&assetsWindow->findChild<QToolButton*>("importAssetsButton"),"Import tab controls missing");
  // Built-in pack: the editor's read-only library beside the project's assets, no camera icons in the asset header.
  Require(!hostA->findChild<QToolButton*>("addCameraTool")&&!hostA->findChild<QToolButton*>("viewCameraTool"),"Camera icons must not sit in the asset header");
  const auto pack=BuiltInAssets();auto packItem=[&](const QString& title){for(const auto& a:pack)if(a.title==title)return a;throw std::runtime_error("Built-in pack lacks "+title.toStdString());};
  const auto flyer=packItem("Free-fly camera");Require(flyer.primitive==6&&flyer.behaviour=="FreeFlyCamera.rb"&&flyer.category=="Cameras"&&packItem("Cube").primitive==0&&packItem("Spot light").primitive==5,"Built-in pack entries wrong");
  BuiltInAsset found;Require(FindBuiltInAsset(flyer.file,found)&&found.title==flyer.title&&!FindBuiltInAsset(QString::fromStdWString((project.root/"Assets"/"FX"/"Deep"/"Boom.e999fx").wstring()),found),"Built-in lookup must accept only library files");
  assetsWindow->Tabs()->setCurrentIndex(0);Require(folders->topLevelItemCount()==2&&folders->topLevelItem(1)->data(0,Qt::UserRole).toString()=="Built-in","Built-in pack must be its own root folder");
  assetsWindow->ShowFolder("Built-in/Cameras");Require(grid->count()==3&&grid->item(0)->data(Qt::UserRole+2).toBool(),"Built-in camera folder must list the pack cameras");
  int flyRow=-1;for(int i=0;i<grid->count();++i)if(grid->item(i)->text()=="Free-fly camera")flyRow=i;Require(flyRow>=0,"Free-fly camera missing from the grid");
  std::unique_ptr<QMimeData> packDrag(grid->model()->mimeData({grid->model()->index(flyRow,0)}));Require(packDrag&&packDrag->urls().size()==1&&QFileInfo(packDrag->urls()[0].toLocalFile())==QFileInfo(flyer.file),"Built-in drag must carry the library file");
  filter->setText("walking");Require(grid->count()==1&&grid->item(0)->text()=="Walking camera","Search must find built-in items");filter->clear();
  const auto before=project.session.objects.size();const std::array<float,3> ground{3,0,2};windowTools.AddBuiltIn(flyer,&ground);
  auto* placed=project.Selected();Require(project.session.objects.size()==before+1&&placed&&placed->primitive==6&&placed->name=="Free-fly camera"&&placed->script=="FreeFlyCamera.rb"&&std::abs(placed->position[1]-1.6f)<1e-4f,"Built-in camera must be placed with its behaviour");
  Require(std::filesystem::exists(project.root/"Scripts"/"FreeFlyCamera.rb"),"Behaviour script must be copied into the project");
  windowTools.AddBuiltIn(packItem("Cube"),&ground);Require(project.Selected()->primitive==0&&std::abs(project.Selected()->position[1]-.5f)<1e-4f,"Built-in cube must rest on the drop point");
 }
 }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
