// The settings page: versions, updates, language and caches.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
#include "GUI/log.hpp"
#include "GUI/map.hpp"
#include <QProcess>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
namespace polaris::desktop {
namespace {
bool launch_application(const QString& program,const QStringList& arguments,const QString& directory){
    QProcess process;process.setProgram(program);process.setArguments(arguments);process.setWorkingDirectory(directory);
#ifdef Q_OS_WIN
    // Without the open files of this process: the new one could not add to the log.
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=CREATE_NO_WINDOW;args->inheritHandles=false;});
#endif
    qint64 pid=0;bool started=process.startDetached(&pid);application_log("restart.launch",started?QString("pid=%1").arg(pid):process.errorString());return started;
}
}
void Window::language_changed(QComboBox* choice){
    auto previous=property("language").toString(),selected=choice->currentData().toString();if(selected==previous)return;
    auto rollback=[&](){QSignalBlocker blocked(choice);choice->setCurrentIndex(choice->findData(previous));ui_cache_["ui_settings"]["language"]=previous.toStdString();};
    auto message=translated(catalog_,"#LOC_Dialog_LanguageRestart_Message");if(working())message+='\n'+translated(catalog_,"#LOC_Dialog_RestartRunning_Message");
    if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_LanguageRestart_Title"),message,translated(catalog_,"#LOC_Button_RestartNow"),translated(catalog_,"#LOC_Button_Later"))){rollback();return;}
    ui_cache_["ui_settings"]["language"]=selected.toStdString();if(!restart_application(runs_installed())){rollback();save_cache(false);QMessageBox::warning(this,translated(catalog_,"#LOC_Dialog_RestartFailed_Title"),translated(catalog_,"#LOC_Dialog_LanguageRestartFailed_Message"));}
}
bool Window::restart_application(bool launcher){
    commit_focused_edit();cache_timer_.stop();if(!save_cache(false))return false;stop_workers();
    // The launcher waits for this window to close, then opens the version of the saved mode.
    auto program=launcher?installed_launcher():QCoreApplication::applicationFilePath();auto arguments=launcher?QStringList{"--after",QString::number(QCoreApplication::applicationPid())}:QStringList{};
    application_log("restart.request",program);if(program.isEmpty()||!launch_application(program,arguments,QDir::currentPath()))return false;
    restart_prepared_=true;return close();
}
QString Window::version_label(const QString& version,bool developer,bool latest,bool online)const{
    QStringList marks;if(latest)marks<<translated(catalog_,"#LOC_Update_Latest_Suffix");if(developer)marks<<translated(catalog_,"#LOC_Update_Developer_Suffix");if(online)marks<<translated(catalog_,"#LOC_Update_Online_Suffix");
    return marks.empty()?version:version+translated(catalog_,"#LOC_Update_Suffix_Format").replace("<<1>>",marks.join(translated(catalog_,"#LOC_Update_Suffix_Separator")));
}
void Window::refresh_versions(){
    auto* choice=findChild<QComboBox*>("update.version");std::vector<VersionItem> items;try{items=installed_versions();}catch(const std::exception& error){qWarning()<<"Installed versions:"<<error.what();}
    auto number=[](const QString& version){return QVersionNumber::fromString(version.mid(1));};const QString running=application_version;
    // A build that is not installed is listed with the versions. Of the published versions that are not installed, the newest release is listed
    // when it is newer than every installed release, and the developer versions when the settings show them.
    struct Row{QString version;bool developer=false,current=false,online=false;};std::vector<Row> rows;for(const auto& item:items)rows.push_back({item.version,item.developer,item.current,false});
    if(std::none_of(rows.begin(),rows.end(),[](const Row& row){return row.current;}))rows.push_back({running,developer_version(),true,false});
    const auto newest=std::find_if(online_.begin(),online_.end(),[](const OnlineItem& item){return !item.developer;});
    if(newest!=online_.end()&&std::none_of(rows.begin(),rows.end(),[&](const Row& row){return !row.developer&&!(number(row.version)<number(newest->version));}))rows.push_back({newest->version,false,false,true});
    if(developer_versions_shown())for(const auto& item:online_)if(item.developer&&std::none_of(rows.begin(),rows.end(),[&](const Row& row){return row.version==item.version;}))rows.push_back({item.version,true,false,true});
    std::stable_sort(rows.begin(),rows.end(),[&](const Row& a,const Row& b){return number(b.version)<number(a.version);});
    const auto latest=std::find_if(rows.begin(),rows.end(),[](const Row& row){return !row.developer;});
    const bool updating=update_worker_&&update_worker_->isRunning(),checking=online_worker_&&online_worker_->isRunning();
    if(choice){QSignalBlocker blocked(choice);choice->clear();for(auto row=rows.begin();row!=rows.end();++row){choice->addItem(version_label(row->version,row->developer,row==latest,row->online),row->version);choice->setItemData(choice->count()-1,row->online,Qt::UserRole+1);choice->setItemData(choice->count()-1,row->online,choice_no_more_role);if(row->current)choice->setCurrentIndex(choice->count()-1);}choice->setEnabled(!updating);}
    if(auto* check=findChild<QPushButton*>("update.check")){check->setEnabled(online_available()&&!updating&&!checking);
        check->setText(updating?translated(catalog_,"#LOC_Update_Running")+(update_progress_>=0?QString(" %1%").arg(update_progress_):QString{}):translated(catalog_,checking?"#LOC_Update_Checking":"#LOC_Update_Check_Button"));}
}
bool Window::developer_versions_shown()const{const auto settings=ui_settings();const auto found=settings.find("developer_versions");return found!=settings.end()&&found->is_boolean()&&found->get<bool>();}
void Window::check_online(bool asked){
    if(!online_available()||(online_worker_&&online_worker_->isRunning()))return;
    if(online_worker_)online_worker_->deleteLater();online_worker_=new QFutureWatcher<OnlineResult>(this);auto* worker=online_worker_;online_cancel_=std::make_shared<std::atomic<bool>>(false);
    connect(worker,&QFutureWatcher<OnlineResult>::finished,this,[this,worker,asked](){
        const auto result=worker->result();if(result.error.isEmpty())online_=result.items;refresh_versions();if(restart_prepared_||!isVisible())return;
        if(result.error.isEmpty())offer_update(asked);else if(asked)QMessageBox::warning(this,translated(catalog_,"#LOC_Update_Section_Title"),error_text(catalog_,result.error));else application_log("update.check",error_text(catalog_,result.error));});
    worker->setFuture(QtConcurrent::run([cancel=online_cancel_](){OnlineResult result;try{result.items=online_versions(cancel);}catch(const std::exception& error){result.error=QString::fromUtf8(error.what());}return result;}));refresh_versions();
}
// The newest published version above the running one: a release, or for a developer version that shows them also a developer version.
// One that is installed, or older than an installed one of its kind, is not offered.
void Window::offer_update(bool asked){
    if(restart_prepared_||!isVisible()||(update_worker_&&update_worker_->isRunning()))return;
    // At the start another dialog or an open list comes first.
    if(!asked&&(QApplication::activeModalWidget()||QApplication::activePopupWidget())){QTimer::singleShot(500,this,[this](){offer_update(false);});return;}
    const auto title=translated(catalog_,"#LOC_Update_Section_Title");auto number=[](const QString& version){return QVersionNumber::fromString(version.mid(1));};
    std::vector<VersionItem> installed;try{installed=installed_versions();}catch(const std::exception& error){qWarning()<<"Installed versions:"<<error.what();}
    const auto newest=std::find_if(online_.begin(),online_.end(),[&](const OnlineItem& item){
        return number(QString(application_version))<number(item.version)&&(!item.developer||(developer_version()&&developer_versions_shown()))&&std::none_of(installed.begin(),installed.end(),[&](const VersionItem& other){return other.developer==item.developer&&!(number(other.version)<number(item.version));});});
    if(newest==online_.end()){if(asked)QMessageBox::information(this,title,translated(catalog_,"#LOC_Update_Latest_Message"));return;}
    PackageInfo package;const auto version=newest->version;try{package=online_package(version);}catch(const std::exception& error){QMessageBox::warning(this,title,error_text(catalog_,error.what()));return;}
    start_update(package,[version](const QString& replaced,const std::shared_ptr<std::atomic<bool>>& cancel,const std::function<void(double)>& progress){install_online(version,replaced,cancel,progress);});
}
void Window::version_chosen(QComboBox* choice){
    const auto selected=choice->currentData().toString();if(selected.isEmpty()||selected==QString(application_version))return;
    // A published version that is not installed is downloaded first.
    if(choice->currentData(Qt::UserRole+1).toBool()){
        PackageInfo package;try{package=online_package(selected);}catch(const std::exception& error){refresh_versions();QMessageBox::warning(this,translated(catalog_,"#LOC_Update_Section_Title"),error_text(catalog_,error.what()));return;}
        if(!start_update(package,[selected](const QString& replaced,const std::shared_ptr<std::atomic<bool>>& cancel,const std::function<void(double)>& progress){install_online(selected,replaced,cancel,progress);}))refresh_versions();return;}
    auto message=translated(catalog_,"#LOC_Update_Switch_Message").replace("<<1>>",choice->currentText());if(working())message+='\n'+translated(catalog_,"#LOC_Dialog_RestartRunning_Message");
    if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Update_Section_Title"),message,translated(catalog_,"#LOC_Button_RestartNow"))){refresh_versions();return;}
    bool restarted=false;try{choose_version(selected);restarted=restart_application(true);if(!restarted)choose_version(application_version);}catch(const std::exception& error){qWarning()<<"Version change failed:"<<error.what();}
    if(!restarted){refresh_versions();QMessageBox::warning(this,translated(catalog_,"#LOC_Dialog_RestartFailed_Title"),translated(catalog_,"#LOC_Dialog_RestartFailed_Message"));}
}
bool Window::start_update(const PackageInfo& package,UpdateJob job){
    const auto title=translated(catalog_,"#LOC_Update_Section_Title");const auto name=version_label(package.version,package.developer,false,false);
    if(package.installed){QMessageBox::information(this,title,translated(catalog_,"#LOC_Update_Same_Message").replace("<<1>>",name));return false;}
    // Only the version this one replaces can be removed with it: the newest of the same kind that is older.
    bool remove=!package.replaced.isEmpty();
    if(package.replaced.isEmpty()){
        const bool newer=QVersionNumber::fromString(QString(application_version).mid(1))<QVersionNumber::fromString(package.version.mid(1));
        if(!ui_confirm(this,catalog_,title,newer?translated(catalog_,"#LOC_Update_Confirm_Message").replace("<<1>>",application_version).replace("<<2>>",name):translated(catalog_,"#LOC_Update_Add_Message").replace("<<1>>",name)))return false;}
    else if(!ui_confirm(this,catalog_,title,translated(catalog_,"#LOC_Update_Confirm_Message").replace("<<1>>",package.replaced).replace("<<2>>",name),{},{},translated(catalog_,"#LOC_Update_DeleteCurrent_Option"),&remove))return false;
    const auto replaced=remove?package.replaced:QString{};
    update_cancel_=std::make_shared<std::atomic<bool>>(false);update_progress_=-1;if(update_worker_)update_worker_->deleteLater();update_worker_=new QFutureWatcher<QString>(this);auto* worker=update_worker_;
    connect(worker,&QFutureWatcher<QString>::finished,this,[this,worker,name,replaced,title](){
        update_progress_=-1;refresh_versions();if(restart_prepared_||!isVisible())return;if(const auto error=worker->result();!error.isEmpty()){QMessageBox::warning(this,title,translated(catalog_,error.toStdString()));return;}
        auto message=translated(catalog_,"#LOC_Update_Restart_Message").replace("<<1>>",name);if(working())message+='\n'+translated(catalog_,"#LOC_Dialog_RestartRunning_Message");
        bool restarted=false;if(ui_confirm(this,catalog_,title,message,translated(catalog_,"#LOC_Button_RestartNow"),translated(catalog_,"#LOC_Button_Later"))){try{restarted=restart_application(true);}catch(const std::exception& error){qWarning()<<"Restart failed:"<<error.what();}if(!restarted)QMessageBox::warning(this,translated(catalog_,"#LOC_Dialog_RestartFailed_Title"),translated(catalog_,"#LOC_Dialog_RestartFailed_Message"));}
        // Later: this version opens again next time, unless it is being removed.
        if(!restarted&&replaced!=QString(application_version))try{choose_version(application_version);}catch(const std::exception& error){qWarning()<<"Version choice failed:"<<error.what();}});
    auto progress=[this](double done){const int percent=int(done*100);QMetaObject::invokeMethod(this,[this,percent](){if(update_worker_&&update_worker_->isRunning()&&percent!=update_progress_){update_progress_=percent;refresh_versions();}},Qt::QueuedConnection);};
    worker->setFuture(QtConcurrent::run([job=std::move(job),replaced,cancel=update_cancel_,progress](){try{job(replaced,cancel,progress);return QString{};}catch(const std::exception& error){return QString::fromUtf8(error.what());}}));refresh_versions();return true;
}
void Window::build_settings_page(QVBoxLayout* layout){
    auto* pane=layout->parentWidget();auto tr=[this](const char* key){return translated(catalog_,key);};auto group=[&](const char* title){auto* box=new QGroupBox(tr(title),pane);auto* grid=new QGridLayout(box);grid->setContentsMargins(10,18,10,10);grid->setHorizontalSpacing(8);grid->setVerticalSpacing(8);grid->setColumnStretch(1,1);layout->addWidget(box);return grid;};
    auto toggle=[&](QGridLayout* grid,int row,const char* label,const char* tip,bool value){auto* text=new QLabel(tr(label),pane);text->setToolTip(tr(tip));auto* sw=new Toggle(pane);sw->setChecked(value);grid->addWidget(text,row,0);grid->addWidget(sw,row,1,Qt::AlignLeft);return sw;};
    auto* general=group("#LOC_Settings_General_Section_Title");auto* language=dropdown(pane,{{tr("#LOC_Settings_Language_Japanese"),"jp"},{tr("#LOC_Settings_Language_English"),"en"}},property("language").toString(),0,false);language->setObjectName("settings.language");language->setFixedWidth(language->fontMetrics().horizontalAdvance(QString(18,'0'))+24);general->addWidget(new QLabel(tr("#LOC_Settings_Language_Label"),pane),0,0);general->addWidget(language,0,1,Qt::AlignLeft);connect(language,&QComboBox::currentIndexChanged,this,[this,language](int){language_changed(language);});QList<QPair<QString,QString>> decimalsChoices={{tr("#LOC_Settings_AutoInputDecimals_Unlimited"),"-1"}};for(int i=0;i<=15;++i)decimalsChoices.push_back({QString::number(i),QString::number(i)});auto* decimals=dropdown(pane,decimalsChoices,QString::number(automatic_input_decimals(ui_settings())),0,false);decimals->setObjectName("settings.auto_input_decimals");decimals->setFixedWidth(ui_pixels(this,150));auto* decimalsLabel=new QLabel(tr("#LOC_Settings_AutoInputDecimals_Label"),pane);decimalsLabel->setToolTip(tr("#LOC_Settings_AutoInputDecimals_Tooltip"));input_label_tooltips(decimalsLabel,decimals);general->addWidget(decimalsLabel,1,0);general->addWidget(decimals,1,1,Qt::AlignLeft);connect(decimals,&QComboBox::currentIndexChanged,this,[this,decimals](int index){if(index<0)return;ui_cache_["ui_settings"]["auto_input_decimals"]=decimals->currentData().toString().toInt();request_cache_save();});
    auto* update=group("#LOC_Update_Section_Title");int line=0;{auto* version=dropdown(pane,{},QString{},0,false);version->setObjectName("update.version");version->setFixedWidth(version->fontMetrics().horizontalAdvance(QString(24,'0'))+24);update->addWidget(new QLabel(tr("#LOC_Update_Version_Label"),pane),line,0);update->addWidget(version,line++,1,Qt::AlignLeft);
        connect(version,&QComboBox::activated,this,[this,version](int){version_chosen(version);});
        choice_more(version,[this,version](int row,QMenu& menu){const auto chosen=version->itemData(row).toString(),label=version->itemText(row);auto* remove=menu.addAction(translated(catalog_,"#LOC_Button_Delete"),this,[this,chosen,label](){
            if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Update_Section_Title"),translated(catalog_,"#LOC_Update_Delete_Message").replace("<<1>>",label)))return;try{remove_version(chosen);}catch(const std::exception& error){QMessageBox::warning(this,translated(catalog_,"#LOC_Update_Section_Title"),error_text(catalog_,error.what()));}refresh_versions();});
            remove->setEnabled(chosen!=QString(application_version)&&!(update_worker_&&update_worker_->isRunning()));});}
    // The button sits under the dropdown, with its left and right edges and its height. Versions are added or removed by hand in the versions folder.
    {auto* version=findChild<QComboBox*>("update.version");auto* holder=new QWidget(pane);auto* row=new QHBoxLayout(holder);row->setContentsMargins(0,0,0,0);
        auto* check=new QPushButton(tr("#LOC_Update_Check_Button"),holder);check->setObjectName("update.check");check->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);row->addWidget(check);
        // ui_controls gives the button at least its text width (plus 4) and stretches it no further than its holder; the longest texts are measured.
        int width=version->minimumWidth();for(const auto& text:{tr("#LOC_Update_Check_Button"),tr("#LOC_Update_Checking"),tr("#LOC_Update_Running")+" 100%"}){check->setText(text);width=std::max(width,check->sizeHint().width()+ui_pixels(this,4));}
        check->setText(tr("#LOC_Update_Check_Button"));version->setFixedWidth(width);holder->setFixedWidth(width);
        update->addWidget(holder,line++,1,Qt::AlignLeft);connect(check,&QPushButton::clicked,this,[this](){check_online(true);});}
    auto* developer=new Toggle(pane);developer->setObjectName("update.developer");developer->setChecked(developer_versions_shown());update->addWidget(new QLabel(tr("#LOC_Update_Developer_Label"),pane),line,0);update->addWidget(developer,line,1,Qt::AlignLeft);
    connect(developer,&QToolButton::toggled,this,[this](bool on){ui_cache_["ui_settings"]["developer_versions"]=on;refresh_versions();request_cache_save();});
    auto* cache=group("#LOC_Settings_Data_Section_Title");QList<QRadioButton*> switches;
    for(auto name:{"Temporary","Inputs","Slots","Presets","Preferences"}){
        auto* card=new QFrame(pane);card->setObjectName(QString("cache.card.")+name);card->setStyleSheet("QFrame[cache_card=\"true\"] {background:palette(alternate-base);border:1px solid palette(mid);border-radius:5px;}");card->setProperty("cache_card",true);
        auto* row=new QHBoxLayout(card);row->setContentsMargins(14,12,14,12);row->setSpacing(14);auto* choice=new QRadioButton(card);choice->setAutoExclusive(false);choice->setStyleSheet(ui_style("QRadioButton::indicator {width:20px;height:20px;border:1px solid palette(mid);border-radius:11px;background:palette(base);} QRadioButton::indicator:checked {border-color:palette(highlight);background:palette(highlight);}",this));choice->setObjectName(QString("cache.select.")+name);choice->setCursor(Qt::PointingHandCursor);row->addWidget(choice,0,Qt::AlignVCenter);switches<<choice;
        auto* text=new QVBoxLayout;auto label="#LOC_Settings_Data_"+std::string(name)+"_Label",tip="#LOC_Settings_Data_"+std::string(name)+"_Tooltip";auto* title=new QLabel(tr(label.c_str()),card);auto font=title->font();font.setBold(true);title->setFont(font);title->setWordWrap(true);text->addWidget(title);card->setToolTip(tr(tip.c_str()));row->addLayout(text,1);cache->addWidget(card,switches.size()-1,0,1,2);
    }
    auto* clear=new QPushButton(tr("#LOC_Settings_Data_Clear_Button"),pane);clear->setObjectName("cache.clear");clear->setEnabled(false);cache->addWidget(clear,switches.size(),0,1,2,Qt::AlignLeft);for(auto* choice:switches)connect(choice,&QRadioButton::toggled,clear,[switches,clear](){bool selected=false;for(auto* choice:switches)selected|=choice->isChecked();clear->setEnabled(selected);});
    refresh_versions();
    connect(clear,&QPushButton::clicked,this,[this,switches,decimals,developer](){
        QStringList selected;const char* labels[]={"#LOC_Settings_Data_Temporary_Label","#LOC_Settings_Data_Inputs_Label","#LOC_Settings_Data_Slots_Label","#LOC_Settings_Data_Presets_Label","#LOC_Settings_Data_Preferences_Label"};for(int i=0;i<switches.size();++i)if(switches[i]->isChecked())selected<<translated(catalog_,labels[i]);if(selected.empty())return;
        if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Settings_Data_Section_Title"),translated(catalog_,"#LOC_Settings_Data_Confirm_Message").replace("<<1>>",selected.join('\n'))))return;
        try{
            // A running operation may be using the temporary files.
            const bool kept=switches[0]->isChecked()&&working();
            if(switches[0]->isChecked()&&!kept){map_images().clear();storage_.remove_temporary();history_.reset(state_);}
            if(switches[1]->isChecked()){storage_.remove_inputs();state_=defaults();history_.reset(state_);apply_state();}
            if(switches[2]->isChecked()){auto slots=store_.slots();for(const auto& item:slots)store_.remove(item.at("id"));selected_save_.clear();refresh_saves();}
            if(switches[3]->isChecked()&&!output_presets_.empty())edit_output_presets([](Json& presets){presets.clear();});
            if(switches[4]->isChecked()){
                storage_.remove_settings();ui_cache_["ui_settings"]={{"language",property("language").toString().toStdString()}};
                {QSignalBlocker blocked(decimals);decimals->setCurrentIndex(decimals->findData("-1"));}developer->setChecked(false);apply_theme("light");ui_cache_["sidebar_visible"]=ui_cache_["quick_visible"]=true;sidebar_overlay_=quick_overlay_=false;layout_sidebar();
            }
            if(!save_cache())return;for(auto* choice:switches)choice->setChecked(false);
            QMessageBox::information(this,translated(catalog_,"#LOC_Settings_Data_Section_Title"),translated(catalog_,kept?"#LOC_Settings_Data_Active_Run_Message":"#LOC_Settings_Data_Complete_Message"));
        }catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Settings_Data_Section_Title"),error_text(catalog_,e.what()));}
    });
}
}
