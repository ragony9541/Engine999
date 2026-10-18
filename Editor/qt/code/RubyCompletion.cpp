#include "RubyCompletion.h"
#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <map>
namespace e999 {
namespace {
// API words from the shipped Studio scripts, read once per folder.
const QStringList& ApiWords(const std::filesystem::path& folder){
 static std::map<std::filesystem::path,QStringList> cache;auto found=cache.find(folder);if(found!=cache.end())return found->second;
 QSet<QString> words;
 for(const char* service:{"graphics","physics","input","camera","scene","debug","state","audio","ui","animation","skeletal","gameplay","net","sequencer","fluid","entity","raster","rt",
  "start","update","on_collision","configure_graphics","true","false","nil","def","end","elsif","unless","while","return","each","each_with_index","attr_accessor"})words.insert(service);
 static const QSet<QString> internal{"initialize","method_missing","respond_to_missing?","assign","validate","validate_bool","commands","changes","drain","profile","levels","events","end_frame","font_update","input_tick","navigate","shown_color","text_assign","gamepad_assign"};
 const QRegularExpression method("\\bdef\\s+(?:self\\.)?([a-z_][A-Za-z0-9_]*[?!=]?)"),keys("KEYS=%i\\[([^\\]]*)\\]"),symbol("([a-z_][a-z0-9_]*)");
 for(const char* file:{"GameServices.rb","Gameplay.rb","Worker.rb"}){
  QFile input(QString::fromStdWString((folder/file).wstring()));if(!input.open(QIODevice::ReadOnly))continue;const QString text=QString::fromUtf8(input.readAll());
  for(auto it=method.globalMatch(text);it.hasNext();){auto name=it.next().captured(1);if(name.endsWith('='))name.chop(1);if(!internal.contains(name)&&!name.startsWith('_'))words.insert(name);}
  // Graphics settings: flat keys and their graphics.rt.* names (rt_ prefix removed).
  for(auto it=keys.globalMatch(text);it.hasNext();){const auto list=it.next().captured(1);for(auto word=symbol.globalMatch(list);word.hasNext();){auto key=word.next().captured(1);words.insert(key);if(key.startsWith("rt_"))words.insert(key.mid(3));}}
 }
 QStringList sorted(words.begin(),words.end());sorted.removeIf([](const QString& word){return word.size()<3;});sorted.sort();
 return cache.emplace(folder,sorted).first->second;
}
}
QStringList RubyCompletionWords(const QString& document,const std::filesystem::path& studioScripts){
 QSet<QString> words;for(const auto& word:ApiWords(studioScripts))words.insert(word);
 static const QRegularExpression identifier("[A-Za-z_][A-Za-z0-9_]{2,}[?!]?");
 for(auto it=identifier.globalMatch(document);it.hasNext();)words.insert(it.next().captured(0));
 QStringList sorted(words.begin(),words.end());sorted.sort(Qt::CaseInsensitive);return sorted;
}
QString RubyCompletionPrefix(const QString& text,int position){
 position=std::clamp(position,0,int(text.size()));int start=position;
 if(start>0&&(text[start-1]=='?'||text[start-1]=='!'))--start;
 while(start>0&&(text[start-1].isLetterOrNumber()||text[start-1]=='_'))--start;
 if(start<position&&text[start].isDigit())return {};
 return text.mid(start,position-start);
}
}
