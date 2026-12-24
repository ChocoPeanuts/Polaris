// The application log.
#include "Launcher/log.hpp"
#include "GUI/log.hpp"
#include "GUI/storage.hpp"
#include "Simulation/environment.hpp"
#include <atomic>
#include <cstdio>
#include <mutex>
namespace polaris::desktop {
namespace {
struct ApplicationLog {std::mutex mutex;std::ofstream stream;QtMessageHandler previous=nullptr;std::atomic<bool> enabled{false};};
ApplicationLog& app_log(){static ApplicationLog value;return value;}
void application_message(QtMsgType type,const QMessageLogContext& context,const QString& message){
    auto& log=app_log();QtMessageHandler previous;{std::lock_guard<std::mutex> lock(log.mutex);previous=log.previous;}
    const char* levels[]={"debug","warning","critical","fatal","info"};application_log(QString("qt.%1").arg(levels[int(type)]),message);
    if(previous&&previous!=application_message)previous(type,context,message);else std::fprintf(stderr,"%s\n",message.toUtf8().constData());
}
}
void open_application_log(){
    auto& log=app_log();std::lock_guard<std::mutex> lock(log.mutex);if(log.enabled)return;
    const auto path=package::open_log(log.stream,file_path(user_directory()),package::given_log());if(path.empty())return;
    SetEnvironmentVariableW(package::log_variable,path.c_str());log.previous=qInstallMessageHandler(application_message);log.enabled=true;
}
void close_application_log(){auto& log=app_log();std::lock_guard<std::mutex> lock(log.mutex);if(log.enabled.exchange(false)){qInstallMessageHandler(log.previous);log.stream.close();}}
void application_log(const QString& stage,const QString& message){
    auto& log=app_log();if(!log.enabled.load(std::memory_order_relaxed))return;std::lock_guard<std::mutex> lock(log.mutex);if(log.enabled)package::log_line(log.stream,stage.toStdString(),message.toStdString());
}
}
