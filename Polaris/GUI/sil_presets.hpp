#pragma once
#include "GUI/sil_widgets.hpp"
#include <QDialog>
class QGridLayout;

namespace polaris::desktop {
// The list of boards or of sensors and parts, edited in a popup window. Every change is part of items(); there is no save button.
class SilPresetDialog final:public QDialog {
public:
    SilPresetDialog(const Json& catalog,const Json& items,bool boards,const QString& selected,QWidget* parent);
    const Json& items()const{return items_;}
    void done(int result)override;
private:
    const Json& catalog_;const bool boards_;Json items_;SilTabs* tabs_;DialogHistory* history_=nullptr;
    QString text(const char*)const;
    Json* item(const QString& id);
    void sync(bool rebuild);void fill(const QString& id);void refill(const QString& id);void add();
    void board(QWidget* pane,const std::string& id);void sensor(QWidget* pane,const std::string& id);
    void range(QWidget* parent,QGridLayout* grid,int line,const Json& initial,const std::function<void(const Json&)>& changed,const std::function<void()>& again,QWidget* more);
    QWidget* pins(QWidget* parent,const std::string& id,const char* side,class ReorderTable*& table);
    QWidget* hexadecimal(QWidget* parent,const Json& value,int width,const std::function<void(const Json&)>& changed);
};
QString sil_hex(const Json& value);
const Json& sil_field(const std::string& name);// Of "sil_wiring" in settings_schema.json.
// A numeric entry of the wiring settings (sil_field). Unfinished text is kept as text and stops the run.
// optional: may be empty, which gives null.
NumericEntry* sil_number(QWidget* parent,const Json& catalog,const char* field,const Json& value,int width,const std::function<void(const Json&)>& changed,bool optional=false);
}
