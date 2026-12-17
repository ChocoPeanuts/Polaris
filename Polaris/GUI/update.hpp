#pragma once
#include <QString>
#include <QWidget>
#include <atomic>
#include <memory>
namespace polaris::desktop {
// The installed version of each mode; empty when there is none. A version waiting for its first start counts.
struct InstalledVersions{QString release,developer;};
InstalledVersions installed_versions();
// Polaris.exe of the Polaris folder; empty when Polaris is not installed there.
QString installed_launcher();
// Whether this program runs from the versions folder (and not from a build).
bool runs_installed();
void save_mode(bool developer);
// A package ZIP. `current` is the version it would replace.
struct PackageInfo{QString version,current;bool developer=false;};
PackageInfo read_package(const QString& zip);
void install_package(const QString& zip,const std::shared_ptr<std::atomic<bool>>& cancel);
// Tells the launcher that this version has started.
void announce_start();
// Keeps a taskbar pin on the launcher, whose path does not change with the version.
void set_taskbar_identity(QWidget* window);
}
