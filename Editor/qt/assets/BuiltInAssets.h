#pragma once
#include <QString>
#include <vector>
namespace e999 {
/* Built-in asset pack: ready-made scene objects shipped with the editor (read-only, <editor>/Assets/Studio/Library),
   kept apart from the project's own assets (<project>/Assets). Each <Category>/<Title>.e999node is JSON:
   {"version":1,"title":"Free-fly camera","kind":"camera","behaviour":"FreeFlyCamera.rb","description":"..."}.
   kind: cube, sphere, point_light, spot_light, camera, decal, audio_source. behaviour: optional Assets/Studio/Behaviours
   script copied into the project's Scripts/ and attached when the object is placed. */
struct BuiltInAsset{QString file,category,title,behaviour,description,icon;unsigned primitive=0;
 // "Built-in/Cameras/Free-fly camera": the path shown in the Assets browser.
 QString Path()const{return "Built-in/"+category+"/"+title;}};
// Library folder (the editor's Assets/Studio/Library; E999_LIBRARY overrides it for tests).
QString BuiltInLibraryFolder();
// Every built-in asset, sorted by category then title; read from disk on each call (a few small files).
std::vector<BuiltInAsset> BuiltInAssets();
// The built-in asset stored in `file` (an absolute .e999node path inside the library); false for any other file.
bool FindBuiltInAsset(const QString& file,BuiltInAsset& asset);
}
