#pragma once
#include "GUI/widgets.hpp"
#include <QPlainTextEdit>
namespace polaris::desktop {
QFont sil_code_font();// A monospaced font that also has Japanese glyphs.
class SilLineNumbers;
// The source editor. Undo and Redo are those of the window's history, as for every other input.
class SilCodeEditor final:public QPlainTextEdit {
public:
    std::function<void(bool redo)> history;
    explicit SilCodeEditor(QWidget* parent);
    void paintNumbers(QPaintEvent*);
    void setFirstLine(int line);// The number shown for the first line of the text.
    void replaceText(const QString&);// Replaces only the part that differs, so the view and the cursor stay at the change.
    void openLine(int line,bool focus=true);
protected:
    void resizeEvent(QResizeEvent*)override;void changeEvent(QEvent*)override;void contextMenuEvent(QContextMenuEvent*)override;
private:
    SilLineNumbers* numbers_;int first_=1;
    void positionNumbers();int margin()const;void updateMargin();
};
}
