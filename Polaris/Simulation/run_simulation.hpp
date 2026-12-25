#pragma once
#include "Output/writer.hpp"
#include <atomic>
#include <fstream>
#include <mutex>
#include <chrono>
namespace polaris::desktop {
class SilProgram;
class RunFiles {
public:
    std::shared_ptr<SilProgram> sil;
    Json state;QString directory;
    explicit RunFiles(const Json&,bool deferred=false);
    void start();void begin_output();bool developer()const;void ensure();
    void log(const std::string& stage,const std::string& detail={});
    void progress(const std::string& key,const std::string& detail);
    // `ended_early` in the value: the run stopped before its calculation or its output was complete. A public version then leaves nothing behind;
    // a developer version keeps the folder with debug_log.txt and states the cause in result.txt.
    Json result(Json);
private:
    std::ofstream debug_;std::mutex mutex_;bool deferred_;QString created_;
    std::map<std::string,std::chrono::steady_clock::time_point> progress_times_;
    void write_log(const std::string&,const std::string&);void end_early(Json&);
};
struct Progress{std::string phase;size_t completed=0,total=0;double fraction=0;QString detail;size_t job_index=0,job_count=0;QString job_name;};
using SingleCapture=std::function<void(const OutputContext&,const QStringList&)>;
// Custom defers ordinary output until all calculations finish. Developer mode
// reserves each child's directory at job start so its debug log can be streamed.
using DeferredOutput=std::function<Json(const QString&)>;
size_t grid_case_count(const StateSchema&,const Json&);
size_t simulation_workers();
Json run_job(const StateSchema&,Json state,const Json& application_metadata,const QString& cache,std::shared_ptr<std::atomic<bool>> cancel,const std::function<void(const Progress&)>& progress,const SingleCapture& capture={},DeferredOutput* deferred=nullptr);
Json run_collection(const StateSchema&,Json state,const Json&,const QString&,std::shared_ptr<std::atomic<bool>>,const std::function<void(const Progress&)>&,DeferredOutput* deferred=nullptr);
}
