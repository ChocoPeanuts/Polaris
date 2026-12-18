#pragma once
#include "Launcher/host.hpp"
#include <QString>
#include <QWidget>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>
namespace polaris::desktop {
// Given by Polaris.exe; null in a build that is not installed.
void set_host(const PolarisHost* host);
// Polaris.exe of the Polaris folder; empty when there is none.
QString installed_launcher();
// Whether Polaris.exe opened this version (and not a build).
bool runs_installed();
// The versions in the Polaris folder, newest first. latest: the newest release.
struct VersionItem{QString version;bool developer=false,intact=false,current=false,latest=false;};
std::vector<VersionItem> installed_versions();
// The version Polaris.exe opens next.
void choose_version(const QString& version);
// Removes a version now, or once it is closed.
void remove_version(const QString& version);
// A package ZIP. replaced: the newest installed version of the same kind that is older than the package.
struct PackageInfo{QString version,replaced;bool developer=false,installed=false;};
PackageInfo read_package(const QString& zip);
// Installs the package as the version Polaris.exe opens next, then removes `replaced` when it is not empty.
void install_package(const QString& zip,const QString& replaced,const std::shared_ptr<std::atomic<bool>>& cancel);
// Versions published on GitHub, newest first. online_versions blocks: call it off the window thread.
bool online_available();
struct OnlineItem{QString version;bool developer=false;};
std::vector<OnlineItem> online_versions();
// The same for a published version (from the last online_versions).
PackageInfo online_package(const QString& version);
void install_online(const QString& version,const QString& replaced,const std::shared_ptr<std::atomic<bool>>& cancel,const std::function<void(double)>& progress);
// Tells Polaris.exe that the window has opened.
void announce_start();
// Keeps a taskbar pin on Polaris.exe of the Polaris folder.
void set_taskbar_identity(QWidget* window);
}
