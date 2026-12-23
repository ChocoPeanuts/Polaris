#include "GUI/GUI.hpp"
#include "GUI/update.hpp"
#include "Simulation/monte_carlo.hpp"
#include "Simulation/custom_run.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/request.hpp"
#include "GUI/sil_page.hpp"
#include "GUI/structure_page.hpp"
#include "GUI/custom_run_dialog.hpp"
#include "Design/export.hpp"
#include "Design/design.hpp"
#include "Output/animation.hpp"
#include <QSplitter>
#include <QTabWidget>
#include <QClipboard>
#include <QDebug>
#include <QScreen>
#include <QScrollBar>
#include <QApplication>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QGroupBox>
#include <QScrollArea>
#include <QPushButton>
#include <QHeaderView>
#include <QFileDialog>
#include <QInputDialog>
#include <QMessageBox>
#include <QVersionNumber>
#include <QCloseEvent>
#include <QSignalBlocker>
#include <QTimer>
#include <QDir>
#include <QtConcurrent>
#include <QDateTime>
#include <QFileInfo>
#include <QPointer>
#include <QMouseEvent>
#include <QGridLayout>
#include <QDateTimeEdit>
#include <QDesktopServices>
#include <QUrl>
#include <QKeyEvent>
#include <QProgressDialog>
#include <QContextMenuEvent>
#include <QScopedValueRollback>
#include <QRegularExpression>
#include <QSlider>
#include <QStyleOptionSlider>
#include <QLocale>
#include <QLibraryInfo>
#include <cmath>
#include <QResizeEvent>
#include <QMenu>
#include <QRadioButton>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <QNetworkAccessManager>
#include <QCache>
#include <QNetworkReply>
#include <set>
#include <QProcess>
#include <fstream>
#include <mutex>
#include <cstdio>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <ctime>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace polaris::desktop {
namespace {
class ActiveSectionStack:public QStackedWidget {
public:
    using QStackedWidget::QStackedWidget;
    QSize sizeHint()const override {return currentWidget()?currentWidget()->sizeHint():QSize{};}
    QSize minimumSizeHint()const override {return currentWidget()?currentWidget()->minimumSizeHint():QSize{};}
};
// A page of tabs that asks for room only while it is the one shown.
class TabPage final:public QWidget {
public:using QWidget::QWidget;bool current=false;
    QSize sizeHint()const override{return current?QWidget::sizeHint():QSize(0,0);}QSize minimumSizeHint()const override{return current?QWidget::minimumSizeHint():QSize(0,0);}
};
// A section whose title, with its switch, sits on the top border; only the heading remains while the section is hidden.
class ToggleSection:public QWidget {
public:
    explicit ToggleSection(QWidget* parent):QWidget(parent),group(new QGroupBox(this)),head(new QWidget(this)){
        head->setAutoFillBackground(true);auto* line=new QHBoxLayout(head);line->setContentsMargins(5,0,5,0);line->setSpacing(8);
        auto* outer=new QVBoxLayout(this);outer->setContentsMargins(0,0,0,0);outer->setSpacing(0);outer->addWidget(group);setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    }
    void place(){const int height=head->sizeHint().height();setMinimumHeight(height);layout()->setContentsMargins(0,std::max(0,height/2-ui_pixels(this,8)),0,0);head->adjustSize();head->move(ui_pixels(this,9),0);head->raise();}
    QGroupBox* group;QWidget* head;
protected:
    void resizeEvent(QResizeEvent* event)override {QWidget::resizeEvent(event);place();}
};
class ComponentSections:public QGroupBox {
public:
    ComponentSections(QWidget* parent,const QList<QPair<QString,QString>>& choices):QGroupBox(parent){
        setProperty("component_sections",true);
        setStyleSheet(ui_style("QGroupBox[component_sections=\"true\"] {margin-top:16px;padding-top:12px;}",this));
        auto* body=new QVBoxLayout(this);body->setContentsMargins(10,18,10,10);body->setSpacing(0);
        stack_=new ActiveSectionStack(this);stack_->setObjectName("component.pages");stack_->setFrameShape(QFrame::NoFrame);body->addWidget(stack_);
        selector_=new ChoiceButtons(this,choices);selector_->setObjectName("component.selector");selector_->setAutoFillBackground(true);
        selector_->changed=[this](const QString& value){stack_->setCurrentIndex(value.toInt());};
        connect(stack_,&QStackedWidget::currentChanged,this,[this](int index){
            selector_->setValue(QString::number(index));stack_->updateGeometry();updateGeometry();
            if(auto* owner=parentWidget();owner&&owner->layout()){owner->layout()->invalidate();owner->layout()->activate();}
            if(shown)shown(index);
        });
        setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
    }
    void addSection(QWidget* content){stack_->addWidget(content);}
    int current()const{return stack_->currentIndex();}
    std::function<void(int)> shown;
    void reveal(QWidget* target){for(int i=0;i<stack_->count();++i)if(stack_->widget(i)->isAncestorOf(target)){stack_->setCurrentIndex(i);break;}}
    QSize minimumSizeHint()const override {auto size=QGroupBox::minimumSizeHint();size.setWidth(std::max(size.width(),selector_->sizeHint().width()+ui_pixels(this,24)));return size;}
protected:
    void resizeEvent(QResizeEvent* event)override {QGroupBox::resizeEvent(event);selector_->adjustSize();selector_->move(ui_pixels(this,12),0);selector_->raise();}
private:
    ActiveSectionStack* stack_;
    ChoiceButtons* selector_;
};
// The state field that holds a key: that of the list for a key of a fin set.
std::string stored_key(const std::string& key){return key.substr(0,key.find('/'));}
const Json& resource(const char* file){return resource_json(file);}
bool english_interface(const Json& settings){auto found=settings.find("ui_settings");return found!=settings.end()&&found->value("language",Json())=="en";}
QCache<QString,QImage>& map_images(){static QCache<QString,QImage> images(50*1024*1024);return images;}
}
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
bool launch_application(const QString& program,const QStringList& arguments,const QString& directory){
    QProcess process;process.setProgram(program);process.setArguments(arguments);process.setWorkingDirectory(directory);
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args){args->flags|=CREATE_NO_WINDOW;});
#endif
    qint64 pid=0;bool started=process.startDetached(&pid);application_debug("restart.launch",started?QString("pid=%1").arg(pid):process.errorString());return started;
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
    application_debug("restart.request",program);if(program.isEmpty()||!launch_application(program,arguments,QDir::currentPath()))return false;
    restart_prepared_=true;return close();
}
Json Window::defaults()const{return schema_.defaults(local_datetime(),default_downloads_directory());}

Window::Window(Storage storage,QWidget* parent):QMainWindow(parent),schema_(settings_schema()),storage_(std::move(storage)),output_(resource("application_schema.json")),catalog_(resource(english_interface(storage_.data.at("settings"))?"en.json":"jp.json")),history_(schema_),store_(schema_){
    const auto& saved=storage_.data;const bool english=english_interface(saved.at("settings"));setProperty("language",english?"en":"jp");QLocale::setDefault(QLocale(english?QLocale::English:QLocale::Japanese));if(!english&&qt_translator_.load("qtbase_ja",QLibraryInfo::path(QLibraryInfo::TranslationsPath)))qApp->installTranslator(&qt_translator_);
    application_debug("startup.resources",QString("fields=%1 pages=%2").arg(schema_.fields().size()).arg(output_.at("pages").size()));
    state_=defaults();state_.update(saved.at("state"));for(auto it=saved.at("design_applied").begin();it!=saved.at("design_applied").end();++it)if(schema_.in_scope(it.key(),"startup"))design_applied_[it.key()]=it.value();
    ui_cache_={{"theme",saved.at("settings").value("theme",std::string("Light"))},{"ui_settings",saved.at("settings").value("ui_settings",Json::object())}};for(const char* key:{"sidebar_visible","quick_visible"})ui_cache_[key]=saved.at("window").value(key,true);ui_cache_["ui_settings"]["language"]=property("language").toString().toStdString();
    const auto selected=saved.at("window").value("selected_slot",std::string{});store_.restore(saved.at("slots"),selected);if(developer_version())store_.add_debug(translated(catalog_,"#LOC_FileMgr_DebugSlot").toStdString(),defaults());selected_save_=QString::fromStdString(store_.selected());
    if(!storage_.recovered.isEmpty()){setProperty("startup_recovery_backup",storage_.recovered);QTimer::singleShot(0,this,[this]{QMessageBox::warning(this,"Polaris",translated(catalog_,"#LOC_Error_CacheRecovered").replace("<<1>>",storage_.recovered.join('\n')));});}
    storage_.data=Json();
    const auto lost=normalize_file_sources();
    structure_timer_.setSingleShot(true);connect(&structure_timer_,&QTimer::timeout,this,[this](){refresh_structure();});cache_timer_.setSingleShot(true);connect(&cache_timer_,&QTimer::timeout,this,[this](){save_cache(false);});setWindowTitle("Polaris");resize(ui_pixels(this,1480),ui_pixels(this,930));apply_theme(QString::fromStdString(ui_cache_.value("theme",std::string("Light"))));build();history_.reset(state_);show_file_fallback(lost);qApp->installEventFilter(this);QTimer::singleShot(0,this,[this](){preload_models();});
}
Window::~Window(){qApp->removeEventFilter(this);stop_workers();application_debug("window.destroyed");}
bool Window::working()const{
    auto running=[](const QFutureWatcher<Json>* worker){return worker&&worker->isRunning();};
    bool result=running(watcher_)||(update_worker_&&update_worker_->isRunning());for(const auto& view:designs_)result|=running(view.worker)||running(view.export_worker);return result;
}
void Window::stop_workers(){
    if(cancel_)cancel_->store(true);if(update_cancel_)update_cancel_->store(true);for(auto& view:designs_)if(view.cancel)view.cancel->store(true);
    if(update_worker_)update_worker_->waitForFinished();
    if(watcher_)watcher_->waitForFinished();for(auto& view:designs_){if(view.worker)view.worker->waitForFinished();if(view.export_worker)view.export_worker->waitForFinished();}
}
void Window::apply_theme(const QString& theme){
    WidgetUpdateGuard updates(this);bool dark=theme.compare("dark",Qt::CaseInsensitive)==0;auto themedWidgets=qApp->allWidgets();bool refreshStyle=qApp->property("polaris.style_ready").toBool();if(refreshStyle)for(auto* widget:themedWidgets)widget->style()->unpolish(widget);QPalette palette;
    palette.setColor(QPalette::Window,QColor(dark?"#3c3f41":"#f2f2f2"));palette.setColor(QPalette::WindowText,QColor(dark?"#eeeeee":"#202020"));palette.setColor(QPalette::Base,QColor(dark?"#45494a":"#ffffff"));palette.setColor(QPalette::AlternateBase,QColor(dark?"#414547":"#f6f7f8"));palette.setColor(QPalette::Text,palette.color(QPalette::WindowText));palette.setColor(QPalette::Button,QColor(dark?"#4b4f51":"#eeeeee"));palette.setColor(QPalette::ButtonText,palette.color(QPalette::WindowText));palette.setColor(QPalette::Highlight,QColor("#4a78a4"));palette.setColor(QPalette::Mid,QColor(dark?"#696d70":"#c2c5c8"));palette.setColor(QPalette::HighlightedText,Qt::white);palette.setColor(QPalette::Disabled,QPalette::Text,QColor(dark?"#93989b":"#9c9fa2"));palette.setColor(QPalette::Disabled,QPalette::ButtonText,palette.color(QPalette::Disabled,QPalette::Text));palette.setColor(QPalette::Disabled,QPalette::Base,QColor(dark?"#2e3032":"#e1e3e5"));palette.setColor(QPalette::PlaceholderText,QColor(dark?"#b1b5b8":"#667078"));palette.setColor(QPalette::Link,palette.color(QPalette::PlaceholderText));qApp->setPalette(palette);setPalette(palette);
    // Refresh each widget once. QApplication stylesheet replacement revisits descendants repeatedly.
    if(!qApp->property("polaris.style_ready").toBool()){qApp->setStyleSheet(ui_style(QString("QGroupBox {border:1px solid %1;border-radius:2px;margin-top:8px;padding-top:5px;} QGroupBox::title {font-family:Yu Gothic UI;font-size:10pt;subcontrol-origin:margin;left:9px;padding:0 5px;font-weight:600;} QLabel[muted=\"true\"] {color:%2;} QLineEdit,QComboBox,QDateTimeEdit {min-height:22px;padding:0 4px;} QPushButton,QToolButton {font-family:Yu Gothic UI;font-size:10pt;min-height:22px;padding:2px 8px;border:1px solid %1;background:%3;border-radius:2px;} QPushButton:hover,QToolButton:hover {border-color:#4a78a4;} QToolButton[navigation=\"true\"] {border:none;background:transparent;padding-right:18px;} QToolButton::menu-indicator {subcontrol-origin:padding;subcontrol-position:right center;right:4px;} QToolButton[choice=\"true\"] {min-height:0;border:1px solid %1;padding:0 1px;} QToolButton[reference=\"true\"],QPushButton[compact_button=\"true\"] {font-size:9pt;} QToolButton[more=\"true\"] {border:none;background:transparent;padding:0;font-size:14pt;font-weight:600;} QToolButton[choice=\"true\"]:checked {background:#4a78a4;color:white;} QToolButton[choice=\"true\"]:disabled {color:%2;} QToolButton[choice=\"true\"]:checked:disabled {background:%3;color:%2;} QPushButton[primary=\"true\"] {min-height:0;padding:0;font-weight:600;border:1px solid %1;background:#70bd91;color:#14241b;} QPushButton[workflow_item=\"true\"] {text-align:left;border:none;border-radius:0;padding:7px 14px;} QPushButton[workflow_item=\"true\"]:hover {background:#4a78a4;color:white;} QTableWidget[objectName=\"saved.conditions\"] {border:none;} QToolButton[pill=\"true\"] {min-height:0;min-width:0;padding:0;border:none;background:transparent;} QPushButton[top_action=\"true\"] {min-height:0;padding:0 10px;} QTableView {border:1px solid %1;} QTabWidget::pane {border:1px solid %1;background:transparent;top:-1px;} QTabBar {background:transparent;} QTabBar::scroller {width:48px;} QTabBar::tab {background:transparent;border:1px solid %1;padding:4px 12px;margin-right:-1px;} QTabBar::tab:last,QTabBar::tab:only-one {margin-right:0;} QTabBar::tab:selected {background:palette(window);border-bottom-color:palette(window);} QSplitter::handle {background:transparent;} QSplitter::handle:hover {background:%1;}").arg("palette(mid)","palette(link)","palette(button)"),this));qApp->setProperty("polaris.style_ready",true);}else for(auto* widget:themedWidgets)widget->style()->polish(widget);
    for(auto* table:findChildren<QTableWidget*>()){auto panel=palette;panel.setColor(QPalette::Base,panel.color(QPalette::Window));table->setPalette(panel);}ui_cache_["theme"]=dark?"dark":"light";if(theme_button_)theme_button_->setText(translated(catalog_,dark?"#LOC_Theme_Light":"#LOC_Theme_Dark"));update();request_cache_save();
}
void Window::apply_state(const Json* previous,QWidget* added){
    auto changed=[&](const QString& key){auto code=stored_key(key.toStdString());return !previous||previous->at(code)!=state_.at(code)||(key.startsWith("out.content.")&&previous->at("out.preset")!=state_.at("out.preset"));};
    refresh_fins();
    for(const auto& key:fields_.uniqueKeys())if(changed(key)){
        if(added){bool present=false;for(auto* field:fields_.values(key))present|=added->isAncestorOf(field);if(!present)continue;}
        sync_field(key);
    }
    bool conditionsChanged=!previous;
    if(previous)for(auto it=schema_.fields().begin();it!=schema_.fields().end();++it){if(it.key().rfind("out.content.",0)==0)continue;const auto& field=it.value();auto type=field.at("type").get<std::string>();if((type=="bool"||type=="path"||field.contains("choices"))&&previous->at(it.key())!=state_.at(it.key())){conditionsChanged=true;break;}}
    for(const char* key:{"structure.fins","payload.structure.fins","sil.codes","sil.active"})conditionsChanged|=changed(key);
    for(auto* page:sil_pages_)if(page)page->setState(state_);
    if(conditionsChanged)refresh_enabled();refresh_input_validity();refresh_variation_signs();update_previews();refresh_design_marks();structure_timer_.start(0);
    if(custom_comparisons_&&(changed("out.custom_outputs")||changed("out.custom_compare_outputs")))QTimer::singleShot(0,this,[this](){refresh_custom_comparisons();});
    if(custom_list_&&changed("out.custom_outputs"))QTimer::singleShot(0,this,[this](){custom_list_->refresh();});
    if(custom_jobs_&&changed("sim.custom_jobs"))QTimer::singleShot(0,this,[this](){refresh_custom_jobs();});
}
void Window::update_field(const QString& key,const Json& value){auto code=key.toStdString();clear_design_mark(key);if(!has_setting(state_,code)||setting_value(state_,code)==value)return;auto before=state_;set_setting(state_,code,value);normalize_file_source(key);
    if(code.rfind("payload.",0)==0&&code.size()>5&&code.compare(code.size()-5,5,"_base")==0){
        auto position=code.substr(0,code.size()-5);
        auto length=position=="payload.mount_position"?"structure.length":"payload.structure.length";
        if(setting_defined(schema_,position))try{
            double span=schema_.numeric_value(length,state_.at(length));
            double old=setting_number(schema_,before,position);
            set_setting(state_,position,QString::number(span-old,'g',16).toStdString());
        }catch(const std::exception&){state_=before;sync_field(key);return;}
    }
    bool dragging=false;for(auto* widget:fields_.values(key))if(auto* slider=qobject_cast<QSlider*>(widget))dragging|=slider->isSliderDown();if(dragging)history_.begin_edit(stored_key(code));else history_.commit(before,state_,stored_key(code));invalidate_design(key);apply_state(&before);request_cache_save();if(code.rfind("out.animation_",0)==0||key.endsWith("Animation_blend"))preload_models();}
// Importing a large animation model file takes up to about a second; load it in the background
// when .blend output is selected so the first run reuses the cached mesh.
void Window::preload_models(){
    bool blend=false;for(auto it=state_.begin();it!=state_.end()&&!blend;++it){const auto& key=it.key();blend=it.value()==true&&key.size()>15&&key.compare(key.size()-15,15,"Animation_blend")==0;}
    if(!blend)return;Json models=Json::object();for(const char* prefix:{"out.animation_model_","out.animation_payload_model_"})for(const char* suffix:{"source","file"}){auto key=std::string(prefix)+suffix;if(state_.contains(key))models[key]=state_.at(key);}
    (void)QtConcurrent::run([models=std::move(models)](){preload_animation_models(models);});
}
void Window::apply_values(const Json& values){
    commit_focused_edit();auto before=state_;state_.update(values);const auto lost=normalize_file_sources();history_.commit(before,state_);
    for(auto it=values.begin();it!=values.end();++it)if(before.at(it.key())!=state_.at(it.key()))invalidate_design(QString::fromStdString(it.key()));
    apply_state(&before);request_cache_save();if(!running_)show_file_fallback(lost);
}
namespace {
struct FileSource {const char *source,*path,*fallback;};
const FileSource fileSources[]={{"engine.thrust_source","engine.thrust_file","Constant"},{"wind.model","wind.file","Power Law"},{"aero.cd_source","aero.cd_file","Constant"},{"aero.cna_source","aero.cna_file","Constant"},{"aero.cp_source","aero.cp_file","Constant"},{"out.animation_model_source","out.animation_model_file","Specifications"},{"out.animation_payload_model_source","out.animation_payload_model_file","Specifications"},{"payload.engine.thrust_source","payload.engine.thrust_file","Constant"},{"payload.aero.cd_source","payload.aero.cd_file","Constant"},{"payload.aero.cna_source","payload.aero.cna_file","Constant"},{"payload.aero.cp_source","payload.aero.cp_file","Constant"}};
// A calculation input read from a file (not the animation shapes, which only change the output appearance).
bool calculation_file(const FileSource& link){return std::string(link.source).rfind("out.",0)!=0;}
bool reference_available(const Json& state,const char* key){auto path=input_path(state.value(key,std::string{}));QFileInfo file(path_string(path));return !path.empty()&&file.isFile()&&file.isReadable();}
}
// A File choice needs a readable file: with an empty path or a missing file the input falls back to its other model (Constant, the power
// law for the wind) and the File button is off. A path that is not found keeps its text, framed red. Choosing a file selects File again.
QStringList Window::normalize_file_sources(){auto missing=missing_files(state_);for(const auto& link:fileSources)normalize_file_source(link.source);return missing;}
// Names the calculation inputs that lost their file, as the results change with them. A run stops for it; the next one uses the new models.
void Window::show_file_fallback(const QStringList& keys,bool run){
    if(keys.isEmpty())return;std::vector<std::string> codes;for(const auto& key:keys)codes.push_back(key.toStdString());
    show_status_error(true);status_->setText(translated(catalog_,run?"#LOC_Status_FileFallbackRun":"#LOC_Status_FileFallback").replace("<<1>>",input_error_names(codes).join(translated(catalog_,"#LOC_Common_ListSeparator"))));}
void Window::normalize_file_source(const QString& edited){for(const auto& link:fileSources)if((edited==link.source||edited==link.path)&&state_[link.source]=="File"&&!reference_available(state_,link.path)){state_[link.source]=link.fallback;sync_field(link.source);}}
QStringList Window::missing_files(const Json& state){QStringList keys;for(const auto& link:fileSources)if(calculation_file(link)&&state.value(link.source,Json())=="File"&&!reference_available(state,link.path))keys<<QString::fromUtf8(link.path);return keys;}
void Window::apply_reference_file(const QString& key,const QString& path){auto before=state_;state_[key.toStdString()]=path.toStdString();for(const auto& link:fileSources)if(key==link.path){state_[link.source]="File";}history_.commit(before,state_,key.toStdString());invalidate_design(key);apply_state();request_cache_save();}
void Window::refresh_input_validity(){
    if(auto* entry=dynamic_cast<NumericEntry*>(QApplication::focusWidget());entry&&entry->window()==this&&entry->property("state_edited").toBool())return;
    auto errors=input_context_errors();
    for(auto it=fields_.begin();it!=fields_.end();++it)if(auto* numeric=dynamic_cast<NumericEntry*>(it.value()))numeric->setContextError(errors.value(it.key()).join('\n'));
    // A path whose file is not found is framed like an invalid number: it shows why File cannot be chosen. It does not stop a run.
    for(const auto& link:fileSources){if(!calculation_file(link))continue;bool invalid=!state_.value(link.path,std::string{}).empty()&&!reference_available(state_,link.path);for(auto* widget:fields_.values(QString::fromUtf8(link.path)))if(auto* entry=qobject_cast<QLineEdit*>(widget)){auto sheet=invalid?QString("QLineEdit {border:1px solid #bb4040;}"):QString{};if(entry->styleSheet()!=sheet)entry->setStyleSheet(sheet);entry->setProperty("validation_tip",invalid?translated(catalog_,"#LOC_Input_FileRequired"):QString{});}}
}
QMap<QString,QStringList> Window::input_context_errors(){
    // These are cheap input checks only: never load files or start a solver while typing.
    // Missing/invalid prerequisites keep their own scalar error, without cascading errors.
    std::map<std::string,double> values;QMap<QString,QStringList> errors;
    auto n=[&](const char* key){return values.at(key);};
    auto check=[&](std::initializer_list<const char*> keys,const auto& test){
        for(auto key:keys)if(!values.count(key))try{values[key]=schema_.numeric_value(key,state_.at(key));}catch(const std::exception&){return;}
        test();
    };
    auto message=[&](const char* key){return translated(catalog_,key);};
    auto mark=[&](std::initializer_list<const char*> keys,const QString& text){for(auto key:keys)if(!errors[key].contains(text))errors[key]<<text;};
    auto label=[&](const char* key){return translated(catalog_,schema_.field(key).at("label_key").get<std::string>());};
    auto positive=[&](const char* key){check({key},[&](){if(n(key)<=0)mark({key},message("#LOC_Input_Positive"));});};
    auto within=[&](const char* key,const char* length){check({key,length},[&](){if(n(key)<0||n(key)>n(length))mark({key},message("#LOC_Input_WithinBody").replace("<<1>>",numeric_text(n(length))));});};
    auto ordered=[&](const char* lo,const char* hi){check({lo,hi},[&](){if(n(lo)>n(hi))mark({lo,hi},message("#LOC_Input_OrderedRange"));});};
    auto less_equal=[&](const char* a,const char* b){check({a,b},[&](){if(n(a)>n(b))mark({a,b},message("#LOC_Input_LessEqual").replace("<<1>>",label(a)).replace("<<2>>",label(b)));});};
    for(auto key:{"structure.dry_cg","prop.fuel_cg","prop.oxidizer_cg_filled","prop.oxidizer_tank_port","structure.upper_lug","structure.lower_lug"})within(key,"structure.length");
    // The lower lug rests at the launch point: it must not lie ahead of the upper lug (with tip-off they must also differ).
    check({"structure.upper_lug","structure.lower_lug","structure.length"},[&](){
        auto tail=[&](const char* key){return state_[std::string(key)+"_base"]=="Nose"?n("structure.length")-n(key):n(key);};
        double upper=tail("structure.upper_lug"),lower=tail("structure.lower_lug");
        if(lower>upper||(state_["structure.tipoff_enabled"]==true&&upper<=lower))mark({"structure.upper_lug","structure.lower_lug"},message("#LOC_Input_LugOrder"));
    });
    if(state_["aero.cp_source"]=="Constant")within("aero.const_cp","structure.length");
    within("control.tvc_pivot","structure.length");within("payload.control.tvc_pivot","payload.structure.length");
    // Outer shape: the first dimension that does not fit is framed, for the body and for each fin set.
    for(bool payload:{false,true})if(const auto front=body_front(schema_,state_,payload)){
        auto trial=state_;const std::string prefix=input_error_prefix;
        for(int guard=0;guard<64;++guard)try{body_shape(schema_,trial,payload,front->end,true);break;}catch(const std::invalid_argument& error){
            const std::string text=error.what();if(text.rfind(prefix,0)!=0)break;const auto key=text.substr(prefix.size());
            try{setting_number(schema_,state_,key);mark({key.c_str()},message("#LOC_Input_ShapeSize"));}catch(const std::exception&){}// An entry that is no number has its own message.
            const auto fin=fin_key(key);if(!fin)break;Json sets=Json::array();const auto held=fin_sets(trial,payload);for(const auto& set:*held)if(set.at("id")!=fin->id)sets.push_back(set);trial[fin_list_key(payload)]=sets.dump();
        }
    }
    for(const std::string body:{"","payload."}){const auto key=body+"aero.const_cna";
        if(state_[body+"aero.model"]!="Shape"&&state_[body+"aero.cna_source"]=="Constant"&&weak_fin_direction(schema_,state_,!body.empty()))mark({key.c_str()},message("#LOC_Input_WeakDirection"));}
    // Input problems are framed even while their feature is off; only the inputs a run actually uses can stop it (calculation side).
    {
        for(const char* key:{"payload.structure.length","payload.structure.diameter","payload.structure.dry_mass","payload.structure.inertia_pitch","payload.structure.inertia_yaw","payload.structure.inertia_roll"})positive(key);
        within("payload.structure.dry_cg","payload.structure.length");
        within("payload.mount_position","structure.length");if(state_["payload.aero.cp_source"]=="Constant")within("payload.aero.const_cp","payload.structure.length");
        {
            for(const char* key:{"payload.prop.fuel_cg","payload.prop.oxidizer_cg_filled","payload.prop.oxidizer_tank_port"})within(key,"payload.structure.length");
            less_equal("payload.prop.fuel_inner_diameter","payload.prop.fuel_outer_diameter");less_equal("payload.prop.fuel_outer_diameter","payload.structure.diameter");less_equal("payload.prop.fuel_length","payload.structure.length");less_equal("payload.engine.nozzle_exit_diameter","payload.structure.diameter");
            if(state_["payload.engine.thrust_source"]=="Constant"){positive("payload.engine.const_thrust");positive("payload.engine.burn_time");}
        }
        check({"payload.structure.dry_mass","payload.prop.fuel_mass_before_burn","payload.prop.oxidizer_mass_before_burn"},[&](){
            bool propulsion=state_["payload.engine.enabled"]==true,fuel=propulsion&&state_["payload.engine.type"]!="Liquid",oxidizer=propulsion&&state_["payload.engine.type"]=="Solid";
            double structural=n("payload.structure.dry_mass")-(fuel?n("payload.prop.fuel_mass_before_burn"):0)-(oxidizer?n("payload.prop.oxidizer_mass_before_burn"):0);
            if(structural<=0)mark({"payload.structure.dry_mass"},message("#LOC_Input_StructuralMass"));
        });
        // The vehicle inputs describe the whole vehicle: a payload that reaches its tip is its front, a shorter one is inside.
        if(state_["payload.enabled"]==true){
            check({"payload.mount_position","payload.structure.length","structure.length"},[&](){
                const double length=n("structure.length"),mount=state_["payload.mount_position_base"]=="Nose"?length-n("payload.mount_position"):n("payload.mount_position"),top=mount+n("payload.structure.length");
                if(top>length*1.001)mark({"payload.mount_position","payload.structure.length"},message("#LOC_Input_PayloadFront"));});
            check({"payload.structure.diameter","structure.diameter","structure.nose_diameter"},[&](){
                const auto front=body_front(schema_,state_,false);if(!front||!front->mount)return;
                if(!front->exposed&&n("payload.structure.diameter")>n("structure.diameter"))mark({"payload.structure.diameter"},message("#LOC_Input_PayloadInsideFairing"));
                if(front->exposed&&n("structure.nose_diameter")<=0)mark({"structure.nose_diameter"},message("#LOC_Input_NoseFace"));});
            check({"structure.dry_mass","payload.structure.dry_mass","prop.fuel_mass_before_burn","prop.oxidizer_mass_before_burn"},[&](){
                const double propellant=(state_["engine.type"]!="Liquid"?n("prop.fuel_mass_before_burn"):0)+(state_["engine.type"]=="Solid"?n("prop.oxidizer_mass_before_burn"):0);
                if(n("structure.dry_mass")<=n("payload.structure.dry_mass")+propellant)mark({"structure.dry_mass"},message("#LOC_Input_StageMass"));});
        }
    }
    less_equal("prop.fuel_inner_diameter","prop.fuel_outer_diameter");less_equal("prop.fuel_outer_diameter","structure.diameter");less_equal("prop.fuel_length","structure.length");less_equal("engine.nozzle_exit_diameter","structure.diameter");
    for(const char* prefix:{"prop.","payload.prop."})for(const char* kind:{"fuel","oxidizer"}){auto before=std::string(prefix)+kind+"_mass_before_burn",after=std::string(prefix)+kind+"_mass_after_burn";check({before.c_str(),after.c_str()},[&](){if(n(before.c_str())<=n(after.c_str()))mark({before.c_str(),after.c_str()},message("#LOC_Input_Consumption"));});}
    for(auto key:{"structure.dry_mass","structure.inertia_pitch","structure.inertia_yaw","structure.inertia_roll","launch.rail_length"})positive(key);
    check({"structure.dry_mass","prop.fuel_mass_before_burn","prop.oxidizer_mass_before_burn"},[&](){
        bool fuel=state_["engine.type"]!="Liquid",oxidizer=state_["engine.type"]=="Solid";
        double structural=n("structure.dry_mass")-(fuel?n("prop.fuel_mass_before_burn"):0)-(oxidizer?n("prop.oxidizer_mass_before_burn"):0);
        if(structural<=0){mark({"structure.dry_mass"},message("#LOC_Input_StructuralMass"));if(fuel)mark({"prop.fuel_mass_before_burn"},message("#LOC_Input_StructuralMass"));if(oxidizer)mark({"prop.oxidizer_mass_before_burn"},message("#LOC_Input_StructuralMass"));}
        check({"para.canopy_mass"},[&](){if(n("para.canopy_mass")>=structural)mark({"para.canopy_mass"},message("#LOC_Recovery_Error_Mass"));});
    });
    {
        within("para.attachment_z","structure.length");for(auto key:{"para.canopy_mass","para.canopy_diameter","para.line_length","para.line_stiffness"})positive(key);
    }
    if(state_["engine.thrust_source"]=="Constant"){positive("engine.const_thrust");positive("engine.burn_time");}
    // Editable inputs are always checked (power law and grid ranges stay editable with any model or mode).
    less_equal("wind.reference_height","wind.max_altitude");
    within("bw.dry_cg","bw.length");within("bw.upper_fin_position","bw.length");for(auto key:{"bw.upper_root_chord","bw.upper_span"})positive(key);
    for(auto key:{"bw.length","bw.diameter","bw.nose_length","bw.dry_mass","bw.fin_thickness","bw.young_modulus"})positive(key);
    for(auto key:{"bw.fin_count","bw.upper_fin_count","pd.gore_count"})check({key},[&](){if(std::floor(n(key))!=n(key))mark({key},message("#LOC_Input_Integer"));});
    check({"bw.poisson_ratio"},[&](){if(n("bw.poisson_ratio")>=.5)mark({"bw.poisson_ratio"},message("#LOC_Input_Poisson"));});
    check({"bw.nose_length","bw.tail_length","bw.length"},[&](){if(n("bw.nose_length")+n("bw.tail_length")>=n("bw.length"))mark({"bw.nose_length","bw.tail_length","bw.length"},message("#LOC_Input_BodySections"));});
    if(state_["bw.nose_shape"]=="ogive")check({"bw.nose_length","bw.diameter"},[&](){if(n("bw.nose_length")<n("bw.diameter")/2)mark({"bw.nose_length","bw.diameter"},message("#LOC_Input_Ogive"));});
    check({"bw.tail_length"},[&](){if(n("bw.tail_length")>0)less_equal("bw.tail_diameter","bw.diameter");});
    for(auto range:{std::pair{"bw.root_chord_min","bw.root_chord_max"},{"bw.tip_chord_min","bw.tip_chord_max"},{"bw.span_min","bw.span_max"},{"bw.offset_min","bw.offset_max"},{"bw.fst_min","bw.fst_max"}})ordered(range.first,range.second);
    check({"bw.fst_min","bw.fst_max","bw.fst_target"},[&](){if(n("bw.fst_min")<=n("bw.fst_max")&&(n("bw.fst_target")<n("bw.fst_min")||n("bw.fst_target")>n("bw.fst_max")))mark({"bw.fst_target"},message("#LOC_DesignError_FSTTargetRange").replace("<<1>>",numeric_text(n("bw.fst_target"))).replace("<<2>>",numeric_text(n("bw.fst_min"))).replace("<<3>>",numeric_text(n("bw.fst_max"))));});
    if(state_["bw.trailing_edge_mode"]=="angle"){
        ordered("bw.trailing_edge_angle_min","bw.trailing_edge_angle_max");
        check({"bw.trailing_edge_angle_min","bw.trailing_edge_angle_max"},[&](){double lo=n("bw.trailing_edge_angle_min"),hi=n("bw.trailing_edge_angle_max");if(lo==hi&&(lo==0||lo==180))mark({"bw.trailing_edge_angle_min","bw.trailing_edge_angle_max"},message("#LOC_DesignError_TrailingAngle"));});
    }else ordered("bw.trailing_edge_length_min","bw.trailing_edge_length_max");
    for(auto range:{std::pair{"bw.root_chord_min","bw.root_chord_max"},{"bw.tip_chord_min","bw.tip_chord_max"},{"bw.span_min","bw.span_max"},{"bw.offset_min","bw.offset_max"},{"bw.trailing_edge_length_min","bw.trailing_edge_length_max"}}){
        if(std::string(range.first)=="bw.trailing_edge_length_min"&&state_["bw.trailing_edge_mode"]=="angle")continue;
        check({range.first,range.second,"bw.rounding"},[&](){
            double step=n("bw.rounding"),lo=n(range.first),hi=n(range.second);auto key=std::string(range.first);
            if(key=="bw.root_chord_min"||key=="bw.span_min")lo=std::max(lo,step);
            bool geometry_valid=true;
            if(key=="bw.root_chord_min"||key=="bw.offset_min"){
                geometry_valid=false;
                check({"bw.length","bw.nose_length","bw.tail_length","bw.diameter","bw.tail_diameter"},[&](){
                    double length=n("bw.length"),nose=n("bw.nose_length"),tail=n("bw.tail_length");
                    if(length<=nose+tail||nose<=0||n("bw.diameter")<=0||(tail>0&&n("bw.tail_diameter")>n("bw.diameter")))return;
                    geometry_valid=true;double limit=length-nose;
                    if(key=="bw.root_chord_min")limit-=tail-(tail>0?std::hypot(tail,(n("bw.diameter")-n("bw.tail_diameter"))/2):0);
                    hi=std::min(hi,limit);
                });
            }
            if(!geometry_valid)return;
            if(lo>hi)mark({range.first,range.second},message("#LOC_DesignError_Bounds"));
            else if(std::ceil(lo/step-1e-10)>std::floor(hi/step+1e-10))mark({range.first,range.second,"bw.rounding"},message("#LOC_DesignError_NoManufacturing"));
        });
    }
    check({"bw.operational_altitude","bw.evaluation_speed"},[&](){if(n("bw.evaluation_speed")/atmosphere(n("bw.operational_altitude"))[3]>.8)mark({"bw.evaluation_speed","bw.operational_altitude"},message("#LOC_DesignError_DragMach"));});
    {
        // Speed is a minimum and a maximum; direction is a Start and a clockwise Span, which may cross north (spec 1.310).
        ordered("wind.grid_speed_min","wind.grid_speed_max");
        check({"wind.grid_speed_min","wind.grid_speed_max","wind.grid_speed_step"},[&](){if(n("wind.grid_speed_min")<n("wind.grid_speed_max")&&n("wind.grid_speed_step")==0)mark({"wind.grid_speed_step"},message("#LOC_Input_GridStep"));});
        check({"wind.grid_direction_span","wind.grid_direction_step"},[&](){if(n("wind.grid_direction_span")>0&&n("wind.grid_direction_step")==0)mark({"wind.grid_direction_step"},message("#LOC_Input_GridStep"));});
        check({"wind.grid_direction_start","wind.grid_direction_span","wind.grid_direction_step","wind.grid_speed_min","wind.grid_speed_max","wind.grid_speed_step"},[&](){
            try{grid_case_count(schema_,state_);}catch(const std::exception& e){if(std::string(e.what()).find("budget exceeded")!=std::string::npos||std::string(e.what())=="Grid exceeds 1000 cases")mark({"wind.grid_direction_start","wind.grid_direction_span","wind.grid_direction_step","wind.grid_speed_min","wind.grid_speed_max","wind.grid_speed_step"},message("#LOC_Input_GridBudget"));}
        });
    }
    // With the dynamic time step the event grid (minimum time step) may not be coarser than the step grid (spec 1.312).
    check({"sim.min_time_step","sim.max_time_step"},[&](){if(n("sim.min_time_step")>n("sim.max_time_step"))mark({"sim.min_time_step"},message("#LOC_Input_LessEqual").replace("<<1>>",label("sim.min_time_step")).replace("<<2>>",label("sim.max_time_step")));});
    // The power-law profile peaks at the maximum altitude; it may not exceed the 150 m/s model limit (Single/Monte Carlo speed, and the largest Grid speed).
    auto windPeak=[&](const char* speed){check({speed,"wind.reference_height","wind.exponent","wind.max_altitude"},[&](){if(n("wind.reference_height")<=0||n("wind.exponent")<1)return;double peak=n(speed)*std::pow(n("wind.max_altitude")/n("wind.reference_height"),1/n("wind.exponent"));if(peak>150)mark({speed},message("#LOC_Input_WindProfileMax").replace("<<1>>",QString::number(peak,'f',1)));});};
    if(state_.value("wind.model",std::string{})=="Power Law")windPeak("wind.single_speed");
    windPeak("wind.grid_speed_max");
    // A flat surface is known without loading terrain: the launch point may not lie below it (the DEM surface is checked when the run starts).
    if(state_.value("terrain.model",std::string{})=="Absolute 0 m")check({"launch.altitude"},[&](){if(n("launch.altitude")<0)mark({"launch.altitude"},message("#LOC_Input_BelowGround"));});
    return errors;
}
QStringList Window::run_input_errors(QStringList* lost){
    // Only an input this run uses can stop it: inputs of the other run modes, of the design pages, of switched-off functions and disabled
    // fields are left to their red frame. Range, number format and cross-field checks are those the fields show.
    const auto mode=state_.value("sim.mode",std::string("Single"));const bool collection=mode=="Monte Carlo"||mode=="Custom";
    const std::string scope=mode=="Single"?"single":mode=="Grid"?"grid":"montecarlo";
    auto used=[&](const std::string& key,const Json& field){
        auto starts=[&](const char* prefix){return key.rfind(prefix,0)==0;};
        if(starts("bw.")||starts("pd."))return false;
        if(starts("sim.")||starts("out."))return true;
        if(starts("uncertainty."))return collection;
        if(starts("comparison."))return collection&&state_.value("comparison.mode",std::string("Off"))!="Off";
        for(const auto& s:field.at("state_scope"))if(mode=="Custom"?(s=="single"||s=="grid"||s=="montecarlo"):s==scope)return true;
        return false;
    };
    auto context=input_context_errors();std::vector<std::string> keys;
    for(auto it=schema_.fields().begin();it!=schema_.fields().end();++it){
        const auto& key=it.key();const auto& field=it.value();auto type=field.at("type").get<std::string>();if((type!="float"&&type!="int")||!used(key,field))continue;
        bool invalid=context.contains(QString::fromStdString(key));if(!invalid)try{schema_.numeric_value(key,state_.at(key));}catch(const std::exception&){invalid=true;}
        if(!invalid)continue;
        auto trial=state_;trial[key]="unfinished";if(effective_simulation_state(schema_,trial).at(key)!=trial.at(key))continue;
        bool enabled=true;for(auto* widget:fields_.values(QString::fromStdString(key)))enabled&=widget->isEnabled();if(!enabled)continue;
        keys.push_back(key);
    }
    {
        for(bool payload:{false,true}){
            if(payload&&state_["payload.enabled"]!=true)continue;
            const auto sets=fin_sets(state_,payload);for(const auto& set:*sets){const auto id=set.at("id").get<std::string>();
                for(auto it=fin_schema().fields().begin();it!=fin_schema().fields().end();++it){
                    const auto type=it.value().at("type").get<std::string>();if((type!="float"&&type!="int")||(it.key()=="angle_width"&&!collection))continue;const auto key=fin_key(payload,id,it.key());
                    // What effective_simulation_state leaves out is not used; the check of the whole set follows the same rule.
                    bool invalid=context.contains(QString::fromStdString(key));if(!invalid)try{setting_number(schema_,state_,key);}catch(const std::exception&){invalid=true;}
                    if(!invalid)continue;auto trial=state_;set_setting(trial,key,"unfinished");if(setting_value(effective_simulation_state(schema_,trial),key)!="unfinished")continue;keys.push_back(key);}}}
    }
    auto effective=effective_simulation_state(schema_,state_);if(mode=="Grid"){effective["wind.enabled"]=true;effective["wind.model"]="Power Law";}
    if(lost)for(const auto& key:missing_files(effective)){auto code=key.toStdString();if(used(code,schema_.field(code)))*lost<<key;}
    return input_error_names(keys);
}
QString Window::fin_label(const std::string& key)const{
    const auto fin=fin_key(key);QString name;const auto sets=fin_sets(state_,fin->payload);for(const auto& set:*sets)if(set.at("id")==fin->id)name=QString::fromStdString(set.value("name",std::string{}));
    return name+" / "+translated(catalog_,fin_schema().field(fin->field).at("label_key").get<std::string>());
}
QStringList Window::input_error_names(const std::vector<std::string>& keys){
    // The field name as the input pages show it: the row label before a component (推力軸の傾き / X), the payload before one of its fields, and the fin set before one of its.
    QStringList names;
    for(const auto& key:keys){
        if(auto fin=fin_key(key)){const auto label=(fin->payload?translated(catalog_,"#LOC_Common_Payload_Label")+" / ":QString{})+fin_label(key);if(!names.contains(label))names<<label;continue;}
        if(!schema_.has_field(key)){names<<QString::fromStdString(key);continue;}
        QString label=translated(catalog_,schema_.field(key).at("label_key").get<std::string>()),parent;
        for(const auto& item:custom_input_fields())if(item.at("key")==key){if(item.contains("label_key"))label=translated(catalog_,item.at("label_key").get<std::string>());if(item.contains("parent_label_key"))parent=translated(catalog_,item.at("parent_label_key").get<std::string>());break;}
        if(!parent.isEmpty())label=parent+" / "+label;
        if((key.rfind("payload.",0)==0||key.rfind("uncertainty.payload_",0)==0))label=translated(catalog_,"#LOC_Common_Payload_Label")+" / "+label;
        if(!names.contains(label))names<<label;
    }
    return names;
}
QString Window::input_error_message(const QStringList& names){return translated(catalog_,"#LOC_Dialog_InputError_Message").replace("<<1>>",names.join(translated(catalog_,"#LOC_Common_ListSeparator")));}
// Run errors are shown in red in the two-line status above the progress bar, not in a dialog: 「入力値エラー：項目、…」 for inputs (the
// fields are framed red too) and 「計算エラー：内容」 for a failed calculation. StatusLabel ends a text that does not fit with "..." and puts
// the whole text in its tooltip.
void Window::show_input_error(const QStringList& names){show_status_error(true);status_->setText(input_error_message(names));}
void Window::show_calculation_error(const QString& message){show_status_error(true);status_->setText(translated(catalog_,"#LOC_Status_CalculationError").replace("<<1>>",message));}
void Window::show_status_error(bool error){status_->setStyleSheet(error?QString("#simulation_status{color:#d05050;}"):QString{});}
void Window::refresh_variation_signs(){
    for(const auto& parameter:uncertainty_parameters(state_)){auto key=QString::fromStdString(parameter.width);if(!variation_signs_.contains(key))continue;auto text=translated(catalog_,uncertainty_one_sided(uncertainty_sample_key(parameter,state_))?"#LOC_UI_Plus":"#LOC_UI_PlusMinus");for(const auto& sign:variation_signs_.values(key))if(sign)sign->setText(text);}
}
void Window::refresh_enabled(){auto b=[&](const char* key){auto v=state_.value(key,Json(false));return v.is_boolean()?v.get<bool>():v==1;};auto mode=state_.value("sim.mode",std::string("Single"));
    auto rules=Json::object();auto enable=[&](const char* key,bool value){rules[key]=value;};
    // Input availability follows the selected input method or model only (constant/file, timer/altitude, auto/manual, ...).
    // Switches that only choose whether a feature is used (wind, parachute, payload, propulsion, ...) never lock inputs, so conditions
    // can be prepared before use; the calculation ignores the inputs of features that are off. Exceptions by request: the reference
    // pressure follows altitude correction, the fixed seed follows its switch, the minimum time step follows the dynamic time step,
    // and the detailed recovery group folds away when off.
    bool engineFile=state_["engine.thrust_source"]=="File",windFile=state_["wind.model"]=="File";
    enable("engine.const_thrust",!engineFile);enable("engine.burn_time",!engineFile);enable("engine.altitude_correction",engineFile);enable("engine.reference_pressure",engineFile&&b("engine.altitude_correction"));enable("uncertainty.seed",b("uncertainty.fixed_seed_enabled"));
    enable("wind.single_direction",!windFile);enable("wind.single_speed",!windFile);// The power law also drives the Grid wind profile, so its inputs stay editable with a wind file.
    enable("launch.magnetic_declination",state_["launch.magnetic_declination_mode"]=="Manual");
    for(const std::string kind:{"cd","cna","cp"}){const bool constant=state_["aero."+kind+"_source"]!="File";rules["aero.const_"+kind]=constant;if(kind=="cp")enable("aero.const_cp_base",constant);}
    // A program that moves an axis or a fin sets its angle: the fixed one is not used.
    const auto use=sil_use(state_);QSet<QString> moving;auto driven=[&](const std::string& key,bool moved){rules[key]=!moved;if(moved)moving<<QString::fromStdString(key);};
    driven("control.tvc_x",use.targets[SilTvcX]);driven("control.tvc_y",use.targets[SilTvcY]);driven("payload.control.tvc_x",use.targets[SilPayloadTvcX]);driven("payload.control.tvc_y",use.targets[SilPayloadTvcY]);
    for(bool payload:{false,true}){const auto sets=fin_sets(state_,payload);for(const auto& set:*sets){const auto id=set.at("id").get<std::string>();for(int i=1;i<=fin_count(set);++i)driven(fin_key(payload,id,"angle_"+std::to_string(i)),use.drives(payload,id,i));}}
    for(auto* mark:findChildren<QLabel*>("sil.mark")){bool any=false;for(const auto& key:mark->property("keys").toStringList())any|=moving.contains(key);mark->setVisible(any);}
    enable("para.first_timer_after_ignition",state_["para.mode"]=="Timer");enable("para.second_timer_after_first_deploy",state_["para.second_mode"]=="Timer");enable("para.second_open_altitude",state_["para.second_mode"]=="Altitude");
    enable("payload.separation_timer_after_ignition",state_["payload.separation_mode"]=="Timer");
    bool crossCanopy=state_["pd.canopy_type"]=="Cross";enable("pd.gore_count",!crossCanopy);enable("pd.vent_diameter_ratio",!crossCanopy);enable("pd.cross_width_ratio",crossCanopy);
    // The multiplier and angles adjust an imported model file only.
    for(const std::string prefix:{"out.animation_model_","out.animation_payload_model_"}){bool modelFile=state_[prefix+"source"]=="File";for(const char* suffix:{"scale","angle_x","angle_y","angle_z","offset_x","offset_y","offset_z"})rules[prefix+suffix]=modelFile;}
    bool payloadFile=state_["payload.engine.thrust_source"]=="File";
    for(auto it=schema_.fields().begin();it!=schema_.fields().end();++it){const auto& k=it.key();
        if(k.rfind("payload.",0)!=0||k=="payload.enabled")continue;
        bool available=true;
        if(k=="payload.engine.const_thrust"||k=="payload.engine.burn_time")available=!payloadFile;
        if(k=="payload.engine.altitude_correction")available=payloadFile;
        if(k=="payload.engine.reference_pressure")available=payloadFile&&b("payload.engine.altitude_correction");
        if(k=="payload.para.open_altitude")available=state_["payload.para.mode"]=="Altitude";
        if(k=="payload.para.timer_after_separation")available=state_["payload.para.mode"]=="Timer";
        for(const std::string kind:{"cd","cna","cp"})if(k=="payload.aero.const_"+kind||k=="payload.aero.const_"+kind+"_base")available=state_["payload.aero."+kind+"_source"]!="File";
        rules[k]=available&&rules.value(k,true);
    }
    for(auto* group:findChildren<QGroupBox*>()){auto key=group->property("visible_by").toString();if(!key.isEmpty())if(const auto code=key.toStdString();has_setting(state_,code)){const auto value=setting_value(state_,code),wanted=Json(group->property("visible_value").toString().toStdString());group->setVisible(wanted==""?value==true:value==wanted);}}
    for(auto* stack:findChildren<QStackedWidget*>("choice.stack"))if(const auto code=stack->property("history_controller").toString().toStdString();has_setting(state_,code))stack->setCurrentIndex(std::max(0,int(stack->property("values").toStringList().indexOf(QString::fromStdString(setting_value(state_,code).get<std::string>())))));
    auto enabled=[&](const std::string& key){return rules.value(key,true)&&!(key.rfind("out.content.",0)==0&&state_["out.preset"]!="Custom");};
    for(auto it=fields_.begin();it!=fields_.end();++it)it.value()->setEnabled(enabled(it.key().toStdString()));
    // Visit the widget tree once, rather than once for every registered input.
    for(auto* button:findChildren<QPushButton*>()){auto key=button->property("enabled_by").toString();if(!key.isEmpty())button->setEnabled(enabled(key.toStdString()));}
    for(const auto& link:fileSources){bool available=reference_available(state_,link.path);for(auto* widget:fields_.values(link.source))if(auto* choice=dynamic_cast<ChoiceButtons*>(widget))choice->setChoiceEnabled("File",available);}
    if(state_["out.preset"]!="Custom"){
        std::map<std::string,QStringList> selections;const auto& files=output_["output"]["file_map"];
        for(auto it=fields_.begin();it!=fields_.end();++it){auto key=it.key().toStdString();if(key.rfind("out.content.",0)!=0||!files.contains(key))continue;
            auto viewMode=key.rfind("out.content.single.",0)==0?"Single":key.rfind("out.content.grid.",0)==0?"Grid":key.rfind("out.content.montecarlo.",0)==0?"Monte Carlo":key.rfind("out.content.custom.",0)==0?"Custom":mode;
            auto selected=selections.find(viewMode);if(selected==selections.end())selected=selections.emplace(viewMode,selected_files(state_,output_,viewMode)).first;
            const auto& entry=files[key];bool active=key.size()>4&&key.compare(key.size()-4,4,".sil")==0&&sil_output_selected(state_,output_,viewMode);if(entry.is_string())active=selected->second.contains(QString::fromStdString(entry.get<std::string>()));else for(const auto& file:entry)active=active||selected->second.contains(QString::fromStdString(file.get<std::string>()));
            if(auto* toggle=qobject_cast<QToolButton*>(it.value())){QSignalBlocker block(toggle);toggle->setChecked(active);}
        }
    }
    if(quick_mc_)quick_mc_->setVisible(mode=="Monte Carlo");for(auto* stack:findChildren<QStackedWidget*>("output.mode.files"))stack->setCurrentIndex(mode=="Single"?0:mode=="Grid"?1:2);for(auto* stack:findChildren<QStackedWidget*>("range.trailing"))stack->setCurrentIndex(state_["bw.trailing_edge_mode"]=="angle"?1:0);
}
Json Window::ui_settings()const{return ui_cache_.value("ui_settings",Json::object());}
bool Window::debug_mode()const{return developer_version();}
void Window::refresh_saves(){
    WidgetUpdateGuard updates(saves_);QSignalBlocker block(saves_);auto selected=selected_save_;int scroll=saves_->verticalScrollBar()->value();
    QStringList ids;for(const auto& slot:store_.slots())ids<<QString::fromStdString(slot.at("id"));
    bool rebuild=saves_->property("slot_ids").toStringList()!=ids||saves_->rowCount()!=ids.size();
    if(rebuild){saves_->setRowCount(0);saves_->setRowCount(ids.size());saves_->setProperty("slot_ids",ids);}
    saves_->fixed_rows=store_.has_debug();int row=0,active=-1;for(const auto& slot:store_.slots()){
        const bool debug=slot.at("id")==StateStore::debug_id;auto name=debug?translated(catalog_,"#LOC_FileMgr_DebugSlot"):QString::fromStdString(slot.at("name"));if(rebuild){saves_->setItem(row,0,new QTableWidgetItem("≡"));saves_->setItem(row,1,new QTableWidgetItem(name));auto* more=more_button(saves_,catalog_);saves_->setCellWidget(row,2,centered_cell(more));connect(more,&QToolButton::clicked,this,[this,row,more](){save_menu_(row,more->mapToGlobal(QPoint(0,more->height())));});saves_->setRowHeight(row,ui_pixels(this,UiMetrics::row_height));}
        else if(saves_->item(row,1)->text()!=name)saves_->item(row,1)->setText(name);
        if(ids[row]==selected)active=row;++row;
    }
    if(active>=0){if(saves_->currentRow()!=active)saves_->setCurrentCell(active,1);store_.select(selected.toStdString());}else{selected_save_.clear();store_.select("");}
    update_save_action();filter_saves();saves_->verticalScrollBar()->setValue(scroll);
}
bool Window::eventFilter(QObject* watched,QEvent* event){
    auto* target=qobject_cast<QWidget*>(watched);
    if((watched==sidebar_host_||watched==quick_host_)&&event->type()==QEvent::Resize)layout_sidebar();
    auto stateKey=[&](){for(auto* widget=target;widget&&widget!=this;widget=widget->parentWidget()){auto key=widget->property("state_key").toString();if(!key.isEmpty())return key;}return QString{};};
    if(target&&target->window()==this&&(event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress)){
        auto* key=static_cast<QKeyEvent*>(event);auto command=history_command(*key);bool redo=command==1,undo=command==0;bool localText=(qobject_cast<QLineEdit*>(target)||qobject_cast<QPlainTextEdit*>(target))&&stateKey().isEmpty();
        if((undo||redo)&&!localText){event->accept();if(event->type()==QEvent::KeyPress)replay_history(redo);return true;}
        if(event->type()==QEvent::KeyPress)++history_reveal_generation_;
        if(event->type()==QEvent::KeyPress&&key->key()==Qt::Key_Escape&&(sidebar_overlay_||quick_overlay_)){sidebar_overlay_=quick_overlay_=false;layout_sidebar();return true;}
    }
    if(event->type()==QEvent::ContextMenu&&target&&target->window()==this&&!stateKey().isEmpty())if(auto* line=qobject_cast<QLineEdit*>(target)){
        QMenu menu(this);const bool pending=history_.snapshot(state_)!=history_.snapshot(history_.cache_snapshot(state_));
        edit_menu(menu,line,catalog_,history_.can_undo()||pending,history_.can_redo()&&!pending,[this](bool redo){replay_history(redo);});menu.exec(static_cast<QContextMenuEvent*>(event)->globalPos());return true;
    }
    if(event->type()==QEvent::MouseButtonPress){
        if(target&&target->window()==this)++history_reveal_generation_;
        if(target&&target->window()==this){bool changed=false;if(sidebar_overlay_&&target!=sidebar_&&!sidebar_->isAncestorOf(target)){sidebar_overlay_=false;changed=true;}if(quick_overlay_&&target!=quick_panel_&&!quick_panel_->isAncestorOf(target)){quick_overlay_=false;changed=true;}if(changed)layout_sidebar();}
        if(!selected_save_.isEmpty()&&target&&target->window()==this&&!target->property("preserve_save_selection").toBool()&&!sidebar_->isAncestorOf(target)){clear_save_selection();}
        if(target==saves_->viewport()&&saves_->rowAt(static_cast<QMouseEvent*>(event)->position().y())<0){clear_save_selection();}
    }
    return QMainWindow::eventFilter(watched,event);
}
void Window::request_cache_save(){cache_timer_.start(160);}
bool Window::save_cache(bool notify){cache_timer_.stop();try{
    Json window={{"selected_slot",selected_save_.toStdString()}};for(const char* key:{"sidebar_visible","quick_visible"})window[key]=ui_cache_.value(key,true);
    storage_.save(history_.cache_snapshot(state_),Json(design_applied_),{{"theme",ui_cache_.at("theme")},{"ui_settings",ui_settings()}},window,store_.slots());return true;
}catch(const std::exception& e){qWarning()<<"Cache save failed:"<<e.what();if(notify)QMessageBox::warning(this,translated(catalog_,"#LOC_Error_SaveFailed"),QString::fromUtf8(e.what()));return false;}}
void Window::commit_focused_edit(){for(auto* page:sil_pages_)if(page)page->flush();if(auto* focus=QApplication::focusWidget();focus&&isAncestorOf(focus)){auto key=focus->property("state_key").toString();focus->clearFocus();if(!key.isEmpty())history_.finish_edit(stored_key(key.toStdString()),state_);}}
void Window::closeEvent(QCloseEvent* event){commit_focused_edit();if(!restart_prepared_&&!save_cache()){event->ignore();return;}application_debug("window.close");cache_timer_.stop();elapsed_timer_.stop();stop_workers();QMainWindow::closeEvent(event);}
void Window::run(){QStringList lost;auto errors=run_input_errors(&lost);// A file can disappear while the window is open.
    if(!lost.isEmpty()){auto before=state_;normalize_file_sources();history_.commit(before,state_);apply_state(&before);request_cache_save();show_file_fallback(lost,true);return;}
    if(!errors.isEmpty()){show_input_error(errors);return;}show_status_error(false);if(sil_use(state_).any)load_page("control");for(auto* page:sil_pages_)if(page)page->runStarted();progress_job_=0;if(auto* focus=qobject_cast<QLineEdit*>(QApplication::focusWidget()))focus->clearFocus();open_result_->setEnabled(false);result_label_->clear();result_directory_.clear();active_run_mode_=QString::fromStdString(state_["sim.mode"]);cancel_=std::make_shared<std::atomic<bool>>(false);elapsed_.restart();elapsed_timer_.start();run_->setEnabled(true);run_->setText(translated(catalog_,"#LOC_Simulation_StopButton"));run_->setStyleSheet(ui_style("QPushButton {background:#c86d6d;}",this));running_=true;progress_->setValue(0);progress_phase_=0;progress_cases_completed_=0;auto generation=++run_generation_;auto state=state_;const auto* output=&output_;if(design_result_.value("success",false)){try{barrowman_simulation_values(design_result_,state_);state["__barrowman"]=design_result_;}catch(const std::exception&){}}state["__runtime"]=ui_settings();auto schema=schema_;auto cache=user_directory();auto cancel=cancel_;QPointer<Window> self(this);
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
void Window::import_state(){auto path=QFileDialog::getOpenFileName(this,translated(catalog_,"#LOC_Button_Load"),{},"Polaris (*.json)");if(!path.isEmpty())load_state(path);}
void Window::load_state(const QString& path){try{auto input=schema_.extract(read_json(file_path(path)),file_path(path));if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_Dialog_LoadSave_Message")+"\n"+QFileInfo(path).fileName()))return;design_applied_.clear();apply_values(schema_.complete(input,"settings",defaults()));}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Error_LoadFailed"),translated(catalog_,e.what()));}}
void Window::export_state(){auto path=QFileDialog::getSaveFileName(this,translated(catalog_,"#LOC_Button_Save"),{},"Polaris (*.json)");if(path.isEmpty())return;try{replace_json(file_path(path),schema_.payload(state_,application_version,"export"));}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Error_SaveFailed"),QString::fromUtf8(e.what()));}}

namespace {
QLabel* heading(QWidget* parent,const QString& text,int points=16){auto* label=new QLabel(text,parent);auto font=label->font();font.setFamily("Yu Gothic UI");font.setPointSize(points);font.setBold(true);label->setFont(font);return label;}
QScrollArea* scroller(QWidget* parent,QWidget* content){auto* scroll=new QScrollArea(parent);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidget(content);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);return scroll;}
}
void Window::build(){
    auto tr=[&](const char* key){return translated(catalog_,key);};
    auto* central=new QWidget(this);setCentralWidget(central);auto* outer=new QVBoxLayout(central);outer->setContentsMargins(10,8,10,10);outer->setSpacing(6);
    top_layout_=new QGridLayout;top_layout_->setContentsMargins(0,0,0,0);top_layout_->setSpacing(6);top_layout_->setColumnStretch(0,1);navigation_=new QWidget(central);navigation_->setObjectName("workspace.navigation");auto* top=new QHBoxLayout(navigation_);top->setContentsMargins(0,0,0,0);top->setSpacing(6);auto* brand=new QVBoxLayout;brand->setSpacing(0);brand->addWidget(heading(central,"Polaris",14));auto* version=new QLabel(application_version,central);version->setFont(QFont("Yu Gothic UI",8));version->setObjectName("workspace.version");version->setProperty("muted",true);brand->addWidget(version);top->addLayout(brand);top->addSpacing(14);
    pages_=new QStackedWidget(central);pages_->setObjectName("workspace.pages");
    for(const auto& menu:output_.at("navigation")){auto label=menu.at("title_key").get<std::string>();const auto& items=menu.at("pages");QList<QPair<QString,QString>> entries;for(const auto& item:items){auto name=item.get<std::string>();entries.push_back({translated(catalog_,output_.at("pages").at(name).value("title_key",name)),QString::fromStdString(name)});}if(label=="#LOC_Topbar_Auxiliary")top->addSpacing(24);auto* button=new WorkflowButton(navigation_,tr(label.c_str()),entries);button->setObjectName("navigation."+QString::fromStdString(items.front().get<std::string>()));button->selected=[this](const QString& name){select_page(name);};top->addWidget(button);}
    top->addStretch();top_actions_=new QWidget(central);top_actions_->setObjectName("workspace.top.actions");auto* actions=new QHBoxLayout(top_actions_);actions->setContentsMargins(0,0,0,0);actions->setSpacing(6);auto* settings=new QPushButton(tr("#LOC_Common_Settings_Label"),top_actions_);settings->setObjectName("navigation.settings");settings->setProperty("top_action",true);settings->setMinimumSize(ui_pixels(this,90),ui_pixels(this,42));connect(settings,&QPushButton::clicked,this,[this](){select_page("settings");});actions->addWidget(settings);
    theme_button_=new QPushButton(top_actions_);theme_button_->setObjectName("theme.toggle");theme_button_->setProperty("top_action",true);theme_button_->setMinimumSize(ui_pixels(this,132),ui_pixels(this,42));connect(theme_button_,&QPushButton::clicked,this,[this](){apply_theme(QString::fromStdString(ui_cache_.value("theme",std::string("light"))).compare("dark",Qt::CaseInsensitive)==0?"light":"dark");});actions->addWidget(theme_button_);top_layout_->addWidget(navigation_,0,0);top_layout_->addWidget(top_actions_,0,1);outer->addLayout(top_layout_);
    auto* body=new QHBoxLayout;body_layout_=body;body->setSpacing(8);outer->addLayout(body,1);
    sidebar_host_=new QWidget(central);sidebar_host_->setObjectName("sidebar.host");sidebar_host_->installEventFilter(this);sidebar_=new QFrame(sidebar_host_);sidebar_->setObjectName("workspace.sidebar");sidebar_->setFixedWidth(ui_pixels(this,300));auto* side=new QVBoxLayout(sidebar_);side->setContentsMargins(8,8,8,8);auto* sideHead=new QHBoxLayout;sideHead->addWidget(heading(sidebar_,tr("#LOC_FileMgr_Title"),10));sideHead->addStretch();auto* collapse=new QToolButton(sidebar_);collapse->setObjectName("sidebar.collapse");collapse->setText(tr("#LOC_Icon_Back"));collapse->setToolTip(tr("#LOC_FileMgr_Title"));collapse->setFixedSize(ui_pixels(this,30),ui_pixels(this,30));connect(collapse,&QToolButton::clicked,this,[this](){toggle_panel(false);});sideHead->addWidget(collapse);side->addLayout(sideHead);side->setAlignment(sideHead,Qt::AlignTop);
    sidebar_body_=new QWidget(sidebar_);auto* sideContent=new QVBoxLayout(sidebar_body_);sideContent->setContentsMargins(0,0,0,0);sideContent->setSpacing(8);
    save_search_=new QLineEdit(sidebar_body_);save_search_->setObjectName("saved.search");save_search_->setPlaceholderText(tr("#LOC_FileMgr_Search"));save_search_->setAccessibleName(tr("#LOC_FileMgr_Search"));save_search_->setClearButtonEnabled(true);sideContent->addWidget(save_search_);connect(save_search_,&QLineEdit::textChanged,this,[this](){filter_saves();});
    save_empty_=new QLabel(sidebar_body_);save_empty_->setObjectName("saved.empty");save_empty_->setWordWrap(true);save_empty_->setProperty("muted",true);sideContent->addWidget(save_empty_);
    saves_=new ReorderTable(sidebar_body_);saves_->setObjectName("saved.conditions");saves_->setColumnCount(3);saves_->horizontalHeader()->hide();saves_->verticalHeader()->hide();saves_->setColumnWidth(0,ui_pixels(this,28));saves_->setColumnWidth(2,ui_pixels(this,UiMetrics::action_size+8));saves_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);saves_->setShowGrid(false);saves_->setEditTriggers(QAbstractItemView::NoEditTriggers);saves_->setSelectionBehavior(QAbstractItemView::SelectRows);saves_->setSelectionMode(QAbstractItemView::SingleSelection);saves_->setContextMenuPolicy(Qt::CustomContextMenu);ui_cards(saves_);sideContent->addWidget(saves_,1);
    connect(saves_,&QTableWidget::itemSelectionChanged,this,[this](){int row=saves_->currentRow();selected_save_=row>=0&&!saves_->selectedItems().isEmpty()?QString::fromStdString(store_.slots()[row].at("id")):QString{};store_.select(selected_save_.toStdString());update_save_action();request_cache_save();});
    auto load=[this](){int row=saves_->currentRow();if(row<0)return;if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_Dialog_LoadSave_Message")+"\n"+translated(catalog_,"#LOC_FileMgr_SavedVersion_Message").replace("<<1>>",store_.slots()[row].at("version")==""?translated(catalog_,"#LOC_FileMgr_SavedVersion_Unknown"):QString::fromStdString(store_.slots()[row].at("version")))))return;design_applied_.clear();auto values=store_.load(store_.slots()[row].at("id"),defaults());if(store_.slots()[row].at("id")==StateStore::debug_id)add_debug_programs(values,state_);apply_values(values);};
    connect(saves_,&QTableWidget::cellDoubleClicked,this,[load](int,int column){if(column==1)load();});
    saves_->reordered=[this](int from,int to){if(!save_search_->text().trimmed().isEmpty())return;store_.move(store_.slots()[from].at("id"),to);refresh_saves();save_cache();};
    save_menu_=[this,load](int row,const QPoint& global){if(row<0)return;saves_->setCurrentCell(row,1);QMenu menu;menu.addAction(translated(catalog_,"#LOC_FileMgr_MenuLoad"),load);if(store_.slots()[row].at("id")==StateStore::debug_id){menu.exec(global);return;}menu.addSeparator();menu.addAction(translated(catalog_,"#LOC_Button_Rename"),[this,row](){saves_->editItem(saves_->item(row,1));});menu.addAction(translated(catalog_,"#LOC_Button_Duplicate"),[this,row](){auto name=numbered_copy_name(QString::fromStdString(store_.slots()[row].at("name")),[this](const QString& candidate){for(const auto& slot:store_.slots())if(QString::fromStdString(slot.at("name"))==candidate)return true;return false;});selected_save_=QString::fromStdString(store_.duplicate(store_.slots()[row].at("id"),name.toStdString()));refresh_saves();save_cache();});menu.addAction(translated(catalog_,"#LOC_Button_Delete"),[this,row](){if(ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_Dialog_DeleteSave_Message").replace("<<1>>",QString::fromStdString(store_.slots()[row].at("name"))))){store_.remove(store_.slots()[row].at("id"));selected_save_.clear();refresh_saves();save_cache();}});menu.exec(global);};
    connect(saves_,&QWidget::customContextMenuRequested,this,[this](const QPoint& pos){save_menu_(saves_->rowAt(pos.y()),saves_->viewport()->mapToGlobal(pos));});connect(saves_,&QTableWidget::itemChanged,this,[this](QTableWidgetItem* item){if(item->column()!=1||item->row()<0||item->row()>=int(store_.slots().size()))return;const auto& slot=store_.slots()[item->row()];auto name=item->text().trimmed();if(name.isEmpty()){QSignalBlocker blocked(saves_);item->setText(QString::fromStdString(slot.at("name")));return;}store_.rename(slot.at("id"),name.toStdString());{QSignalBlocker blocked(saves_);item->setText(name);}filter_saves();request_cache_save();});
    save_action_=new QPushButton(sidebar_body_);save_action_->setProperty("preserve_save_selection",true);connect(save_action_,&QPushButton::clicked,this,[this](){save_slot();});sideContent->addWidget(save_action_);
    auto* saveButtons=new QHBoxLayout;auto* import=new QPushButton(tr("#LOC_Button_Import"),sidebar_body_);auto* exportButton=save_export_=new QPushButton(tr("#LOC_Button_Export"),sidebar_body_);exportButton->setObjectName("saved.export");import->setProperty("preserve_save_selection",true);exportButton->setProperty("preserve_save_selection",true);saveButtons->addWidget(import);saveButtons->addWidget(exportButton);connect(import,&QPushButton::clicked,this,[this](){import_state();});connect(exportButton,&QPushButton::clicked,this,[this](){export_state();});sideContent->addLayout(saveButtons);side->addWidget(sidebar_body_,1);body->addWidget(sidebar_host_);
    center_=new QWidget(central);center_->setObjectName("workspace.center");auto* centerLayout=new QHBoxLayout(center_);centerLayout->setContentsMargins(0,0,0,0);centerLayout->setSpacing(8);centerLayout->addWidget(pages_,1);body->addWidget(center_,1);
    for(auto it=output_.at("pages").begin();it!=output_.at("pages").end();++it){auto* widget=new QWidget(pages_);page_widgets_[QString::fromStdString(it.key())]=widget;pages_->addWidget(widget);}
    quick_host_=new QWidget(center_);quick_host_->setObjectName("quick.host");quick_host_->installEventFilter(this);quick_panel_=new QFrame(quick_host_);quick_panel_->setObjectName("workspace.quick.panel");auto* panelLayout=new QVBoxLayout(quick_panel_);panelLayout->setContentsMargins(8,8,8,8);panelLayout->setSpacing(4);auto* quickHead=new QHBoxLayout;auto* quickCollapse=new QToolButton(quick_panel_);quickCollapse->setObjectName("quick.collapse");quickCollapse->setToolTip(tr("#LOC_QuickRun_Title"));quickCollapse->setFixedSize(ui_pixels(this,30),ui_pixels(this,30));connect(quickCollapse,&QToolButton::clicked,this,[this](){toggle_panel(true);});quickHead->addWidget(quickCollapse);quickHead->addWidget(heading(quick_panel_,tr("#LOC_QuickRun_Title"),12));quickHead->addStretch();panelLayout->addLayout(quickHead);panelLayout->setAlignment(quickHead,Qt::AlignTop);
    auto* quick=new QWidget(quick_panel_);quick->setObjectName("workspace.quick");auto* quickLayout=new QVBoxLayout(quick);quickLayout->setContentsMargins(4,4,4,4);quickLayout->setSpacing(0);
    auto group=[&](const char* title){auto* box=new QGroupBox(tr(title),quick);auto* layout=new QVBoxLayout(box);layout->setSpacing(8);layout->setContentsMargins(10,18,10,10);quickLayout->addSpacing(6);quickLayout->addWidget(box);quickLayout->addSpacing(6);return layout;};
    auto* mode=group("#LOC_QuickRun_Mode_Title");render_nodes(mode,Json::array({Json{{"key","sim.mode"},{"layout","segmented_row"}}}),true);
    auto* output=group("#LOC_Common_Output_Label");render_nodes(output,Json::array({Json{{"key","out.preset"}},Json{{"key","out.name"}},Json{{"layout","output_preview"},{"label_key","#LOC_QuickRun_ResultName_Label"}},Json{{"key","out.directory"}}}),true);
    auto* shared=group("#LOC_Common_Shared_Label");Json sharedNodes=Json::array();for(const char* key:{"sim.forced_end_enabled","sim.end_time","sim.max_time_step","sim.min_time_step"})sharedNodes.push_back({{"key",key}});render_nodes(shared,sharedNodes,true);
    quick_mc_=new QGroupBox(tr("#LOC_Common_MonteCarlo_Label"),quick);auto* mc=new QVBoxLayout(quick_mc_);render_nodes(mc,Json::array({Json{{"key","sim.montecarlo_runs"}}}),true);quickLayout->addSpacing(6);quickLayout->addWidget(quick_mc_);quickLayout->addStretch();quick_body_=scroller(quick_panel_,quick);quick_body_->setObjectName("workspace.quick.scroll");panelLayout->addWidget(quick_body_,1);centerLayout->addWidget(quick_host_);
    auto* bottom=new QFrame(central);monitor_=bottom;bottom->setObjectName("workspace.monitor");auto* monitor=new QGridLayout(bottom);monitor_layout_=monitor;monitor->setContentsMargins(12,10,12,10);monitor->setHorizontalSpacing(12);monitor->setVerticalSpacing(5);
    mode_label_=new QLabel(bottom);mode_label_->setProperty("muted",true);run_=new QPushButton(tr("#LOC_Simulation_StartButton"),bottom);run_->setFont(QFont("Yu Gothic UI",11,QFont::Bold));run_->setFixedSize(std::max(run_->fontMetrics().horizontalAdvance(tr("#LOC_Simulation_StartButton")),run_->fontMetrics().horizontalAdvance(tr("#LOC_Simulation_StopButton")))+ui_pixels(this,46),run_->fontMetrics().height()+ui_pixels(this,22));run_->setProperty("primary",true);run_->setProperty("extra_height",14);run_->setObjectName("simulation.start");monitor->addWidget(mode_label_,0,0);monitor->addWidget(run_,1,0);
    status_=new StatusLabel(bottom,2);status_->setObjectName("simulation_status");{auto font=status_->font();font.setFamily("Yu Gothic UI");font.setPointSize(10);font.setBold(true);status_->setFont(font);}status_->setText(tr("#LOC_Status_Ready"));status_->setFixedHeight(status_->fontMetrics().lineSpacing()*2);progress_=new StableProgressBar(bottom);progress_->setObjectName("simulation.progress");progress_->setRange(0,1000);progress_->setValue(0);progress_->setTextVisible(false);progress_->setFixedHeight(ui_pixels(this,18));monitor->addWidget(status_,0,1);monitor->addWidget(progress_,1,1);elapsed_label_=new QLabel("00:00.00",bottom);elapsed_label_->setObjectName("simulation.elapsed");elapsed_label_->setAlignment(Qt::AlignRight|Qt::AlignBottom);elapsed_label_->setContentsMargins(0,0,0,ui_pixels(this,2));monitor->addWidget(elapsed_label_,0,2);
    auto* separator=new QFrame(bottom);monitor_separator_=separator;separator->setFrameShape(QFrame::VLine);monitor->addWidget(separator,0,3,2,1);auto* results=new QWidget(bottom);monitor_results_=results;results->setObjectName("workspace.results");results->setFixedWidth(ui_pixels(this,230));auto* resultLayout=new QVBoxLayout(results);resultLayout->setContentsMargins(0,0,0,0);resultLayout->setSpacing(5);open_result_=new QPushButton(tr("#LOC_Button_OpenFile"),results);open_result_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);open_result_->setProperty("extra_height",4);open_result_->setEnabled(false);result_label_=new ElidedLabel(results);result_label_->setAlignment(Qt::AlignCenter);result_label_->setProperty("muted",true);resultLayout->addWidget(open_result_);resultLayout->addWidget(result_label_);monitor->addWidget(results,0,4,2,1);monitor->setColumnStretch(1,1);outer->addWidget(bottom);
    connect(run_,&QPushButton::clicked,this,[this](){if(running_){if(cancel_)cancel_->store(true);}else run();});connect(open_result_,&QPushButton::clicked,this,[this](){QDesktopServices::openUrl(QUrl::fromLocalFile(result_directory_));});
    elapsed_timer_.setInterval(100);connect(&elapsed_timer_,&QTimer::timeout,this,[this](){auto value=elapsed_.elapsed();elapsed_label_->setText(QString("%1:%2.%3").arg(value/60000,2,10,QChar('0')).arg((value/1000)%60,2,10,QChar('0')).arg((value/10)%100,2,10,QChar('0')));});
    watcher_=new QFutureWatcher<Json>(this);connect(watcher_,&QFutureWatcher<Json>::finished,this,[this](){try{finish_run(watcher_->result());}catch(const std::exception& e){finish_run({{"success",false},{"error",e.what()}});}});
    refresh_saves();ui_spacing(central);quick_width_=std::max(ui_pixels(this,550),quick->minimumSizeHint().width()+quick_body_->style()->pixelMetric(QStyle::PM_ScrollBarExtent)+ui_pixels(this,16));layout_sidebar();apply_state();select_page("structure");theme_button_->setText(translated(catalog_,ui_cache_.value("theme",std::string("light"))=="dark"?"#LOC_Theme_Light":"#LOC_Theme_Dark"));
}
// A page is built when it is first needed; what is shown stays.
void Window::load_page(const QString& name){
    auto* widget=page_widgets_.value(name);if(!widget||widget->property("page_loaded").toBool())return;auto* shown=pages_->currentWidget();int index=pages_->indexOf(widget);auto* loaded=page(name);loaded->setProperty("page_loaded",true);pages_->insertWidget(index,loaded);pages_->setCurrentWidget(shown==widget?loaded:shown);pages_->removeWidget(widget);page_widgets_[name]=loaded;widget->hide();widget->deleteLater();apply_state(nullptr,loaded);
}
void Window::select_page(const QString& name){++history_reveal_generation_;if(page_widgets_.contains(name)){auto* widget=page_widgets_[name];WidgetUpdateGuard updates(pages_->currentWidget()!=widget||!widget->property("page_loaded").toBool()?pages_:nullptr);load_page(name);pages_->setCurrentWidget(page_widgets_[name]);pages_->setFocusPolicy(Qt::ClickFocus);pages_->setFocus(Qt::OtherFocusReason);}}
void Window::resizeEvent(QResizeEvent* event){QMainWindow::resizeEvent(event);layout_sidebar();}
void Window::layout_sidebar(){
    if(!body_layout_||!sidebar_host_||!sidebar_||!quick_host_||!quick_panel_||!quick_body_||!monitor_||!monitor_layout_||!monitor_results_||!monitor_separator_||!top_layout_||!navigation_||!top_actions_||sidebar_layout_active_)return;
    QScopedValueRollback<bool> guard(sidebar_layout_active_,true);
    int full=ui_pixels(this,300),rail=ui_pixels(this,46);
    auto* outer=centralWidget()->layout();auto margins=outer->contentsMargins();auto bodyMargins=body_layout_->contentsMargins();
    int centerMinimum=std::max(ui_pixels(this,640),fontMetrics().horizontalAdvance(QString(52,'0')));
    int gaps=std::max(0,body_layout_->spacing())+std::max(0,center_->layout()->spacing());
    int minimumWidth=std::max(navigation_->minimumSizeHint().width(),2*rail+centerMinimum+gaps)+margins.left()+margins.right()+bodyMargins.left()+bodyMargins.right();
    int available=centralWidget()->width()-margins.left()-margins.right()-bodyMargins.left()-bodyMargins.right();
    auto monitorMargins=monitor_layout_->contentsMargins();int monitorGap=std::max(0,monitor_layout_->horizontalSpacing());
    int monitorWidth=run_->minimumWidth()+progress_->minimumSizeHint().width()+elapsed_label_->sizeHint().width()+monitor_results_->width()+std::max(0,monitor_separator_->sizeHint().width())+4*monitorGap+monitorMargins.left()+monitorMargins.right();
    bool compactMonitor=available<monitorWidth+ui_pixels(this,16);
    if(monitor_compact_!=compactMonitor){
        monitor_compact_=compactMonitor;for(auto* widget:std::array<QWidget*,7>{mode_label_,run_,status_,progress_,elapsed_label_,monitor_results_,monitor_separator_})monitor_layout_->removeWidget(widget);
        for(int column=0;column<5;++column)monitor_layout_->setColumnStretch(column,0);monitor_separator_->setVisible(!compactMonitor);
        if(compactMonitor){monitor_layout_->addWidget(mode_label_,0,0);monitor_layout_->addWidget(status_,0,1,1,2);monitor_layout_->addWidget(elapsed_label_,0,3);monitor_layout_->addWidget(run_,1,0,1,2,Qt::AlignLeft);monitor_layout_->addWidget(monitor_results_,1,2,1,2,Qt::AlignRight);monitor_layout_->addWidget(progress_,2,0,1,4);monitor_layout_->setColumnStretch(1,1);monitor_layout_->setColumnStretch(2,1);}
        else{monitor_layout_->addWidget(mode_label_,0,0);monitor_layout_->addWidget(run_,1,0);monitor_layout_->addWidget(status_,0,1);monitor_layout_->addWidget(progress_,1,1);monitor_layout_->addWidget(elapsed_label_,0,2);monitor_layout_->addWidget(monitor_separator_,0,3,2,1);monitor_layout_->addWidget(monitor_results_,0,4,2,1);monitor_layout_->setColumnStretch(1,1);}
    }
    int minimumHeight=std::max(ui_pixels(this,480),navigation_->minimumSizeHint().height()+top_actions_->minimumSizeHint().height()+std::max(0,top_layout_->verticalSpacing())+monitor_->minimumSizeHint().height()+std::max(ui_pixels(this,160),fontMetrics().lineSpacing()*8)+margins.top()+margins.bottom()+2*std::max(0,outer->spacing()));
    if(minimumSize()!=QSize(minimumWidth,minimumHeight))setMinimumSize(minimumWidth,minimumHeight);
    available=centralWidget()->width()-margins.left()-margins.right()-bodyMargins.left()-bodyMargins.right();
    int threshold=(ui_cache_.value("sidebar_visible",true)?full:rail)+(ui_cache_.value("quick_visible",true)?quick_width_:rail)
        +centerMinimum+gaps;
    bool wrapped=available<navigation_->minimumSizeHint().width()+top_actions_->minimumSizeHint().width()+std::max(0,top_layout_->horizontalSpacing())+ui_pixels(this,32);if(top_wrapped_!=wrapped){top_wrapped_=wrapped;top_layout_->removeWidget(navigation_);top_layout_->removeWidget(top_actions_);top_layout_->addWidget(navigation_,0,0,1,wrapped?2:1);top_layout_->addWidget(top_actions_,wrapped?1:0,wrapped?0:1,1,wrapped?2:1,Qt::AlignRight);}bool compact=available<threshold;if(sidebar_compact_!=compact){sidebar_compact_=compact;sidebar_overlay_=quick_overlay_=false;}
    struct Panel{QWidget *host,*pane,*content;int full;bool right,overlay;const char *preference,*button;};
    const Panel panels[]={{sidebar_host_,sidebar_,sidebar_body_,full,false,sidebar_overlay_,"sidebar_visible","sidebar.collapse"},{quick_host_,quick_panel_,quick_body_,quick_width_,true,quick_overlay_,"quick_visible","quick.collapse"}};
    for(const auto& p:panels){bool expanded=p.overlay||(!sidebar_compact_&&ui_cache_.value(p.preference,true));p.host->setFixedWidth(sidebar_compact_?rail:expanded?p.full:rail);}
    // The outer box caches its nested body's size; shrinking the hosts alone leaves a blank strip.
    body_layout_->invalidate();center_->layout()->invalidate();outer->invalidate();outer->activate();center_->layout()->activate();
    for(const auto& p:panels){bool expanded=p.overlay||(!sidebar_compact_&&ui_cache_.value(p.preference,true));QWidget* owner=p.overlay?centralWidget():p.host;if(p.pane->parentWidget()!=owner)p.pane->setParent(owner);
        int paneWidth=expanded?std::min(p.full,p.overlay?pages_->width()+rail:p.full):rail;
        p.pane->setFixedWidth(paneWidth);p.pane->setAutoFillBackground(true);if(auto* frame=qobject_cast<QFrame*>(p.pane))frame->setFrameShape(p.overlay?QFrame::StyledPanel:QFrame::NoFrame);if(p.content->isHidden()==expanded)p.content->setVisible(expanded);
        if(auto* title=p.pane->findChild<QLabel*>())if(title->isHidden()==expanded)title->setVisible(expanded);
        if(auto* button=p.pane->findChild<QToolButton*>(p.button))button->setText(translated(catalog_,expanded?(p.right?"#LOC_Icon_Forward":"#LOC_Icon_Back"):"#LOC_Icon_Menu"));
        QPoint origin=p.overlay?p.host->mapTo(centralWidget(),QPoint()):QPoint();if(p.overlay&&p.right)origin.rx()+=p.host->width()-paneWidth;
        p.pane->setGeometry(QRect(origin,QSize(paneWidth,p.host->height())));if(p.pane->isHidden())p.pane->show();if(p.overlay)p.pane->raise();
    }
}
void Window::toggle_panel(bool right){
    if(sidebar_compact_){bool& overlay=right?quick_overlay_:sidebar_overlay_;overlay=!overlay;if(overlay)(right?sidebar_overlay_:quick_overlay_)=false;}
    else{const char* key=right?"quick_visible":"sidebar_visible";bool open=!ui_cache_.value(key,true);ui_cache_[key]=open;request_cache_save();layout_sidebar();if(open&&sidebar_compact_){(right?quick_overlay_:sidebar_overlay_)=true;(right?sidebar_overlay_:quick_overlay_)=false;}}
    layout_sidebar();
}
void Window::filter_saves(){
    if(!saves_||!save_search_)return;
    auto normalize=[](const QString& text){return text.normalized(QString::NormalizationForm_KC).toCaseFolded();};
    auto words=normalize(save_search_->text()).split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);int matches=0;
    int current=saves_->currentRow();QSignalBlocker block(saves_);for(int row=0;row<saves_->rowCount();++row){auto* item=saves_->item(row,1);bool show=item&&(row>=saves_->fixed_rows||debug_mode());auto name=item?normalize(item->text()):QString{};for(const auto& word:words)show=show&&name.contains(word);saves_->setRowHidden(row,!show);if(show)++matches;if(auto* handle=saves_->item(row,0))handle->setText(words.isEmpty()&&row>=saves_->fixed_rows?"≡":QString{});}
    if(current>=0&&saves_->isRowHidden(current))clear_save_selection();
    save_empty_->setText(translated(catalog_,saves_->rowCount()>(debug_mode()?0:saves_->fixed_rows)?"#LOC_FileMgr_NoMatches":"#LOC_FileMgr_Empty"));save_empty_->setVisible(matches==0);
}
void Window::replay_history(bool redo){
    if(history_replaying_)return;++history_reveal_generation_;commit_focused_edit();auto value=redo?history_.redo():history_.undo();if(!value)return;
    QScopedValueRollback<bool> guard(history_replaying_,true);auto before=state_;state_.update(redo?value->after:value->before);
    for(auto it=value->after.begin();it!=value->after.end();++it)invalidate_design(QString::fromStdString(it.key()));
    apply_state(&before);request_cache_save();reveal_history(*value);
}
void Window::reveal_history(const HistoryEntry& entry){
    if(entry.after.size()!=1)return; // Bulk actions preserve the current page and scroll position.
    QString key=QString::fromStdString(entry.target);
    if(key.startsWith("sil.")||(key.isEmpty()&&QString::fromStdString(entry.after.begin().key()).startsWith("sil."))){if(auto* sil=changed_sil_page())show_sil(sil==sil_pages_[1]);return;}
    if(const auto list=entry.after.begin().key();list==fin_list_key(false)||list==fin_list_key(true)){// One changed field of one set, otherwise the row of sets.
        const bool payload=list==fin_list_key(true);key=QString::fromStdString(list);Json one,other;one[list]=entry.before.at(list);other[list]=entry.after.at(list);const auto a=fin_sets(one,payload),b=fin_sets(other,payload);int count=0;std::string found;
        if(a->size()==b->size())for(size_t i=0;i<a->size();++i){if((*a)[i].at("id")!=(*b)[i].at("id")||(*a)[i].value("name",Json())!=(*b)[i].value("name",Json())){count=9;break;}
            for(auto it=fin_schema().fields().begin();it!=fin_schema().fields().end();++it)if(fin_value((*a)[i],it.key())!=fin_value((*b)[i],it.key())){++count;found=fin_key(payload,(*a)[i].at("id").get<std::string>(),it.key());}}
        if(count==1)key=QString::fromStdString(found);}
    if(key.isEmpty()||!setting_defined(schema_,key.toStdString()))for(auto it=entry.after.begin();it!=entry.after.end();++it){auto candidate=QString::fromStdString(it.key());if(schema_.has_field(candidate.toStdString())){key=candidate;break;}}
    auto pageName=setting_defined(schema_,key.toStdString())?QString::fromStdString(setting_field(schema_,key.toStdString()).value("page",std::string{})):QString{};if(key.endsWith("/angle_width"))pageName="uncertainty";if(!page_widgets_.contains(pageName))return;select_page(pageName);auto generation=++history_reveal_generation_;
    QTimer::singleShot(0,this,[this,key,pageName,generation](){
        if(generation!=history_reveal_generation_||pages_->currentWidget()!=page_widgets_.value(pageName))return;
        auto* page=page_widgets_.value(pageName);QWidget* target=nullptr;
        for(auto* field:fields_.values(key))if(page->isAncestorOf(field)){target=field;break;}
        if(!target)target=page->findChild<QWidget*>("fins."+key);
        if(!target)return;
        for(auto* ancestor=target->parentWidget();ancestor;ancestor=ancestor->parentWidget())if(auto* sections=dynamic_cast<ComponentSections*>(ancestor))sections->reveal(target);
            else if(auto* tabs=qobject_cast<QTabWidget*>(ancestor))for(int i=0;i<tabs->count();++i)if(tabs->widget(i)->isAncestorOf(target))tabs->setCurrentIndex(i);
        // A restored option may hide its dependent inputs. Show its controller without changing any restored value.
        if(!target->isVisible())for(auto* parent=target->parentWidget();parent&&parent!=page&&!target->isVisible();parent=parent->parentWidget()){
        auto controller=parent->property("visible_by").toString();if(controller.isEmpty())controller=parent->property("history_controller").toString();if(!controller.isEmpty())for(auto* field:fields_.values(controller))if(field->isVisible()&&page->isAncestorOf(field)){target=field;break;}
        }
        if(!target->isVisible())return;
        QWidget* focus=target;if(focus->focusPolicy()==Qt::NoFocus)for(auto* child:target->findChildren<QWidget*>())if(child->isVisible()&&child->isEnabled()&&child->focusPolicy()!=Qt::NoFocus){focus=child;break;}
        if(focus->isEnabled()&&focus->focusPolicy()!=Qt::NoFocus){focus->setFocus(Qt::OtherFocusReason);if(auto* line=qobject_cast<QLineEdit*>(focus))line->selectAll();}
        for(auto* parent=target->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(parent)){if(scroll->widget()->layout())scroll->widget()->layout()->activate();scroll->ensureWidgetVisible(target,ui_pixels(this,24),ui_pixels(this,24));}
    });
}
void Window::clear_save_selection(){saves_->clearSelection();saves_->setCurrentIndex(QModelIndex{});saves_->viewport()->update();selected_save_.clear();store_.select("");update_save_action();request_cache_save();}
void Window::update_save_action(){if(save_action_)save_action_->setText(translated(catalog_,selected_save_.isEmpty()?"#LOC_Button_New":"#LOC_FileMgr_BtnSaveOverwrite"));if(save_export_)save_export_->setEnabled(selected_save_!=StateStore::debug_id);}
void Window::save_slot(){if(!selected_save_.isEmpty()){if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_Dialog_OverwriteSave_Message")))return;store_.overwrite(selected_save_.toStdString(),state_);}else{bool ok;auto name=QInputDialog::getText(this,translated(catalog_,"#LOC_FileMgr_Title"),translated(catalog_,"#LOC_Common_Name_Label"),QLineEdit::Normal,translated(catalog_,"#LOC_FileMgr_DefaultSaveName"),&ok);if(!ok||name.trimmed().isEmpty())return;selected_save_=QString::fromStdString(store_.add(name.trimmed().toStdString(),state_));}refresh_saves();save_cache();}
void Window::finish_run(const Json& result){elapsed_timer_.stop();QString silError;for(auto* page:sil_pages_)if(page)if(const auto text=page->runFinished(result);!text.isEmpty())silError=text;if(result.value("success",false))progress_->setValue(1000);run_->setEnabled(true);run_->setText(translated(catalog_,"#LOC_Simulation_StartButton"));run_->setStyleSheet({});running_=false;update_previews();show_status_error(false);status_->setText(translated(catalog_,result.value("success",false)?"#LOC_Status_Complete":result.value("aborted",false)?"#LOC_Status_Cancelled":"#LOC_Status_RunFailed"));if(result.contains("directory")){result_directory_=QString::fromStdString(result["directory"]);result_label_->setText(QFileInfo(result_directory_).fileName());result_label_->setToolTip(result_directory_);open_result_->setEnabled(QDir(result_directory_).exists());}if(result.contains("error")){const auto error=result.at("error").get<std::string>();const std::string prefix=input_error_prefix;if(error.rfind(prefix,0)==0){std::vector<std::string> keys;std::stringstream list(error.substr(prefix.size()));for(std::string key;std::getline(list,key,',');)if(!key.empty())keys.push_back(key);show_input_error(input_error_names(keys));return;}}if(result.contains("error"))show_calculation_error((silError.isEmpty()?translated(catalog_,result.at("error").get<std::string>()):silError)+(result.contains("output_file")?"\n"+translated(catalog_,"#LOC_Error_OutputFile").replace("<<1>>",QString::fromStdString(result.at("output_file").get<std::string>())):QString{}));}
namespace {
// Slider that also reports value changes made while its signals are blocked (state sync, Undo/Redo), for an attached readout.
// The handle marks the boundary between two shares: the groove left of it (left share) is drawn in `left`, the part right of it
// (right share) in `right`. The value is the right share in steps; the appearance is inverted so the handle sits at the boundary.
// It draws its own groove and tick marks (one per step, longer at both ends and the middle): the application style sheet hides the
// native ticks and colours only one side.
class BalanceSlider:public QSlider{public:using QSlider::QSlider;std::function<void(int)> changed;QColor left,right;
protected:void sliderChange(SliderChange change)override{QSlider::sliderChange(change);if(change==SliderValueChange&&changed)changed(value());}
    void paintEvent(QPaintEvent*)override{QStyleOptionSlider option;initStyleOption(&option);auto handle=style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,this);const int span=width()-handle.width();QPainter painter(this);painter.setRenderHint(QPainter::Antialiasing);
        const double middle=handle.center().y(),start=handle.width()/2.,end=width()-handle.width()/2.,boundary=handle.center().x(),thickness=4;painter.setPen(Qt::NoPen);
        painter.setBrush(isEnabled()?left:palette().color(QPalette::Mid));painter.drawRoundedRect(QRectF(start,middle-thickness/2,std::max(0.,boundary-start),thickness),2,2);
        painter.setBrush(isEnabled()?right:palette().color(QPalette::Mid));painter.drawRoundedRect(QRectF(boundary,middle-thickness/2,std::max(0.,end-boundary),thickness),2,2);
        option.subControls=QStyle::SC_SliderHandle;style()->drawComplexControl(QStyle::CC_Slider,&option,&painter,this);
        if(span<=0||maximum()<=minimum())return;painter.setRenderHint(QPainter::Antialiasing,false);painter.setPen(QPen(palette().color(QPalette::WindowText),1));const int bottom=height()-1;
        for(int value=minimum();value<=maximum();++value){int x=QStyle::sliderPositionFromValue(minimum(),maximum(),value,span)+handle.width()/2;bool major=value==minimum()||value==maximum()||2*(value-minimum())==maximum()-minimum();painter.drawLine(x,bottom-(major?6:3),x,bottom);}}};
}
QWidget* Window::make_field(const QString& key,QWidget* parent,const Json& node,bool compact){
    const auto code=key.toStdString();const auto& item=setting_field(schema_,code);auto type=item.at("type").get<std::string>();auto kind=node.value("layout",item.value("ui",std::string{}));
    auto* box=new QWidget(parent);box->setObjectName("field."+key);auto* row=new QHBoxLayout(box);row->setContentsMargins(0,0,0,0);row->setSpacing(6);
    auto reg=[&](QWidget* widget,const QString& name){widget->setObjectName(name);widget->setProperty("state_key",name);choice_tooltips(widget,setting_field(schema_,name.toStdString()),catalog_);fields_.insert(name,widget);if(dynamic_cast<DateTimeInput*>(widget))for(auto* entry:widget->findChildren<QLineEdit*>())entry->setProperty("state_key",name);};
    bool full=type=="path"||(item.contains("entry_max_width")&&item["entry_max_width"].is_null());QWidget* control=nullptr;
    QSlider* slider=nullptr;if(kind=="slider_entry_row"){slider=new QSlider(Qt::Horizontal,box);slider->setFixedWidth(ui_pixels(this,150));double resolution=node.value("integer",false)?1.:node.value("resolution",.01);slider->setProperty("resolution",resolution);slider->setRange(int(std::round(node.value("from_",0.)/resolution)),int(std::round(node.value("to",1.)/resolution)));reg(slider,key);if(!node.value("entry_first",false))row->addWidget(slider);connect(slider,&QSlider::sliderPressed,this,[this,key](){history_.begin_edit(stored_key(key.toStdString()));});connect(slider,&QSlider::sliderReleased,this,[this,key](){history_.finish_edit(stored_key(key.toStdString()),state_);request_cache_save();});connect(slider,&QSlider::valueChanged,this,[this,key,resolution](int value){update_field(key,QString::number(value*resolution,'g',12).toStdString());});}
    if(kind=="error_field"||kind=="uncertainty_row"){auto* sign=new QLabel(translated(catalog_,"#LOC_UI_PlusMinus"),box);sign->setObjectName("sign."+key);row->addWidget(sign);variation_signs_.insert(key,sign);}
    if(type=="bool"){auto* toggle=new Toggle(box);toggle->setFixedSize(ui_pixels(this,52),ui_pixels(this,28));control=toggle;connect(toggle,&QToolButton::toggled,this,[this,key](bool value){update_field(key,value);});}
    else if(item.contains("choices")){
        QList<QPair<QString,QString>> choices;const auto& values=node.contains("choices")?node.at("choices"):item.at("choices");for(const auto& value:values){auto v=value.get<std::string>();choices.push_back({item.contains("choice_keys")&&item.at("choice_keys").contains(v)?translated(catalog_,item.at("choice_keys").at(v)):QString::fromStdString(v),QString::fromStdString(v)});}
        auto* choice=new ChoiceButtons(box,choices);control=choice;choice->changed=[this,key](const QString& value){update_field(key,value.toStdString());};
        if(compact){auto buttons=choice->findChildren<QToolButton*>();int buttonWidth=0;for(auto* button:buttons)buttonWidth=std::max(buttonWidth,button->fontMetrics().horizontalAdvance(button->text())+ui_pixels(this,12));for(auto* button:buttons)button->setFixedWidth(buttonWidth);choice->setFixedWidth(buttonWidth*buttons.size()+choice->layout()->spacing()*std::max(0,int(buttons.size())-1));}
    }else if(type=="datetime"||kind=="datetime_now"){auto* date=new DateTimeInput(box);date->setProperty("calendar_title",translated(catalog_,"#LOC_DatePicker_Title"));control=date;date->changed=[this,key](const QString& value){update_field(key,value.toStdString());};}
    else{
        QLineEdit* entry=(type=="float"||type=="int")?new NumericEntry(box,item,catalog_):new QLineEdit(box);control=entry;entry->setMinimumWidth(ui_pixels(this,24));int chars=12;if(item.contains("entry_max_width")&&item["entry_max_width"].is_number_integer())chars=item["entry_max_width"].get<int>();if(node.contains("width")&&node["width"].is_number_integer()){chars=node["width"].get<int>();entry->setProperty("numeric_characters",chars);}if(!full)entry->setFixedWidth(entry->fontMetrics().horizontalAdvance(QString(chars,'0'))+ui_pixels(this,14));entry->installEventFilter(this);if(type=="path")full_value_tooltip(entry);
        if(key=="bw.fin_count"||key=="bw.upper_fin_count"||key=="pd.gore_count"||key.endsWith("/count"))if(auto* numeric=dynamic_cast<NumericEntry*>(entry))numeric->extra_validation=[this](double value){return std::floor(value)==value?QString{}:translated(catalog_,"#LOC_Input_Integer");};
        connect(entry,&QLineEdit::textEdited,this,[this,key,entry](const QString& value){const auto code=key.toStdString();if(history_replaying_||!has_setting(state_,code))return;history_.begin_edit(stored_key(code));entry->setProperty("state_edited",true);set_setting(state_,code,value.toStdString());if(!dynamic_cast<NumericEntry*>(entry))sync_field(key,entry);update_previews();});connect(entry,&QLineEdit::editingFinished,this,[this,key,entry,availability=type=="path"](){const auto code=key.toStdString(),stored=stored_key(code);if(history_replaying_||!has_setting(state_,code))return;if(!entry->property("state_edited").toBool()){history_.finish_edit(stored,state_);return;}clear_design_mark(key);history_.begin_edit(stored);entry->setProperty("state_edited",false);if(dynamic_cast<NumericEntry*>(entry)){set_setting(state_,code,entry->text().toStdString());sync_field(key,entry);}normalize_file_source(key);history_.finish_edit(stored,state_);if(stored!=code)refresh_fins();structure_timer_.start(0);if(!dynamic_cast<NumericEntry*>(entry))entry->setToolTip({});if(availability)refresh_enabled();refresh_input_validity();invalidate_design(key);request_cache_save();});
    }
    reg(control,key);row->addWidget(control,full?1:0);if(slider&&node.value("entry_first",false))row->addWidget(slider);auto unit=item.value("unit",std::string{});if(!unit.empty()&&type!="path"&&node.value("show_unit",true)&&!(kind=="uncertainty_row"&&item.contains("variation_unit_key")))row->addWidget(new QLabel(translated(catalog_,unit),box));
    if(kind=="base_toggle_field"){auto base=node.value("base_key",code+"_base");bool component=code.rfind("payload.",0)==0&&code!="payload.mount_position";if(code.find('/')!=std::string::npos)base=code+"_base";auto* choice=new ReferenceButton(box,{{translated(catalog_,component?"#LOC_Payload_RearBase":"#LOC_UI_TailBase"),"Tail"},{translated(catalog_,component?"#LOC_Payload_FrontBase":"#LOC_UI_NoseBase"),"Nose"}});reg(choice,QString::fromStdString(base));row->addSpacing(2);row->addWidget(choice);choice->changed=[this,base](const QString& value){update_field(QString::fromStdString(base),value.toStdString());};}
    if(type=="path"){auto* browse=new QPushButton(translated(catalog_,"#LOC_Button_Browse"),box);browse->setObjectName("browse."+key);browse->setProperty("enabled_by",key);browse->setFixedWidth(browse->fontMetrics().horizontalAdvance(QString(8,'0'))+ui_pixels(this,8));row->addWidget(browse);connect(browse,&QPushButton::clicked,this,[this,key](){auto path=key=="out.directory"?QFileDialog::getExistingDirectory(this,translated(catalog_,"#LOC_Common_File"),QString::fromStdString(state_.value(key.toStdString(),std::string{}))):QFileDialog::getOpenFileName(this,translated(catalog_,"#LOC_Common_File"));if(!path.isEmpty()){if(key=="out.directory")update_field(key,path.toStdString());else apply_reference_file(key,path);}});}
    if(kind=="datetime_now"){auto* now=new QPushButton(translated(catalog_,node.value("button_text_key",std::string("#LOC_Button_Now"))),box);now->setObjectName("now."+key);row->addWidget(now);connect(now,&QPushButton::clicked,this,[this,key](){update_field(key,local_datetime());});}
    if(kind=="coord_field"){auto* map=new QPushButton(translated(catalog_,node.value("text_key",std::string("#LOC_Button_Browse"))),box);map->setObjectName("coordinate.picker");row->addSpacing(2);row->addWidget(map);connect(map,&QPushButton::clicked,this,[this,node](){coordinate_picker(QString::fromStdString(node.at("lat_key")),QString::fromStdString(node.at("lon_key")));});}
    if(kind=="uncertainty_row"&&item.contains("variation_unit_key")){auto unitKey=QString::fromStdString(item.at("variation_unit_key").get<std::string>());auto* choice=new ReferenceButton(box,{{"%","percent"},{translated(catalog_,item.at("variation_absolute_unit")),"absolute"}});choice->setInkCentered(true);reg(choice,unitKey);row->addSpacing(2);row->addWidget(choice);choice->changed=[this,unitKey](const QString& value){update_field(unitKey,value.toStdString());};}if(!full)row->addStretch();return box;
}
void Window::render_nodes(QVBoxLayout* layout,const Json& nodes,bool compact){
    QGridLayout* grid=nullptr;int nextRow=0;auto form=[&](){if(!grid){grid=new QGridLayout;grid->setContentsMargins(0,0,0,0);grid->setHorizontalSpacing(8);grid->setVerticalSpacing(8);grid->setColumnStretch(1,1);grid->setProperty("form_grid",true);layout->addLayout(grid);}return grid;};
    auto labelFor=[&](const Json& node,const std::string& key){if(node.contains("label"))return QString::fromStdString(node.at("label"));return translated(catalog_,setting_defined(schema_,key)?setting_field(schema_,key).value("label_key",key):node.value("label_key",key));};
    auto label=[&](const QString& text,const std::string& key,const Json& node){auto* result=new QLabel(text,layout->parentWidget());if(compact)result->setSizePolicy(QSizePolicy::Maximum,QSizePolicy::Preferred);auto tip=node.value("tooltip_key",setting_defined(schema_,key)?setting_field(schema_,key).value("tooltip_key",std::string{}):std::string{});if(!tip.empty())result->setToolTip(translated(catalog_,tip));return result;};
    for(const auto& node:nodes){auto kind=node.value("layout",std::string("setting"));auto* parent=layout->parentWidget();
        if(kind=="component_sections"){
            grid=nullptr;nextRow=0;QList<QPair<QString,QString>> choices;
            for(const auto& section:node.at("sections"))choices.push_back({translated(catalog_,section.at("title_key")),QString::number(choices.size())});
            auto* sections=new ComponentSections(parent,choices);
            sections->setObjectName(QString::fromStdString(node.value("id",std::string("component.sections"))));
            for(const auto& section:node.at("sections")){
                auto* content=new QWidget(sections);auto* body=new QVBoxLayout(content);
                body->setContentsMargins(0,0,0,0);body->setSpacing(12);
                render_nodes(body,section.value("children",Json::array()),compact);body->addStretch();
                sections->addSection(content);
            }
            layout->addWidget(sections);continue;
        }
        if(kind=="outline"||kind=="body_sections"||kind=="fin_sets"||kind=="control_fins"||kind=="fin_widths"||kind=="shape_aero"||kind=="sil"){grid=nullptr;nextRow=0;body_node(layout,node,kind);continue;}
        if(kind=="choice_stack_row"){// One entry per value of a choice, and the choice behind it.
            const int row=nextRow++;auto* box=new QWidget(parent);auto* line=new QHBoxLayout(box);line->setContentsMargins(0,0,0,0);line->setSpacing(6);auto* stack=new QStackedWidget(box);stack->setFrameShape(QFrame::NoFrame);stack->setObjectName("choice.stack");const auto mode=node.at("mode_key").get<std::string>();stack->setProperty("history_controller",QString::fromStdString(mode));QStringList values;
            for(const auto& item:node.at("items")){values<<QString::fromStdString(item.at("value"));stack->addWidget(make_field(QString::fromStdString(item.at("key")),stack,{{"show_unit",false}},compact));}stack->setProperty("values",values);stack->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);line->addWidget(stack);line->addWidget(make_field(QString::fromStdString(mode),box,Json::object(),compact));line->addStretch();
            const auto first=node.at("items")[0].at("key").get<std::string>();auto* text=label(labelFor(node,first),first,node);input_label_tooltips(text,box);auto* g=form();g->addWidget(text,row,0);g->addWidget(box,row,1);continue;
        }
        if(kind=="section"){grid=nullptr;nextRow=0;auto* group=new QGroupBox(node.contains("title")?QString::fromStdString(node.at("title")):translated(catalog_,node.value("title_key",std::string{})),parent);if(node.contains("name"))group->setObjectName(QString::fromStdString(node.at("name")));group->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);auto* content=new QVBoxLayout(group);content->setContentsMargins(10,18,10,10);content->setSpacing(0);layout->addWidget(group);render_nodes(content,node.value("children",Json::array()),compact);continue;}
        if(kind=="comparison_table"){
            // Comparison input items as a table: item | switch | input value(s). Every comparison table uses the same item-column
            // width so the switches and values line up across the sections.
            grid=nullptr;nextRow=0;auto* table=new QGridLayout;table->setContentsMargins(0,0,0,0);table->setHorizontalSpacing(10);table->setVerticalSpacing(8);if(layout->count())layout->addSpacing(ui_pixels(this,8));layout->addLayout(table);
            int itemWidth=0;QFontMetrics metrics(parent->font());for(auto it=schema_.fields().begin();it!=schema_.fields().end();++it){const auto& name=it.key();if(name.rfind("comparison.",0)==0&&name.size()>8&&name.compare(name.size()-8,8,"_enabled")==0)itemWidth=std::max(itemWidth,metrics.horizontalAdvance(translated(catalog_,it.value().at("label_key"))));}
            table->setColumnMinimumWidth(0,itemWidth+ui_pixels(this,8));table->setColumnStretch(2,1);
            int line=0;for(const auto& item:node.at("rows")){
                auto key=item.at("key").get<std::string>();auto* text=label(labelFor(item,key),key,item);table->addWidget(text,line,0);
                auto* use=make_field(QString::fromStdString(key),parent,Json::object(),compact);use->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);table->addWidget(use,line,1,Qt::AlignHCenter);input_label_tooltips(text,use);
                auto* box=new QWidget(parent);auto* values=new QHBoxLayout(box);values->setContentsMargins(0,0,0,0);values->setSpacing(6);const auto& names=item.at("values");
                for(const auto& value:names){auto name=value.get<std::string>();QLabel* caption=nullptr;if(names.size()>1){caption=label(labelFor(Json::object(),name),name,Json::object());values->addWidget(caption);}auto* field=make_field(QString::fromStdString(name),box,Json::object(),compact);field->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);values->addWidget(field);if(caption)input_label_tooltips(caption,field);}
                if(item.value("picker",false)&&names.size()==2){auto* map=new QPushButton(translated(catalog_,"#LOC_Launch_Text_Select_from_map_Message"),box);map->setObjectName("coordinate.picker."+QString::fromStdString(key));values->addWidget(map);auto lat=QString::fromStdString(names[0]),lon=QString::fromStdString(names[1]);connect(map,&QPushButton::clicked,this,[this,lat,lon](){coordinate_picker(lat,lon);});}
                values->addStretch();table->addWidget(box,line,2);++line;}
            continue;
        }
        int row=node.value("row",nextRow);nextRow=std::max(nextRow,row+1);
        if(kind=="balance_slider"){
            // Two-sided share: left label | slider with ticks below | right label, and a readout of both shares under the slider.
            auto key=node.at("key").get<std::string>();const auto& item=schema_.field(key);const double resolution=node.value("resolution",10.);const int steps=int(std::round((item.value("max",100.)-item.value("min",0.))/resolution));
            auto* box=new QWidget(parent);auto* lines=new QGridLayout(box);lines->setContentsMargins(0,0,0,0);lines->setHorizontalSpacing(8);lines->setVerticalSpacing(2);
            auto* slider=new BalanceSlider(Qt::Horizontal,box);slider->setRange(0,steps);slider->setSingleStep(1);slider->setPageStep(1);slider->setFixedWidth(ui_pixels(this,280));slider->setMinimumHeight(slider->sizeHint().height()+ui_pixels(this,8));
            // The value is the nominal share; inverted so that moving the handle toward the nominal side enlarges the fit share on its left.
            slider->setInvertedAppearance(true);slider->setInvertedControls(true);slider->left=QColor("#3d7bd6");slider->right=QColor("#d0453f");slider->setProperty("resolution",resolution);
            const auto name=QString::fromStdString(key);slider->setObjectName(name);slider->setProperty("state_key",name);fields_.insert(name,slider);
            auto* readout=new QLabel(box);readout->setProperty("muted",true);readout->setAlignment(Qt::AlignHCenter);
            slider->changed=[this,readout,resolution](int value){int nominal=int(std::round(value*resolution));readout->setText(translated(catalog_,"#LOC_Comparison_Balance_Readout").replace("<<1>>",QString::number(100-nominal)).replace("<<2>>",QString::number(nominal)));};slider->changed(slider->value());
            connect(slider,&QSlider::sliderPressed,this,[this,key](){history_.begin_edit(key);});connect(slider,&QSlider::sliderReleased,this,[this,key](){history_.finish_edit(key,state_);request_cache_save();});
            connect(slider,&QSlider::valueChanged,this,[this,name,resolution](int value){update_field(name,QString::number(value*resolution,'g',12).toStdString());});
            lines->addWidget(new QLabel(translated(catalog_,node.at("left_key")),box),0,0);lines->addWidget(slider,0,1);lines->addWidget(new QLabel(translated(catalog_,node.at("right_key")),box),0,2);lines->addWidget(readout,1,1);lines->setColumnStretch(3,1);
            auto* g=form();auto* text=label(labelFor(node,key),key,node);input_label_tooltips(text,slider);g->addWidget(text,row,0);g->addWidget(box,row,1);continue;
        }
        if(kind=="toggle_section"){
            // A heading with its switch; the inputs below exist on the page only while the switch is on.
            grid=nullptr;nextRow=0;auto key=node.at("key").get<std::string>();if(layout->count())layout->addSpacing(8);
            auto* section=new ToggleSection(parent);auto* line=section->head->layout();auto* text=label(labelFor(node,key),key,node);line->addWidget(text);
            auto* toggle=make_field(QString::fromStdString(key),section->head,Json::object(),compact);input_label_tooltips(text,toggle);line->addWidget(toggle);section->place();layout->addWidget(section);
            auto* group=section->group;group->setProperty("visible_by",QString::fromStdString(key));auto* content=new QVBoxLayout(group);content->setContentsMargins(8,18,8,8);content->setSpacing(0);render_nodes(content,node.at("children"),compact);continue;
        }
        if(kind=="field_group"){auto* group=new QGroupBox(translated(catalog_,node.value("title_key",std::string{})),parent);if(node.contains("visible_by"))group->setProperty("visible_by",QString::fromStdString(node.at("visible_by")));if(node.contains("visible_value"))group->setProperty("visible_value",QString::fromStdString(node.at("visible_value")));auto* content=new QVBoxLayout(group);const bool plain=!node.contains("title_key");// Without a title: rows that come and go together.
            if(plain){group->setProperty("plain",true);group->ensurePolished();group->setStyleSheet("QGroupBox[plain=\"true\"] {border:none;margin:0px;padding:0px;}");}content->setContentsMargins(plain?QMargins(0,layout->spacing()>0?0:8,0,0):QMargins(8,16,8,8));content->setSpacing(0);grid=nullptr;nextRow=0;if(!plain)layout->addSpacing(8);layout->addWidget(group);render_nodes(content,node.value("children",Json::array()),compact);continue;}
        if(kind=="output_content_files"){grid=nullptr;layout->addWidget(output_files(parent));continue;}
        if(kind=="custom_jobs"){grid=nullptr;layout->addWidget(custom_jobs_panel(parent));continue;}
        if(kind=="output_preview"){auto tip=translated(catalog_,"#LOC_QuickRun_ResultName_Tooltip");auto* preview=new ElidedLabel(parent,tip);preview->setProperty("muted",true);name_previews_<<preview;auto* title=new QLabel(translated(catalog_,node.value("label_key",std::string("#LOC_Output_Preview_Name_Label"))),parent);title->setToolTip(tip);form()->addWidget(title,row,0);form()->addWidget(preview,row,1);continue;}
        if(kind=="range_group"||kind=="minmax_row"||kind=="fst_minmax_row"||kind=="range_toggle_row"||kind=="components_row"){
            auto key=node.value("key_min",std::string{});if(kind=="fst_minmax_row")key="bw.fst_min";auto* box=new QWidget(parent);auto* ranges=new QHBoxLayout(box);ranges->setContentsMargins(0,0,0,0);ranges->setSpacing(6);Json items=node.value("items",Json::array());if(items.empty())for(const char* name:{"key_min","key_max"})if(node.contains(name))items.push_back({{"key",node[name]},{"label_key",std::string(name)=="key_min"?"#LOC_Common_Min":"#LOC_Common_Max"}});
            bool leadingLabel=kind=="fst_minmax_row"||kind=="components_row";if(kind=="components_row")key=items.at(0).at("key");
            auto makeRanges=[&](const Json& values,QWidget* owner){auto* entries=new QWidget(owner);auto* line=new QHBoxLayout(entries);line->setContentsMargins(0,0,0,0);line->setSpacing(6);int entryIndex=0;for(const auto& entry:values){QLabel* text=nullptr;auto caption=translated(catalog_,entry.value("label_key",std::string{}));if((!leadingLabel||entryIndex>0)&&!caption.isEmpty()){text=label(caption,entry.at("key"),entry);line->addWidget(text);}++entryIndex;Json options={{"show_unit",false}};if(entry.contains("width"))options["width"]=entry.at("width");if(entry.contains("layout"))options["layout"]=entry.at("layout");auto* field=make_field(QString::fromStdString(entry.at("key")),entries,options,compact);field->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);if(text)input_label_tooltips(text,field);line->addWidget(field);}if(!values.empty()){auto u=node.value("unit",setting_field(schema_,values[0].at("key").get<std::string>()).value("unit",std::string{}));if(!u.empty())line->addWidget(new QLabel(QString::fromStdString(u),entries));if(node.value("sil_mark",false)){QStringList keys;for(const auto& entry:values)keys<<QString::fromStdString(entry.at("key"));auto* mark=new QLabel(translated(catalog_,"#LOC_SIL_Mark"),entries);mark->setObjectName("sil.mark");mark->setProperty("keys",keys);mark->hide();line->addWidget(mark);}}return entries;};
            if(kind=="range_group")ranges->addWidget(label(translated(catalog_,node.value("label_key",std::string{})),key,node));
            if(kind=="range_toggle_row"){auto edge=node.at("edge").get<std::string>();auto* stack=new QStackedWidget(box);stack->setContentsMargins(0,0,0,0);stack->setFrameShape(QFrame::NoFrame);stack->setObjectName(QString::fromStdString("range."+edge));stack->setProperty("history_controller",QString::fromStdString("bw."+edge+"_edge_mode"));stack->addWidget(makeRanges(items,stack));auto angles=items;angles[0]["key"]="bw."+edge+"_edge_angle_min";angles[1]["key"]="bw."+edge+"_edge_angle_max";stack->addWidget(makeRanges(angles,stack));stack->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);ranges->addWidget(stack);auto* choice=new ReferenceButton(box,{{translated(catalog_,"#LOC_Barrowman_EdgeLength"),"length"},{translated(catalog_,"#LOC_Barrowman_EdgeAngle"),"angle"}});auto name=QString::fromStdString("bw."+edge+"_edge_mode");choice->setObjectName(name);choice_tooltips(choice,schema_.field(name.toStdString()),catalog_);choice->setProperty("state_key",name);fields_.insert(name,choice);ranges->addWidget(choice);choice->changed=[this,name](const QString& value){update_field(name,value.toStdString());};}else ranges->addWidget(makeRanges(items,box));ranges->addStretch();auto* g=form();if(kind=="range_group")g->addWidget(box,row,0,1,3);else{if(leadingLabel){auto* left=new QWidget(parent);auto* line=new QHBoxLayout(left);line->setContentsMargins(0,0,0,0);auto* text=label(translated(catalog_,node.value("label_key",std::string{})),key,node);if(kind=="fst_minmax_row"||kind=="components_row")input_label_tooltips(text,box);line->addWidget(text);line->addStretch();auto* first=label(translated(catalog_,items[0].value("label_key",std::string("#LOC_Common_Min"))),key,items[0]);if(auto* field=box->findChild<QWidget*>("field."+QString::fromStdString(key)))input_label_tooltips(first,field);line->addWidget(first);g->addWidget(left,row,0);}else g->addWidget(label(translated(catalog_,node.value("label_key",std::string{})),key,node),row,0);g->addWidget(box,row,1);}continue;
        }
        auto key=node.value("key",std::string{});if(key.empty()||!setting_defined(schema_,key))continue;auto* g=form();auto* text=label(labelFor(node,key),key,node);auto* field=make_field(QString::fromStdString(key),parent,node,compact);input_label_tooltips(text,field);g->addWidget(field,row,1);
        // A fixed sign belongs to the label column, so the entries of all rows start at the same position.
        if(const auto& item=setting_field(schema_,key);item.contains("display_prefix")){auto* left=new QWidget(parent);auto* line=new QHBoxLayout(left);line->setContentsMargins(0,0,0,0);line->setSpacing(6);line->addWidget(text);line->addStretch();auto* prefix=new QLabel(QString::fromStdString(item.at("display_prefix")),left);prefix->setObjectName("prefix."+QString::fromStdString(key));line->addWidget(prefix);g->addWidget(left,row,0);}
        else g->addWidget(text,row,0);
    }
}
// The labels of all rows under `root` that belong to one section take the same width, so that their entries line up.
void Window::align_labels(QWidget* root){
    auto align=[](QWidget* page){
        int width=0;QList<QGridLayout*> grids;for(auto* grid:page->findChildren<QGridLayout*>())if(grid->property("form_grid").toBool()){grids<<grid;for(int row=0;row<grid->rowCount();++row)if(auto* item=grid->itemAtPosition(row,0))width=std::max(width,item->sizeHint().width());}
        for(auto* grid:grids)grid->setColumnMinimumWidth(0,width);};
    for(const char* name:{"fin_widths.vehicle","fin_widths.payload"})if(auto* box=root->findChild<QWidget*>(name))align(box->parentWidget());
    for(auto* pages:root->findChildren<QStackedWidget*>("component.pages"))for(int i=0;i<pages->count();++i)align(pages->widget(i));
}
namespace {
// Gives the SIL page the height that is left in the window, and not less than it needs to work with.
class FillHeight final:public QObject {
public:
    FillHeight(QScrollArea* scroll,QList<QWidget*> pages):QObject(scroll),scroll_(scroll),pages_(std::move(pages)){scroll->viewport()->installEventFilter(this);scroll->widget()->installEventFilter(this);timer_.setSingleShot(true);connect(&timer_,&QTimer::timeout,this,[this](){fit();});}
protected:bool eventFilter(QObject*,QEvent* event)override{if(event->type()==QEvent::Resize||event->type()==QEvent::LayoutRequest||event->type()==QEvent::Show)timer_.start(0);return false;}
private:QScrollArea* scroll_;QList<QWidget*> pages_;QTimer timer_;
    void fit(){for(auto* page:pages_)if(page->isVisible()){const int above=page->mapTo(scroll_->widget(),QPoint()).y(),height=std::max(ui_pixels(page,560),scroll_->viewport()->height()-above-ui_pixels(page,44));if(page->height()!=height||page->minimumHeight()!=height)page->setFixedHeight(height);}}
};
}
namespace {
// A page whose sections differ in height: its contents neither change their width nor move when another section is chosen.
class SectionScroll final:public QScrollArea {
public:
    explicit SectionScroll(QWidget* parent):QScrollArea(parent){
        // The room of the bar is kept; the bar is painted only when there is something to scroll.
        struct Bar final:QScrollBar {using QScrollBar::QScrollBar;void paintEvent(QPaintEvent* event)override{if(maximum()>minimum())QScrollBar::paintEvent(event);}};
        setVerticalScrollBar(new Bar(Qt::Vertical,this));setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        timer_.setSingleShot(true);connect(&timer_,&QTimer::timeout,this,[this](){fit();});connect(verticalScrollBar(),&QScrollBar::valueChanged,this,[this](){if(spare_&&spare_->height()>0)timer_.start(0);});
    }
    // Before another section is shown: the page keeps its place although the new section may be short.
    void hold(){if(!widget()||!verticalScrollBar()->value())return;if(!spare_){spare_=new QWidget(widget());widget()->layout()->addWidget(spare_);}spare_->setFixedHeight(verticalScrollBar()->value()+viewport()->height());spare_->show();timer_.start(0);}
private:
    QWidget* spare_=nullptr;QTimer timer_;
    void fit(){// Only as much spare room as the present place needs; none is left at the top.
        const int value=verticalScrollBar()->value(),contents=widget()->minimumSizeHint().height()-spare_->height();const int height=value?std::clamp(value+viewport()->height()-contents,0,spare_->height()):0;if(height!=spare_->height()){spare_->setFixedHeight(height);spare_->setVisible(height>0);}}
};
void hold_page(QWidget* inner){for(auto* parent=inner->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=dynamic_cast<SectionScroll*>(parent)){scroll->hold();return;}}
}
void Window::fill_height(QScrollArea* scroll){new FillHeight(scroll,{sil_pages_[0],sil_pages_[1]});}
void Window::body_node(QVBoxLayout* layout,const Json& node,const std::string& kind){
    auto* parent=layout->parentWidget();const bool payload=node.value("body",std::string{})=="payload";const auto body=QString::fromUtf8(payload?"payload":"vehicle");
    if(kind=="outline"){outline_=new StructureOutline(parent,schema_,catalog_);outline_->chosen=[this](bool chosen){if(auto* bodies=findChild<QTabWidget*>("structure.bodies"))bodies->setCurrentIndex(chosen);};layout->addWidget(outline_);return;}
    if(kind=="shape_aero"){auto* values=new ShapeCoefficients(parent,catalog_);coefficients_[payload]=values;layout->addWidget(values);return;}
    if(kind=="sil"){
        auto* page=new SilPage(catalog_,payload,parent);sil_pages_[payload]=page;page->changed=[this](const Json& values){if(values.size()==1)update_field(QString::fromStdString(values.begin().key()),values.begin().value());else apply_values(values);};page->history=[this](bool redo){replay_history(redo);};page->opened=[this,payload](){show_sil(payload);};layout->addWidget(page);return;}
    if(kind=="body_sections"){
        const auto id=QString::fromStdString(node.at("id"));auto* tabs=new SilViews(parent);tabs->setObjectName(id);
        for(const auto& entry:node.at("bodies")){
            auto* pane=new TabPage(tabs);auto* content=new QVBoxLayout(pane);content->setContentsMargins(10,12,10,10);content->setSpacing(4);if(entry.contains("enable_key"))render_nodes(content,Json::array({{{"layout","toggle_button_row"},{"key",entry.at("enable_key")}}}));
            QList<QPair<QString,QString>> choices;for(const auto& section:entry.at("sections"))choices.push_back({translated(catalog_,section.at("title_key")),QString::number(choices.size())});
            auto* sections=new ComponentSections(pane,choices);sections->setObjectName(id+"."+QString::fromStdString(entry.at("body")));
            for(const auto& section:entry.at("sections")){auto* widget=new QWidget(sections);auto* rows=new QVBoxLayout(widget);rows->setContentsMargins(0,0,0,0);rows->setSpacing(12);render_nodes(rows,section.at("children"));rows->addStretch();sections->addSection(widget);}
            sections->shown=[this,tabs](int){hold_page(tabs);tabs->updateGeometry();show_outline();};content->addWidget(sections);content->addStretch();tabs->addTab(pane,translated(catalog_,entry.at("title_key")));}
        auto fit=[tabs](int current){for(int i=0;i<tabs->count();++i){static_cast<TabPage*>(tabs->widget(i))->current=i==current;tabs->widget(i)->updateGeometry();}tabs->updateGeometry();};
        connect(tabs,&QTabWidget::currentChanged,this,[this,tabs,fit](int current){hold_page(tabs);fit(current);show_outline();});fit(0);tabs->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);layout->addWidget(tabs);return;}
    if(kind=="fin_sets"){
        const auto list=QString::fromUtf8(fin_list_key(payload));auto* tabs=new SilTabs(parent,catalog_,170,false,"#LOC_SIL_Add");tabs->setObjectName("fins."+list);tabs->setProperty("body",body);fin_tabs_[payload]=tabs;
        auto edit=[this,payload,list](const std::function<void(Json&)>& change){commit_focused_edit();auto sets=*fin_sets(state_,payload);change(sets);update_field(list,sets.dump());};
        tabs->created=[this,edit,tabs](){const auto id=sil_new_id();edit([&](Json& sets){sets.push_back({{"id",id},{"name",sil_new_name(sets,translated(catalog_,"#LOC_Structure_FinName")).toStdString()}});});tabs->select(QString::fromStdString(id));};
        tabs->renamed=[edit](const QString& id,const QString& name){edit([&](Json& sets){(*sil_item(sets,id))["name"]=name.toStdString();});};
        tabs->copied=[edit,tabs](const QString& id){const auto added=sil_new_id();edit([&](Json& sets){Json copy=*sil_item(sets,id);copy["id"]=added;copy["name"]=sil_new_name(sets,QString::fromStdString(copy.at("name"))).toStdString();sets.push_back(std::move(copy));});tabs->select(QString::fromStdString(added));};
        tabs->removed=[edit](const QString& id){edit([&](Json& sets){sil_erase(sets,id);});};tabs->moved=[edit](const QStringList& ids){edit([&](Json& sets){sil_reorder(sets,ids);});};
        layout->addWidget(tabs);return;}
    // The groups of the control fins and the widths of their angles follow the sets: refresh_fins fills them.
    auto* box=new QWidget(parent);box->setObjectName(QString::fromStdString(kind)+"."+body);box->setProperty("fin_rows",QString::fromStdString(kind));box->setProperty("body",body);auto* rows=new QVBoxLayout(box);rows->setContentsMargins(0,0,0,0);rows->setSpacing(kind=="fin_widths"?0:12);layout->addWidget(box);
}
void Window::drop_fields(QWidget* owner){for(auto it=fields_.begin();it!=fields_.end();)if(owner->isAncestorOf(it.value()))it=fields_.erase(it);else ++it;}
void Window::refresh_fins(){
    bool built=false;
    for(bool payload:{false,true}){
        const auto sets=fin_sets(state_,payload);auto key=[&](const Json& set,const char* field){return fin_key(payload,set.at("id").get<std::string>(),field);};
        if(auto* tabs=fin_tabs_[payload]){
            QList<SilTabs::Item> items;QSet<QString> ids;for(const auto& set:*sets){const auto id=QString::fromStdString(set.at("id"));ids<<id;items<<SilTabs::Item{id,QString::fromStdString(set.value("name",std::string{}))};}
            for(int i=0;i<tabs->count();++i)if(!ids.contains(tabs->widget(i)->property("item").toString()))drop_fields(tabs->widget(i));
            tabs->setItems(items);
            for(const auto& set:*sets){auto* pane=tabs->pane(QString::fromStdString(set.at("id")));if(pane->property("filled").toBool())continue;pane->setProperty("filled",true);pane->layout()->setContentsMargins(10,12,10,10);
                Json rows=Json::array();rows.push_back({{"layout","slider_entry_row"},{"key",key(set,"count")},{"from_",2},{"to",8},{"integer",true},{"width",4},{"entry_first",true}});rows.push_back({{"layout","field"},{"key",key(set,"thickness")}});rows.push_back({{"layout","base_toggle_field"},{"key",key(set,"position")}});
                for(const char* field:{"root","tip"})rows.push_back({{"layout","field"},{"key",key(set,field)}});
                rows.push_back({{"layout","choice_stack_row"},{"mode_key",key(set,"trailing_mode")},{"items",{{{"value","length"},{"key",key(set,"trailing")}},{{"value","angle"},{"key",key(set,"trailing_angle")}}}}});
                for(const char* field:{"span","azimuth"})rows.push_back({{"layout","field"},{"key",key(set,field)}});
                auto* column=static_cast<QVBoxLayout*>(pane->layout());render_nodes(column,rows);column->addStretch();ui_spacing(pane);built=true;}
            const int height=items.isEmpty()?tabs->tabBar()->sizeHint().height()+ui_pixels(this,10):QWIDGETSIZE_MAX;if(tabs->maximumHeight()!=height)tabs->setMaximumHeight(height);
        }
        for(const char* kind:{"control_fins","fin_widths"})if(auto* box=findChild<QWidget*>(QString(kind)+(payload?".payload":".vehicle"))){
            const bool widths=box->property("fin_rows")=="fin_widths";QStringList made;for(const auto& set:*sets)made<<QString::fromStdString(set.at("id"))<<QString::fromStdString(set.value("name",std::string{}))<<(widths?QString(fin_value(set,"control")==true?"1":"0"):QString::number(fin_count(set)));if(box->property("made")==made&&!box->property("made").isNull())continue;
            box->setProperty("made",made);drop_fields(box);auto* column=static_cast<QVBoxLayout*>(box->layout());while(auto* item=column->takeAt(0)){if(auto* old=item->widget()){old->hide();old->deleteLater();}delete item;}
            auto* inner=new QWidget(box);auto* rows=new QVBoxLayout(inner);rows->setContentsMargins(0,0,0,0);rows->setSpacing(widths?0:12);if(widths)rows->setContentsMargins(0,8,0,8);Json nodes=Json::array();
            for(const auto& set:*sets){const auto name=set.value("name",std::string{});
                if(widths){if(fin_value(set,"control")==true)nodes.push_back({{"layout","uncertainty_row"},{"key",key(set,"angle_width")},{"label",name+" "+translated(catalog_,"#LOC_Control_FinWidth_Label").toStdString()}});continue;}
                const int count=fin_count(set);Json group=Json::array();group.push_back({{"layout","toggle_button_row"},{"key",key(set,"control")}});Json used=Json::array();
                for(int first=1;first<=count;first+=4){Json items=Json::array();for(int i=first;i<=std::min(count,first+3);++i)items.push_back({{"key",key(set,("angle_"+std::to_string(i)).c_str())},{"label_key","#LOC_Control_Fin_"+std::to_string(i)+"_Short"},{"width",8}});
                    used.push_back({{"layout","components_row"},{"label_key",first==1?"#LOC_Control_FinWidth_Label":""},{"tooltip_key","#LOC_Control_FinAngle_Tooltip"},{"items",items},{"sil_mark",true}});}
                Json servo=Json::array();for(const char* field:{"servo_neutral","servo_ratio","max_angle","max_rate"})servo.push_back({{"layout","field"},{"key",key(set,field)}});
                used.push_back({{"layout","field_group"},{"title_key","#LOC_Control_Servo_Title"},{"children",servo}});group.push_back({{"layout","field_group"},{"visible_by",key(set,"control")},{"children",used}});
                nodes.push_back({{"layout","section"},{"title",name},{"children",group}});}
            render_nodes(rows,nodes);if(!widths&&nodes.empty()){auto* none=new QLabel(translated(catalog_,"#LOC_Control_NoFins"),inner);none->setProperty("muted",true);rows->addWidget(none);}
            column->addWidget(inner);ui_spacing(inner);inner->show();built=true;}
    }
    if(!built)return;for(const auto& key:fields_.uniqueKeys())if(key.contains('/'))sync_field(key);
    for(const char* page:{"page.structure","page.control","page.uncertainty"})if(auto* pane=findChild<QWidget*>(page))align_labels(pane);refresh_enabled();refresh_uncertainty();refresh_variation_signs();
}
void Window::show_outline(){
    if(!outline_)return;auto* bodies=findChild<QTabWidget*>("structure.bodies");if(!bodies)return;const bool payload=bodies->currentIndex()==1;auto* sections=dynamic_cast<ComponentSections*>(findChild<QWidget*>(payload?"structure.bodies.payload":"structure.bodies.vehicle"));const int current=sections?sections->current():-1;outline_->choose(payload,current==1,payload&&current==5);
}
// The drawing and the values of the structure page follow the inputs; a body whose inputs are not complete has no values.
void Window::refresh_structure(){
    if(!outline_)return;std::array<std::optional<BodySummary>,2> values;for(int i:{0,1})try{values[size_t(i)]=body_summary(schema_,state_,i==1);}catch(const std::exception&){}
    outline_->setState(state_,values);for(int i:{0,1})if(coefficients_[i])coefficients_[i]->setValues(state_.value(i?"payload.aero.model":"aero.model",std::string{})=="Shape"?values[size_t(i)]:std::nullopt);show_outline();
}
void Window::show_sil(bool payload){
    select_page("control");if(auto* bodies=findChild<QTabWidget*>("control.bodies"))bodies->setCurrentIndex(payload);if(auto* sections=dynamic_cast<ComponentSections*>(findChild<QWidget*>(payload?"control.bodies.payload":"control.bodies.vehicle"));sections&&sil_pages_[payload])sections->reveal(sil_pages_[payload]);
}
SilPage* Window::changed_sil_page(){load_page("control");for(auto* page:sil_pages_)if(page&&page->takeChanged())return page;auto* bodies=findChild<QTabWidget*>("control.bodies");return sil_pages_[bodies&&bodies->currentIndex()==1];}
QWidget* Window::output_files(QWidget* parent){
    return output_file_groups(parent,schema_,output_,catalog_,{"Single","Grid","Monte Carlo","Custom"},debug_mode(),
        [this](const std::string& key,Toggle* toggle){fields_.insert(QString::fromStdString(key),toggle);connect(toggle,&QToolButton::toggled,this,[this,key](bool value){update_field(QString::fromStdString(key),value);});},
        [this](QVBoxLayout* layout,const std::string& mode,const std::string& group){
            auto* owner=layout->parentWidget();
            if(mode=="Single"&&group=="Animation"){Json nodes=Json::array();for(bool payload:{false,true}){std::string prefix=payload?"out.animation_payload_model_":"out.animation_model_";for(const char* suffix:{"source","file","scale"})nodes.push_back({{"key",prefix+suffix}});Json angles=Json::array();for(const char* axis:{"X","Y","Z"})angles.push_back({{"key",prefix+"angle_"+char(std::tolower(axis[0]))},{"label_key",std::string("#LOC_Output_Custom_Insert_")+axis},{"width",8}});nodes.push_back({{"layout","components_row"},{"label_key",payload?"#LOC_Output_Animation_PayloadAngle_Label":"#LOC_Output_Animation_VehicleAngle_Label"},{"tooltip_key","#LOC_Output_Animation_ModelAngle_Tooltip"},{"items",angles}});Json offsets=Json::array();for(const char* axis:{"X","Y","Z"})offsets.push_back({{"key",prefix+"offset_"+char(std::tolower(axis[0]))},{"label_key",std::string("#LOC_Output_Custom_Insert_")+axis},{"width",8}});nodes.push_back({{"layout","components_row"},{"label_key",payload?"#LOC_Output_Animation_PayloadOffset_Label":"#LOC_Output_Animation_VehicleOffset_Label"},{"tooltip_key","#LOC_Output_Animation_ModelOffset_Tooltip"},{"items",offsets}});}Json coordinates=Json::array();for(const auto& axis:{std::string("X"),std::string("Y"),std::string("Z")})coordinates.push_back({{"key",std::string("out.animation_camera_")+char(std::tolower(axis[0]))},{"label_key","#LOC_Output_Custom_Insert_"+axis},{"width",8}});nodes.push_back({{"layout","components_row"},{"label_key","#LOC_Output_Animation_CameraPosition_Label"},{"tooltip_key","#LOC_Output_Animation_CameraPosition_Tooltip"},{"items",coordinates}});nodes.push_back({{"key","out.animation_fps"}});render_nodes(layout,nodes);}
            if(mode=="Single"&&group=="CustomOutput")layout->addWidget(custom_list(owner));
            if(mode=="Custom"&&group=="SingleComparison"){auto* box=new QGroupBox(translated(catalog_,"#LOC_Common_CustomOutput_Label"),owner);box->setObjectName("output.custom.comparisons");custom_comparisons_=box;new QGridLayout(box);layout->addWidget(box);refresh_custom_comparisons();}
        });
}
QWidget* Window::page(const QString& name){
    auto* pane=new QWidget(this);pane->setObjectName("page."+name);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(10,0,10,8);layout->setSpacing(16);const auto& meta=output_.at("pages").at(name.toStdString());auto* header=new QWidget(pane);header->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);auto* head=new QVBoxLayout(header);head->setContentsMargins(6,14,6,14);head->setSpacing(4);auto* title=new QLabel(translated(catalog_,meta.value("title_key",name.toStdString())),header);auto font=title->font();font.setFamily("Yu Gothic UI");font.setPointSize(16);font.setBold(true);title->setFont(font);head->addWidget(title);layout->addWidget(header);if(name!="settings")render_nodes(layout,meta.value("children",Json::array()));if(name=="barrowman"||name=="parachute_design")build_design_page(layout,name=="barrowman");if(name=="settings")build_settings_page(layout);layout->addStretch();auto* scroll=name=="structure"||name=="control"?new SectionScroll(this):new QScrollArea(this);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);scroll->setWidget(pane);scroll->setObjectName("scroll."+name);ui_spacing(pane);align_labels(pane);if(name=="control")fill_height(scroll);return scroll;
}
void Window::sync_field(const QString& key,QWidget* except){if(!has_setting(state_,key.toStdString()))return;const auto value=setting_value(state_,key.toStdString());auto text=value.is_string()?QString::fromStdString(value.get<std::string>()):QString::fromStdString(value.dump());for(auto* widget:fields_.values(key)){if(widget==except)continue;QSignalBlocker block(widget);if(auto* choice=dynamic_cast<ReferenceButton*>(widget))choice->setValue(text);else if(auto* date=dynamic_cast<DateTimeInput*>(widget))date->setValue(text);else if(auto* segmented=dynamic_cast<ChoiceButtons*>(widget))segmented->setValue(text);else if(auto* toggle=qobject_cast<QToolButton*>(widget))toggle->setChecked(value.is_boolean()?value.get<bool>():value==1);else if(auto* combo=qobject_cast<QComboBox*>(widget))combo->setCurrentIndex(combo->findData(text));else if(auto* slider=qobject_cast<QSlider*>(widget)){bool ok;double v=text.toDouble(&ok);if(ok&&std::isfinite(v))slider->setValue(int(std::round(std::clamp(v/slider->property("resolution").toDouble(),double(slider->minimum()),double(slider->maximum())))));}else if(auto* entry=qobject_cast<QLineEdit*>(widget)){entry->setProperty("state_edited",false);if(auto* numeric=dynamic_cast<NumericEntry*>(entry))numeric->setValue(value);else{entry->setText(text);entry->setToolTip({});}}}}
void Window::refresh_uncertainty(){
    for(const auto& p:uncertainty_parameters(state_)){
        auto spec=setting_field(schema_,p.width);spec["unit"]=uncertainty_width_unit(p,state_);
        for(auto* widget:fields_.values(QString::fromStdString(p.width)))if(auto* entry=dynamic_cast<NumericEntry*>(widget))entry->setSpecification(spec);
    }
}

void Window::update_previews(){refresh_uncertainty();auto mode=running_?active_run_mode_.toStdString():state_.value("sim.mode",std::string("Single"));auto name=simulation_output_name(state_);for(auto* label:name_previews_)label->setText(name);if(mode_label_){auto shown=translated(catalog_,mode=="Single"?"#LOC_Common_Single_Label":mode=="Grid"?"#LOC_Common_Grid_Label":mode=="Custom"?"#LOC_Common_Custom_Label":"#LOC_Common_MonteCarlo_Label");if(sil_use(state_).any)shown=translated(catalog_,"#LOC_SIL_ModeFormat").replace("<<1>>",shown);mode_label_->setText(translated(catalog_,"#LOC_Status_ModeFormat").replace("<<1>>",shown));}}
namespace {
class DesignPreview:public QWidget {
public:
    explicit DesignPreview(QWidget* parent,QSize extent):QWidget(parent),extent_(extent){}
    // Re-render at the on-screen pixel size instead of shrinking the export bitmap, which dropped thin lines and text.
    void setRenderer(std::function<QImage(QSize)> render){render_=std::move(render);image_={};update();}
    bool hasHeightForWidth()const override{return true;}
    int heightForWidth(int width)const override{return width*extent_.height()/extent_.width();}
    QSize sizeHint()const override{return {600,heightForWidth(600)};}
protected:
    void paintEvent(QPaintEvent*)override{QPainter painter(this);painter.fillRect(rect(),Qt::white);if(!render_)return;auto size=extent_.scaled(this->size(),Qt::KeepAspectRatio);if(size.isEmpty())return;
        const double ratio=devicePixelRatioF();const QSize pixels(qRound(size.width()*ratio),qRound(size.height()*ratio));if(image_.size()!=pixels){image_=render_(pixels);image_.setDevicePixelRatio(ratio);}
        painter.drawImage(QPoint((width()-size.width())/2,(height()-size.height())/2),image_);}
private:QSize extent_;QImage image_;std::function<QImage(QSize)> render_;
};
}
QWidget* Window::custom_list(QWidget* parent){
    custom_list_=new CustomOutputList(parent,output_,catalog_,[this](){return state_;},[this](const std::string& value){update_field("out.custom_outputs",value);});fields_.insert("out.custom_outputs",custom_list_);return custom_list_;
}
void Window::refresh_custom_comparisons(){
    if(!custom_comparisons_)return;WidgetUpdateGuard updates(custom_comparisons_);auto* grid=static_cast<QGridLayout*>(custom_comparisons_->layout());while(auto* item=grid->takeAt(0)){delete item->widget();delete item;}
    try{auto specs=Json::parse(state_.value("out.custom_outputs",std::string("[]")));auto flags=Json::parse(state_.value("out.custom_compare_outputs",std::string("{}")));if(!specs.is_array()||!flags.is_object())return;int count=0;
        for(const auto& spec:specs){if(spec.value("format",std::string{})!="png")continue;auto name=custom_output_filename(spec);auto* cell=new QWidget(custom_comparisons_);auto* row=new QHBoxLayout(cell);row->setContentsMargins(6,0,6,0);auto* toggle=new Toggle(cell,true);toggle->setObjectName("out.custom.compare."+name);toggle->setChecked(flags.value(name.toStdString(),false));row->addWidget(toggle);auto* label=new QLabel("compare_"+name,cell);label->setWordWrap(true);label->setMinimumWidth(0);label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);row->addWidget(label,1);grid->addWidget(cell,count/2,count%2);++count;
            connect(toggle,&QToolButton::toggled,this,[this,name](bool enabled){auto values=Json::parse(state_.at("out.custom_compare_outputs").get<std::string>());values[name.toStdString()]=enabled;update_field("out.custom_compare_outputs",values.dump());});
        }grid->setColumnStretch(0,1);grid->setColumnStretch(1,1);ui_spacing(custom_comparisons_);
    }catch(const std::exception&){ }
}

QWidget* Window::custom_jobs_panel(QWidget* parent){
    auto* pane=new QWidget(parent);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(4,4,4,4);custom_jobs_empty_=new QLabel(translated(catalog_,"#LOC_CustomRun_Empty"),pane);layout->addWidget(custom_jobs_empty_);
    custom_jobs_=new ReorderTable(pane);custom_jobs_->setObjectName("custom.run.jobs");custom_jobs_->setColumnCount(4);custom_jobs_->horizontalHeader()->hide();custom_jobs_->verticalHeader()->hide();custom_jobs_->setShowGrid(false);custom_jobs_->setEditTriggers(QAbstractItemView::NoEditTriggers);custom_jobs_->setSelectionMode(QAbstractItemView::NoSelection);custom_jobs_->setColumnWidth(0,ui_pixels(this,28));custom_jobs_->setColumnWidth(1,ui_pixels(this,60));custom_jobs_->setColumnWidth(3,ui_pixels(this,40));custom_jobs_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);ui_cards(custom_jobs_);layout->addWidget(custom_jobs_);
    custom_jobs_->reordered=[this](int from,int to){auto jobs=custom_jobs(state_);move_row(jobs,from,to);update_field("sim.custom_jobs",jobs.dump());};connect(custom_jobs_,&QTableWidget::cellDoubleClicked,this,[this](int row,int column){if(column==2)edit_custom_job(row);});
    custom_jobs_->setContextMenuPolicy(Qt::CustomContextMenu);connect(custom_jobs_,&QWidget::customContextMenuRequested,this,[this](const QPoint& position){int row=custom_jobs_->rowAt(position.y());if(row>=0)custom_job_menu(row,custom_jobs_->viewport()->mapToGlobal(position));});
    auto* buttons=new QHBoxLayout;auto* add=new QPushButton(translated(catalog_,"#LOC_CustomRun_Add"),pane);add->setObjectName("custom.run.add");add->setProperty("state_key","sim.custom_jobs");fields_.insert("sim.custom_jobs",add);buttons->addWidget(add);connect(add,&QPushButton::clicked,this,[this](){edit_custom_job();});
    buttons->addStretch();layout->addLayout(buttons);
    refresh_custom_jobs();return pane;
}
void Window::refresh_custom_jobs(){
    if(!custom_jobs_)return;auto serialized=QString::fromStdString(state_.value("sim.custom_jobs",std::string("[]")));if(custom_jobs_->property("serialized").toString()==serialized)return;WidgetUpdateGuard updates(custom_jobs_->parentWidget());custom_jobs_->setProperty("serialized",serialized);
    try{auto jobs=custom_jobs(state_);custom_jobs_empty_->setText(translated(catalog_,"#LOC_CustomRun_Empty"));custom_jobs_empty_->setVisible(jobs.empty());custom_jobs_->setVisible(!jobs.empty());auto structure=jobs;for(auto& job:structure)job.erase("enabled");auto signature=QString::fromStdString(structure.dump());if(custom_jobs_->property("structure").toString()==signature&&custom_jobs_->rowCount()==int(jobs.size())){for(size_t i=0;i<jobs.size();++i){auto* toggle=custom_jobs_->cellWidget(int(i),1)->findChild<QToolButton*>();QSignalBlocker block(toggle);toggle->setChecked(jobs[i].value("enabled",true));}return;}custom_jobs_->setProperty("structure",signature);custom_jobs_->setRowCount(0);custom_jobs_->setRowCount(int(jobs.size()));for(size_t i=0;i<jobs.size();++i){int row=int(i);custom_jobs_->setItem(row,0,new QTableWidgetItem("≡"));auto* toggle=new Toggle(custom_jobs_,true);toggle->setChecked(jobs[i].value("enabled",true));custom_jobs_->setCellWidget(row,1,centered_cell(toggle));auto mode=jobs[i].at("mode").get<std::string>();auto label=translated(catalog_,mode=="Single"?"#LOC_Common_Single_Label":mode=="Grid"?"#LOC_Common_Grid_Label":"#LOC_Common_MonteCarlo_Label");auto* item=new QTableWidgetItem(QString::fromStdString(jobs[i].at("name"))+"  /  "+label);custom_jobs_->setItem(row,2,item);auto* more=more_button(custom_jobs_,catalog_);custom_jobs_->setCellWidget(row,3,centered_cell(more));custom_jobs_->setRowHeight(row,ui_pixels(this,UiMetrics::row_height));connect(toggle,&QToolButton::toggled,this,[this,i](bool enabled){auto jobs=custom_jobs(state_);jobs[i]["enabled"]=enabled;update_field("sim.custom_jobs",jobs.dump());});connect(more,&QToolButton::clicked,this,[this,row,more](){custom_job_menu(row,more->mapToGlobal(QPoint(0,more->height())));});}custom_jobs_->setFixedHeight(int(jobs.size())*ui_pixels(this,UiMetrics::row_height)+ui_pixels(this,2));ui_spacing(custom_jobs_);}
    catch(const std::exception& e){custom_jobs_empty_->setText(translated(catalog_,e.what()));custom_jobs_empty_->show();custom_jobs_->hide();}
}
void Window::edit_custom_job(int index){EditingRowGuard highlight(custom_jobs_,index);try{auto jobs=custom_jobs(state_);auto baseline=state_;baseline["__runtime"]=ui_settings();CustomRunEditor editor(schema_,baseline,index<0?Json::object():jobs.at(index),catalog_,this);if(editor.exec()!=QDialog::Accepted)return;if(index<0)jobs.push_back(editor.result());else jobs[index]=editor.result();validate_custom_jobs(schema_,baseline,jobs,false);update_field("sim.custom_jobs",jobs.dump());}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_CustomRun_Title"),translated(catalog_,e.what()));}}
void Window::custom_job_menu(int row,const QPoint& global){
    if(row<0||size_t(row)>=custom_jobs(state_).size())return;
    auto* menu=popup_menu(this);menu->addAction(translated(catalog_,"#LOC_Button_Edit"),this,[this,row](){edit_custom_job(row);});
    menu->addAction(translated(catalog_,"#LOC_Button_Delete"),this,[this,row](){auto jobs=custom_jobs(state_);if(size_t(row)>=jobs.size())return;jobs.erase(jobs.begin()+row);update_field("sim.custom_jobs",jobs.dump());});menu->popup(global);
}

void Window::build_design_page(QVBoxLayout* layout,bool barrowman){
    auto& view=designs_[barrowman?0:1];auto* pane=layout->parentWidget();auto* actions=new QWidget(pane);actions->setObjectName(barrowman?"design.barrowman.actions":"design.parachute.actions");auto* grid=new QGridLayout(actions);grid->setContentsMargins(12,12,12,12);grid->setHorizontalSpacing(12);grid->setVerticalSpacing(8);grid->setColumnStretch(0,1);grid->setColumnStretch(1,1);
    view.progress=new StableProgressBar(actions);view.progress->setFixedHeight(ui_pixels(this,18));view.progress->setRange(0,1000);view.progress->setTextVisible(false);grid->addWidget(view.progress,0,0,1,2);view.status=new QLabel(translated(catalog_,"#LOC_Status_Ready"),actions);view.status->setWordWrap(true);grid->addWidget(view.status,1,0,1,2);view.run=new QPushButton(translated(catalog_,"#LOC_Button_Run"),actions);grid->addWidget(view.run,2,0,1,2);view.apply=new QPushButton(translated(catalog_,"#LOC_Button_ImportResult"),actions);view.export_button=new QPushButton(translated(catalog_,"#LOC_Button_ExportResult"),actions);view.apply->setEnabled(false);view.export_button->setEnabled(false);grid->addWidget(view.apply,3,0);grid->addWidget(view.export_button,3,1);
    layout->addWidget(actions);
    connect(view.run,&QPushButton::clicked,this,[this,barrowman](){design(barrowman);});connect(view.apply,&QPushButton::clicked,this,[this,barrowman](){design_apply(barrowman);});connect(view.export_button,&QPushButton::clicked,this,[this,barrowman](){design_export(barrowman);});
    auto* results=new QGroupBox(translated(catalog_,"#LOC_Common_DesignResult_Title"),pane);results->setObjectName(barrowman?"design.barrowman.results":"design.parachute.results");auto* cells=new QGridLayout(results);cells->setContentsMargins(10,20,10,10);cells->setHorizontalSpacing(20);cells->setVerticalSpacing(8);cells->setColumnStretch(1,1);layout->addWidget(results);
    if(barrowman){for(const auto& group:output_.at("design_results").at("barrowman_result_groups")){auto* block=new QWidget(results);auto* rows=new QGridLayout(block);rows->setContentsMargins(0,0,0,0);rows->setVerticalSpacing(8);rows->setHorizontalSpacing(10);rows->setColumnStretch(1,1);auto* title=new QLabel(translated(catalog_,group.at("title")),block);auto font=title->font();font.setBold(true);title->setFont(font);rows->addWidget(title,0,0,1,2);int row=1;for(const auto& item:group.at("items")){auto* label=new QLabel(translated(catalog_,item.at("label")),block);if(item.at("key").is_null()){rows->addWidget(label,row++,0,1,2);continue;}auto key=QString::fromStdString(item.at("key"));rows->addWidget(label,row,0);auto* value=new QLabel("---",block);value->setAlignment(Qt::AlignRight);value->setMinimumWidth(value->fontMetrics().horizontalAdvance(QString(14,'0')));view.values[key]=value;rows->addWidget(value,row++,1);}cells->addWidget(block,group.at("row").get<int>(),group.at("column").get<int>(),Qt::AlignTop);}}
    else{int i=0;for(const auto& item:output_.at("design_results").at("parachute_result_items")){auto* label=new QLabel(translated(catalog_,item.at("label")),results);label->setToolTip(translated(catalog_,item.at("tooltip")));cells->addWidget(label,i/2,(i%2)*2);auto* value=new QLabel("---",results);view.values[QString::fromStdString(item.at("key"))]=value;cells->addWidget(value,i/2,(i%2)*2+1);++i;}cells->setColumnStretch(3,1);}
    {int i=0;for(const char* title:barrowman?std::initializer_list<const char*>{"FinBlueprint","Geometry"}:std::initializer_list<const char*>{"Overview","Pattern"}){auto* group=new QGroupBox(translated(catalog_,std::string(barrowman?"#LOC_Barrowman_Preview_":"#LOC_ParachuteDesign_Preview_")+title),pane);group->setObjectName(QString("design.preview.")+title);auto* content=new QVBoxLayout(group);auto* preview=new DesignPreview(group,design_picture_size(barrowman,barrowman?i==0:i==1));preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);content->addWidget(preview);view.previews[i++]=preview;layout->addWidget(group);}}
    view.worker=new QFutureWatcher<Json>(this);connect(view.worker,&QFutureWatcher<Json>::finished,this,[this,barrowman](){auto& v=designs_[barrowman?0:1];v.result=v.worker->result();v.run->setText(translated(catalog_,"#LOC_Button_Run"));v.run->setEnabled(true);refresh_design(barrowman);});
}
void Window::design(bool barrowman){
    auto& view=designs_[barrowman?0:1];if(view.worker->isRunning()){view.cancel->store(true);view.run->setEnabled(false);return;}if(auto* focus=qobject_cast<QLineEdit*>(QApplication::focusWidget()))focus->clearFocus();view.cancel=std::make_shared<std::atomic<bool>>(false);view.input=state_;view.input["__runtime"]=ui_settings();view.result=Json::object();view.apply->setEnabled(false);view.export_button->setEnabled(false);view.progress->setValue(0);view.status->setText(translated(catalog_,"#LOC_Status_DesignRunning"));view.run->setText(translated(catalog_,"#LOC_Simulation_StopButton"));auto input=view.input;auto schema=schema_;auto cancelled=view.cancel;QPointer<Window> self(this);
    view.worker->setFuture(QtConcurrent::run([schema,input,cancelled,self,barrowman](){try{return barrowman?barrowman_design(schema,input,[cancelled](){return cancelled->load();},[self](double fraction){if(self)QMetaObject::invokeMethod(self,[self,fraction](){if(self)self->designs_[0].progress->setValue(int(fraction*1000));},Qt::QueuedConnection);}):parachute_design(schema,input);}catch(const std::exception& e){return Json{{"success",false},{"error",e.what()}};}}));
}
void Window::invalidate_design(const QString& key){for(int i=0;i<2;++i)if((i==0&&key.startsWith("bw."))||(i==1&&key.startsWith("pd."))){auto& v=designs_[i];if(v.apply)v.apply->setEnabled(false);if(v.export_button)v.export_button->setEnabled(false);}}
// A finished design whose inputs are still those on screen.
bool Window::design_current(bool barrowman)const{
    const auto& view=designs_[barrowman?0:1];if(!(barrowman?view.result.value("success",false):view.result.contains("simulator_cds_m2")))return false;
    for(auto it=state_.begin();it!=state_.end();++it)if(it.key().rfind(barrowman?"bw.":"pd.",0)==0&&view.input.value(it.key(),Json{})!=it.value())return false;
    return true;
}
void Window::refresh_design(bool barrowman){
    auto& v=designs_[barrowman?0:1];const bool ok=design_current(barrowman);v.apply->setEnabled(ok);v.export_button->setEnabled(ok&&(!v.export_worker||!v.export_worker->isRunning()));v.status->setText(ok?translated(catalog_,"#LOC_Status_DesignComplete"):v.result.contains("error")?translated(catalog_,v.result.at("error")):translated(catalog_,"#LOC_DesignError_NoSolution"));if(ok)v.progress->setValue(1000);for(auto* label:v.values)label->setText("---");if(!ok){for(auto* preview:v.previews)if(preview)static_cast<DesignPreview*>(preview)->setRenderer({});return;}if(barrowman)for(int i=0;i<2;++i)static_cast<DesignPreview*>(v.previews[i])->setRenderer([result=v.result,i](QSize size){return design_picture(result,true,i==0,size);});
    auto fmt=[](const Json& value,const QString& unit={},double scale=1.){return value.is_number()?QString::number(value.get<double>()*scale,'g',6)+(unit.isEmpty()?QString{}:" "+unit):QString("---");};
    if(!barrowman){for(const auto& item:output_.at("design_results").at("parachute_result_items"))v.values[QString::fromStdString(item.at("key"))]->setText(fmt(v.result.value(item.at("value").get<std::string>(),Json{}),QString::fromStdString(item.at("unit")),item.value("scale",1.)));for(int i=0;i<2;++i)static_cast<DesignPreview*>(v.previews[i])->setRenderer([result=v.result,i](QSize size){return design_picture(result,false,i==1,size);});return;}
    design_result_=v.result;auto best=v.result.at("best"),fin=best.at("fin"),aero=best.at("aerodynamics"),conf=best.at("configuration"),drag=best.value("fin_drag",Json::object());auto put=[&](const char* name,const Json& object,const char* key,const QString& unit={},double scale=1.){if(v.values.contains(name))v.values[name]->setText(fmt(object.value(key,Json{}),unit,scale));};
    for(auto pair:std::array<std::pair<const char*,const char*>,10>{{{"root","root_chord_m"},{"tip","tip_chord_m"},{"leading","leading_edge_chord_m"},{"trailing","trailing_edge_axial_m"},{"span","span_m"},{"offset","offset_tail_m"},{"thickness","thickness_m"},{"fin_cg","cg_tail_m"},{"fin_cp","cp_tail_m"},{"sweep","sweep_deg"}}})put(pair.first,fin,pair.second,pair.first==std::string("sweep")?"deg":"mm",pair.first==std::string("sweep")?1.:1000.);
    put("mass",conf,"mass_kg","kg");put("cg",conf,"cg_tail_m","mm",1000);put("fst",conf,"fst_percent","%");put("cp",aero,"cp_tail_m","mm",1000);put("cna",aero,"cna_total","1/rad");put("cmq",aero,"cmq");put("clp",aero,"clp");put("flutter",aero,"flutter_velocity_m_s","m/s");put("fin_mass",fin,"mass_one_kg","kg");put("fin_mass_total",fin,"mass_kg","kg");put("fin_area_one",fin,"area_one_m2","m²");put("fin_cna",fin,"cna","1/rad");put("fin_count",v.result.at("geometry"),"fin_count",translated(catalog_,"#LOC_Common_CountUnit"));double count=v.result["geometry"]["fin_count"];if(count>0){v.values["fin_cna_one"]->setText(fmt(fin.value("cna",Json{}),"1/rad",2/count));v.values["fin_area_total"]->setText(fmt(fin.value("area_one_m2",Json{}),"m²",count));}
    for(auto pair:std::array<std::pair<const char*,const char*>,7>{{{"drag_coefficient","cd_mean"},{"friction_drag","cd_friction"},{"induced_drag","cd_induced_mean"},{"drag_force","drag_force_mean_n"},{"drag_coefficient_max","cd_max"},{"drag_force_max","drag_force_max_n"},{"drag_mach","mach"}}})put(pair.first,pair.first==std::string("drag_mach")?v.result.value("drag_conditions",Json::object()):drag,pair.second,std::string(pair.first).find("force")!=std::string::npos?"N":"");
}
// The lines of the list of changes for the fins of a body.
static QString fin_changes(const Json& catalog,const Json& before,const Json& after){
    QString text;auto name=[](const Json& set){return "\n"+QString::fromStdString(set.at("name"));};auto find=[](const Json& sets,const Json& id){return std::find_if(sets.begin(),sets.end(),[&](const Json& set){return set.at("id")==id;});};
    for(const auto& set:before)if(find(after,set.at("id"))==after.end())text+=name(set)+": "+translated(catalog,"#LOC_Button_Delete");
    for(const auto& set:after){auto old=find(before,set.at("id"));
        for(const char* key:{"count","thickness","position","root","tip","trailing_mode","trailing","trailing_angle","span","azimuth"}){
            const auto value=fin_value(set,key),given=old==before.end()?Json():fin_value(*old,key);if(value==given||(std::string(key)=="trailing_angle"&&fin_value(set,"trailing_mode")!="angle")||(std::string(key)=="trailing"&&fin_value(set,"trailing_mode")=="angle"))continue;
            const auto& field=fin_schema().field(key);auto unit=QString::fromStdString(field.value("unit",std::string{}));auto show=[&](const Json& x){return field.contains("choice_keys")?translated(catalog,field.at("choice_keys").at(x.get<std::string>())):numeric_text(x);};
            text+=name(set)+" "+translated(catalog,field.at("label_key"))+": "+(given.is_null()?QString{}:show(given)+" → ")+show(value)+(unit.isEmpty()||unit=="-"?QString{}:" "+unit);}}
    return text;
}
void Window::design_apply(bool barrowman){try{
    // Choose the target, then list only the values that change, as text (current -> design).
    auto& v=designs_[barrowman?0:1];std::vector<std::pair<QString,Json>> targets;
    if(barrowman){const auto name=translated(catalog_,"#LOC_Structure_Fins_Title").toStdString(),upper=translated(catalog_,"#LOC_Barrowman_UpperFin_Title").toStdString();
        auto vehicle=barrowman_simulation_values(v.result,state_);Json payload=Json::object();for(auto it=vehicle.begin();it!=vehicle.end();++it)payload["payload."+it.key()]=it.value();
        vehicle.update(barrowman_shape_values(v.result,state_,false,name,upper));payload.update(barrowman_shape_values(v.result,state_,true,name,upper));
        targets={{translated(catalog_,"#LOC_Common_Vehicle_Label"),vehicle},{translated(catalog_,"#LOC_Common_Payload_Label"),payload},{translated(catalog_,"#LOC_Barrowman_UpperFin_Title"),barrowman_upper_fin_values(v.result,state_)}};
        for(bool of_payload:{false,true}){const auto sets=fin_sets(state_,of_payload);for(const auto& set:*sets)
            targets.push_back({(of_payload?translated(catalog_,"#LOC_Common_Payload_Label")+" / ":QString{})+QString::fromStdString(set.at("name")),barrowman_fin_set_values(v.result,state_,of_payload,set.at("id"))});}}
    else{const auto& cds=v.result.at("simulator_cds_m2");Json main={{"para.first_cds",cds}};
        // With the detailed main-parachute model on, the design also gives its canopy (inflated) diameter and effective line length.
        if(state_.value("para.detailed_enabled",Json(false))==true){main["para.canopy_diameter"]=v.result.at("projected_diameter_m").get<double>()*1000;main["para.line_length"]=v.result.at("line_length_m").get<double>()*1000;}
        targets={{translated(catalog_,"#LOC_Common_MainParachute_Label"),main},
        {translated(catalog_,"#LOC_Common_SecondParachuteName_Label"),Json{{"para.second_cds",cds}}},{translated(catalog_,"#LOC_Common_Payload_Label"),Json{{"payload.para.cds",cds}}}};}
    int decimals=automatic_input_decimals(ui_settings());
    auto rounded=[&](Json values){if(decimals>=0)for(auto it=values.begin();it!=values.end();++it)if(it.value().is_number()&&schema_.field(it.key()).at("type")=="float"){auto text=automatic_input_number(it.value().get<double>(),decimals);
        try{schema_.numeric_value(it.key(),text.toStdString());}catch(const std::exception&){throw std::invalid_argument(translated(catalog_,"#LOC_Settings_AutoInputDecimals_RangeError").replace("<<1>>",translated(catalog_,schema_.field(it.key()).at("label_key"))).toUtf8().toStdString());}it.value()=text.toStdString();}return values;};
    auto same=[&](const std::string& key,const Json& value){if(state_.at(key)==value)return true;auto type=schema_.field(key).at("type");if(type=="float"||type=="int")try{return schema_.numeric_value(key,state_.at(key))==schema_.numeric_value(key,value);}catch(const std::exception&){}return false;};
    QDialog dialog(this);dialog.setWindowTitle(translated(catalog_,"#LOC_Dialog_Confirm_Title"));auto* layout=new QVBoxLayout(&dialog);layout->setContentsMargins(14,14,14,14);layout->setSpacing(14);
    auto* row=new QHBoxLayout;row->addWidget(new QLabel(translated(catalog_,"#LOC_Design_Target_Label"),&dialog));QList<QPair<QString,QString>> options;for(size_t i=0;i<targets.size();++i)options.push_back({targets[i].first,QString::number(i)});
    auto* target=dropdown(&dialog,options,"0",0,false);row->addWidget(target,1);layout->addLayout(row);
    auto* message=new QLabel(&dialog);message->setWordWrap(true);message->setMinimumWidth(ui_pixels(&dialog,440));message->setMaximumWidth(ui_pixels(&dialog,620));message->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(message);
    auto* buttons=new QHBoxLayout;buttons->setSpacing(12);auto* ok=new QPushButton(translated(catalog_,"#LOC_Button_OK"),&dialog);auto* cancel=new QPushButton(translated(catalog_,"#LOC_Button_Cancel"),&dialog);ok->setDefault(true);buttons->addWidget(ok,1);buttons->addWidget(cancel,1);layout->addLayout(buttons);
    connect(ok,&QPushButton::clicked,&dialog,&QDialog::accept);connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    Json chosen;auto refresh=[&](){chosen=Json::object();
        Json values;try{values=rounded(targets.at(size_t(std::max(0,target->currentIndex()))).second);}catch(const std::exception& e){message->setText(QString::fromUtf8(e.what()));ok->setEnabled(false);dialog.adjustSize();return;}
        QString text=translated(catalog_,"#LOC_Dialog_ImportDesign_Message");
        for(auto it=values.begin();it!=values.end();++it){if(same(it.key(),it.value()))continue;chosen[it.key()]=it.value();
            if(it.key()==fin_list_key(false)||it.key()==fin_list_key(true)){auto lines=fin_changes(catalog_,*fin_sets(state_,it.key()==fin_list_key(true)),Json::parse(it.value().get<std::string>()));if(it.key()==fin_list_key(true)&&values.contains(fin_list_key(false)))lines.replace("\n","\n"+translated(catalog_,"#LOC_Common_Payload_Label")+" / ");text+=lines;continue;}
            const auto& field=schema_.field(it.key());auto unit=QString::fromStdString(field.value("unit",std::string{}));
            auto show=[&](const Json& x){if(x.is_boolean())return translated(catalog_,x.get<bool>()?"#LOC_Common_On":"#LOC_Common_Off");if(field.value("base_selector",false)&&x.is_string())return translated(catalog_,x=="Nose"?"#LOC_UI_NoseBase":"#LOC_UI_TailBase");if(field.contains("choice_keys")&&x.is_string()&&field.at("choice_keys").contains(x.get<std::string>()))return translated(catalog_,field.at("choice_keys").at(x.get<std::string>()));return numeric_text(x);};
            text+="\n"+translated(catalog_,field.at("label_key"))+": "+show(state_.at(it.key()))+" → "+show(it.value())+(unit.isEmpty()||unit=="-"||!(field.at("type")=="float"||field.at("type")=="int")?QString{}:" "+unit);}
        if(chosen.empty())text=translated(catalog_,"#LOC_Design_NoChanges");message->setText(text);ok->setEnabled(!chosen.empty());dialog.adjustSize();};
    connect(target,&QComboBox::currentIndexChanged,&dialog,[&](int){refresh();});refresh();ui_spacing(&dialog);
    if(dialog.exec()!=QDialog::Accepted||chosen.empty())return;apply_values(chosen);
    // Mark the values written by the design until each is edited or diverges; kept in the user cache across restarts.
    for(auto it=chosen.begin();it!=chosen.end();++it)design_applied_[it.key()]=it.value();refresh_design_marks();request_cache_save();
}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Common_Settings_Label"),translated(catalog_,e.what()));}}
void Window::refresh_design_marks(){
    for(auto it=design_applied_.begin();it!=design_applied_.end();){bool equal=state_.at(it->first)==it->second;auto type=schema_.field(it->first).at("type");
        if(!equal&&(type=="float"||type=="int"))try{equal=schema_.numeric_value(it->first,state_.at(it->first))==schema_.numeric_value(it->first,it->second);}catch(const std::exception&){}
        if(equal)++it;else{it=design_applied_.erase(it);request_cache_save();}}
    for(auto it=fields_.begin();it!=fields_.end();++it)set_design_mark(it.value(),design_applied_.count(it.key().toStdString())>0);
}
void Window::clear_design_mark(const QString& key){if(!design_applied_.erase(key.toStdString()))return;for(auto* widget:fields_.values(key))set_design_mark(widget,false);request_cache_save();}
void Window::design_export(bool barrowman){
    auto& view=designs_[barrowman?0:1];if(view.export_worker&&view.export_worker->isRunning())return;
    auto result=view.result;auto settings=ui_settings();
    std::string prefix=barrowman?"barrowman":"parachute_design";
    auto directory=QString::fromStdString(settings.value(prefix+"_export_directory",QDir::homePath().toStdString()));
    auto name=QString::fromStdString(settings.value(prefix+"_export_name",std::string(barrowman?"Barrowman":"Parachute")));
    {
        // The selected path names the result folder; no placeholder file is created.
        QFileDialog dialog(this,translated(catalog_,"#LOC_Design_Export_Title"),directory);
        dialog.setAcceptMode(QFileDialog::AcceptSave);dialog.setFileMode(QFileDialog::AnyFile);
        dialog.setOption(QFileDialog::DontConfirmOverwrite); // export_design reserves a new, numbered folder.
        dialog.setLabelText(QFileDialog::FileName,translated(catalog_,"#LOC_Design_Export_FolderName"));
        dialog.setLabelText(QFileDialog::Accept,translated(catalog_,"#LOC_Button_Save"));
        dialog.selectFile(name);
        if(dialog.exec()!=QDialog::Accepted||dialog.selectedFiles().isEmpty())return;
        QFileInfo destination(dialog.selectedFiles().first());
        if(destination.exists()&&!destination.isDir()){
            QMessageBox::warning(this,translated(catalog_,"#LOC_Button_ExportResult"),translated(catalog_,"#LOC_DesignError_ExportFileExists"));return;
        }
        directory=destination.absolutePath();name=destination.fileName();
        ui_cache_["ui_settings"][prefix+"_export_directory"]=directory.toStdString();
        ui_cache_["ui_settings"][prefix+"_export_name"]=name.toStdString();request_cache_save();
    }
    bool debug=settings.value("developer_mode",false);view.export_button->setEnabled(false);auto* worker=new QFutureWatcher<Json>(this);view.export_worker=worker;connect(worker,&QFutureWatcher<Json>::finished,this,[this,worker,barrowman,result](){auto response=worker->result();worker->deleteLater();auto& view=designs_[barrowman?0:1];view.export_worker=nullptr;if(response.contains("path")&&view.result==result)view.status->setText(QString::fromStdString(response.at("path")));else if(response.contains("error"))QMessageBox::warning(this,translated(catalog_,"#LOC_Button_ExportResult"),translated(catalog_,response.at("error")));view.export_button->setEnabled(design_current(barrowman));});worker->setFuture(QtConcurrent::run([=](){try{return Json{{"path",export_design(result,barrowman,directory,name,debug).toStdString()}};}catch(const std::exception& e){return Json{{"error",e.what()}};}}));
}

namespace {
class ShownHook:public QObject{
public:ShownHook(QObject* parent,std::function<void()> shown):QObject(parent),shown_(std::move(shown)){}
protected:bool eventFilter(QObject*,QEvent* event)override{if(event->type()==QEvent::Show)shown_();return false;}
private:std::function<void()> shown_;
};
}
QString Window::version_label(const QString& version,bool developer,bool latest,bool online)const{
    QStringList marks;if(latest)marks<<translated(catalog_,"#LOC_Update_Latest_Suffix");if(developer)marks<<translated(catalog_,"#LOC_Update_Developer_Suffix");if(online)marks<<translated(catalog_,"#LOC_Update_Online_Suffix");
    return marks.empty()?version:version+translated(catalog_,"#LOC_Update_Suffix_Format").replace("<<1>>",marks.join(translated(catalog_,"#LOC_Update_Suffix_Separator")));
}
void Window::refresh_versions(){
    auto* choice=findChild<QComboBox*>("update.version");std::vector<VersionItem> items;try{items=installed_versions();}catch(const std::exception& error){qWarning()<<"Installed versions:"<<error.what();}
    auto number=[](const QString& version){return QVersionNumber::fromString(version.mid(1));};const QString running=application_version;
    // A build that is not installed is listed with the versions. Of the published versions that are not installed, only the newest of each kind
    // (release, developer) is listed, and only when it is newer than every installed version of that kind.
    struct Row{QString version;bool developer=false,current=false,online=false;};std::vector<Row> rows;for(const auto& item:items)rows.push_back({item.version,item.developer,item.current,false});
    if(std::none_of(rows.begin(),rows.end(),[](const Row& row){return row.current;}))rows.push_back({running,developer_version(),true,false});
    for(bool developer:{false,true}){const OnlineItem* newest=nullptr;for(const auto& item:online_)if(item.developer==developer&&(!newest||number(newest->version)<number(item.version)))newest=&item;
        if(newest&&std::none_of(rows.begin(),rows.end(),[&](const Row& row){return row.developer==developer&&!(number(row.version)<number(newest->version));}))rows.push_back({newest->version,developer,false,true});}
    std::stable_sort(rows.begin(),rows.end(),[&](const Row& a,const Row& b){return number(b.version)<number(a.version);});
    const auto latest=std::find_if(rows.begin(),rows.end(),[](const Row& row){return !row.developer;});
    const bool updating=update_worker_&&update_worker_->isRunning(),checking=online_worker_&&online_worker_->isRunning();
    if(choice){QSignalBlocker blocked(choice);choice->clear();for(auto row=rows.begin();row!=rows.end();++row){choice->addItem(version_label(row->version,row->developer,row==latest,row->online),row->version);choice->setItemData(choice->count()-1,row->online,Qt::UserRole+1);choice->setItemData(choice->count()-1,row->online,choice_no_more_role);if(row->current)choice->setCurrentIndex(choice->count()-1);}choice->setEnabled(!updating);}
    if(auto* check=findChild<QPushButton*>("update.check")){check->setEnabled(online_available()&&!updating&&!checking);
        check->setText(updating?translated(catalog_,"#LOC_Update_Running")+(update_progress_>=0?QString(" %1%").arg(update_progress_):QString{}):translated(catalog_,checking?"#LOC_Update_Checking":"#LOC_Update_Check_Button"));}
}
void Window::check_online(bool report){
    if(!online_available()||(online_worker_&&online_worker_->isRunning()))return;online_checked_=true;
    if(online_worker_)online_worker_->deleteLater();online_worker_=new QFutureWatcher<OnlineResult>(this);auto* worker=online_worker_;
    connect(worker,&QFutureWatcher<OnlineResult>::finished,this,[this,worker,report](){
        const auto result=worker->result();if(result.error.isEmpty())online_=result.items;refresh_versions();if(!report||restart_prepared_||!isVisible())return;
        const auto title=translated(catalog_,"#LOC_Update_Section_Title");if(!result.error.isEmpty()){QMessageBox::warning(this,title,translated(catalog_,result.error.toStdString()));return;}
        // The newest published version of the kind that is running, when nothing of that kind as new is installed.
        const bool developer=developer_version();auto number=[](const QString& version){return QVersionNumber::fromString(version.mid(1));};
        const auto newest=std::find_if(online_.begin(),online_.end(),[&](const OnlineItem& item){return item.developer==developer;});
        bool current=newest==online_.end()||!(number(QString(application_version))<number(newest->version));
        if(!current)try{for(const auto& item:installed_versions())if(item.developer==developer&&!(number(item.version)<number(newest->version)))current=true;}catch(const std::exception&){}
        if(current){QMessageBox::information(this,title,translated(catalog_,"#LOC_Update_Latest_Message"));return;}
        PackageInfo package;try{package=online_package(newest->version);}catch(const std::exception& error){QMessageBox::warning(this,title,translated(catalog_,error.what()));return;}
        const auto version=newest->version;start_update(package,[version](const QString& replaced,const std::shared_ptr<std::atomic<bool>>& cancel,const std::function<void(double)>& progress){install_online(version,replaced,cancel,progress);});});
    worker->setFuture(QtConcurrent::run([](){OnlineResult result;try{result.items=online_versions();}catch(const std::exception& error){result.error=QString::fromUtf8(error.what());}return result;}));refresh_versions();
}
void Window::version_chosen(QComboBox* choice){
    const auto selected=choice->currentData().toString();if(selected.isEmpty()||selected==QString(application_version))return;
    // A published version that is not installed is downloaded first.
    if(choice->currentData(Qt::UserRole+1).toBool()){
        PackageInfo package;try{package=online_package(selected);}catch(const std::exception& error){refresh_versions();QMessageBox::warning(this,translated(catalog_,"#LOC_Update_Section_Title"),translated(catalog_,error.what()));return;}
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
    if(package.replaced.isEmpty()){if(!ui_confirm(this,catalog_,title,translated(catalog_,"#LOC_Update_Add_Message").replace("<<1>>",name)))return false;}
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
            if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Update_Section_Title"),translated(catalog_,"#LOC_Update_Delete_Message").replace("<<1>>",label)))return;try{remove_version(chosen);}catch(const std::exception& error){QMessageBox::warning(this,translated(catalog_,"#LOC_Update_Section_Title"),translated(catalog_,error.what()));}refresh_versions();});
            remove->setEnabled(chosen!=QString(application_version)&&!(update_worker_&&update_worker_->isRunning()));});}
    // The button sits under the dropdown, with its left and right edges and its height. Versions are added or removed by hand in the versions folder.
    {auto* version=findChild<QComboBox*>("update.version");auto* holder=new QWidget(pane);auto* row=new QHBoxLayout(holder);row->setContentsMargins(0,0,0,0);
        auto* check=new QPushButton(tr("#LOC_Update_Check_Button"),holder);check->setObjectName("update.check");check->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);row->addWidget(check);
        // ui_controls gives the button at least its text width (plus 4) and stretches it no further than its holder; the longest texts are measured.
        int width=version->minimumWidth();for(const auto& text:{tr("#LOC_Update_Check_Button"),tr("#LOC_Update_Checking"),tr("#LOC_Update_Running")+" 100%"}){check->setText(text);width=std::max(width,check->sizeHint().width()+ui_pixels(this,4));}
        check->setText(tr("#LOC_Update_Check_Button"));version->setFixedWidth(width);holder->setFixedWidth(width);
        update->addWidget(holder,line,1,Qt::AlignLeft);connect(check,&QPushButton::clicked,this,[this](){check_online(true);});}
    if(auto* box=update->parentWidget())box->installEventFilter(new ShownHook(box,[this](){if(!online_checked_)check_online(false);}));
    auto* cache=group("#LOC_Settings_Cache_Section_Title");QList<QRadioButton*> switches;
    for(auto name:{"Temporary","Inputs","Saves","Preferences"}){
        auto* card=new QFrame(pane);card->setObjectName(QString("cache.card.")+name);card->setStyleSheet("QFrame[cache_card=\"true\"] {background:palette(alternate-base);border:1px solid palette(mid);border-radius:5px;}");card->setProperty("cache_card",true);
        auto* row=new QHBoxLayout(card);row->setContentsMargins(14,12,14,12);row->setSpacing(14);auto* choice=new QRadioButton(card);choice->setAutoExclusive(false);choice->setStyleSheet(ui_style("QRadioButton::indicator {width:20px;height:20px;border:1px solid palette(mid);border-radius:11px;background:palette(base);} QRadioButton::indicator:checked {border-color:palette(highlight);background:palette(highlight);}",this));choice->setObjectName(QString("cache.select.")+name);choice->setCursor(Qt::PointingHandCursor);row->addWidget(choice,0,Qt::AlignVCenter);switches<<choice;
        auto* text=new QVBoxLayout;auto label="#LOC_Settings_Cache_"+std::string(name)+"_Label",tip="#LOC_Settings_Cache_"+std::string(name)+"_Tooltip";auto* title=new QLabel(tr(label.c_str()),card);auto font=title->font();font.setBold(true);title->setFont(font);title->setWordWrap(true);text->addWidget(title);card->setToolTip(tr(tip.c_str()));row->addLayout(text,1);cache->addWidget(card,switches.size()-1,0,1,2);
    }
    auto* clear=new QPushButton(tr("#LOC_Settings_Cache_Clear_Button"),pane);clear->setObjectName("cache.clear");clear->setEnabled(false);cache->addWidget(clear,4,0,1,2,Qt::AlignLeft);for(auto* choice:switches)connect(choice,&QRadioButton::toggled,clear,[switches,clear](){bool selected=false;for(auto* choice:switches)selected|=choice->isChecked();clear->setEnabled(selected);});
    refresh_versions();
    connect(clear,&QPushButton::clicked,this,[this,switches,decimals](){
        QStringList selected;const char* labels[]={"#LOC_Settings_Cache_Temporary_Label","#LOC_Settings_Cache_Inputs_Label","#LOC_Settings_Cache_Saves_Label","#LOC_Settings_Cache_Preferences_Label"};for(int i=0;i<4;++i)if(switches[i]->isChecked())selected<<translated(catalog_,labels[i]);if(selected.empty())return;
        if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Settings_Cache_Section_Title"),translated(catalog_,"#LOC_Settings_Cache_Confirm_Message").replace("<<1>>",selected.join('\n'))))return;
        try{
            int removed=0;const bool active=working();bool protectedTemporary=active&&switches[0]->isChecked();
            if(switches[0]->isChecked()&&!active){
                map_images().clear();
                removed=storage_.remove_temporary();
                history_.reset(state_);
            }
            if(switches[1]->isChecked()){storage_.remove_inputs();state_=defaults();history_.reset(state_);apply_state();}
            if(switches[2]->isChecked()){auto slots=store_.slots();for(const auto& item:slots)store_.remove(item.at("id"));selected_save_.clear();refresh_saves();}
            if(switches[3]->isChecked()){
                storage_.remove_settings();ui_cache_["ui_settings"]={{"language",property("language").toString().toStdString()}};
                {QSignalBlocker blocked(decimals);decimals->setCurrentIndex(decimals->findData("-1"));}apply_theme("light");ui_cache_["sidebar_visible"]=ui_cache_["quick_visible"]=true;sidebar_overlay_=quick_overlay_=false;layout_sidebar();
            }
            if(!save_cache())return;for(auto* choice:switches)choice->setChecked(false);
            QMessageBox::information(this,translated(catalog_,"#LOC_Settings_Cache_Section_Title"),translated(catalog_,protectedTemporary?"#LOC_Settings_Cache_Active_Run_Message":"#LOC_Settings_Cache_Complete_Message").replace("<<1>>",QString::number(removed)));
        }catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Settings_Cache_Section_Title"),QString::fromUtf8(e.what()));}
    });
}
namespace {
class CoordinateMap:public QWidget {
public:
    CoordinateMap(QWidget* parent,double latitude,double longitude):QWidget(parent),network_(new QNetworkAccessManager(this)),images_(map_images()){setMinimumSize(ui_pixels(this,300),ui_pixels(this,180));setMouseTracking(true);setPosition(latitude,longitude,true);int index=0;for(int direction:{1,-1}){auto* button=new QToolButton(this);button->setText(direction>0?"+":"−");button->setGeometry(ui_pixels(this,10),ui_pixels(this,10+index++*34),ui_pixels(this,30),ui_pixels(this,30));connect(button,&QToolButton::clicked,this,[this,direction](){zoom(direction);});}}
    std::function<void(double,double)> selected;
    void setPosition(double latitude,double longitude,bool center){marker_=project(latitude,longitude);if(center)center_=marker_;update();}
    void zoom(int amount){auto latlon=unproject(center_);auto marker=unproject(marker_);zoom_=std::clamp(zoom_+amount,1,18);center_=project(latlon.x(),latlon.y());marker_=project(marker.x(),marker.y());update();}
protected:
    void paintEvent(QPaintEvent*)override{
        QPainter p(this);p.fillRect(rect(),palette().color(QPalette::Base));QPointF origin=center_-QPointF(width()/2.,height()/2.);int count=1<<zoom_;double side=256./devicePixelRatioF();
        for(int y=int(std::floor(origin.y()/side));y<=int(std::floor((origin.y()+height())/side));++y)for(int x=int(std::floor(origin.x()/side));x<=int(std::floor((origin.x()+width())/side));++x){if(y<0||y>=count)continue;int tileX=((x%count)+count)%count;QString key=QString("%1/%2/%3").arg(zoom_).arg(tileX).arg(y);QRectF tile(x*side-origin.x(),y*side-origin.y(),side,side);if(auto* image=images_.object(key))p.drawImage(tile,*image);else{p.setPen(palette().color(QPalette::Mid));p.drawRect(tile);if(!pending_.count(key)&&!failed_.count(key)&&!qEnvironmentVariableIsSet("POLARIS_UI_OFFLINE")){pending_.insert(key);QNetworkRequest request(QUrl("https://tile.openstreetmap.org/"+key+".png"));request.setRawHeader("User-Agent",QByteArray("Polaris/")+application_version+" (native coordinate picker)");request.setTransferTimeout(15000);auto* reply=network_->get(request);connect(reply,&QNetworkReply::finished,this,[this,reply,key](){pending_.erase(key);QImage image;if(reply->error()==QNetworkReply::NoError&&image.loadFromData(reply->readAll())&&image.size()==QSize(256,256))images_.insert(key,new QImage(image),int(image.sizeInBytes()));else failed_.insert(key);reply->deleteLater();update();});}}}
        auto point=marker_-origin;p.save();p.setRenderHint(QPainter::Antialiasing);p.translate(point);p.scale(1/devicePixelRatioF(),1/devicePixelRatioF());QPainterPath pin;pin.moveTo(0,0);pin.cubicTo(-4,-9,-13,-14,-13,-23);pin.cubicTo(-13,-40,13,-40,13,-23);pin.cubicTo(13,-14,4,-9,0,0);p.setBrush(palette().color(QPalette::Highlight));p.setPen(QPen(QColor(0,0,0,160),6,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(pin);p.setPen(QPen(Qt::white,3,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.drawPath(pin);p.setPen(Qt::NoPen);p.setBrush(Qt::white);p.drawEllipse(QPointF(0,-23),4,4);p.restore();
    }
    void mousePressEvent(QMouseEvent* event)override{if(event->button()==Qt::LeftButton){pressed_=event->position();pressCenter_=center_;dragged_=false;}}
    void mouseMoveEvent(QMouseEvent* event)override{if(event->buttons()&Qt::LeftButton){auto delta=event->position()-pressed_;if(delta.manhattanLength()>4)dragged_=true;if(dragged_){center_=pressCenter_-delta;double world=(1<<zoom_)*256./devicePixelRatioF();center_.setY(std::clamp(center_.y(),0.,world));update();}}}
    void mouseReleaseEvent(QMouseEvent* event)override{if(event->button()==Qt::LeftButton&&!dragged_){marker_=center_+event->position()-QPointF(width()/2.,height()/2.);auto coords=unproject(marker_);if(selected)selected(coords.x(),coords.y());update();}}
    void wheelEvent(QWheelEvent* event)override{zoom(event->angleDelta().y()>0?1:-1);event->accept();}
private:
    QNetworkAccessManager* network_;QCache<QString,QImage>& images_;std::set<QString> pending_,failed_;int zoom_=14;QPointF center_,marker_,pressed_,pressCenter_;bool dragged_=false;
    QPointF project(double lat,double lon)const{double world=(1<<zoom_)*256./devicePixelRatioF();double a=std::clamp(lat,-85.0511287798,85.0511287798)*pi/180;return {(lon+180)/360*world,(1-std::asinh(std::tan(a))/pi)*world/2};}
    QPointF unproject(QPointF point)const{double world=(1<<zoom_)*256./devicePixelRatioF();double lon=std::fmod(point.x()/world*360,360.);if(lon<0)lon+=360;return {std::atan(std::sinh(pi*(1-2*point.y()/world)))*180/pi,lon-180};}
};
}
void Window::coordinate_picker(const QString& latKey,const QString& lonKey){
    QDialog dialog(this);dialog.setWindowTitle(translated(catalog_,"#LOC_CoordPicker_Title"));dialog.resize(ui_pixels(this,760),ui_pixels(this,570));dialog.setMinimumSize(ui_pixels(this,660),ui_pixels(this,450));dialog.setObjectName("coordinate.dialog");auto* layout=new QVBoxLayout(&dialog);layout->setContentsMargins(10,10,10,10);layout->setSpacing(8);
    double lat=0,lon=0;Json shownLat,shownLon;auto use=[&](const std::string& a,const std::string& b,const Json& values){try{lat=schema_.numeric_value(a,values.at(a));lon=schema_.numeric_value(b,values.at(b));}catch(const std::exception&){return false;}shownLat=values.at(a);shownLon=values.at(b);return true;};
    // An unset point (0, 0) other than the launch site, or an unfinished input, opens around the launch site.
    const bool given=use(latKey.toStdString(),lonKey.toStdString(),state_);if((!given||(latKey!="launch.latitude"&&lat==0&&lon==0))&&!use("launch.latitude","launch.longitude",state_))use("launch.latitude","launch.longitude",schema_.defaults({},{}));
    auto* map=new CoordinateMap(&dialog,lat,lon);map->setObjectName("coordinate.map");layout->addWidget(map,1);auto* credits=new QLabel(QString::fromUtf8("© OpenStreetMap contributors"),&dialog);credits->setObjectName("coordinate.attribution");credits->setProperty("muted",true);credits->setFont(QFont("Yu Gothic UI",8));credits->setAlignment(Qt::AlignRight);layout->addWidget(credits);auto* latitude=new NumericEntry(&dialog,schema_.field(latKey.toStdString()),catalog_);auto* longitude=new NumericEntry(&dialog,schema_.field(lonKey.toStdString()),catalog_);latitude->preserve_precision=longitude->preserve_precision=true;latitude->setValue(shownLat);longitude->setValue(shownLon);latitude->setObjectName("coordinate.latitude");longitude->setObjectName("coordinate.longitude");
    // Each coordinate keeps its label, entry and unit together on one compact, left-aligned row; the auto-altitude switch follows on the same line.
    auto* form=new QHBoxLayout;form->setSpacing(6);auto pairWith=[&](const char* labelKey,NumericEntry* entry,const QString& key){auto* name=new QLabel(translated(catalog_,labelKey),&dialog);name->setBuddy(entry);entry->setFixedWidth(ui_pixels(entry,150));form->addWidget(name);form->addWidget(entry);auto unit=QString::fromStdString(schema_.field(key.toStdString()).value("unit",std::string{}));if(!unit.isEmpty())form->addWidget(new QLabel(unit,&dialog));};
    pairWith("#LOC_Common_Latitude_Label",latitude,latKey);form->addSpacing(ui_pixels(this,18));pairWith("#LOC_Common_Longitude_Label",longitude,lonKey);form->addSpacing(ui_pixels(this,24));
    // Only the launch site takes its altitude from the map; other coordinates (e.g. a measured landing point) leave launch.altitude alone.
    const bool launchSite=latKey=="launch.latitude";auto* autoAltitude=new Toggle(&dialog,true);autoAltitude->setChecked(ui_settings().value("coordinate_auto_altitude",true));auto* label=new QLabel(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Label"),&dialog);label->setToolTip(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Tooltip"));form->addWidget(label);form->addWidget(autoAltitude);label->setVisible(launchSite);autoAltitude->setVisible(launchSite);form->addStretch();layout->addLayout(form);auto* status=new QLabel(&dialog);layout->addWidget(status);auto* buttons=new QHBoxLayout;buttons->addStretch();auto* ok=new QPushButton(translated(catalog_,"#LOC_Button_OK"),&dialog);auto* cancel=new QPushButton(translated(catalog_,"#LOC_Button_Cancel"),&dialog);buttons->addWidget(ok);buttons->addWidget(cancel);layout->addLayout(buttons);
    map->selected=[=](double lat,double lon){int decimals=automatic_input_decimals(ui_settings());latitude->setText(decimals<0?QString::number(lat,'f',8):automatic_input_number(lat,decimals));longitude->setText(decimals<0?QString::number(lon,'f',8):automatic_input_number(lon,decimals));};QPointer<QWidget> mapGuard(map);auto reposition=[=](){bool a,b;double lat=latitude->text().toDouble(&a),lon=longitude->text().toDouble(&b);if(mapGuard&&a&&b&&std::isfinite(lat)&&std::isfinite(lon)&&std::abs(lat)<=90&&std::abs(lon)<=180)map->setPosition(lat,lon,true);};connect(latitude,&QLineEdit::editingFinished,&dialog,reposition);connect(longitude,&QLineEdit::editingFinished,&dialog,reposition);
    QFutureWatcher<Json> worker;auto stop=std::make_shared<std::atomic<bool>>(false);QPointer<QDialog> self(&dialog);auto apply=[this,latKey,lonKey,&dialog,latitude,longitude,status,map,autoAltitude,ok](const Json& result){QString altitude;if(result.contains("altitude")){int decimals=automatic_input_decimals(ui_settings());try{double value=result["altitude"].get<double>();altitude=decimals<0?QString::number(value,'g',12):automatic_input_number(value,decimals);schema_.numeric_value("launch.altitude",altitude.toStdString());}catch(const std::exception&){auto message=decimals<0?translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Error").replace("<<1>>",translated(catalog_,"#LOC_Input_InvalidNumber")):translated(catalog_,"#LOC_Settings_AutoInputDecimals_RangeError").replace("<<1>>",translated(catalog_,"#LOC_Launch_Altitude_Label"));status->setText(message);ok->setEnabled(true);map->setEnabled(true);latitude->setEnabled(true);longitude->setEnabled(true);autoAltitude->setEnabled(true);return;}}auto before=state_;state_[latKey.toStdString()]=latitude->text().toStdString();state_[lonKey.toStdString()]=longitude->text().toStdString();if(result.contains("altitude"))state_["launch.altitude"]=altitude.toStdString();history_.commit(before,state_);apply_state();request_cache_save();dialog.accept();};
    connect(ok,&QPushButton::clicked,&dialog,[&,this](){bool a,b;double lat=latitude->text().toDouble(&a),lon=longitude->text().toDouble(&b);if(!a||!b||!std::isfinite(lat)||!std::isfinite(lon)||std::abs(lat)>90||std::abs(lon)>180){status->setText(translated(catalog_,"#LOC_Input_InvalidNumber"));return;}if(!launchSite){apply(Json::object());return;}ui_cache_["ui_settings"]["coordinate_auto_altitude"]=autoAltitude->isChecked();if(!autoAltitude->isChecked()){apply(Json::object());return;}ok->setEnabled(false);map->setEnabled(false);latitude->setEnabled(false);longitude->setEnabled(false);autoAltitude->setEnabled(false);status->setText(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Loading"));auto cache=user_directory();worker.setFuture(QtConcurrent::run([cache,lat,lon,stop](){try{return Json{{"altitude",coordinate_altitude(cache,lat,lon,[stop](){return stop->load();})}};}catch(const std::exception& e){return Json{{"error",e.what()}};}}));});
    connect(&worker,&QFutureWatcher<Json>::finished,&dialog,[&](){auto result=worker.result();if(result.contains("error")){status->setText(translated(catalog_,"#LOC_CoordPicker_AutoAltitude_Error").replace("<<1>>",QString::fromStdString(result.at("error"))));ok->setEnabled(true);map->setEnabled(true);latitude->setEnabled(true);longitude->setEnabled(true);autoAltitude->setEnabled(true);}else apply(result);});connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);ui_spacing(&dialog);dialog.exec();QObject::disconnect(latitude,nullptr,&dialog,nullptr);QObject::disconnect(longitude,nullptr,&dialog,nullptr);stop->store(true);if(worker.isRunning())worker.waitForFinished();
}
}
