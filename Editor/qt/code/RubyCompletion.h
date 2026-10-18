#pragma once
#include <QString>
#include <QStringList>
#include <filesystem>
namespace e999 {
// Words for the script editor's completion popup: Engine999 script services, their methods
// ("def" names in Assets/Studio/*.rb), graphics settings keys (graphics.raster.* / graphics.rt.*)
// and identifiers already in the document. Sorted, unique, at least 3 characters.
QStringList RubyCompletionWords(const QString& document,const std::filesystem::path& studioScripts);
// The identifier being typed that ends at position (letters, digits, _, trailing ? or !).
QString RubyCompletionPrefix(const QString& text,int position);
}
