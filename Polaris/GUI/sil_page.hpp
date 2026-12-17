#pragma once
#include "GUI/sil_widgets.hpp"

namespace polaris::desktop {
class SilCodePanel;
// The SIL page: one tab per program for the vehicle or the payload. Every change is written to the settings state at once
// (sil.codes, sil.active, sil.boards, sil.sensors, sil.libraries), so Undo/Redo, the cache and the saved settings need nothing else.
class SilPage final:public QWidget {
public:
    explicit SilPage(const Json& catalog,QWidget* parent=nullptr);
    void setState(const Json& state);
    void flush();// Writes source text still being typed.
    void runStarted();
    // Shows the serial text and the error of a run; returns the error text for the status line (empty: not a SIL error).
    QString runFinished(const Json& result);
    std::function<void(const Json& values)> changed;// State values to apply as one step.
    std::function<void(bool redo)> history;
    std::function<void()> opened;// Bring this page to the front.
private:
    const Json& catalog_;SilTabs* tabs_;QMap<QString,QPointer<SilCodePanel>> panels_;
    std::map<std::string,std::string> texts_;// State text each part of the page was built from.
    Json codes_=Json::array(),boards_=Json::array(),sensors_=Json::array(),libraries_=Json::array(),library_errors_=Json::array(),problems_=Json::array(),error_,monitor_=Json::array();std::vector<std::string> active_;
    QString text(const char*)const;
    Json* code(const QString& id);
    SilCodePanel* panel(const QString& id);
    void refreshTabs();void refreshProblems();void commit(Json values);void edited(const Json& code);
    void add();void editPresets(bool boards,const QString& selected);void editLibraries(const QString& library,const QString& file,int line);
};
}
