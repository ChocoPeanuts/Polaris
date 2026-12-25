#pragma once
#include "GUI/state.hpp"
#include <QString>
#include <functional>
#include <QStringList>
#include <map>
#include <set>
namespace polaris::desktop {
using namespace polaris::app;
// The Polaris folder chosen at installation (see Launcher/package.hpp).
QString home_directory();
// Inputs, slots, preferences, the window and caches: user\ of the Polaris folder.
QString user_directory();
// dev\ of this version: the diagnostics and the debug slot of a development version.
QString developer_folder();
// Adds to `values`, the loaded debug specs, the SIL programs that belong to them where `state` does not have them. A program that is there stays as it is;
// only outputs that name a fin these specs do not have are set again.
void add_debug_programs(Json& values,const Json& state);

// User data on disk. A file holds the items of the version that wrote it, and in "newer" those a later version has written there before.
class Storage{
public:
    explicit Storage(const StateSchema& schema);
    // {"state","newer","design_applied","settings","window","slots","output_presets"} as read at start.
    Json data=Json::object();
    QStringList recovered;// Damaged files, moved aside.
    // Writes what changed since the last call.
    void save(const Json& state,const Json& newer,const Json& design_applied,const Json& settings,const Json& window,const Json& slots);
    // Changes the registered output presets, [{"name","on":[switches]}], on the file as it is now (another window may have changed it), and returns them.
    Json edit_output_presets(const std::function<void(Json& presets)>& edit);
    void remove_inputs();void remove_settings();
    QString drop_input(const std::string& reason);// Sets the input aside and starts without it. Where the file is then, empty when there was none.
    // Files left by an interrupted write, and what is made again when it is needed: the maps, the elevations and the SIL builds.
    void remove_temporary();
private:
    StateSchema schema_;std::map<QString,std::string> written_;std::set<std::string> slot_files_;std::set<QString> locked_;
    Json read(const QString& path);void set_aside(const QString& path,const std::string& reason,bool copy=false);// copy: the file stays, only a part of it was unusable.
    void write(const QString& path,const Json& value);
    QString slot_path(const std::string& id)const;
};
}
