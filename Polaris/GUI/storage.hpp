#pragma once
#include "GUI/state.hpp"
#include <QString>
#include <QStringList>
#include <map>
#include <set>
namespace polaris::desktop {
using namespace polaris::app;
// %LOCALAPPDATA%/Polaris (or POLARIS_HOME): the only folder of the application.
QString home_directory();
// Inputs, slots and preferences, shared by the normal and the developer version.
QString shared_directory();
// The state of the window and the diagnostics of this version.
QString mode_directory();

// User data on disk. Fields this version does not know stay in every file it writes.
class Storage{
public:
    explicit Storage(const StateSchema& schema);
    // {"state","design_applied","settings","window","slots"} as read at start.
    Json data=Json::object();
    QStringList recovered;// Damaged files, moved aside.
    // Writes what changed since the last call.
    void save(const Json& state,const Json& design_applied,const Json& settings,const Json& window,const Json& slots);
    // Forgets the saved file, so fields of other versions go as well.
    void remove_inputs();void remove_settings();
    // Files left by an interrupted write. Returns how many were removed.
    int remove_temporary();
private:
    StateSchema schema_;std::map<QString,std::string> written_;std::set<std::string> slot_files_;std::set<QString> locked_;
    Json read(const QString& path);Json current(const QString& path)const;void set_aside(const QString& path,const std::string& reason);
    void write(const QString& path,const Json& value,const std::function<Json(const Json& saved)>& merged);
    QString slot_path(const std::string& id)const;
};
}
