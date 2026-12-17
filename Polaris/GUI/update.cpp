#include "GUI/update.hpp"
#include "Launcher/package.hpp"
#include "Simulation/environment.hpp"
#include <shellapi.h>
#include <propkey.h>
#include <propvarutil.h>
#include <shobjidl.h>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QtCore/private/qzipreader_p.h>
namespace polaris::desktop {
namespace {
using namespace polaris::package;
// The folder inside the ZIP that holds package.json: the ZIP itself, or one folder when it was packed again by hand.
struct Archive{
    QZipReader zip;QString prefix;Manifest manifest;
    explicit Archive(const QString& path):zip(path){
        if(!zip.isReadable())throw std::runtime_error("#LOC_Update_Error_Package");QString found;
        for(const auto& item:zip.fileInfoList())if(item.isFile&&QFileInfo(item.filePath).fileName()=="package.json"&&item.filePath.count('/')<=1&&(found.isEmpty()||item.filePath.size()<found.size()))found=item.filePath;
        if(found.isEmpty())throw std::runtime_error("#LOC_Update_Error_Package");prefix=found.chopped(int(qstrlen("package.json")));manifest=read_manifest(zip.fileData(found).toStdString());
    }
};
QString text(const std::optional<Version>& version){return version?QString::fromStdString(version->text()):QString{};}
}
InstalledVersions installed_versions(){auto launch=read_launch(home_directory());return {text(launch.next("release")),text(launch.next("dev"))};}
QString installed_launcher(){auto path=home_directory()/launcher_name;return is_file(path)?path_string(path):QString{};}
bool runs_installed(){return QDir::cleanPath(QCoreApplication::applicationDirPath()).startsWith(QDir::cleanPath(path_string(versions_directory(home_directory())))+"/",Qt::CaseInsensitive);}
void save_mode(bool developer){Lock lock(home_directory(),10000);auto launch=read_launch(home_directory());launch.data["mode"]=developer?"dev":"release";launch.save();}
PackageInfo read_package(const QString& zip){Archive archive(zip);auto launch=read_launch(home_directory());const auto& version=archive.manifest.version;return {QString::fromStdString(version.text()),text(launch.next(version.channel())),version.developer()};}
void install_package(const QString& zip,const std::shared_ptr<std::atomic<bool>>& cancel){
    Archive archive(zip);install(home_directory(),archive.manifest,[&](const std::string& path){auto bytes=archive.zip.fileData(archive.prefix+QString::fromStdString(path));return Bytes(bytes.begin(),bytes.end());},[&]{return cancel&&cancel->load();});
}
void announce_start(){auto name=qEnvironmentVariable("POLARIS_READY_EVENT");if(name.isEmpty())return;qunsetenv("POLARIS_READY_EVENT");Handle ready(OpenEventW(EVENT_MODIFY_STATE,FALSE,reinterpret_cast<const wchar_t*>(name.utf16())));if(ready.value)SetEvent(ready.value);}
void set_taskbar_identity(QWidget* window){
    const auto launcher=installed_launcher();if(launcher.isEmpty()||!runs_installed())return;
    IPropertyStore* store=nullptr;if(FAILED(SHGetPropertyStoreForWindow(reinterpret_cast<HWND>(window->winId()),IID_PPV_ARGS(&store))))return;
    auto set=[store](const PROPERTYKEY& key,const QString& value){PROPVARIANT item;if(SUCCEEDED(InitPropVariantFromString(reinterpret_cast<const wchar_t*>(value.utf16()),&item))){store->SetValue(key,item);PropVariantClear(&item);}};
    const auto path=QDir::toNativeSeparators(launcher);set(PKEY_AppUserModel_RelaunchCommand,"\""+path+"\"");set(PKEY_AppUserModel_RelaunchDisplayNameResource,"Polaris");set(PKEY_AppUserModel_RelaunchIconResource,path+",0");set(PKEY_AppUserModel_ID,"SPARK.Polaris");store->Commit();store->Release();
}
}
