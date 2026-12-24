// The application log.
#include "GUI/log.hpp"
#include "GUI/storage.hpp"
#include "Simulation/environment.hpp"
#include <QDir>
#include <QFileInfo>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <mutex>
#include <sstream>
namespace polaris::desktop {
namespace {
struct ApplicationLog {
    std::mutex mutex;std::ofstream stream;QString path;QtMessageHandler previous=nullptr;std::atomic<bool> enabled{false};
};
ApplicationLog& app_log(){static ApplicationLog value;return value;}
void application_message(QtMsgType type,const QMessageLogContext& context,const QString& message){
    auto& log=app_log();QtMessageHandler previous;{std::lock_guard<std::mutex> lock(log.mutex);previous=log.previous;}
    const char* levels[]={"DEBUG","WARNING","CRITICAL","FATAL","INFO"};application_debug(QString("qt.%1").arg(levels[int(type)]),message);
    if(previous&&previous!=application_message)previous(type,context,message);else std::fprintf(stderr,"%s\n",message.toUtf8().constData());
}
}
bool set_application_debug(bool enabled){
    auto& log=app_log();std::lock_guard<std::mutex> lock(log.mutex);
    if(!enabled){if(log.enabled.exchange(false)){qInstallMessageHandler(log.previous);log.stream.flush();log.stream.close();}return true;}
    QString path=developer_folder()+"/debug_log.txt";if(log.enabled&&log.path==path)return true;
    if(log.enabled.exchange(false)){qInstallMessageHandler(log.previous);log.stream.close();}
    if(!QDir().mkpath(QFileInfo(path).absolutePath()))return false;log.stream.clear();log.stream.open(file_path(path),std::ios::binary|std::ios::app);if(!log.stream)return false;
    log.path=path;log.previous=qInstallMessageHandler(application_message);log.enabled=true;return true;
}
void application_debug(const QString& stage,const QString& message){
    auto& log=app_log();if(!log.enabled.load(std::memory_order_relaxed))return;auto now=std::chrono::system_clock::now();auto seconds=std::chrono::system_clock::to_time_t(now);std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc,&seconds);
#else
    gmtime_r(&seconds,&utc);
#endif
    std::ostringstream stamp;stamp<<std::put_time(&utc,"%Y-%m-%dT%H:%M:%S")<<'.'<<std::setw(3)<<std::setfill('0')<<(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count()%1000)<<'Z';std::lock_guard<std::mutex> lock(log.mutex);if(log.enabled){log.stream<<stamp.str()<<" | "<<stage.toStdString()<<" | "<<message.toUtf8().toStdString()<<'\n';log.stream.flush();}
}
}
