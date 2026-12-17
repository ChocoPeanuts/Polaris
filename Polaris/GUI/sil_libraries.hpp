#pragma once
#include "GUI/sil_widgets.hpp"
#include <QDialog>

namespace polaris::desktop {
class SilLibraryPane;
// All libraries, edited in a popup window: by function or by file. Every change is part of items(); there is no save button.
class SilLibraryDialog final:public QDialog {
public:
    SilLibraryDialog(const Json& catalog,const Json& items,const Json& programs,const Json& errors,QWidget* parent);
    Json items();// Those of the user, with text still being typed.
    void done(int result)override;
    void openLine(const QString& library,const QString& file,int line);
private:
    const Json& catalog_;Json items_;const Json &programs_,&errors_;QMap<QString,QPair<QString,QString>> faults_;// Of the library as a whole, and of a function.
    SilTabs* tabs_;QMap<QString,QPointer<SilLibraryPane>> panes_;DialogHistory* history_=nullptr;
    QString text(const char*)const;
    SilLibraryPane* pane(const QString& id);
    void check(const QString& id);void showTabs();void sync();void load();void add();void flush();
};
}
