#pragma once
#include <QDialog>
#include <QString>
#include <QStringList>
#include <functional>
#include <vector>
class QLineEdit;class QTreeWidget;
namespace e999 {
// One row of the command palette (Ctrl+P): a menu command, scene object, script, scene or asset.
struct PaletteEntry{QString kind,text,detail;std::function<void()> run;};
// Fuzzy match score of query in text: -1 = no match, higher = better. Case-insensitive subsequence; the
// first letter, word starts and consecutive letters score more, a plain substring most.
int PaletteScore(const QString& query,const QString& text);
// Ranks entries for a query. Prefix ">" keeps commands only, "@" scene objects only. An empty query lists
// recent entries (most recent first) and then commands. Returns entry indices, best first.
std::vector<int> PaletteRank(const std::vector<PaletteEntry>&,const QString& query,const QStringList& recent={},int limit=80);
class CommandPalette:public QDialog {
public:
 CommandPalette(QWidget* parent,std::vector<PaletteEntry> entries,QStringList recent);
 // The chosen entry (-1 when closed with Esc); runs nothing itself.
 int Chosen()const{return m_Chosen;}
 const PaletteEntry& Entry(int index)const{return m_Entries.at(size_t(index));}
 QLineEdit* Edit()const{return m_Edit;}
 // Picks the highlighted row as if Enter were pressed (tests).
 void Choose();
 int Rows()const;
protected:
 bool eventFilter(QObject*,QEvent*) override;
private:
 void Filter();QLineEdit* m_Edit=nullptr;QTreeWidget* m_List=nullptr;std::vector<PaletteEntry> m_Entries;QStringList m_Recent;int m_Chosen=-1;
};
// Key under which an entry is remembered in the recent list.
inline QString PaletteKey(const PaletteEntry& e){return e.kind+"\x1f"+e.text+"\x1f"+e.detail;}
}
