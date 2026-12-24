#include "GUI/window.hpp"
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
            const auto text=QString::fromUtf8(error.what());polaris::desktop::application_debug("event.error",text);std::cerr<<error.what()<<'\n';
            if(!shown_){shown_=true;QTimer::singleShot(0,this,[this,text](){QMessageBox::warning(activeWindow(),"Polaris",text);shown_=false;});}return false;}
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
    struct DebugLogGuard {~DebugLogGuard(){polaris::desktop::application_debug("shutdown.complete");polaris::desktop::set_application_debug(false);}} debugLogGuard;
    // The two schemas are read while Qt starts; an error reappears where they are first used.
    auto resources=std::async(std::launch::async,[](){try{polaris::app::settings_schema();polaris::app::resource_json("application_schema.json");}catch(const std::exception&){}});
    PolarisApplication app(argc,argv);app.setApplicationName("Polaris");app.setApplicationVersion(polaris::app::application_version);app.setOrganizationName("SPARK");app.setWindowIcon(application_icon());app.setStyle(new PolarisStyle);app.setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));QToolTip::setFont(QFont("Yu Gothic UI",9));
    struct JoinWorkers {~JoinWorkers(){QThreadPool::globalInstance()->waitForDone();}} joinWorkers;
    try{if(polaris::app::developer_version())polaris::desktop::set_application_debug(true);
    polaris::desktop::application_debug("startup.begin",QString("pid=%1 executable=%2 Qt=%3").arg(QCoreApplication::applicationPid()).arg(QCoreApplication::applicationFilePath(),qVersion()));
#ifdef _MSC_VER
    polaris::desktop::application_debug("startup.runtime",QString("iterator_debug_level=%1 threads=%2 no_debug_heap=%3").arg(_ITERATOR_DEBUG_LEVEL).arg(QThread::idealThreadCount()).arg(qEnvironmentVariable("_NO_DEBUG_HEAP","unset")));
#endif
    QElapsedTimer startup;startup.start();polaris::desktop::Window window{polaris::desktop::Storage{polaris::app::settings_schema()}};app.setProperty("startup_ms",startup.nsecsElapsed()/1e6);polaris::desktop::application_debug("startup.window_ready",QString("elapsed_ms=%1").arg(app.property("startup_ms").toDouble()));
    polaris::desktop::set_taskbar_identity(&window);window.showMaximized();QTimer::singleShot(0,&window,[](){polaris::desktop::announce_start();polaris::desktop::application_debug("startup.event_loop");});return app.exec();}catch(const std::exception& error){polaris::desktop::application_debug("application.error",QString::fromUtf8(error.what()));std::cerr<<error.what()<<'\n';QMessageBox::critical(nullptr,"Polaris",QString::fromUtf8(error.what()));return 1;}
}
