// Runs a calculation and shows its progress and result.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
#include "GUI/log.hpp"
#include <sstream>
namespace polaris::desktop {
void Window::run(){QStringList lost;auto errors=run_input_errors(&lost);// A file can disappear while the window is open.
    if(!lost.isEmpty()){auto before=state_;normalize_file_sources();history_.commit(before,state_);apply_state(&before);request_cache_save();show_file_fallback(lost,true);return;}
    if(!errors.isEmpty()){application_log("run.input_error",errors.join(", "));show_input_error(errors);return;}application_log("run.start",QString::fromStdString(state_["sim.mode"]));show_status_error(false);if(sil_use(state_).any)load_page("control");for(auto* page:sil_pages_)if(page)page->runStarted();progress_job_=0;if(auto* focus=qobject_cast<QLineEdit*>(QApplication::focusWidget()))focus->clearFocus();open_result_->setEnabled(false);result_label_->clear();result_directory_.clear();active_run_mode_=QString::fromStdString(state_["sim.mode"]);cancel_=std::make_shared<std::atomic<bool>>(false);elapsed_.restart();elapsed_timer_.start();run_->setEnabled(true);run_->setText(translated(catalog_,"#LOC_Simulation_StopButton"));run_->setStyleSheet(ui_style("QPushButton {background:#c86d6d;}",this));running_=true;progress_->setValue(0);progress_phase_=0;progress_cases_completed_=0;auto generation=++run_generation_;auto state=state_;const auto* output=&output_;auto schema=schema_;auto cache=user_directory();auto cancel=cancel_;QPointer<Window> self(this);
    watcher_->setFuture(QtConcurrent::run([=](){std::mutex progressMutex;QElapsedTimer progressClock;progressClock.start();qint64 lastUpdate=-100;std::string lastPhase;auto callback=[&](const Progress& value){bool repeated=value.phase=="cases"||value.phase=="compute";{std::lock_guard<std::mutex> lock(progressMutex);qint64 now=progressClock.elapsed();bool terminal=value.total&&value.completed==value.total;if(repeated&&value.phase==lastPhase&&!terminal&&now-lastUpdate<40)return;lastPhase=value.phase;lastUpdate=now;}if(self)QMetaObject::invokeMethod(self,[self,value,generation](){if(self&&self->run_generation_==generation)self->progress(value);},Qt::QueuedConnection);};return run_job(schema,state,*output,cache,cancel,callback);}));}
void Window::progress(const Progress& info){
    if(!running_)return;
    if(info.job_count&&progress_job_!=info.job_index+1){progress_job_=info.job_index+1;progress_phase_=0;progress_cases_completed_=0;}
    int rank=info.phase=="prepare"||info.phase=="sil_compile"?0:info.phase=="compute"||info.phase=="cases"?1:info.phase=="case_output"||info.phase=="aggregate"?2:3;
    if(rank<progress_phase_)return;
    if(info.phase=="cases"){if(info.completed<progress_cases_completed_)return;progress_cases_completed_=info.completed;}
    progress_phase_=rank;
    QString label=info.phase=="sil_compile"?translated(catalog_,"#LOC_Status_SilCompiling"):info.phase=="cases"?translated(catalog_,"#LOC_Status_CasesRunning"):info.phase=="output"||info.phase=="case_output"?translated(catalog_,"#LOC_Status_OutputRunning"):info.phase=="prepare"?translated(catalog_,"#LOC_Status_PreparingInput"):translated(catalog_,"#LOC_Status_Calculating");
    if(info.phase=="cases")label+=" "+QString::number(info.completed)+"/"+QString::number(info.total);
    if(info.phase=="output"&&!info.detail.isEmpty())label+="  "+info.detail;
    if(info.job_count)label=info.job_name+"  "+label;status_->setText(label);
    double fraction=std::isfinite(info.fraction)?std::clamp(info.fraction,0.,1.):0.;double overall=rank==0?0:rank==1?.05+.7*fraction:rank==2?.75:rank==3?.75+.15*fraction:.9+.09*fraction;
    if(info.job_count)overall=(info.job_index+overall)/info.job_count;
    progress_->setValue(std::max(progress_->value(),int(overall*1000)));
}
void Window::finish_run(const Json& result){{
        QString text=QString("%1, %2 s").arg(result.value("aborted",false)?"stopped":result.value("success",false)?"completed":"failed").arg(elapsed_.elapsed()/1000.,0,'f',1);if(result.contains("cases")&&result.at("cases").is_array())text+=QString(", %1 cases").arg(result.at("cases").size());
        if(result.contains("failure_category")&&result.at("failure_category").is_string())text+=", "+QString::fromStdString(result.at("failure_category"));if(result.contains("error"))text+=": "+QString::fromStdString(result.at("error").get<std::string>());application_log("run.end",text);}
    elapsed_timer_.stop();QString silError;for(auto* page:sil_pages_)if(page)if(const auto text=page->runFinished(result);!text.isEmpty())silError=text;if(result.value("success",false))progress_->setValue(1000);run_->setEnabled(true);run_->setText(translated(catalog_,"#LOC_Simulation_StartButton"));run_->setStyleSheet({});running_=false;update_previews();show_status_error(false);status_->setText(translated(catalog_,result.value("success",false)?"#LOC_Status_Complete":result.value("aborted",false)?"#LOC_Status_Cancelled":"#LOC_Status_RunFailed"));if(result.contains("directory")){result_directory_=QString::fromStdString(result["directory"]);result_label_->setText(QFileInfo(result_directory_).fileName());result_label_->setToolTip(result_directory_);open_result_->setEnabled(QDir(result_directory_).exists());}
    // The jobs of a stopped custom run also name the stop as their error.
    if(result.value("aborted",false))return;
    if(result.contains("error")){const auto error=result.at("error").get<std::string>();const std::string prefix=input_error_prefix;if(error.rfind(prefix,0)==0){std::vector<std::string> keys;std::stringstream list(error.substr(prefix.size()));for(std::string key;std::getline(list,key,',');)if(!key.empty())keys.push_back(key);show_input_error(input_error_names(keys));return;}}if(result.contains("error"))show_calculation_error((silError.isEmpty()?result_error(catalog_,result):silError)+(result.contains("output_file")?"\n"+translated(catalog_,"#LOC_Error_OutputFile").replace("<<1>>",QString::fromStdString(result.at("output_file").get<std::string>())):QString{}));}
}
