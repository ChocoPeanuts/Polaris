#include "GUI/sil_editor.hpp"
#include <QApplication>
#include <QTextBlock>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QMenu>
#include <QPainter>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSyntaxHighlighter>

namespace polaris::desktop {
namespace {
class CodeHighlight final : public QSyntaxHighlighter {
public:explicit CodeHighlight(QTextDocument* document):QSyntaxHighlighter(document){}
protected:void highlightBlock(const QString& line) override {
    const bool dark=document()->defaultStyleSheet().isEmpty()&&qApp->palette().color(QPalette::Base).lightness()<128;
    const QColor keyword=dark?QColor("#91c8ff"):QColor("#17569b"),comment=dark?QColor("#a2c997"):QColor("#48743a"),literal=dark?QColor("#efc58e"):QColor("#945419");
    static const QRegularExpression words(R"(\b(alignas|auto|bool|break|case|char|class|const|constexpr|continue|default|delete|do|double|else|enum|extern|false|float|for|if|inline|int|long|namespace|new|nullptr|private|protected|public|return|short|signed|sizeof|static|struct|switch|template|this|true|typedef|typename|union|unsigned|using|virtual|void|volatile|while)\b)");
    auto matches=words.globalMatch(line);while(matches.hasNext()){auto match=matches.next();setFormat(int(match.capturedStart()),int(match.capturedLength()),keyword);}
    static const QRegularExpression tokens(R"rx(/\*|//.*$|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')rx");
    int offset=0;setCurrentBlockState(0);
    if(previousBlockState()==1){int end=int(line.indexOf("*/"));if(end<0){setFormat(0,int(line.size()),comment);setCurrentBlockState(1);return;}setFormat(0,end+2,comment);offset=end+2;}
    while(offset<line.size()){
        auto match=tokens.match(line,offset);if(!match.hasMatch())break;int start=int(match.capturedStart()),length=int(match.capturedLength());
        if(match.captured()=="/*"){int end=int(line.indexOf("*/",start+2));if(end<0){setFormat(start,int(line.size())-start,comment);setCurrentBlockState(1);break;}length=end+2-start;setFormat(start,length,comment);}
        else setFormat(start,length,match.captured().startsWith("//")?comment:literal);offset=start+length;
    }
}
};
}
// A monospaced font that also has Japanese glyphs: with the system fixed font (no Japanese), the first Japanese
// comment made Qt scan every installed font for a fallback, which took about 1.5 s when the SIL page opened.
QFont sil_code_font(){
    static const QFont font=[](){QFont result=QFontDatabase::systemFont(QFontDatabase::FixedFont);
        for(const char* family:{"BIZ UDGothic","MS Gothic"})if(QFontDatabase::hasFamily(family)){result.setFamily(family);break;}
        result.setStyleHint(QFont::Monospace);return result;}();
    return font;
}
class SilLineNumbers final:public QWidget {
public:explicit SilLineNumbers(SilCodeEditor* editor):QWidget(editor),editor_(editor){}
protected:void paintEvent(QPaintEvent* event)override{editor_->paintNumbers(event);}
private:SilCodeEditor* editor_;
};
SilCodeEditor::SilCodeEditor(QWidget* parent):QPlainTextEdit(parent),numbers_(new SilLineNumbers(this)){
    setLineWrapMode(QPlainTextEdit::NoWrap);setFont(sil_code_font());setUndoRedoEnabled(false);setTabStopDistance(fontMetrics().horizontalAdvance(' ')*4);new CodeHighlight(document());
    connect(this,&QPlainTextEdit::blockCountChanged,this,[this](){updateMargin();});
    connect(this,&QPlainTextEdit::updateRequest,this,[this](const QRect& rect,int dy){if(dy)numbers_->scroll(0,dy);else numbers_->update(0,rect.y(),numbers_->width(),rect.height());if(rect.contains(viewport()->rect()))updateMargin();});updateMargin();
}
void SilCodeEditor::setFirstLine(int line){if(first_==line)return;first_=line;updateMargin();numbers_->update();}
void SilCodeEditor::paintNumbers(QPaintEvent* event){
    QPainter painter(numbers_);painter.fillRect(event->rect(),palette().color(QPalette::Window));painter.setPen(palette().color(QPalette::PlaceholderText));painter.setFont(font());
    auto block=firstVisibleBlock();int number=block.blockNumber();int top=qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
    while(block.isValid()&&top<=event->rect().bottom()){int height=qRound(blockBoundingRect(block).height());if(block.isVisible()&&top+height>=event->rect().top())painter.drawText(0,top,numbers_->width()-8,fontMetrics().height(),Qt::AlignRight,QString::number(number+first_));top+=height;block=block.next();++number;}
}
void SilCodeEditor::replaceText(const QString& text){
    auto old=toPlainText();if(old==text)return;qsizetype start=0,limit=std::min(old.size(),text.size());while(start<limit&&old[start]==text[start])++start;qsizetype tail=0;while(tail<limit-start&&old[old.size()-1-tail]==text[text.size()-1-tail])++tail;
    QSignalBlocker block(this);QTextCursor cursor(document());cursor.setPosition(int(start));cursor.setPosition(int(old.size()-tail),QTextCursor::KeepAnchor);cursor.insertText(text.mid(start,text.size()-tail-start));setTextCursor(cursor);updateMargin();numbers_->update();
}
void SilCodeEditor::openLine(int line,bool focus){QTextCursor cursor(document()->findBlockByNumber(std::clamp(line-1,0,blockCount()-1)));setTextCursor(cursor);if(!focus)return;centerCursor();setFocus(Qt::OtherFocusReason);}
void SilCodeEditor::resizeEvent(QResizeEvent* event){QPlainTextEdit::resizeEvent(event);positionNumbers();}
void SilCodeEditor::changeEvent(QEvent* event){QPlainTextEdit::changeEvent(event);if(event->type()==QEvent::PaletteChange){for(auto* highlighter:document()->findChildren<QSyntaxHighlighter*>())highlighter->rehighlight();numbers_->update();}if(event->type()==QEvent::FontChange)updateMargin();}
void SilCodeEditor::contextMenuEvent(QContextMenuEvent* event){
    std::unique_ptr<QMenu> menu(createStandardContextMenu());for(auto* action:menu->actions()){bool redo=action->objectName()=="edit-redo";if(!redo&&action->objectName()!="edit-undo")continue;action->disconnect();action->setEnabled(true);connect(action,&QAction::triggered,this,[this,redo](){if(history)history(redo);});}
    menu->exec(event->globalPos());
}
void SilCodeEditor::positionNumbers(){auto area=contentsRect();numbers_->setGeometry(area.left(),area.top(),margin(),area.height());}
int SilCodeEditor::margin()const{return 16+fontMetrics().horizontalAdvance('9')*std::max(3,int(QString::number(blockCount()+first_).size()));}
void SilCodeEditor::updateMargin(){setViewportMargins(margin(),0,0,0);positionNumbers();}
}
