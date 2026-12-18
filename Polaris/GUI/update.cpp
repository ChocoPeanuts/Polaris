#include "GUI/update.hpp"
#include "Launcher/package.hpp"
#include "Simulation/environment.hpp"
#include "Output/io.hpp"
#include <shellapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shobjidl.h>
#include <QDir>
namespace polaris::desktop {
namespace {
using namespace polaris::package;
const PolarisHost* host_=nullptr;
Version parsed(const QString& text){auto version=parse_version(text.toStdString());if(!version)throw std::invalid_argument("Invalid version");return *version;}
}
void set_host(const PolarisHost* host){host_=host;if(host)home_override()=fs::path(host->home);}
QString installed_launcher(){if(host_)return QDir::fromNativeSeparators(QString::fromWCharArray(host_->launcher));auto path=home_directory()/launcher_name;return is_file(path)?path_string(path):QString{};}
bool runs_installed(){return host_!=nullptr;}
std::vector<VersionItem> installed_versions(){
    std::vector<VersionItem> result;bool latest=false;const auto home=home_directory();const auto removed=read_launch(home).removals();
    for(const auto& item:package::installed_versions(home)){if(std::find(removed.begin(),removed.end(),item.version.text())!=removed.end())continue;
        VersionItem value{QString::fromStdString(item.version.text()),item.developer,item.intact,item.version.text()==app::application_version,false};if(!item.developer&&!latest)value.latest=latest=true;result.push_back(value);}
    return result;
}
void choose_version(const QString& version){const auto home=home_directory();Lock lock(home,10000);auto launch=read_launch(home);launch.set_version(parsed(version));launch.save();}
void remove_version(const QString& version){const auto home=home_directory();Lock lock(home,10000);auto launch=read_launch(home);package::remove_version(launch,parsed(version));}
PackageInfo read_package(const QString& zip){
    Source source(file_path(zip));const auto& manifest=source.manifest;PackageInfo info{QString::fromStdString(manifest.version.text()),{},manifest.developer,false};
    for(const auto& item:package::installed_versions(home_directory())){if(item.version==manifest.version)info.installed=item.intact;else if(item.developer==manifest.developer&&item.version<manifest.version&&info.replaced.isEmpty())info.replaced=QString::fromStdString(item.version.text());}
    return info;
}
void install_package(const QString& zip,const QString& replaced,const std::shared_ptr<std::atomic<bool>>& cancel){
    Source source(file_path(zip));const auto home=home_directory();install(home,source,[&]{return cancel&&cancel->load();});
    if(!replaced.isEmpty()){Lock lock(home,10000);auto launch=read_launch(home);package::remove_version(launch,parsed(replaced));}
}
void announce_start(){static bool announced=false;if(announced||!host_||!host_->ready)return;announced=true;host_->ready(host_->context);}
void set_taskbar_identity(QWidget* window){
    const auto launcher=installed_launcher();if(launcher.isEmpty()||!runs_installed())return;
    IPropertyStore* store=nullptr;if(FAILED(SHGetPropertyStoreForWindow(reinterpret_cast<HWND>(window->winId()),IID_PPV_ARGS(&store))))return;
    auto set=[store](const PROPERTYKEY& key,const QString& value){PROPVARIANT item;if(SUCCEEDED(InitPropVariantFromString(reinterpret_cast<const wchar_t*>(value.utf16()),&item))){store->SetValue(key,item);PropVariantClear(&item);}};
    const auto path=QDir::toNativeSeparators(launcher);set(PKEY_AppUserModel_RelaunchCommand,"\""+path+"\"");set(PKEY_AppUserModel_RelaunchDisplayNameResource,"Polaris");set(PKEY_AppUserModel_RelaunchIconResource,path+",0");set(PKEY_AppUserModel_ID,"SPARK.Polaris");store->Commit();store->Release();
}
}
