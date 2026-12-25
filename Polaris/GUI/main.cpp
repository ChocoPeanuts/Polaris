#include "GUI/window.hpp"
#include "GUI/messages.hpp"
#include "GUI/log.hpp"
#include <QSysInfo>
#include "GUI/update.hpp"
#include "Simulation/environment.hpp"
#include "Output/io.hpp"
#include <QApplication>
#include <QStandardPaths>
#include <QFile>
#include <QTimer>
#include <QFontDatabase>
#include <QProxyStyle>
#include <QToolTip>
#include <QElapsedTimer>
#include <QThreadPool>
#include <QThread>
#include <QMessageBox>
#include <QIcon>
#include "GUI/storage.hpp"
#include "GUI/widgets.hpp"
#include <future>
#ifdef _WIN32
#include <windows.h>
#endif
#include <iostream>
class PolarisStyle:public QProxyStyle {public:PolarisStyle():QProxyStyle("Fusion"){}int styleHint(StyleHint hint,const QStyleOption* option=nullptr,const QWidget* widget=nullptr,QStyleHintReturn* result=nullptr)const override{return hint==SH_Menu_Scrollable?1:hint==SH_ToolTip_WakeUpDelay?450:QProxyStyle::styleHint(hint,option,widget,result);}};
// An error in the reaction to one input ends that reaction, not the window with its inputs.
class PolarisApplication:public QApplication {
    bool shown_=false;
public:
    using QApplication::QApplication;
    bool notify(QObject* receiver,QEvent* event)override{
        try{return QApplication::notify(receiver,event);}catch(const std::exception& error){
            const auto text=QString::fromUtf8(error.what());std::cerr<<error.what()<<'\n';
            if(!shown_){shown_=true;QTimer::singleShot(0,this,[this,text](){QMessageBox::warning(activeWindow(),"Polaris",polaris::desktop::error_text(polaris::desktop::interface_catalog(),text));shown_=false;});}return false;}
    }
};
// The icon of the program's own resource, without an image format plugin.
QIcon application_icon(){
    QIcon icon;
#ifdef _WIN32
    for(int size:{16,20,24,32,40,48,64,256})if(auto* handle=static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr),L"IDI_ICON1",IMAGE_ICON,size,size,LR_DEFAULTCOLOR))){icon.addPixmap(QPixmap::fromImage(QImage::fromHICON(handle)));DestroyIcon(handle);}
#endif
    return icon;
}
// polaris.dll: Polaris.exe loads it from the folder of the version and calls polaris_run.
extern "C" __declspec(dllexport) int polaris_interface(){return polaris::package::host_interface;}
extern "C" __declspec(dllexport) int polaris_run(const PolarisHost* host){
    if(host&&host->size<int(sizeof(PolarisHost)))return 1;polaris::desktop::set_host(host);
    // Qt plugins (platforms\, tls\) are beside this DLL, not beside Polaris.exe.
    QCoreApplication::addLibraryPath(polaris::desktop::path_string(polaris::app::module_directory()));
    static int argc=1;static char name[]="Polaris";static char* argv[]={name,nullptr};
    struct LogGuard {~LogGuard(){polaris::desktop::application_log("end");polaris::desktop::close_application_log();}} logGuard;
    // The two schemas are read while Qt starts; an error reappears where they are first used.
    auto resources=std::async(std::launch::async,[](){try{polaris::app::settings_schema();polaris::app::resource_json("application_schema.json");}catch(const std::exception&){}});
    PolarisApplication app(argc,argv);app.setApplicationName("Polaris");app.setApplicationVersion(polaris::app::application_version);app.setOrganizationName("SPARK");app.setWindowIcon(application_icon());app.setStyle(new PolarisStyle);app.setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));QToolTip::setFont(QFont("Yu Gothic UI",9));
    struct JoinWorkers {~JoinWorkers(){QThreadPool::globalInstance()->waitForDone();}} joinWorkers;
    try{polaris::desktop::open_application_log();
    polaris::desktop::application_log("start",QString("Polaris %1%2, %3 (%4), Qt %5, pid %6, threads %7").arg(polaris::app::application_version,polaris::app::developer_version()?" (Developer)":"",QSysInfo::prettyProductName(),QSysInfo::kernelVersion(),qVersion()).arg(QCoreApplication::applicationPid()).arg(QThread::idealThreadCount()));
    QElapsedTimer startup;startup.start();auto opened=polaris::desktop::Window::open();auto& window=*opened;app.setProperty("startup_ms",startup.nsecsElapsed()/1e6);polaris::desktop::application_log("window.ready",QString("%1 ms").arg(app.property("startup_ms").toDouble()));
    polaris::desktop::set_taskbar_identity(&window);window.showMaximized();QTimer::singleShot(0,&window,[&window](){polaris::desktop::announce_start();window.check_online(false);});return app.exec();}catch(const std::exception& error){std::cerr<<error.what()<<'\n';QMessageBox::critical(nullptr,"Polaris",polaris::desktop::error_text(polaris::desktop::interface_catalog(),error.what()));return 1;}
}
