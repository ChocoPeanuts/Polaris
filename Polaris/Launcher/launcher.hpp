#pragma once
// Polaris.exe: installs Polaris, chooses a version and runs its polaris.dll in this process.
#include "Launcher/package.hpp"
#include <optional>
#include <string>
namespace polaris::launcher {
using namespace polaris::package;
std::wstring wide(const std::string& text);
// The text of a key in the language of Polaris (or of Windows before it has one), from the same files as the application. value: <<1>>.
std::wstring text(const std::string& key,const std::wstring& value={});
void choose_language(const std::optional<fs::path>& home);
void log(const std::string& stage,const std::string& detail={});
// The text of a #LOC_ key of package.hpp; any other error is internal and goes to the log.
std::wstring error_text(const std::string& text);
int message(HWND owner,const std::wstring& text,UINT type);
fs::path own_path();
// What the installer window asks for. With choose_folder the Polaris folder is chosen too (`home` is the suggestion);
// otherwise only where the version comes from. reason: shown above the fields.
struct InstallRequest{fs::path home;bool choose_folder=true;std::wstring reason;};
// The Polaris folder a version was installed into; empty when the window was closed.
std::optional<fs::path> run_installer(const InstallRequest& request);
// Folders, launch.json and the copy of Polaris.exe of a Polaris folder. Returns what was missing (empty for a new folder).
// register: also the registry, the Start menu shortcut and the entry in Windows settings (not with POLARIS_HOME).
std::vector<std::wstring> prepare_home(const fs::path& home,bool register_it,bool fresh);
}
