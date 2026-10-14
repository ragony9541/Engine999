#pragma once
#include "Engine/assets/E999File.h"
#include <algorithm>
#include <stdexcept>
#include <cmath>
namespace e999 {
// Value based drafts keep failed edits and Undo independent of the loaded GPU model.
class AnimationDocument {
public:
 ModelAsset model;
 std::vector<std::vector<AssetClip>> undo,redo;
 void Commit(ModelAsset next) { E999File::Validate(next);undo.push_back(model.clips);if(undo.size()>32)undo.erase(undo.begin());redo.clear();model.clips=std::move(next.clips); }
 bool Undo(){if(undo.empty())return false;redo.push_back(model.clips);model.clips=std::move(undo.back());undo.pop_back();return true;}
 bool Redo(){if(redo.empty())return false;undo.push_back(model.clips);model.clips=std::move(redo.back());redo.pop_back();return true;}
 static void Key(AssetClip& clip,unsigned bone,unsigned channel,AssetKey key,bool step=false){
  if(!std::isfinite(key.time)||key.time<0||key.time>clip.duration||channel>3)throw std::runtime_error("Key time is outside the clip.");
  auto track=std::find_if(clip.tracks.begin(),clip.tracks.end(),[&](auto& t){return t.bone==bone&&t.channel==channel;});
  if(track==clip.tracks.end()){clip.tracks.push_back({bone,channel,step,{}});track=clip.tracks.end()-1;}
  track->step=step;auto at=std::lower_bound(track->keys.begin(),track->keys.end(),key.time,[](auto& k,float t){return k.time<t;});
  if(at!=track->keys.end()&&std::abs(at->time-key.time)<.00001f)*at=key;else track->keys.insert(at,key);
 }
};
}
