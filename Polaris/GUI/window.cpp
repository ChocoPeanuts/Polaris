// The window: start and end, layout, pages, themes and the handling of events.
#include "GUI/window_parts.hpp"
#include "GUI/area_page.hpp"
#include "GUI/messages.hpp"
#include <QDebug>
namespace polaris::desktop {
namespace {
const Json& resource(const char* file){return resource_json(file);}
// Before a language is chosen, that of Windows.
bool english_interface(const Json& settings){auto found=settings.find("ui_settings");if(found!=settings.end()&&found->contains("language"))return found->at("language")=="en";return QLocale::system().language()!=QLocale::Japanese;}
QLabel* heading(QWidget* parent,const QString& text,int points=16){auto* label=new QLabel(text,parent);auto font=label->font();font.setFamily("Yu Gothic UI");font.setPointSize(points);font.setBold(true);label->setFont(font);return label;}
QScrollArea* scroller(QWidget* parent,QWidget* content){auto* scroll=new QScrollArea(parent);scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidget(content);scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);return scroll;}
}
Json Window::defaults()const{return schema_.defaults(local_datetime(),default_downloads_directory());}

Window::Window(Storage storage,QWidget* parent):QMainWindow(parent),schema_(settings_schema()),storage_(std::move(storage)),output_(resource("application_schema.json")),catalog_(resource(english_interface(storage_.data.at("settings"))?"en.json":"jp.json")),history_(schema_),store_(schema_){
    const auto& saved=storage_.data;const bool english=english_interface(saved.at("settings"));setProperty("language",english?"en":"jp");QLocale::setDefault(QLocale(english?QLocale::English:QLocale::Japanese));if(!english&&qt_translator_.load("qtbase_ja",QLibraryInfo::path(QLibraryInfo::TranslationsPath)))qApp->installTranslator(&qt_translator_);
    state_=defaults();state_.update(saved.at("state"));newer_=saved.at("newer");for(auto it=saved.at("design_applied").begin();it!=saved.at("design_applied").end();++it)if(schema_.in_scope(it.key(),"startup"))design_applied_[it.key()]=it.value();
    ui_cache_={{"theme",saved.at("settings").value("theme",std::string("Light"))},{"ui_settings",saved.at("settings").value("ui_settings",Json::object())}};for(const char* key:{"sidebar_visible","quick_visible"})ui_cache_[key]=saved.at("window").value(key,true);ui_cache_["ui_settings"]["language"]=property("language").toString().toStdString();
    const auto selected=saved.at("window").value("selected_slot",std::string{});store_.restore(saved.at("slots"),selected);if(developer_version())store_.add_debug(translated(catalog_,"#LOC_FileMgr_DebugSlot").toStdString(),defaults());selected_save_=QString::fromStdString(store_.selected());
    if(!storage_.recovered.isEmpty()){setProperty("startup_recovery_backup",storage_.recovered);QTimer::singleShot(0,this,[this]{QMessageBox::warning(this,"Polaris",translated(catalog_,"#LOC_Error_CacheRecovered").replace("<<1>>",storage_.recovered.join('\n')));});}
    output_presets_=saved.at("output_presets");storage_.data=Json();
    const auto lost=normalize_file_sources();
    structure_timer_.setSingleShot(true);connect(&structure_timer_,&QTimer::timeout,this,[this](){refresh_structure();});cache_timer_.setSingleShot(true);connect(&cache_timer_,&QTimer::timeout,this,[this](){save_cache(false);});setWindowTitle("Polaris");resize(ui_pixels(this,1480),ui_pixels(this,930));apply_theme(QString::fromStdString(ui_cache_.value("theme",std::string("Light"))));build();history_.reset(state_);show_file_fallback(lost);qApp->installEventFilter(this);
}
std::unique_ptr<Window> Window::open(){
    try{return std::make_unique<Window>(Storage{settings_schema()});}catch(const std::exception& error){
        Storage storage{settings_schema()};const auto aside=storage.drop_input(error.what());if(aside.isEmpty())throw;
        try{return std::make_unique<Window>(std::move(storage));}catch(const std::exception&){QFile::rename(aside,aside.section(".unreadable-",0,0));throw;}}
}
Window::~Window(){qApp->removeEventFilter(this);stop_workers();}
bool Window::working()const{
    auto running=[](const QFutureWatcher<Json>* worker){return worker&&worker->isRunning();};
    bool result=running(watcher_)||(update_worker_&&update_worker_->isRunning());for(const auto& view:designs_)result|=running(view.worker)||running(view.export_worker);return result;
}
void Window::stop_workers(){
    if(cancel_)cancel_->store(true);if(update_cancel_)update_cancel_->store(true);if(online_cancel_)online_cancel_->store(true);for(auto& view:designs_)if(view.cancel)view.cancel->store(true);
    if(update_worker_)update_worker_->waitForFinished();
    if(watcher_)watcher_->waitForFinished();for(auto& view:designs_){if(view.worker)view.worker->waitForFinished();if(view.export_worker)view.export_worker->waitForFinished();}
}
void Window::apply_theme(const QString& theme){
    WidgetUpdateGuard updates(this);bool dark=theme.compare("dark",Qt::CaseInsensitive)==0;auto themedWidgets=qApp->allWidgets();bool refreshStyle=qApp->property("polaris.style_ready").toBool();if(refreshStyle)for(auto* widget:themedWidgets)widget->style()->unpolish(widget);QPalette palette;
    palette.setColor(QPalette::Window,QColor(dark?"#3c3f41":"#f2f2f2"));palette.setColor(QPalette::WindowText,QColor(dark?"#eeeeee":"#202020"));palette.setColor(QPalette::Base,QColor(dark?"#45494a":"#ffffff"));palette.setColor(QPalette::AlternateBase,QColor(dark?"#414547":"#f6f7f8"));palette.setColor(QPalette::Text,palette.color(QPalette::WindowText));palette.setColor(QPalette::Button,QColor(dark?"#4b4f51":"#eeeeee"));palette.setColor(QPalette::ButtonText,palette.color(QPalette::WindowText));palette.setColor(QPalette::Highlight,QColor("#4a78a4"));palette.setColor(QPalette::Mid,QColor(dark?"#696d70":"#c2c5c8"));palette.setColor(QPalette::HighlightedText,Qt::white);palette.setColor(QPalette::Disabled,QPalette::Text,QColor(dark?"#93989b":"#9c9fa2"));palette.setColor(QPalette::Disabled,QPalette::ButtonText,palette.color(QPalette::Disabled,QPalette::Text));palette.setColor(QPalette::Disabled,QPalette::Base,QColor(dark?"#2e3032":"#e1e3e5"));palette.setColor(QPalette::PlaceholderText,QColor(dark?"#b1b5b8":"#667078"));palette.setColor(QPalette::Link,palette.color(QPalette::PlaceholderText));qApp->setPalette(palette);setPalette(palette);
    // Refresh each widget once. QApplication stylesheet replacement revisits descendants repeatedly.
    if(!qApp->property("polaris.style_ready").toBool()){qApp->setStyleSheet(ui_style(QString("QGroupBox {border:1px solid %1;border-radius:2px;margin-top:8px;padding-top:5px;} QGroupBox::title {font-family:Yu Gothic UI;font-size:10pt;subcontrol-origin:margin;left:9px;padding:0 5px;font-weight:600;} QLabel[muted=\"true\"] {color:%2;} QLineEdit,QComboBox,QDateTimeEdit {min-height:22px;padding:0 4px;} QPushButton,QToolButton {font-family:Yu Gothic UI;font-size:10pt;min-height:22px;padding:2px 8px;border:1px solid %1;background:%3;border-radius:2px;} QPushButton:hover,QToolButton:hover {border-color:#4a78a4;} QToolButton[navigation=\"true\"] {border:none;background:transparent;padding-right:18px;} QToolButton::menu-indicator {subcontrol-origin:padding;subcontrol-position:right center;right:4px;} QToolButton[choice=\"true\"] {min-height:0;border:1px solid %1;padding:0 1px;} QToolButton[reference=\"true\"],QPushButton[compact_button=\"true\"] {font-size:9pt;} QToolButton[more=\"true\"] {border:none;background:transparent;padding:0;font-size:14pt;font-weight:600;} QToolButton[choice=\"true\"]:checked {background:#4a78a4;color:white;} QToolButton[choice=\"true\"]:disabled {color:%2;} QComboBox[chosen=\"true\"] {background:#4a78a4;color:white;} QToolButton[choice=\"true\"]:checked:disabled {background:%3;color:%2;} QPushButton[primary=\"true\"] {min-height:0;padding:0;font-weight:600;border:1px solid %1;background:#70bd91;color:#14241b;} QPushButton[workflow_item=\"true\"] {text-align:left;border:none;border-radius:0;padding:7px 14px;} QPushButton[workflow_item=\"true\"]:hover {background:#4a78a4;color:white;} QTableWidget[objectName=\"saved.conditions\"] {border:none;} QToolButton[pill=\"true\"] {min-height:0;min-width:0;padding:0;border:none;background:transparent;} QPushButton[top_action=\"true\"] {min-height:0;padding:0 10px;} QTableView {border:1px solid %1;} QTabWidget::pane {border:1px solid %1;background:transparent;top:-1px;} QTabBar {background:transparent;} QTabBar::scroller {width:48px;} QTabBar::tab {background:transparent;border:1px solid %1;padding:4px 12px;margin-right:-1px;} QTabBar::tab:last,QTabBar::tab:only-one {margin-right:0;} QTabBar::tab:selected {background:palette(window);border-bottom-color:palette(window);} QSplitter::handle {background:transparent;} QSplitter::handle:hover {background:%1;}").arg("palette(mid)","palette(link)","palette(button)"),this));qApp->setProperty("polaris.style_ready",true);}else{for(auto* widget:themedWidgets)widget->style()->polish(widget);ui_controls(this);}// Polishing puts back the heights of the style sheet.
    for(auto* table:findChildren<QTableWidget*>()){auto panel=palette;panel.setColor(QPalette::Base,panel.color(QPalette::Window));table->setPalette(panel);}ui_cache_["theme"]=dark?"dark":"light";if(theme_button_)theme_button_->setText(translated(catalog_,dark?"#LOC_Theme_Light":"#LOC_Theme_Dark"));update();request_cache_save();
}
void Window::apply_state(const Json* previous,QWidget* added){
    auto changed=[&](const QString& key){const auto code=key.toStdString();if(!previous)return true;const auto fin=fin_key(code);auto differs=[&](const std::string& at){return previous->at(at)!=state_.at(at);};return fin?differs(fin_list_key(fin->payload))||differs(fin_off_key(fin->payload)):differs(code);};
    refresh_fins();
    for(const auto& key:fields_.uniqueKeys())if(changed(key)){
        if(added){bool present=false;for(auto* field:fields_.values(key))present|=added->isAncestorOf(field);if(!present)continue;}
        sync_field(key);
    }
    bool conditionsChanged=!previous;
    if(previous)for(auto it=schema_.fields().begin();it!=schema_.fields().end();++it){if(it.key().rfind("out.content.",0)==0)continue;const auto& field=it.value();auto type=field.at("type").get<std::string>();if((type=="bool"||type=="path"||field.contains("choices"))&&previous->at(it.key())!=state_.at(it.key())){conditionsChanged=true;break;}}
    for(const char* key:{"structure.fins","payload.structure.fins","sil.codes","sil.active"})conditionsChanged|=changed(key);
    for(auto* page:sil_pages_)if(page)page->setState(state_);
    if(area_page_)area_page_->setState(state_);
    {bool switched=!previous||changed("out.preset");for(const auto& item:output_["output"]["file_map"].items())switched=switched||changed(QString::fromStdString(item.key()));if(switched)refresh_output_presets();}
    if(conditionsChanged)refresh_enabled();refresh_input_validity();refresh_variation_signs();update_previews();refresh_design_marks();structure_timer_.start(0);
    if(custom_comparisons_&&(changed("out.custom_outputs")||changed("out.custom_compare_outputs")))QTimer::singleShot(0,this,[this](){refresh_custom_comparisons();});
    if(custom_list_&&changed("out.custom_outputs"))QTimer::singleShot(0,this,[this](){custom_list_->refresh();});
    if(custom_jobs_&&(changed("sim.custom_jobs")||changed("sim.custom_groups")||changed("sim.custom_closed")))QTimer::singleShot(0,this,[this](){refresh_custom_jobs();});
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
    bool dragging=false;for(auto* widget:fields_.values(key))if(auto* slider=qobject_cast<QSlider*>(widget))dragging|=slider->isSliderDown();if(dragging)history_.begin_edit(setting_store(state_,code));else history_.commit(before,state_,setting_store(state_,code));invalidate_design(key);apply_state(&before);request_cache_save();}
void Window::apply_values(const Json& values){
    commit_focused_edit();auto before=state_;state_.update(values);const auto lost=normalize_file_sources();history_.commit(before,state_);
    for(auto it=values.begin();it!=values.end();++it)if(before.at(it.key())!=state_.at(it.key()))invalidate_design(QString::fromStdString(it.key()));
    apply_state(&before);request_cache_save();if(!running_)show_file_fallback(lost);
}
Json Window::ui_settings()const{return ui_cache_.value("ui_settings",Json::object());}
bool Window::debug_mode()const{return developer_version();}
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
    storage_.save(history_.cache_snapshot(state_),newer_,Json(design_applied_),{{"theme",ui_cache_.at("theme")},{"ui_settings",ui_settings()}},window,store_.slots());return true;
}catch(const std::exception& e){qWarning()<<"Cache save failed:"<<e.what();if(notify)QMessageBox::warning(this,translated(catalog_,"#LOC_Error_SaveFailed"),error_text(catalog_,e.what()));return false;}}
void Window::commit_focused_edit(){for(auto* page:sil_pages_)if(page)page->flush();if(auto* focus=QApplication::focusWidget();focus&&isAncestorOf(focus)){auto key=focus->property("state_key").toString();focus->clearFocus();QScopedValueRollback<bool> origin(history_.quick,quick_panel_&&quick_panel_->isAncestorOf(focus));if(!key.isEmpty())history_.finish_edit(setting_store(state_,key.toStdString()),state_);}}
void Window::closeEvent(QCloseEvent* event){commit_focused_edit();if(!restart_prepared_&&!save_cache()){event->ignore();return;}application_log("window.close");cache_timer_.stop();elapsed_timer_.stop();stop_workers();QMainWindow::closeEvent(event);}
void Window::build(){
    auto tr=[&](const char* key){return translated(catalog_,key);};
    auto* central=new QWidget(this);setCentralWidget(central);auto* outer=new QVBoxLayout(central);outer->setContentsMargins(10,8,10,10);outer->setSpacing(6);
    top_layout_=new QGridLayout;top_layout_->setContentsMargins(0,0,0,0);top_layout_->setSpacing(6);top_layout_->setColumnStretch(0,1);navigation_=new QWidget(central);navigation_->setObjectName("workspace.navigation");auto* top=new QHBoxLayout(navigation_);top->setContentsMargins(0,0,0,0);top->setSpacing(6);auto* brand=new QVBoxLayout;brand->setSpacing(0);brand->addWidget(heading(central,"Polaris",14));auto* version=new QLabel(application_version,central);version->setFont(QFont("Yu Gothic UI",8));version->setObjectName("workspace.version");version->setProperty("muted",true);brand->addWidget(version);top->addLayout(brand);top->addSpacing(14);
    pages_=new QStackedWidget(central);pages_->setObjectName("workspace.pages");
    for(const auto& menu:output_.at("navigation")){auto label=menu.at("title_key").get<std::string>();const auto& items=menu.at("pages");QList<QPair<QString,QString>> entries;for(const auto& item:items){auto name=item.get<std::string>();entries.push_back({translated(catalog_,output_.at("pages").at(name).value("title_key",name)),QString::fromStdString(name)});}auto* button=new WorkflowButton(navigation_,tr(label.c_str()),entries);button->setObjectName("navigation."+QString::fromStdString(items.front().get<std::string>()));button->selected=[this](const QString& name){select_page(name);};top->addWidget(button);}
    top->addStretch();top_actions_=new QWidget(central);top_actions_->setObjectName("workspace.top.actions");auto* actions=new QHBoxLayout(top_actions_);actions->setContentsMargins(0,0,0,0);actions->setSpacing(6);auto* settings=new QPushButton(tr("#LOC_Common_Settings_Label"),top_actions_);settings->setObjectName("navigation.settings");settings->setProperty("top_action",true);settings->setMinimumSize(ui_pixels(this,90),ui_pixels(this,42));connect(settings,&QPushButton::clicked,this,[this](){select_page("settings");});actions->addWidget(settings);
    theme_button_=new QPushButton(top_actions_);theme_button_->setObjectName("theme.toggle");theme_button_->setProperty("top_action",true);theme_button_->setMinimumSize(ui_pixels(this,132),ui_pixels(this,42));connect(theme_button_,&QPushButton::clicked,this,[this](){apply_theme(QString::fromStdString(ui_cache_.value("theme",std::string("light"))).compare("dark",Qt::CaseInsensitive)==0?"light":"dark");});actions->addWidget(theme_button_);top_layout_->addWidget(navigation_,0,0);top_layout_->addWidget(top_actions_,0,1);outer->addLayout(top_layout_);
    auto* body=new QHBoxLayout;body_layout_=body;body->setSpacing(8);outer->addLayout(body,1);
    sidebar_host_=new QWidget(central);sidebar_host_->setObjectName("sidebar.host");sidebar_host_->installEventFilter(this);sidebar_=new QFrame(sidebar_host_);sidebar_->setObjectName("workspace.sidebar");sidebar_->setFixedWidth(ui_pixels(this,300));auto* side=new QVBoxLayout(sidebar_);side->setContentsMargins(8,8,8,8);auto* sideHead=new QHBoxLayout;sideHead->addWidget(heading(sidebar_,tr("#LOC_FileMgr_Title"),10));sideHead->addStretch();auto* collapse=new QToolButton(sidebar_);collapse->setObjectName("sidebar.collapse");collapse->setText(tr("#LOC_Icon_Back"));collapse->setToolTip(tr("#LOC_FileMgr_Title"));collapse->setFixedSize(ui_pixels(this,30),ui_pixels(this,30));connect(collapse,&QToolButton::clicked,this,[this](){toggle_panel(false);});sideHead->addWidget(collapse);side->addLayout(sideHead);side->setAlignment(sideHead,Qt::AlignTop);
    sidebar_body_=new QWidget(sidebar_);auto* sideContent=new QVBoxLayout(sidebar_body_);sideContent->setContentsMargins(0,0,0,0);sideContent->setSpacing(8);
    save_search_=new QLineEdit(sidebar_body_);save_search_->setObjectName("saved.search");save_search_->setPlaceholderText(tr("#LOC_FileMgr_Search"));save_search_->setAccessibleName(tr("#LOC_FileMgr_Search"));save_search_->setClearButtonEnabled(true);sideContent->addWidget(save_search_);connect(save_search_,&QLineEdit::textChanged,this,[this](){filter_saves();});
    save_empty_=new QLabel(sidebar_body_);save_empty_->setObjectName("saved.empty");save_empty_->setWordWrap(true);save_empty_->setProperty("muted",true);sideContent->addWidget(save_empty_);
    saves_=new ReorderTable(sidebar_body_);saves_->setObjectName("saved.conditions");saves_->setColumnCount(3);saves_->horizontalHeader()->hide();saves_->verticalHeader()->hide();saves_->setColumnWidth(0,ui_pixels(this,28));saves_->setColumnWidth(2,ui_pixels(this,UiMetrics::action_size+8));saves_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);saves_->setShowGrid(false);saves_->setEditTriggers(QAbstractItemView::SelectedClicked);/* As in the Explorer: a click on the chosen name renames it, a double click loads. */saves_->setSelectionBehavior(QAbstractItemView::SelectRows);saves_->setSelectionMode(QAbstractItemView::SingleSelection);saves_->setContextMenuPolicy(Qt::CustomContextMenu);ui_cards(saves_);sideContent->addWidget(saves_,1);
    connect(saves_,&QTableWidget::itemSelectionChanged,this,[this](){int row=saves_->currentRow();selected_save_=row>=0&&!saves_->selectedItems().isEmpty()?QString::fromStdString(store_.slots()[row].at("id")):QString{};store_.select(selected_save_.toStdString());update_save_action();request_cache_save();});
    auto load=[this](){int row=saves_->currentRow();if(row<0)return;if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_Dialog_LoadSave_Message")+"\n"+translated(catalog_,"#LOC_FileMgr_SavedVersion_Message").replace("<<1>>",store_.slots()[row].at("version")==""?translated(catalog_,"#LOC_FileMgr_SavedVersion_Unknown"):QString::fromStdString(store_.slots()[row].at("version")))))return;design_applied_.clear();const auto id=store_.slots()[row].at("id").get<std::string>(),saved=store_.saved(id).dump();auto values=store_.load(id,defaults());if(id==StateStore::debug_id)add_debug_programs(values,state_);newer_=store_.newer(id);apply_values(values);show_unread(Json::parse(saved));};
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
}
