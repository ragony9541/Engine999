// configure_graphics lookup in Scripts/Engine.rb, shared by the Graphics and DLSS panels (and SharcDockTests, which
// links only the DLSS panel). Declared in GraphicsDock.h.
#include "GraphicsDock.h"
#include <QRegularExpression>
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
}
/* Engine.rb without a configure_graphics method (deleted or rewritten by hand): the Graphics panel adds an empty one
   at the top instead of refusing to save. Only called from a user's Graphics / DLSS panel change; the rest of the file stays. */
void ConfigureGraphicsBody(QString& source,int& start,int& end,QString& indent){
 QString problem;if(FindBody(source,start,end,indent,problem))return;if(!problem.isEmpty())throw std::runtime_error(problem.toStdString());
 const auto newline=source.contains("\r\n")?QString("\r\n"):QString("\n");source.insert(source.startsWith(QChar(0xFEFF))?1:0,"def configure_graphics"+newline+"end"+newline+newline);
 if(!FindBody(source,start,end,indent,problem))throw std::runtime_error("configure_graphics could not be added to Engine.rb.");}
}
