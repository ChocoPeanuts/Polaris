#include "GUI/GUI.hpp"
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
#include <future>
#include <iostream>
class PolarisStyle:public QProxyStyle {public:PolarisStyle():QProxyStyle("Fusion"){}int styleHint(StyleHint hint,const QStyleOption* option=nullptr,const QWidget* widget=nullptr,QStyleHintReturn* result=nullptr)const override{return hint==SH_Menu_Scrollable?1:hint==SH_ToolTip_WakeUpDelay?450:QProxyStyle::styleHint(hint,option,widget,result);}};
int main(int argc,char** argv){
    struct DebugLogGuard {~DebugLogGuard(){polaris::desktop::application_debug("shutdown.complete");polaris::desktop::set_application_debug(false);}} debugLogGuard;
    // The two schemas are read while Qt starts; an error reappears where they are first used.
    auto resources=std::async(std::launch::async,[](){try{polaris::app::settings_schema();polaris::app::resource_json("application_schema.json");}catch(const std::exception&){}});
    QApplication app(argc,argv);app.setApplicationName("Polaris");app.setApplicationVersion(polaris::app::application_version);app.setOrganizationName("SPARK");app.setWindowIcon(QIcon(":/Polaris_icon.ico"));app.setStyle(new PolarisStyle);app.setFont(QFontDatabase::systemFont(QFontDatabase::GeneralFont));QToolTip::setFont(QFont("Yu Gothic UI",9));
    struct JoinWorkers {~JoinWorkers(){QThreadPool::globalInstance()->waitForDone();}} joinWorkers;
    auto args=app.arguments();QString cache=qEnvironmentVariable("APPDATA",QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))+"/Polaris/cache/cache.json";
    if(args.contains("--cache")){int i=args.indexOf("--cache");if(i+1<args.size())cache=args[i+1];}
    try{polaris::app::Json saved;if(QFile::exists(cache)){try{saved=polaris::app::read_json(polaris::desktop::file_path(cache));if(saved.value("ui_settings",polaris::app::Json::object()).value("developer_mode",false))polaris::desktop::set_application_debug(true,cache);}catch(const std::exception&){saved=polaris::app::Json::array();}}
    polaris::desktop::application_debug("startup.begin",QString("pid=%1 executable=%2 Qt=%3").arg(QCoreApplication::applicationPid()).arg(QCoreApplication::applicationFilePath(),qVersion()));
#ifdef _MSC_VER
    polaris::desktop::application_debug("startup.runtime",QString("iterator_debug_level=%1 threads=%2 no_debug_heap=%3").arg(_ITERATOR_DEBUG_LEVEL).arg(QThread::idealThreadCount()).arg(qEnvironmentVariable("_NO_DEBUG_HEAP","unset")));
#endif
    QElapsedTimer startup;startup.start();polaris::desktop::Window window(cache,nullptr,std::move(saved));app.setProperty("startup_ms",startup.nsecsElapsed()/1e6);polaris::desktop::application_debug("startup.window_ready",QString("elapsed_ms=%1").arg(app.property("startup_ms").toDouble()));
    window.showMaximized();QTimer::singleShot(0,&window,[](){polaris::desktop::application_debug("startup.event_loop");});return app.exec();}catch(const std::exception& error){polaris::desktop::application_debug("application.error",QString::fromUtf8(error.what()));std::cerr<<error.what()<<'\n';QMessageBox::critical(nullptr,"Polaris",QString::fromUtf8(error.what()));return 1;}
}
