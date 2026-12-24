#pragma once
#include "GUI/sil_widgets.hpp"
#include <utility>

namespace polaris::desktop {
class SilCodePanel;
// The SIL programs of one body: one tab per program. Every change is written to the settings state at once
// (sil.codes, sil.active, sil.boards, sil.sensors, sil.libraries), so Undo/Redo, the cache and the saved settings need nothing else.
class SilPage final:public QWidget {
public:
    SilPage(const Json& catalog,bool payload,QWidget* parent=nullptr);
    bool takeChanged(){return std::exchange(changed_here_,false);}// A program of this body changed elsewhere since the last call.
    void setState(const Json& state);
    void flush();// Writes source text still being typed.
    void runStarted();
    // Shows the serial text and the error of a run; returns the error text for the status line (empty: not a SIL error).
    QString runFinished(const Json& result);
    std::function<void(const Json& values)> changed;// State values to apply as one step.
    std::function<void(bool redo)> history;
    std::function<void()> sized;// The height the page needs may have changed.
    int neededHeight()const;// 0: the shown view fills whatever height there is.
    std::function<void()> opened;// Bring this page to the front.
private:
    const Json& catalog_;bool payload_,changed_here_=false;QList<QPair<QString,QString>> targets_;SilTabs* tabs_;QMap<QString,QPointer<SilCodePanel>> panels_;
    std::map<std::string,std::string> texts_;// State text each part of the page was built from.
    Json codes_=Json::array(),boards_=Json::array(),sensors_=Json::array(),libraries_=Json::array(),library_errors_=Json::array(),problems_=Json::array(),error_,monitor_=Json::array();std::vector<std::string> active_;
    QString text(const char*)const;
    Json* code(const QString& id);
    bool own(const Json& code)const;QList<QPair<QString,QString>> targets(const Json& state)const;
    SilCodePanel* panel(const QString& id);
    void refreshTabs();void refreshProblems();void commit(Json values);void edited(const Json& code);
    void add();void editPresets(bool boards,const QString& selected);void editLibraries(const QString& library,const QString& file,int line);
};
}
