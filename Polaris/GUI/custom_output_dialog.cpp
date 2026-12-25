#include <QScreen>
#include "GUI/messages.hpp"
#include <QTextBlock>
#include <QStandardItemModel>
#include <QRegularExpression>
#include "GUI/custom_output_dialog.hpp"
#include "Output/writer.hpp"
#include <QGridLayout>
#include <QVBoxLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QScrollArea>
#include <QPushButton>
#include <QMenu>
#include <QMessageBox>
#include <QTimer>
#include <set>
#include <QSignalBlocker>
#include <QTextCursor>
#include <QSyntaxHighlighter>
#include <QListWidget>
#include <QScrollBar>
#include <QKeyEvent>
#include <QHelpEvent>
#include <QToolTip>
#include <QCursor>
#include <QPainter>
#include <cmath>

namespace polaris::desktop {
namespace {
std::string scope_value(const Json& row){return row.value("scope",std::string("hard"));}
QList<QPair<QString,QString>> scopes(const Json& catalog){return {{translated(catalog,"#LOC_Output_Custom_Scope_hard"),"hard"},{translated(catalog,"#LOC_Output_Custom_Scope_soft"),"soft"},{translated(catalog,"#LOC_Output_Custom_Scope_payload_hard"),"payload_hard"},{translated(catalog,"#LOC_Output_Custom_Scope_payload_soft"),"payload_soft"}};}
void build_text_editor(QWidget*,QVBoxLayout*,QPlainTextEdit*&,const Json&,const Json&,const QString&,QLabel*);
void validate_text_editor(const Json&,const QString&);
QString expression_error(const Json&,const QString&);
void interval_time_visibility(QLineEdit* time,QComboBox* event){bool timed=event->currentData()=="time";time->setVisible(timed);if(auto* unit=time->parentWidget()->findChild<QLabel*>(time->objectName()+".unit"))unit->setVisible(timed);}
}
CustomOutputList::CustomOutputList(QWidget* parent,const Json& metadata,const Json& catalog,std::function<Json()> state,std::function<void(const std::string&)> changed):QWidget(parent),metadata_(metadata),catalog_(catalog),state_(std::move(state)),changed_(std::move(changed)){
    auto* pane=this;auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(4,2,4,3);layout->setSpacing(6);
    empty_=new QLabel(pane);layout->addWidget(empty_);table_=new ReorderTable(pane);table_->setColumnCount(4);table_->setColumnWidth(0,ui_pixels(this,28));table_->setColumnWidth(1,ui_pixels(this,60));table_->setColumnWidth(3,ui_pixels(this,40));table_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);table_->horizontalHeader()->hide();table_->verticalHeader()->hide();table_->setShowGrid(false);table_->setEditTriggers(QAbstractItemView::NoEditTriggers);table_->setSelectionMode(QAbstractItemView::NoSelection);table_->setFocusPolicy(Qt::NoFocus);table_->setObjectName("custom.outputs.inline");ui_cards(table_);layout->addWidget(table_);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);connect(table_,&QWidget::customContextMenuRequested,this,[this](const QPoint& pos){menu(table_->rowAt(pos.y()),table_->viewport()->mapToGlobal(pos));});
    connect(table_,&QTableWidget::cellDoubleClicked,this,[this](int row,int column){if(column==2)edit(row);});
    table_->reordered=[this](int from,int to){auto specs=Json::parse(state_().at("out.custom_outputs").get<std::string>());move_row(specs,from,to);store(specs);};
    auto* add=new QPushButton(translated(catalog_,"#LOC_Output_Custom_Add"),pane);add->setObjectName("custom.outputs.add");add->setProperty("state_key","out.custom_outputs");layout->addWidget(add,0,Qt::AlignLeft);connect(add,&QPushButton::clicked,this,[this](){edit();});refresh();
}
void CustomOutputList::refresh(){
    if(!table_)return;WidgetUpdateGuard updates(this);auto serialized=QString::fromStdString(state_().value("out.custom_outputs",std::string("[]")));if(table_->property("serialized").toString()==serialized)return;table_->setProperty("serialized",serialized);Json specs;try{specs=Json::parse(serialized.toStdString());if(!specs.is_array())throw std::invalid_argument("Custom outputs must be an array");for(const auto& spec:specs){custom_output_filename(spec);spec.value("enabled",true);}}catch(const std::exception&){empty_->setText(translated(catalog_,"#LOC_Output_Custom_InvalidSettings"));empty_->show();table_->hide();return;}
    empty_->setText(translated(catalog_,"#LOC_Output_Custom_Empty"));empty_->setVisible(specs.empty());table_->setVisible(!specs.empty());
    auto structure=specs;for(auto& spec:structure)spec.erase("enabled");auto signature=QString::fromStdString(structure.dump());
    if(table_->property("structure").toString()==signature&&table_->rowCount()==int(specs.size())){
        for(size_t i=0;i<specs.size();++i){auto* toggle=table_->cellWidget(int(i),1)->findChild<QToolButton*>();QSignalBlocker block(toggle);toggle->setChecked(specs[i].value("enabled",true));}
        return;
    }
    table_->setProperty("structure",signature);
    table_->setRowCount(0);table_->setRowCount(int(specs.size()));
    for(size_t i=0;i<specs.size();++i){int row=int(i);table_->setItem(row,0,new QTableWidgetItem("≡"));auto* toggle=new Toggle(table_,true);toggle->setChecked(specs[i].value("enabled",true));table_->setCellWidget(row,1,centered_cell(toggle));auto name=custom_output_filename(specs[i]);auto* item=new QTableWidgetItem(name);item->setFlags(Qt::ItemIsEnabled);table_->setItem(row,2,item);auto* more=more_button(table_,catalog_);more->setObjectName("custom.outputs.more");table_->setCellWidget(row,3,centered_cell(more));table_->setRowHeight(row,ui_pixels(this,UiMetrics::row_height));
        connect(toggle,&QToolButton::toggled,this,[this,row](bool enabled){auto specs=Json::parse(state_().at("out.custom_outputs").get<std::string>());specs[row]["enabled"]=enabled;store(specs);});
        connect(more,&QToolButton::clicked,this,[this,row,more](){menu(row,more->mapToGlobal(QPoint(0,more->height())));});
    }table_->setFixedHeight(int(specs.size())*ui_pixels(this,UiMetrics::row_height)+ui_pixels(this,2));ui_spacing(table_);
}
void CustomOutputList::menu(int row,const QPoint& global){
    auto specs=Json::parse(state_().at("out.custom_outputs").get<std::string>());if(row<0||row>=int(specs.size()))return;
    auto* menu=popup_menu(this);menu->setObjectName("custom.outputs.menu");
    menu_action(menu,translated(catalog_,"#LOC_Button_Edit"),this,[this,row](){edit(row);});
    menu_action(menu,translated(catalog_,"#LOC_Button_Duplicate"),this,[this,row](){duplicate(row);});
    menu->addSeparator();
    menu_action(menu,translated(catalog_,"#LOC_Button_Delete"),this,[this,row](){auto specs=Json::parse(state_().at("out.custom_outputs").get<std::string>());if(row<int(specs.size())){specs.erase(specs.begin()+row);store(specs);}});
    menu->popup(global);
}
void CustomOutputList::edit(int index){EditingRowGuard highlight(table_,index);try{auto specs=Json::parse(state_().at("out.custom_outputs").get<std::string>());auto draft=index>=0?specs.at(index):Json::object();auto metadata=active_output_metadata(metadata_,state_());CustomEditor editor(draft,metadata,catalog_,this);if(editor.exec()!=QDialog::Accepted)return;auto value=editor.result();for(size_t i=0;i<specs.size();++i)if(int(i)!=index&&custom_output_filename(specs[i]).normalized(QString::NormalizationForm_KC).toCaseFolded()==custom_output_filename(value).normalized(QString::NormalizationForm_KC).toCaseFolded())throw std::invalid_argument("#LOC_Desktop_DuplicateOutput");if(index<0)specs.push_back(value);else specs[index]=value;store(specs);}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Common_Settings_Label"),error_text(catalog_,e.what()));}}
// The copy goes right below the original as "name (n)" with the first free n (from 1).
void CustomOutputList::duplicate(int index){try{
    auto specs=Json::parse(state_().at("out.custom_outputs").get<std::string>());if(index<0||index>=int(specs.size()))return;auto copy=specs.at(index);auto format=QString::fromStdString(copy.at("format"));
    auto base=QString::fromStdString(copy.at("name"));if(base.endsWith('.'+format,Qt::CaseInsensitive))base.chop(format.size()+1);
    std::set<QString> taken;for(const auto& spec:specs)taken.insert(custom_output_filename(spec).normalized(QString::NormalizationForm_KC).toCaseFolded());
    copy["name"]=numbered_copy_name(base,[&](const QString& name){auto candidate=copy;candidate["name"]=name.toStdString();return taken.count(custom_output_filename(candidate).normalized(QString::NormalizationForm_KC).toCaseFolded())>0;}).toStdString();
    specs.insert(specs.begin()+index+1,copy);store(specs);
}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Common_Settings_Label"),error_text(catalog_,e.what()));}}
void CustomOutputList::store(const Json& specs){changed_(specs.dump());refresh();}
CustomEditor::CustomEditor(Json spec,const Json& metadata,const Json& catalog,QWidget* parent):QDialog(parent),spec_(std::move(spec)),meta_(metadata),catalog_(catalog){
    setWindowTitle(translated(catalog_,"#LOC_Common_CustomOutput_Label"));resize(ui_pixels(this,1240),ui_pixels(this,760));setMinimumSize(ui_pixels(this,1160),ui_pixels(this,680));if(!spec_.contains("name"))spec_={{"enabled",true},{"name",""},{"format","png"},{"x","time[s]"},{"series",Json::array({Json{{"column","altitude[m]"},{"scope","hard"}}})}};if(!spec_.contains("series"))spec_["series"]=Json::array({Json{{"column",std::string("altitude[m]")},{"scope",scope_value(spec_)}}});
    auto* outer=new QVBoxLayout(this);outer->setContentsMargins(16,12,16,8);outer->setSpacing(8);auto* form=new QGridLayout;form->setColumnStretch(1,1);form->setHorizontalSpacing(12);form->setVerticalSpacing(8);name_=new QLineEdit(QString::fromStdString(spec_.at("name")),this);format_=new ChoiceButtons(this,{{"TXT","txt"},{"CSV","csv"},{"PNG","png"}});format_->setValue(QString::fromStdString(spec_.at("format")));form->addWidget(new QLabel(translated(catalog_,"#LOC_Output_Custom_FileName"),this),0,0);form->addWidget(name_,0,1);form->addWidget(new QLabel(translated(catalog_,"#LOC_Output_Custom_Format"),this),1,0);form->addWidget(format_,1,1);outer->addLayout(form);contents_=new QWidget(this);outer->addWidget(contents_,1);error_=new QLabel(this);error_->setWordWrap(true);error_->setObjectName("custom.error");error_->setStyleSheet("color:#bb4040");error_->setMinimumWidth(0);error_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);auto* buttons=new QHBoxLayout;buttons->addWidget(error_,1,Qt::AlignVCenter);auto* saveButton=new QPushButton(translated(catalog_,"#LOC_Button_Save"),this);auto* cancel=new QPushButton(translated(catalog_,"#LOC_Button_Cancel"),this);saveButton->setMinimumWidth(ui_pixels(this,100));cancel->setMinimumWidth(ui_pixels(this,100));buttons->addWidget(saveButton);buttons->addWidget(cancel);outer->addLayout(buttons);saveButton->setObjectName("custom.save");connect(saveButton,&QPushButton::clicked,this,[this](){save();});connect(cancel,&QPushButton::clicked,this,&QDialog::reject);format_->changed=[this](const QString& value){capture_draft();spec_["format"]=value.toStdString();build();no_default_buttons(this);ui_spacing(this);};format_->setObjectName("custom.format");name_->setObjectName("custom.name");connect(name_,&QLineEdit::textChanged,error_,[this](){error_->setProperty("save_error",false);error_->clear();});build();no_default_buttons(this);ui_spacing(this);history_=new DialogHistory(this,catalog_,[this](){return history_state();},[this](const Json& state){restore_history(state);});
}
void CustomEditor::capture_draft(){auto fmt=spec_.at("format").get<std::string>();if(fmt=="txt"&&text_)spec_["template"]=text_->toPlainText().toStdString();if(fmt=="csv"&&csv_scope_){spec_["scope"]=csv_scope_->currentData().toString().toStdString();spec_["columns"]=Json::array();for(auto [column,button]:csv_buttons_)if(button->property("selected").toBool())spec_["columns"].push_back(column);}if(fmt=="png"&&left_){spec_["show_legend"]=legend_->isChecked();if(x_->currentIndex()>=0)spec_["x"]=x_->currentData().toString().toStdString();spec_["axis_labels"]={{"left",left_->text().toStdString()},{"right",right_->text().toStdString()},{"x",x_label_->text().toStdString()}};spec_["axis_label_auto"]={{"left",left_auto_},{"right",right_auto_},{"x",x_auto_}};if(auto ranges=axis_ranges();ranges.empty())spec_.erase("axis_ranges");else spec_["axis_ranges"]=ranges;if(interval_->isChecked()){auto point=[](QLineEdit* time,QComboBox* event){bool ok;double value=time->text().toDouble(&ok);return Json{{"kind",event->currentData()=="time"?"time":"event"},{"value",event->currentData()!="time"?Json(event->currentData().toString().toStdString()):ok&&std::isfinite(value)?Json(value):Json(time->text().toStdString())}};};spec_["interval"]={{"start",point(start_time_,start_event_)},{"end",point(end_time_,end_event_)}};}else spec_.erase("interval");}}
Json CustomEditor::history_state(){capture_draft();auto state=spec_;state["name"]=name_->text().toStdString();return state;}
void CustomEditor::restore_history(const Json& state){
    if(text_&&spec_.value("format",std::string{})=="txt"&&state.value("format",std::string{})=="txt"){
        spec_=state;{QSignalBlocker block(name_);name_->setText(QString::fromStdString(spec_.at("name")));}text_->setPlainText(QString::fromStdString(spec_.value("template",std::string{})));return;
    }
    auto* search=findChild<QLineEdit*>("custom.csv.search");auto query=search?search->text():QString{};spec_=state;{QSignalBlocker block(name_);name_->setText(QString::fromStdString(spec_.at("name")));}format_->setValue(QString::fromStdString(spec_.at("format")));build();ui_spacing(this);if(auto* restored=findChild<QLineEdit*>("custom.csv.search"))restored->setText(query);
}
void CustomEditor::build(){WidgetUpdateGuard updates(contents_);
    if(contents_->layout()){auto* old=contents_->layout();while(auto* item=old->takeAt(0)){if(item->widget())delete item->widget();delete item;}delete old;}csv_buttons_.clear();rows_=nullptr;text_=nullptr;csv_scope_=nullptr;csv_count_=nullptr;left_=right_=x_label_=nullptr;x_=nullptr;for(auto& axis:ranges_)axis[0]=axis[1]=nullptr;for(auto*& unit:range_units_)unit=nullptr;for(auto*& name:axis_names_)name=nullptr;error_->clear();error_->setProperty("save_error",false);error_->setStyleSheet("color:#bb4040");auto* layout=new QGridLayout(contents_);layout->setContentsMargins(0,0,0,0);layout->setHorizontalSpacing(12);layout->setVerticalSpacing(12);auto fmt=spec_.at("format").get<std::string>();
    if(fmt=="txt"){auto* pane=new QWidget(contents_);auto* v=new QVBoxLayout(pane);v->setContentsMargins(0,0,0,0);build_text_editor(pane,v,text_,meta_,catalog_,QString::fromStdString(spec_.value("template",std::string{})),error_);layout->addWidget(pane,0,0);return;}
    if(fmt=="csv"){
        auto* pane=new QWidget(contents_);auto* v=new QVBoxLayout(pane);v->setContentsMargins(0,0,0,0);auto* scopeRow=new QHBoxLayout;scopeRow->addWidget(new QLabel(translated(catalog_,"#LOC_Output_Custom_PlotScope"),pane));csv_scope_=dropdown(pane,scopes(catalog_),QString::fromStdString(scope_value(spec_)),0,false);scopeRow->addWidget(csv_scope_,1);v->addLayout(scopeRow);auto* searchRow=new QHBoxLayout;searchRow->addWidget(new QLabel(translated(catalog_,"#LOC_Output_Custom_Search"),pane));auto* search=new QLineEdit(pane);search->setObjectName("custom.csv.search");search->setProperty("history_ignore",true);searchRow->addWidget(search,1);v->addLayout(searchRow);
        auto* scroll=new QScrollArea(pane);scroll->setObjectName("custom.csv.scroll");scroll->setWidgetResizable(true);scroll->setFrameShape(QFrame::NoFrame);auto* rows=new QWidget(scroll);auto* list=new QVBoxLayout(rows);list->setContentsMargins(8,0,8,0);list->setSpacing(6);std::set<std::string> chosen;for(const auto& c:spec_.value("columns",Json::array({"time[s]"})))chosen.insert(c.get<std::string>());QMap<QString,QWidget*> headings;
        for(const char* group:{"time","position","motion","orientation","mass","propulsion","air","forces"}){
            auto* head=new QWidget(rows);auto* h=new QHBoxLayout(head);h->setContentsMargins(0,10,0,6);auto title=translated(catalog_,meta_["template_ui"]["groups"][group]);h->addWidget(new QLabel(title,head),1);h->addWidget(new QLabel(translated(catalog_,"#LOC_Common_Unit_Label"),head));headings[group]=head;list->addWidget(head);
            for(const auto& c:quantities("",true)){auto column=c.second.toStdString();if(meta_.at("column_groups").value(column,std::string("time"))!=group)continue;auto* line=new QWidget(rows);line->setProperty("group",group);line->setProperty("search",c.first+" "+c.second+" "+title);auto* row=new QHBoxLayout(line);row->setContentsMargins(0,0,0,0);row->setSpacing(8);auto* toggle=new Toggle(line,true);toggle->setChecked(chosen.count(column));toggle->setProperty("selected",toggle->isChecked());toggle->setProperty("quantity",c.second);row->addWidget(toggle);auto text=c.first;auto suffix=" ["+output_unit(column)+"]";if(text.endsWith(suffix))text.chop(suffix.size());row->addWidget(new QLabel(text,line),1);row->addWidget(new QLabel(output_unit(column),line));list->addWidget(line);csv_buttons_.push_back({column,toggle});connect(toggle,&QToolButton::toggled,this,[this,toggle](bool value){if(toggle->isEnabled())toggle->setProperty("selected",value);update_csv_count();});}
        }list->addStretch();scroll->setWidget(rows);v->addWidget(scroll,1);auto* footer=new QHBoxLayout;auto* all=new QPushButton(translated(catalog_,"#LOC_Output_Custom_SelectVisible"),pane);auto* none=new QPushButton(translated(catalog_,"#LOC_Output_Custom_ClearVisible"),pane);footer->addWidget(all);footer->addWidget(none);footer->addStretch();csv_count_=new QLabel(pane);csv_count_->setProperty("muted",true);footer->addWidget(csv_count_);v->addLayout(footer);layout->addWidget(pane,0,0);auto select=[this](bool value){for(auto [column,toggle]:csv_buttons_)if(toggle->isEnabled()&&!toggle->parentWidget()->isHidden()){QSignalBlocker blocked(toggle);toggle->setChecked(value);toggle->setProperty("selected",value);}update_csv_count();};connect(all,&QPushButton::clicked,this,[select](){select(true);});connect(none,&QPushButton::clicked,this,[select](){select(false);});connect(search,&QLineEdit::textChanged,this,[this,headings](const QString& query){QSet<QString> visible;auto words=query.toCaseFolded().split(' ',Qt::SkipEmptyParts);for(auto [column,toggle]:csv_buttons_){auto* row=toggle->parentWidget();bool match=true;for(const auto& word:words)match&=row->property("search").toString().toCaseFolded().contains(word);row->setVisible(match);if(match)visible.insert(row->property("group").toString());}for(auto it=headings.begin();it!=headings.end();++it)it.value()->setVisible(visible.contains(it.key()));});connect(csv_scope_,&QComboBox::currentIndexChanged,this,[this](){apply_csv_scope();update_csv_count();});apply_csv_scope();update_csv_count();return;
    }
    // Left column: X quantity above the Y series. Right column: the axis table (label, min, max, unit), then plot settings.
    layout->setColumnStretch(0,1);layout->setRowStretch(1,1);
    auto labels=spec_.value("axis_labels",Json::object()),automatic=spec_.value("axis_label_auto",Json::object()),ranges=spec_.value("axis_ranges",Json::object());if(!ranges.is_object())ranges=Json::object();x_auto_=automatic.value("x",labels.value("x",std::string{}).empty());left_auto_=automatic.value("left",labels.value("left",std::string{}).empty());right_auto_=automatic.value("right",labels.value("right",std::string{}).empty());
    auto* xcard=new QGroupBox(translated(catalog_,"#LOC_Output_Custom_XItems"),contents_);auto* xv=new QHBoxLayout(xcard);xv->setContentsMargins(12,22,12,12);x_=searchable(xcard,quantities(""),QString::fromStdString(spec_.value("x",std::string("time[s]"))));x_->setObjectName("custom.x");choice_categories(x_,quantity_categories(meta_,catalog_),translated(catalog_,"#LOC_Output_Custom_Search"));quantity_tooltips(x_,meta_,catalog_);xv->addWidget(x_,1);connect(x_,&QComboBox::currentIndexChanged,this,[this](){update_axes();});layout->addWidget(xcard,0,0);
    auto* side=new QWidget(contents_);auto* sideLayout=new QVBoxLayout(side);sideLayout->setContentsMargins(0,0,0,0);sideLayout->setSpacing(12);layout->addWidget(side,0,1,2,1);
    auto* settings=new QGroupBox(translated(catalog_,"#LOC_Output_Custom_PlotAxes"),side);settings->setObjectName("custom.axes");auto* f=new QGridLayout(settings);f->setContentsMargins(12,22,12,12);f->setHorizontalSpacing(8);f->setVerticalSpacing(8);f->setColumnStretch(1,1);
    {int column=1;for(const char* key:{"#LOC_Output_Custom_AxisLabel","#LOC_Output_Custom_Function_Min","#LOC_Output_Custom_Function_Max"}){auto* head=new QLabel(translated(catalog_,key),settings);head->setProperty("muted",true);f->addWidget(head,0,column++);}}
    const char* axisNames[]={"x","left","right"};QLineEdit** axisEdits[]={&x_label_,&left_,&right_};bool* axisAuto[]={&x_auto_,&left_auto_,&right_auto_};
    for(int axis=0;axis<3;++axis){int row=axis+1;const char* name=axisNames[axis];axis_names_[axis]=new QLabel(translated(catalog_,std::string("#LOC_Output_Custom_Axis_")+name),settings);f->addWidget(axis_names_[axis],row,0);
        auto* edit=new QLineEdit(QString::fromStdString(labels.value(name,std::string{})),settings);*axisEdits[axis]=edit;edit->setObjectName(QString("custom.%1_label").arg(name));f->addWidget(edit,row,1);bool* labelAuto=axisAuto[axis];connect(edit,&QLineEdit::textEdited,this,[labelAuto](){*labelAuto=false;});connect(edit,&QLineEdit::editingFinished,this,[this,edit,labelAuto](){if(edit->text().trimmed().isEmpty()){*labelAuto=true;update_axes();}});
        auto stored=ranges.value(name,Json::object());for(int bound=0;bound<2;++bound){const char* key=bound?"max":"min";auto* entry=new NumericEntry(settings,{{"type","float"},{"default",0.}},catalog_);entry->preserve_precision=true;entry->value_transform=[](const QString& raw){return raw.isEmpty()?Json(0.):Json(raw.toStdString());};entry->setPlaceholderText(translated(catalog_,"#LOC_Common_Auto"));entry->setObjectName(QString("custom.range.%1.%2").arg(name,key));entry->setProperty("numeric_control",true);entry->setProperty("numeric_characters",8);entry->setFixedWidth(ui_numeric_width(entry));if(stored.is_object()&&stored.contains(key)&&(stored.at(key).is_number()||stored.at(key).is_string()))entry->setText(numeric_text(stored.at(key)));f->addWidget(entry,row,2+bound);ranges_[axis][bound]=entry;}
        range_units_[axis]=new QLabel(settings);range_units_[axis]->setMinimumWidth(ui_pixels(this,36));f->addWidget(range_units_[axis],row,4);}
    sideLayout->addWidget(settings);
    auto* ys=new QGroupBox(translated(catalog_,"#LOC_Output_Custom_YSeries"),contents_);auto* yv=new QVBoxLayout(ys);yv->setContentsMargins(12,22,12,12);rows_=new ReorderTable(ys);rows_->setObjectName("custom.y");rows_->setSelectionMode(QAbstractItemView::NoSelection);rows_->setEditTriggers(QAbstractItemView::NoEditTriggers);ui_cards(rows_);rows_->setColumnCount(4);rows_->horizontalHeader()->hide();rows_->verticalHeader()->hide();rows_->setShowGrid(false);rows_->setColumnWidth(0,ui_pixels(this,28));rows_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);rows_->setColumnWidth(2,ui_pixels(this,150));rows_->setColumnWidth(3,ui_pixels(this,40));yv->addWidget(rows_,1);auto* add=new QPushButton(translated(catalog_,"#LOC_Output_Custom_AddY"),ys);add->setObjectName("custom.y.add");yv->addWidget(add,0,Qt::AlignLeft);warning_=error_;layout->addWidget(ys,1,0);rows_->reordered=[this](int from,int to){move_row(spec_["series"],from,to);rebuild_rows();if(history_)history_->record();};connect(add,&QPushButton::clicked,this,[this](){if(spec_["series"].size()<12){spec_["series"].push_back({{"column","altitude[m]"},{"scope",spec_["series"].empty()?std::string("hard"):scope_value(spec_["series"].back())}});rebuild_rows();}});
    auto* interval=new QGroupBox(translated(catalog_,"#LOC_Output_Custom_PlotInterval"),side);auto* iv=new QVBoxLayout(interval);iv->setContentsMargins(12,22,12,12);auto* enable=new QHBoxLayout;interval_=new Toggle(interval,true);interval_->setChecked(spec_.contains("interval")&&!spec_["interval"].is_null());enable->addWidget(interval_);enable->addWidget(new QLabel(translated(catalog_,"#LOC_Output_Custom_LimitInterval"),interval));enable->addStretch();legend_=new Toggle(interval,true);legend_->setObjectName("custom.show_legend");legend_->setChecked(spec_.value("show_legend",true));auto* legendRow=new QHBoxLayout;legendRow->addWidget(legend_);legendRow->addWidget(new QLabel(translated(catalog_,"#LOC_Output_Custom_ShowLegend"),interval));legendRow->addStretch();iv->addLayout(legendRow);iv->addLayout(enable);auto* fields=new QWidget(interval);auto* points=new QGridLayout(fields);points->setContentsMargins(0,0,0,0);points->setHorizontalSpacing(8);points->setVerticalSpacing(12);points->setColumnStretch(2,1);
    QList<QPair<QString,QString>> events={{translated(catalog_,"#LOC_Common_Time_Label"),"time"}};for(const auto& event:meta_.at("plot_events").at("hard"))events.push_back({translated(catalog_,event[1]),QString::fromStdString(event[0])});
    auto point=[&](int row,const char* label,QLineEdit*& time,QComboBox*& event,const char* initial){points->addWidget(new QLabel(translated(catalog_,label),fields),row,0);event=dropdown(fields,events,initial,0,false);event->setFixedWidth(ui_pixels(this,200));event->setObjectName(row==0?"custom.start_event":"custom.end_event");points->addWidget(event,row,1);time=new NumericEntry(fields,{{"type","float"},{"default",0.},{"min",0.}},catalog_);static_cast<NumericEntry*>(time)->preserve_precision=true;time->setText("0");time->setObjectName(row==0?"custom.start_time":"custom.end_time");time->setProperty("numeric_control",true);time->setProperty("numeric_characters",8);time->setFixedWidth(ui_numeric_width(time));auto timePolicy=time->sizePolicy();timePolicy.setRetainSizeWhenHidden(true);time->setSizePolicy(timePolicy);points->setColumnMinimumWidth(2,time->width());points->addWidget(time,row,2);auto* unit=new QLabel("s",fields);unit->setObjectName(time->objectName()+".unit");auto unitPolicy=unit->sizePolicy();unitPolicy.setRetainSizeWhenHidden(true);unit->setSizePolicy(unitPolicy);points->addWidget(unit,row,3);auto apply=[=](){interval_time_visibility(time,event);};connect(event,&QComboBox::currentIndexChanged,this,apply);apply();};point(0,"#LOC_Common_Start",start_time_,start_event_,"simulation_start");point(1,"#LOC_Output_Custom_IntervalEnd",end_time_,end_event_,"simulation_end");points->setColumnStretch(1,0);points->setColumnStretch(2,0);points->setColumnStretch(4,1);interval_->setObjectName("custom.limit_interval");iv->addWidget(fields);sideLayout->addWidget(interval);sideLayout->addStretch();auto apply=[=](){fields->setVisible(interval_->isChecked());};connect(interval_,&QToolButton::toggled,this,apply);
    if(spec_.contains("interval")&&spec_["interval"].is_object())for(auto name:{"start","end"}){auto value=spec_["interval"].at(name);bool begin=std::string(name)=="start";auto* time=begin?start_time_:end_time_;auto* event=begin?start_event_:end_event_;if(value.at("kind")=="time"){event->setCurrentIndex(event->findData("time"));time->setText(numeric_text(value.at("value")));}else event->setCurrentIndex(event->findData(QString::fromStdString(value.at("value"))));}
rebuild_rows();ui_spacing(contents_);fields->show();side->setFixedWidth(std::max(ui_pixels(this,500),side->minimumSizeHint().width()));apply();
}
void CustomEditor::update_csv_count(){if(!csv_count_)return;int chosen=0;for(auto [column,toggle]:csv_buttons_)chosen+=toggle->isEnabled()&&toggle->property("selected").toBool();csv_count_->setText(translated(catalog_,"#LOC_Output_Custom_SelectedCount").replace("<<1>>",QString::number(chosen)).replace("<<2>>",QString::number(csv_buttons_.size())));}
QList<QPair<QString,QString>> CustomEditor::quantities(const std::string& scope,bool events)const {
    auto key=QString::fromStdString(scope)+(events?"/events":"");auto cached=quantity_choices_.constFind(key);if(cached!=quantity_choices_.cend())return cached.value();
    auto choices=quantity_choices(meta_,catalog_,scope,events);quantity_choices_.insert(key,choices);return choices;
}
void CustomEditor::rebuild_rows(){if(!rows_||spec_["format"]!="png")return;WidgetUpdateGuard updates(rows_);for(auto* entry:rows_->findChildren<QLineEdit*>())entry->blockSignals(true);rows_->setRowCount(0);rows_->setRowCount(int(spec_["series"].size()));int row=0;for(auto& series:spec_["series"]){int index=row++;rows_->setItem(index,0,new QTableWidgetItem("≡"));auto scope=scope_value(series);auto code=QString::fromStdString(series.at("column"));auto* quantity=searchable(rows_,quantities(scope),code);quantity->setObjectName(QString("custom.y.quantity.%1").arg(index));choice_categories(quantity,quantity_categories(meta_,catalog_),translated(catalog_,"#LOC_Output_Custom_Search"));quantity_tooltips(quantity,meta_,catalog_);if(quantity->findData(code)<0){quantity->setCurrentIndex(-1);for(const auto& entry:quantities(""))if(entry.second==code)quantity->setEditText(entry.first);quantity->setStyleSheet("QComboBox {border:1px solid #bb4040;}");}auto* trajectory=dropdown(rows_,scopes(catalog_),QString::fromStdString(scope),0,false);trajectory->setObjectName(QString("custom.y.scope.%1").arg(index));auto* remove=remove_button(rows_,catalog_);remove->setObjectName(QString("custom.y.remove.%1").arg(index));auto* item=new QWidget(rows_);auto* itemLayout=new QVBoxLayout(item);itemLayout->setContentsMargins(4,4,4,4);itemLayout->setSpacing(6);itemLayout->addWidget(quantity);auto* legendRow=new QHBoxLayout;legendRow->setContentsMargins(0,0,0,0);legendRow->setSpacing(8);legendRow->addWidget(new QLabel(translated(catalog_,"#LOC_Output_Custom_LegendLabel"),item));auto* label=new QLineEdit(custom_series_label(meta_,series),item);label->setObjectName(QString("custom.y.legend.%1").arg(index));legendRow->addWidget(label,1);itemLayout->addLayout(legendRow);rows_->setCellWidget(index,1,item);rows_->setCellWidget(index,2,centered_cell(trajectory,Qt::AlignVCenter));connect(label,&QLineEdit::textEdited,this,[this,index](const QString& value){spec_["series"][index]["legend"]=value.toStdString();});connect(label,&QLineEdit::editingFinished,this,[this,index,label](){if(label->text().trimmed().isEmpty()){spec_["series"][index].erase("legend");label->setText(custom_series_label(meta_,spec_["series"][index]));}});rows_->setCellWidget(index,3,centered_cell(remove));rows_->setRowHeight(index,2*ui_control_height(this)+ui_pixels(this,14));
        connect(quantity,&QComboBox::currentIndexChanged,this,[this,index,quantity,label](){if(quantity->currentIndex()<0)return;quantity->setStyleSheet({});spec_["series"][index]["column"]=quantity->currentData().toString().toStdString();if(spec_["series"][index].value("legend",std::string{}).empty())label->setText(custom_series_label(meta_,spec_["series"][index]));update_axes();});connect(trajectory,&QComboBox::currentIndexChanged,this,[this,index,trajectory](){spec_["series"][index]["scope"]=trajectory->currentData().toString().toStdString();QTimer::singleShot(0,this,[this](){rebuild_rows();});});connect(remove,&QToolButton::clicked,this,[this,index](){spec_["series"].erase(spec_["series"].begin()+index);QTimer::singleShot(0,this,[this](){rebuild_rows();});});
    }update_axes();ui_spacing(rows_);}
void CustomEditor::update_axes(){std::vector<QString> units;QString left_label,right_label;std::set<std::string> left_columns,right_columns;for(auto& row:spec_["series"]){auto u=output_unit(row.at("column"));auto it=std::find(units.begin(),units.end(),u);if(it==units.end()){units.push_back(u);it=units.end()-1;}int side=int(it-units.begin());(side==0?left_columns:right_columns).insert(row.at("column").get<std::string>());QString label=QString::fromStdString(row.at("column"));for(const auto& choice:quantities(scope_value(row)))if(choice.second==label){label=choice.first;break;}if(side==0&&left_label.isEmpty())left_label=label;if(side==1&&right_label.isEmpty())right_label=label;}
    auto chosen=x_->currentData().toString();if(chosen.isEmpty())chosen=QString::fromStdString(spec_.value("x",std::string("time[s]")));QList<QPair<QString,QString>> common;for(const auto& choice:quantities("")){bool allowed=true;for(const auto& row:spec_["series"]){const auto& columns=meta_.at("scope_columns").at(scope_value(row));allowed&=std::find(columns.begin(),columns.end(),choice.second.toStdString())!=columns.end();}if(allowed)common.push_back(choice);}QStringList codes;for(const auto& choice:common)codes<<choice.second;if(x_->property("common_columns").toStringList()!=codes){QSignalBlocker block(x_);x_->setProperty("common_columns",codes);x_->clear();for(const auto& choice:common)x_->addItem(choice.first,choice.second);x_->setCurrentIndex(x_->findData(chosen));quantity_tooltips(x_,meta_,catalog_);if(x_->currentIndex()<0){for(const auto& choice:quantities(""))if(choice.second==chosen)x_->setEditText(choice.first);x_->setStyleSheet("QComboBox {border:1px solid #bb4040;}");}else x_->setStyleSheet({});}
    auto scope=spec_["series"].empty()?std::string("hard"):scope_value(spec_["series"][0]);QList<QPair<QString,QString>> events={{translated(catalog_,"#LOC_Common_Time_Label"),"time"}};for(const auto& event:meta_.at("plot_events").at(scope)){bool allowed=true;for(const auto& row:spec_["series"]){bool found=false;for(const auto& other:meta_.at("plot_events").at(scope_value(row)))found|=other[0]==event[0];allowed&=found;}if(allowed)events.push_back({translated(catalog_,event[1]),QString::fromStdString(event[0])});}for(auto* combo:{start_event_,end_event_}){auto selectedEvent=combo->currentData().toString();QSignalBlocker block(combo);combo->clear();for(const auto& event:events)combo->addItem(event.first,event.second);int index=combo->findData(selectedEvent);combo->setCurrentIndex(index>=0?index:combo->findData(combo==start_event_?"simulation_start":"simulation_end"));}interval_time_visibility(start_time_,start_event_);interval_time_visibility(end_time_,end_event_);
    if(x_auto_){QString label=chosen;for(const auto& choice:quantities(""))if(choice.second==chosen){label=choice.first;break;}x_label_->setText(label);}if(left_columns.size()>1)left_label="["+units[0]+"]";if(right_columns.size()>1&&units.size()>1)right_label="["+units[1]+"]";warning_->setText(units.size()>2?translated(catalog_,"#LOC_Output_Custom_TooManyUnits"):"");right_->setEnabled(units.size()==2);if(left_auto_)left_->setText(left_label);if(right_auto_)right_->setText(right_label);
    if(range_units_[0]){range_units_[0]->setText(output_unit(chosen.toStdString()));range_units_[1]->setText(units.empty()?QString{}:units[0]);range_units_[2]->setText(units.size()==2?units[1]:QString{});bool right=units.size()==2;for(auto* entry:ranges_[2])entry->setEnabled(right);for(auto* label:{axis_names_[2],range_units_[2]}){label->setEnabled(right);if(label->property("muted").toBool()!=!right){label->setProperty("muted",!right);label->style()->unpolish(label);label->style()->polish(label);}}}
}
// Blank bounds are omitted; text that is not a number is kept so the draft and Undo/Redo show it, and save rejects it.
Json CustomEditor::axis_ranges()const{Json result=Json::object();const char* names[]={"x","left","right"};for(int axis=0;axis<3;++axis)for(int bound=0;bound<2;++bound){auto* entry=ranges_[axis][bound];if(!entry)continue;auto raw=entry->text().trimmed();if(raw.isEmpty())continue;bool ok;double value=raw.toDouble(&ok);result[names[axis]][bound?"max":"min"]=ok&&std::isfinite(value)?Json(value):Json(raw.toStdString());}return result;}
void CustomEditor::apply_csv_scope(){auto scope=csv_scope_->currentData().toString().toStdString();const auto& allowed=meta_["scope_columns"][scope];for(auto [column,button]:csv_buttons_){bool active=column=="Events"||std::find(allowed.begin(),allowed.end(),column)!=allowed.end();QSignalBlocker blocked(button);button->setEnabled(active);button->setChecked(active&&button->property("selected").toBool());}}
void CustomEditor::save(){try{
    capture_draft();spec_["name"]=name_->text().trimmed().toStdString();custom_output_filename(spec_);spec_.erase("filename");spec_.erase("y");if(!spec_.contains("enabled"))spec_["enabled"]=true;auto fmt=spec_["format"].get<std::string>();
    if(fmt=="txt"){validate_text_editor(meta_,text_->toPlainText());}
    else if(fmt=="csv"){spec_["columns"]=Json::array();for(auto [column,button]:csv_buttons_)if(button->isEnabled()&&button->isChecked())spec_["columns"].push_back(column);if(spec_["columns"].empty())throw std::invalid_argument("Select CSV columns");}
    else {if(spec_["series"].empty())throw std::invalid_argument("#LOC_Output_Custom_InvalidPlot");for(auto& series:spec_["series"]){series.erase("axis");const auto& allowed=meta_.at("scope_columns").at(scope_value(series));if(std::find(allowed.begin(),allowed.end(),series.at("column"))==allowed.end())throw std::invalid_argument("#LOC_Output_Custom_InvalidPlot");}std::set<QString> units;std::set<std::pair<std::string,std::string>> seen;for(const auto& row:spec_["series"]){units.insert(output_unit(row.at("column")));if(!seen.insert({scope_value(row),row.at("column").get<std::string>()}).second)throw std::invalid_argument("Duplicate Y series");}if(units.size()>2)throw std::invalid_argument("Y series require at most two units");auto* model=qobject_cast<QStandardItemModel*>(x_->model());if(!model||x_->currentIndex()<0||!model->item(x_->currentIndex())->isEnabled())throw std::invalid_argument("X quantity is unavailable for selected trajectories");
        // A disabled right axis (one Y unit) drops its range; every kept bound must be a number and min < max.
        auto ranges=axis_ranges();if(!right_->isEnabled())ranges.erase("right");for(auto& [name,range]:ranges.items()){for(auto& [bound,value]:range.items())if(!value.is_number())throw std::invalid_argument("#LOC_Input_InvalidNumber");if(range.contains("min")&&range.contains("max")&&range["min"].get<double>()>=range["max"].get<double>())throw std::invalid_argument("#LOC_Output_Custom_InvalidAxisRange");}if(ranges.empty())spec_.erase("axis_ranges");else spec_["axis_ranges"]=ranges;
        if(auto interval=spec_.value("interval",Json());interval.is_object()){
            for(const char* name:{"start","end"}){const auto& point=interval.at(name);if(point.at("kind")=="event"){if(point.at("value")=="")throw std::invalid_argument("Interval event is unavailable for selected trajectories");}else if(!point.at("value").is_number()||point.at("value")<0)throw std::invalid_argument("Invalid interval time");}
            const auto &start=interval.at("start"),&end=interval.at("end");if(start.at("kind")=="time"&&end.at("kind")=="time"&&start.at("value")>=end.at("value"))throw std::invalid_argument("Interval start must precede end");}
    }error_->setProperty("save_error",false);accept();
}catch(const std::exception& error){auto message=translated(catalog_,error.what());if(message==QString::fromUtf8(error.what()))message=spec_["format"]=="txt"?expression_error(catalog_,message):translated(catalog_,spec_["format"]=="png"?"#LOC_Output_Custom_InvalidPlot":"#LOC_Output_Custom_InvalidSettings");error_->setProperty("save_error",true);error_->setStyleSheet("color:#bb4040");error_->setText(message);}}
namespace {
QString template_unit(const Json& meta,const std::string& id){
    // Input units come from settings_schema.json, the single source of field units.
    if(id.rfind("input.",0)==0){const auto& fields=resource_json("settings_schema.json").at("fields");auto key=id.substr(6);if(fields.contains(key)&&fields.at(key).contains("unit")&&fields.at(key).at("unit").is_string())return QString::fromStdString(fields.at(key).at("unit").get<std::string>());return {};}
    if(meta.at("template_ui").contains("units")&&meta["template_ui"]["units"].contains(id)&&meta["template_ui"]["units"][id].is_string())return QString::fromStdString(meta["template_ui"]["units"][id]);const auto& field=meta.at("templates").at(id);if(!field.contains("column")||!field["column"].is_string())return {};return output_unit(field.at("column").get<std::string>());}
const TextFunction* expression_function(const QString& name){for(const auto& function:text_functions())if(name==function.name)return &function;return nullptr;}
QString argument_name(const TextFunction& function,int index,const Json& catalog){if(index<int(function.arguments.size()))return translated(catalog,function.arguments[index]);return translated(catalog,"#LOC_Output_Custom_Argument_Number")+(function.maximum>1?QString::number(index+1):QString{});}
QString function_tooltip(const TextFunction& function,const Json& catalog){
    const QString name=function.name;const bool series=name=="min"||name=="max";auto text=[&](const char* key){return translated(catalog,key).toHtmlEscaped();};QStringList args;
    if(series)args<<text("#LOC_Output_Custom_Expression_Series");else for(int i=0;i<function.minimum;++i)args<<argument_name(function,i,catalog).toHtmlEscaped();if(!series&&function.maximum>function.minimum)args<<"…";
    auto result=name+"["+args.join(name=="if"?" &lt; ":", ")+"]";
    if(name=="if"){QStringList operators;for(const auto& op:text_comparison_operators())operators<<QString::fromStdString(op).toHtmlEscaped();return result+"<br>"+operators.join("　");}
    if(series)result+="<br>"+name+"["+args[0]+", "+text("#LOC_Output_Custom_Insert_Start")+", "+text("#LOC_Output_Custom_Insert_End")+"]";return result;
}
bool expression_event(const Json& meta,const QString& id){return meta.at("scoped_events").contains(id.toLower().toStdString())||meta.at("events").contains(id.toUpper().toStdString());}
QString expression_error(const Json& catalog,const QString& error){
    const char* key="#LOC_Output_Custom_Expression_Invalid";
    if(error.contains("Missing ']'"))key="#LOC_Output_Custom_Expression_MissingBracket";
    else if(error.contains("numeric",Qt::CaseInsensitive)||error.contains("Unary signs")||error.contains("abs argument"))key="#LOC_Output_Custom_Expression_NumericRequired";
    else if(error.contains("Unknown template field"))key="#LOC_Output_Custom_Expression_Unknown";
    else if(error.contains("argument count")||error.contains("needs a value")||error.contains("Invalid template syntax"))key="#LOC_Output_Custom_Expression_Incomplete";
    else if(error.contains("digits"))key="#LOC_Output_Custom_Expression_DigitsError";
    else if(error.contains("comparison"))key="#LOC_Output_Custom_Expression_ComparisonError";
    else if(error.contains("domain")||error.contains("power")||error.contains("undefined")||error.contains("division by zero")||error.contains("non-finite"))key="#LOC_Output_Custom_Expression_DomainError";
    return translated(catalog,key);
}
QString field_caption(const Json& meta,const Json& catalog,const QString& id){
    auto code=id.toStdString();if(meta.at("templates").contains(code)){const auto& item=meta.at("templates").at(code);auto unit=template_unit(meta,code);return translated(catalog,item.at("label_key"))+(unit.isEmpty()?QString{}:" ["+unit+"]");}
    if(meta.at("scoped_events").contains(code)){auto dot=id.indexOf('.');auto scope=id.left(dot).toStdString();for(const auto& event:meta.at("plot_events").at(scope))if(id.mid(dot+1)==QString::fromStdString(event[0]))return translated(catalog,event[1])+" [s]";}
    if(meta.at("events").contains(id.toUpper().toStdString()))return translated(catalog,"#LOC_Output_Custom_Event_"+id.toUpper().toStdString())+" [s]";
    return id;
}
// The <<...>> around the position; begin<0: none.
TemplateSpan active_expression(const QString& text,int position){
    int open=text.lastIndexOf("<<",std::max(0,position-1));if(open<0||open<text.lastIndexOf(">>",std::max(0,position-1)))return {-1,-1};int end=text.indexOf(">>",open+2);if(position<open+2)return {-1,-1};return {open+2,end<0?int(text.size()):end};
}
enum class TextExpected {Any,Number,Integer,Time,Event,Series,Quantity,Operator,None};
struct TextContext {TemplateSpan bounds{-1,-1};TemplateInspection info;QString text;};
TextContext text_context(const Json& meta,const QString& text,int position){
    TextContext result;result.text=text;result.bounds=active_expression(text,position);if(result.bounds.begin<0)return result;
    result.info=inspect_template_expression(meta,text.mid(result.bounds.begin,result.bounds.end-result.bounds.begin));
    for(auto& node:result.info.elements){node.begin+=result.bounds.begin;node.end+=result.bounds.begin;if(node.open>=0)node.open+=result.bounds.begin;if(!node.comparison.isEmpty()){node.comparison_operator.begin+=result.bounds.begin;node.comparison_operator.end+=result.bounds.begin;}for(auto& arg:node.arguments){arg.begin+=result.bounds.begin;arg.end+=result.bounds.begin;}}return result;
}
int containing_call(const TextContext& context,int position){int selected=-1;for(int i=0;i<int(context.info.elements.size());++i){const auto& node=context.info.elements[i];if(node.open>=0&&position>=node.begin&&position<node.end&&(selected<0||node.begin>=context.info.elements[selected].begin))selected=i;}return selected;}
int argument_at(const TemplateElement& node,int position){for(int i=0;i<int(node.arguments.size());++i)if(position<=node.arguments[i].end)return i;return std::max(0,int(node.arguments.size())-1);}
bool series_field(const Json& meta,const QString& id){auto key=id.toLower().toStdString();return meta.at("templates").contains(key)&&meta.at("templates").at(key).at("kind")=="series";}
QString inside_abs(QString source){source=source.trimmed();while(source.startsWith("abs[",Qt::CaseInsensitive)&&source.endsWith(']'))source=source.mid(4,source.size()-5).trimmed();return source;}
bool series_source(const Json& meta,const QString& source){return series_field(meta,inside_abs(source));}
bool series_extremum(const Json& meta,const TemplateElement& node,const QString& text){if((node.name!="min"&&node.name!="max")||node.arguments.empty())return false;auto arg=node.arguments.front();auto source=inside_abs(text.mid(arg.begin,arg.end-arg.begin));return source.isEmpty()||source=="?"||series_field(meta,source);}
TextExpected argument_type(const Json& meta,const TextContext& context,int index,int argument){
    if(index<0)return TextExpected::Any;const auto& node=context.info.elements[index];
    if(series_field(meta,node.name))return TextExpected::Time;
    if(node.name=="time")return TextExpected::Event;
    if(series_extremum(meta,node,context.text))return argument==0?TextExpected::Series:TextExpected::Time;
    if((node.name=="fixed"||node.name=="round")&&argument==1)return TextExpected::Integer;
    if(node.name=="abs")for(int i=index-1;i>=0;--i){const auto& parent=context.info.elements[i];for(int a=0;a<int(parent.arguments.size());++a)if(parent.arguments[a].begin<=node.begin&&node.end<=parent.arguments[a].end)return argument_type(meta,context,i,a)==TextExpected::Series?TextExpected::Series:TextExpected::Number;}
    return TextExpected::Number;
}
TextExpected span_type(const Json& meta,const TextContext& context,TemplateSpan span,const QString& text){
    if(context.bounds.begin<0)return TextExpected::Any;
    if(span.begin<context.bounds.begin||span.end>context.bounds.end)return TextExpected::None;
    for(const auto& node:context.info.elements)if(!node.comparison.isEmpty()&&span.begin>=node.comparison_operator.begin&&span.end<=node.comparison_operator.end&&span.begin<node.comparison_operator.end)return span.begin==node.comparison_operator.begin&&span.end==node.comparison_operator.end?TextExpected::Operator:TextExpected::None;
    int parent=-1,argument=-1;
    for(int i=0;i<int(context.info.elements.size());++i){const auto& node=context.info.elements[i];for(int a=0;a<int(node.arguments.size());++a){const auto& arg=node.arguments[a];if(arg.begin<=span.begin&&span.end<=arg.end&&(parent<0||node.begin>context.info.elements[parent].begin)){parent=i;argument=a;}}}
    if(parent>=0)return argument_type(meta,context,parent,argument);
    auto before=text.mid(context.bounds.begin,span.begin-context.bounds.begin).trimmed(),after=text.mid(span.end,context.bounds.end-span.end).trimmed();
    return before.isEmpty()&&after.isEmpty()?TextExpected::Any:TextExpected::Number;
}
TextExpected selection_type(const Json& meta,const TextContext& context,TemplateSpan span,const QString& text){
    auto type=span_type(meta,context,span,text);if(type==TextExpected::None)return type;QString replacement=type==TextExpected::Event?"simulation_start":type==TextExpected::Series||type==TextExpected::Quantity?"hard.alpha":type==TextExpected::Operator?"<":"(0)";if(context.bounds.begin<0)replacement="<<0>>";auto candidate=text;candidate.replace(span.begin,span.end-span.begin,replacement);try{validate_template(meta,candidate);}catch(const std::exception&){return TextExpected::None;}return type;
}
QString function_scaffold(const TextFunction& function,TextExpected expected=TextExpected::Any){QString name=function.name;if(name=="if")return "if[0<0]";bool series=name=="min"||name=="max";QStringList args;int count=series?1:function.minimum;for(int i=0;i<count;++i)args<<(series||name=="time"||(name=="abs"&&expected==TextExpected::Series)?"?":"0");return name+'['+args.join(',')+']';}
struct TextChoices {QList<QPair<QString,QString>> rows;QMap<QString,QStringList> categories;QMap<QString,QString> tooltips;};
class TextLibrary {
    const Json& catalog_;struct Field {QString id,label,kind,unit;QStringList category;};std::vector<Field> fields_;mutable std::map<std::pair<TextExpected,bool>,TextChoices> cache_;
public:
    TextLibrary(const Json& meta,const Json& catalog):catalog_(catalog){auto groups=quantity_categories(meta,catalog);const auto& fields=resource_json("settings_schema.json").at("fields");for(auto it=meta.at("templates").begin();it!=meta.at("templates").end();++it){const auto& item=it.value();auto kind=QString::fromStdString(item.at("kind"));QStringList category;
        if(kind=="series"){auto scope=item.at("scope").get<std::string>();const auto& columns=meta.at("scope_columns").at(scope);if(item.at("column")=="time[s]"||std::find(columns.begin(),columns.end(),item.at("column"))==columns.end())continue;category<<translated(catalog,"#LOC_Output_Custom_Scope_"+scope);category+=groups.value(QString::fromStdString(item.at("column")));}
        else if(it.key().rfind("input.",0)==0){auto key=it.key().substr(6);if(!fields.contains(key))continue;const auto& field=fields.at(key);const auto& scopes=field.at("state_scope");if(std::find(scopes.begin(),scopes.end(),"single")==scopes.end())continue;category<<translated(catalog,"#LOC_Output_Custom_Insert_InputInformation");auto page=field.value("page",std::string{});if(meta.at("pages").contains(page))category<<translated(catalog,meta.at("pages").at(page).at("title_key"));auto section=field.value("section_key",std::string{});if(!section.empty()&&page!="structure"){auto title=translated(catalog,section);if(category.back()!=title)category<<title;}}
        else category<<translated(catalog,"#LOC_Output_Custom_Insert_RunInformation");auto id=QString::fromStdString(it.key());fields_.push_back({id,field_caption(meta,catalog,id),kind,template_unit(meta,it.key()),category});}
        for(const auto& code:meta.at("text_events")){auto id=QString::fromStdString(code.get<std::string>()).toLower();fields_.push_back({id,field_caption(meta,catalog,id),"event","s",{translated(catalog,"#LOC_Output_Custom_PointEvent")}});}
    }
    TextChoices choices(TextExpected expected,bool literals=true)const{
        auto key=std::make_pair(expected,literals);if(auto found=cache_.find(key);found!=cache_.end())return found->second;
        TextChoices result;if(expected==TextExpected::None)return result;auto add=[&](const QString& label,const QString& value,const QStringList& category){result.rows.push_back({label,value});result.categories[value]=category;};
        if(expected==TextExpected::Operator){for(const auto& op:text_comparison_operators()){auto code=QString::fromStdString(op);add(code,code,{});result.tooltips[code]=code;}return result;}
        if(literals&&(expected==TextExpected::Time)){add(translated(catalog_,"#LOC_Common_Time_Label"),"@number",{});result.tooltips["@number"]="0";}
        if(literals&&(expected==TextExpected::Number||expected==TextExpected::Integer)){add(translated(catalog_,"#LOC_Output_Custom_Argument_Number"),"@number",{});result.tooltips["@number"]="0";}
        for(const auto& field:fields_){QString value=field.id;if(expected==TextExpected::Quantity||expected==TextExpected::Series){if(field.kind!="series")continue;}
            else if(expected==TextExpected::Event){if(field.kind!="event")continue;}
            else if(expected==TextExpected::Integer)continue;
            // In a time slot an event name or an extremum stands for its time; X[T] samples X at T.
            else if(expected==TextExpected::Time){if(field.kind!="event")continue;}
            else if(field.kind=="series")value+="[?]";
            else if(field.kind=="event")continue;
            else if(expected!=TextExpected::Any&&(field.kind=="boolean"||field.kind=="text"))continue;
            add(field.label,value,field.category);result.tooltips[value]=field.kind=="series"&&expected!=TextExpected::Series&&expected!=TextExpected::Quantity?field.id+"["+translated(catalog_,"#LOC_Common_Time_Label")+"]":value;
        }
        if(expected!=TextExpected::Quantity&&expected!=TextExpected::Integer)for(const auto& function:text_functions()){QString name=function.name;if((name=="fixed"||name=="if")&&expected!=TextExpected::Any)continue;
            if(expected==TextExpected::Series&&name!="abs")continue;if(expected==TextExpected::Event&&name!="min"&&name!="max")continue;
            bool timeSlot=expected==TextExpected::Time||expected==TextExpected::Event;
            // A time slot offers only the extremum times, listed directly under Functions.
            if(timeSlot){if(name!="min"&&name!="max")continue;auto value=name+"[?]";add(translated(catalog_,function.label_key),value,{translated(catalog_,"#LOC_Common_Functions_Label")});result.tooltips[value]=function_tooltip(function,catalog_);continue;}
            // min/max always mean an extremum of one series in the insertion UI.
            if(expected==TextExpected::Series&&(name=="min"||name=="max"))continue;
            QString category=translated(catalog_,name=="if"?"#LOC_Common_Comparison_Label":name.endsWith("_deg")?"#LOC_Output_Custom_Expression_Degrees":name.endsWith("_rad")?"#LOC_Output_Custom_Expression_Radians":name=="round"||name=="floor"||name=="ceil"||name=="trunc"||name=="fixed"?"#LOC_Output_Custom_Expression_Rounding":"#LOC_Output_Custom_Expression_Arithmetic");
            auto value=function_scaffold(function,expected);
            // A series slot offers only abs, so it sits directly under Functions.
            QStringList path{translated(catalog_,"#LOC_Common_Functions_Label")};if(expected!=TextExpected::Series)path<<category;
            add(translated(catalog_,function.label_key),value,path);
            result.tooltips[value]=function_tooltip(function,catalog_);
            // max and min also take values: these two rows insert that form.
            if(name=="if")for(auto [insert,label]:{std::pair{"max[0,0]","#LOC_Output_Custom_Function_MaxValue"},{"min[0,0]","#LOC_Output_Custom_Function_MinValue"}})add(translated(catalog_,label),insert,path);
        }const auto functions=translated(catalog_,"#LOC_Common_Functions_Label");std::stable_partition(result.rows.begin(),result.rows.end(),[&](const auto& row){const auto path=result.categories.value(row.second);return !path.isEmpty()&&path.front()==functions;});cache_[key]=result;return result;
    }
};
class ExpressionColors:public QSyntaxHighlighter {
    const Json& meta_;QColor function_,field_,delimiter_;
public:
    ExpressionColors(QPlainTextEdit* editor,const Json& meta):QSyntaxHighlighter(editor->document()),meta_(meta){bool dark=editor->palette().color(QPalette::Base).lightness()<128;function_=dark?QColor("#83c5f4"):QColor("#005a91");field_=dark?QColor("#a4d7bb"):QColor("#206344");delimiter_=dark?QColor("#cccccc"):QColor("#555555");}
    void highlightBlock(const QString& text)override{
        bool in=previousBlockState()==1;int start=in?0:-1;std::vector<TemplateSpan> spans;
        for(int i=0;i<text.size();++i){if(!in&&text.mid(i,2)=="<<"){setFormat(i,2,delimiter_);start=i+2;in=true;++i;}else if(in&&text.mid(i,2)==">>"){spans.push_back({start,i});setFormat(i,2,delimiter_);in=false;start=-1;++i;}}
        if(in)spans.push_back({start,int(text.size())});setCurrentBlockState(in?1:0);
        static const QRegularExpression names("[A-Za-z_][A-Za-z_0-9.]*");
        for(const auto& span:spans){auto matches=names.globalMatch(text.mid(span.begin,span.end-span.begin));while(matches.hasNext()){auto match=matches.next();auto name=match.captured().toLower();if(expression_function(name))setFormat(span.begin+int(match.capturedStart()),int(match.capturedLength()),function_);else if(meta_.at("templates").contains(name.toStdString())||expression_event(meta_,name))setFormat(span.begin+int(match.capturedStart()),int(match.capturedLength()),field_);}}
    }
};
// One invalid <<...>> in the template body: the marked character range and its message.
struct TemplateProblem {TemplateSpan span;QString message;};
std::vector<TemplateProblem> template_problems(const Json& meta,const Json& catalog,const QString& text);
class ExpressionAssistance:public QObject {
    QPlainTextEdit* editor_;const Json& meta_;const Json& catalog_;QTimer timer_;QFrame* popup_;QListWidget* list_;
    const TextLibrary& library_;std::function<void(TemplateSpan,const QString&)> insert_;int wordBegin_=0,wordEnd_=0;std::vector<TemplateProblem> problems_;
    // Lists every invalid expression below the editor as "line, column: message" links that move the cursor.
    void showProblems(){
        auto* label=editor_->parentWidget()?editor_->parentWidget()->findChild<QLabel*>("custom.template.problems"):nullptr;if(!label)return;
        if(problems_.empty()){label->clear();label->hide();return;}
        QStringList rows;const int shown=3;for(int i=0;i<int(problems_.size())&&i<shown;++i){const auto& problem=problems_[size_t(i)];auto block=editor_->document()->findBlock(problem.span.begin);
            auto row=translated(catalog_,"#LOC_Output_Custom_Expression_Problem").replace("<<1>>",QString::number(block.blockNumber()+1)).replace("<<2>>",QString::number(problem.span.begin-block.position()+1));row.replace("<<3>>",problem.message);
            rows<<"<a style=\"color:#bb4040\" href=\""+QString::number(problem.span.begin)+"\">"+row.toHtmlEscaped()+"</a>";}
        if(int(problems_.size())>shown)rows<<translated(catalog_,"#LOC_Output_Custom_Expression_MoreProblems").replace("<<1>>",QString::number(problems_.size()-shown)).toHtmlEscaped();
        label->setText(rows.join("<br>"));label->show();
    }
    void positionPopup(){
        auto point=editor_->viewport()->mapToGlobal(editor_->cursorRect().bottomLeft()+QPoint(0,4));auto* screen=QGuiApplication::screenAt(point);if(!screen)screen=QGuiApplication::primaryScreen();auto area=screen->availableGeometry();int height=std::min({ui_pixels(editor_,250),int(list_->count())*ui_pixels(editor_,30)+4,area.bottom()-point.y()-4});if(height<ui_pixels(editor_,28)){popup_->hide();return;}int width=std::min(ui_pixels(editor_,620),area.width()-12);point.setX(std::clamp(point.x(),area.left()+4,area.right()-width-4));popup_->resize(width,height);popup_->move(point);popup_->show();
    }
    void complete(bool explicitRequest=false){
        auto text=editor_->toPlainText();int position=editor_->textCursor().position();auto bounds=active_expression(text,position);if(bounds.begin<0||!editor_->hasFocus()){popup_->hide();return;}
        wordBegin_=position;while(wordBegin_>bounds.begin&&(text[wordBegin_-1].isLetterOrNumber()||text[wordBegin_-1]=='_'||text[wordBegin_-1]=='.'))--wordBegin_;wordEnd_=position;while(wordEnd_<bounds.end&&(text[wordEnd_].isLetterOrNumber()||text[wordEnd_]=='_'||text[wordEnd_]=='.'))++wordEnd_;
        auto cursor=editor_->textCursor();if(cursor.hasSelection()){wordBegin_=cursor.selectionStart();wordEnd_=cursor.selectionEnd();}
        auto prefix=cursor.hasSelection()?QString{}:text.mid(wordBegin_,position-wordBegin_);if(prefix.isEmpty()&&!explicitRequest&&!(position>=2&&text.mid(position-2,2)=="<<")){popup_->hide();return;}
        auto context=text_context(meta_,text,position);
        const TemplateElement* existing=nullptr;for(const auto& node:context.info.elements)if(node.begin==wordBegin_&&node.open==wordEnd_)existing=&node;
        auto expected=cursor.hasSelection()&&!existing?selection_type(meta_,context,{wordBegin_,wordEnd_},text):span_type(meta_,context,existing?TemplateSpan{existing->begin,existing->end}:TemplateSpan{wordBegin_,wordEnd_},text);
        list_->clear();auto candidates=library_.choices(expected,false);QSet<QString> offered;
        for(const auto& entry:candidates.rows){if(!prefix.isEmpty()&&!entry.first.contains(prefix,Qt::CaseInsensitive)&&!entry.second.startsWith(prefix,Qt::CaseInsensitive))continue;
            QString inserted=entry.second;
            // Completing a call name must retain its existing arguments.
            if(existing){int bracket=inserted.indexOf('[');if(bracket<0)continue;auto name=inserted.left(bracket);
                if(name=="time"&&inserted!="time[?]")continue;
                if(auto* function=expression_function(name)){if((name=="if")!=(existing->name=="if"))continue;int count=int(existing->arguments.size());if(name=="min"||name=="max"){if((count!=1&&count!=3)||!series_source(meta_,text.mid(existing->arguments[0].begin,existing->arguments[0].end-existing->arguments[0].begin)))continue;}else if(count<function->minimum||count>function->maximum)continue;}
                else if(!series_field(meta_,name)||existing->arguments.size()!=1)continue;
                inserted=name;
            }
            if(offered.contains(inserted))continue;offered.insert(inserted);
            auto caption=entry.first;auto code=entry.second.section('[',0,0);if(const auto* function=expression_function(code);function&&entry.second==function_scaffold(*function,expected))caption=code+" ("+caption+")";auto* row=new QListWidgetItem(caption,list_);row->setData(Qt::UserRole,inserted);row->setToolTip(candidates.tooltips.value(entry.second));
        }
        if(list_->count()){list_->setCurrentRow(0);positionPopup();}else popup_->hide();
    }
    void accept(){auto* row=list_->currentItem();if(!row)return;auto value=row->data(Qt::UserRole).toString();popup_->hide();insert_({wordBegin_,wordEnd_},value);}
    void refresh(){
        auto text=editor_->toPlainText();int position=editor_->textCursor().position();auto bounds=active_expression(text,position);QList<QTextEdit::ExtraSelection> selections;
        // Every expression in the body is checked, not only the one at the cursor.
        problems_=template_problems(meta_,catalog_,text);
        for(const auto& problem:problems_){QTextEdit::ExtraSelection mark;mark.cursor=editor_->textCursor();mark.cursor.setPosition(problem.span.begin);mark.cursor.setPosition(problem.span.end,QTextCursor::KeepAnchor);mark.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);mark.format.setUnderlineColor(QColor("#bd4646"));selections<<mark;}
        showProblems();
        if(bounds.begin>=0){auto source=text.mid(bounds.begin,bounds.end-bounds.begin);int local=position-bounds.begin;
            // Matching delimiters are a visual aid, not a rewrite of the text.
            int at=local>0&&(source[local-1]==']'||source[local-1]==')')?local-1:local;
            if(at>=0&&at<source.size()){QChar c=source[at];bool opening=c=='['||c=='(';if(opening||c==']'||c==')'){int step=opening?1:-1,depth=0,match=-1;QChar partner=c=='['?']':c=='('?')':c==']'?'[':'(';for(int i=at;i>=0&&i<source.size();i+=step){if(source[i]==c)++depth;if(source[i]==partner&&--depth==0){match=i;break;}}if(match>=0)for(int i:{at,match}){QTextEdit::ExtraSelection mark;mark.cursor=editor_->textCursor();mark.cursor.setPosition(bounds.begin+i);mark.cursor.setPosition(bounds.begin+i+1,QTextCursor::KeepAnchor);mark.format.setFontWeight(QFont::Bold);mark.format.setBackground(editor_->palette().color(QPalette::AlternateBase));selections<<mark;}}}
        }
        editor_->setExtraSelections(selections);
    }
protected:
    bool eventFilter(QObject* watched,QEvent* event)override{
        if((watched==popup_||watched==list_->viewport())&&event->type()==QEvent::Leave)QTimer::singleShot(220,this,[this](){if(popup_->isVisible()&&!popup_->geometry().contains(QCursor::pos()))popup_->hide();});
        if(watched==editor_&&event->type()==QEvent::KeyPress){auto* key=static_cast<QKeyEvent*>(event);if(popup_->isVisible()){
            if(key->key()==Qt::Key_Tab||key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter){accept();return true;}if(key->key()==Qt::Key_Escape){popup_->hide();return true;}
            if(key->key()==Qt::Key_Up||key->key()==Qt::Key_Down){list_->setCurrentRow(std::clamp(list_->currentRow()+(key->key()==Qt::Key_Down?1:-1),0,list_->count()-1));return true;}
        }if(key->key()==Qt::Key_Space&&key->modifiers()==Qt::ControlModifier){complete(true);return true;}
            bool request=!key->text().isEmpty()&&(key->text()[0].isLetterOrNumber()||key->text()=="."||key->text()=="<"||key->text()=="_");if(request||popup_->isVisible())QTimer::singleShot(0,this,[this](){complete();});
        }
        if(watched==editor_&&(event->type()==QEvent::FocusOut||event->type()==QEvent::Hide))popup_->hide();
        if(watched==editor_->viewport()&&event->type()==QEvent::ToolTip){auto* help=static_cast<QHelpEvent*>(event);auto cursor=editor_->cursorForPosition(help->pos());QString text;auto area=editor_->cursorRect(cursor);
            for(const auto& problem:problems_)if(cursor.position()>=problem.span.begin&&cursor.position()<=problem.span.end){text=problem.message.toHtmlEscaped();break;}
            if(text.isEmpty()){auto source=editor_->toPlainText();auto bounds=active_expression(source,cursor.position());if(bounds.begin>=0){int first=cursor.position(),last=first;while(first>bounds.begin&&(source[first-1].isLetterOrNumber()||source[first-1]=='_'||source[first-1]=='.'))--first;while(last<bounds.end&&(source[last].isLetterOrNumber()||source[last]=='_'||source[last]=='.'))++last;auto name=source.mid(first,last-first).toLower();if(const auto* f=expression_function(name))text=function_tooltip(*f,catalog_);else if(meta_.at("templates").contains(name.toStdString())||expression_event(meta_,name))text=name.toHtmlEscaped();cursor.setPosition(first);area=editor_->cursorRect(cursor);cursor.setPosition(last);area=area.united(editor_->cursorRect(cursor));}}
            if(!text.isEmpty())QToolTip::showText(help->globalPos(),text,editor_->viewport(),area.adjusted(-2,0,2,0));else QToolTip::hideText();return true;
        }return QObject::eventFilter(watched,event);
    }
public:
    ExpressionAssistance(QPlainTextEdit* editor,const Json& meta,const Json& catalog,const TextLibrary& library,std::function<void(TemplateSpan,const QString&)> insert):QObject(editor),editor_(editor),meta_(meta),catalog_(catalog),library_(library),insert_(std::move(insert)){
        new ExpressionColors(editor,meta);popup_=new QFrame(editor,Qt::ToolTip);popup_->setObjectName("expression.completion");popup_->setFrameShape(QFrame::StyledPanel);popup_->setFocusPolicy(Qt::NoFocus);auto* layout=new QVBoxLayout(popup_);layout->setContentsMargins(1,1,1,1);list_=new QListWidget(popup_);list_->setObjectName("expression.completion.list");popup_->installEventFilter(this);list_->viewport()->installEventFilter(this);list_->setFocusPolicy(Qt::NoFocus);list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);layout->addWidget(list_);connect(list_,&QListWidget::itemClicked,this,[this](){accept();});
        timer_.setSingleShot(true);timer_.setInterval(140);connect(&timer_,&QTimer::timeout,this,[this](){refresh();});connect(editor,&QPlainTextEdit::textChanged,this,[this](){timer_.start();});connect(editor,&QPlainTextEdit::cursorPositionChanged,this,[this](){timer_.start();});connect(editor->verticalScrollBar(),&QScrollBar::valueChanged,this,[this](){popup_->hide();});connect(editor->horizontalScrollBar(),&QScrollBar::valueChanged,this,[this](){popup_->hide();});editor->installEventFilter(this);editor->viewport()->installEventFilter(this);refresh();
    }
    ~ExpressionAssistance()override{delete popup_;}
};

bool literal_number(const QString& source,double* value=nullptr){static const QRegularExpression number("^[+-]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+)(?:[eE][+-]?[0-9]+)?$");bool ok=false;double n=source.trimmed().toDouble(&ok);if(!ok||!std::isfinite(n)||!number.match(source.trimmed()).hasMatch())return false;if(value)*value=n;return true;}
void validate_text_editor(const Json& meta,const QString& text){
    validate_template(meta,text);int position=0;
    while((position=text.indexOf("<<",position))>=0){auto context=text_context(meta,text,position+2);for(const auto& node:context.info.elements){bool sample=series_field(meta,node.name);bool bounded=(node.name=="min"||node.name=="max")&&node.arguments.size()==3&&series_source(meta,text.mid(node.arguments[0].begin,node.arguments[0].end-node.arguments[0].begin));
            if(!sample&&!bounded)continue;double start=0,end=0;bool first=false,last=false;for(int i=sample?0:1;i<int(node.arguments.size());++i){auto arg=node.arguments[i];double n;if(literal_number(text.mid(arg.begin,arg.end-arg.begin),&n)){if(n<0)throw std::invalid_argument("#LOC_Output_Custom_Expression_TimeRange");if(i==1){start=n;first=true;}if(i==2){end=n;last=true;}}}if(first&&last&&start>end)throw std::invalid_argument("#LOC_Output_Custom_Expression_TimeRange");}
        position=context.bounds.end+2;
    }
}
std::vector<TemplateProblem> template_problems(const Json& meta,const Json& catalog,const QString& text){
    std::vector<TemplateProblem> problems;int position=0;
    while((position=text.indexOf("<<",position))>=0){
        int begin=position+2,end=text.indexOf(">>",begin),next=text.indexOf("<<",begin);
        // An opening << whose expression is interrupted by another << (or the end) is unclosed.
        if(end<0||(next>=0&&next<end)){problems.push_back({{position,position+2},translated(catalog,"#LOC_Output_Custom_Expression_Unclosed")});if(next<0)break;position=next;continue;}
        auto source=text.mid(begin,end-begin);auto info=inspect_template_expression(meta,source);QString error=info.error;TemplateSpan span{position,end+2};
        if(!error.isEmpty()){int index=begin+std::clamp(info.error_position,0,std::max(0,int(source.size())-1));span={index,std::min(index+1,end)};
            // A misspelled name is marked as a whole word rather than one character.
            auto word=[&](int i){return i>=begin&&i<end&&(text[i].isLetterOrNumber()||text[i]=='_'||text[i]=='.');};
            if(word(index)||word(index-1)){int first=word(index)?index:index-1,last=first;while(word(first-1))--first;while(word(last))++last;span={first,last};}
            if(span.end<=span.begin)span={position,end+2};}
        else try{validate_text_editor(meta,"<<"+source+">>");}catch(const std::exception& e){error=QString::fromUtf8(e.what());}
        if(!error.isEmpty())problems.push_back({span,error.startsWith("#LOC_")?translated(catalog,error.toStdString()):expression_error(catalog,error)});
        position=end+2;
    }
    return problems;
}

// The body is the only source of truth. These controls edit spans in that body;
// no second expression draft or lossy numeric conversion is involved.
class InlineTextEditor:public QWidget {
    QPlainTextEdit* editor_;const Json& meta_;const Json& catalog_;TextLibrary library_;QWidget* arguments_;QVBoxLayout* argumentsLayout_;QLabel* path_;QLabel* status_;QLabel* insertLabel_;QComboBox* insert_;QTimer refresh_;bool changing_=false,rendered_=false,userSelection_=false,renderedSelection_=false;int selectedCall_=-1,renderedCall_=-1;TemplateSpan renderedInsertion_;TextExpected renderedType_=TextExpected::None;
    TemplateSpan insertion_{0,0};TextExpected insertionType_=TextExpected::Any;QString rangeKey_;QStringList savedBounds_;
    QString tr(const char* key)const{return translated(catalog_,key);}
    DialogHistory* history()const{return dynamic_cast<DialogHistory*>(window()->findChild<QObject*>("dialog.history",Qt::FindDirectChildrenOnly));}
    void checkpoint(){if(auto* h=history())h->checkpoint();}
    void record(){if(auto* h=history())h->record();}
    QString slice(TemplateSpan span)const{return editor_->toPlainText().mid(span.begin,span.end-span.begin);}
    void updatePicker(){
        if(renderedCall_>=0){insert_->hidePopup();insert_->hide();insertLabel_->hide();return;}
        const char* role=insertionType_==TextExpected::Any?"#LOC_Output_Custom_Expression_TextValue":insertionType_==TextExpected::Series||insertionType_==TextExpected::Quantity?"#LOC_Output_Custom_Expression_Series":insertionType_==TextExpected::Time?"#LOC_Common_Time_Label":insertionType_==TextExpected::Event?"#LOC_Output_Custom_Argument_Event":insertionType_==TextExpected::Integer?"#LOC_Output_Custom_Argument_Digits":insertionType_==TextExpected::Operator?"#LOC_Output_Custom_Argument_Operator":insertionType_==TextExpected::None?"#LOC_Output_Custom_Expression_SelectPosition":"#LOC_Output_Custom_Argument_Number";
        insertLabel_->setText(tr(userSelection_?"#LOC_Output_Custom_Expression_ReplaceSelection":"#LOC_Output_Custom_Expression_InsertContext").replace("<<1>>",tr(role)));
        QSignalBlocker block(insert_);auto entries=library_.choices(insertionType_);insert_->hidePopup();insert_->clear();for(const auto& entry:entries.rows){insert_->addItem(entry.first,entry.second);insert_->setItemData(insert_->count()-1,entries.tooltips.value(entry.second),Qt::ToolTipRole);}choice_categories(insert_,entries.categories,tr("#LOC_Output_Custom_Search"));insert_->setCurrentIndex(-1);insert_->setEditText({});insert_->setVisible(!entries.rows.isEmpty());insertLabel_->setVisible(!entries.rows.isEmpty());
    }
    void targetArgument(int callBegin,int index,bool selectText){
        if(changing_)return;auto ctx=text_context(meta_,editor_->toPlainText(),callBegin);for(int j=0;j<int(ctx.info.elements.size());++j){const auto& node=ctx.info.elements[j];if(node.begin!=callBegin||index>=int(node.arguments.size()))continue;
            auto type=argument_type(meta_,ctx,j,index);bool changed=insertionType_!=type;insertion_=node.arguments[index];insertionType_=type;renderedInsertion_=insertion_;renderedType_=type;
            if(selectText){changing_=true;userSelection_=false;auto cursor=editor_->textCursor();cursor.setPosition(insertion_.end);editor_->setTextCursor(cursor);changing_=false;}
            if(changed)updatePicker();return;
        }
    }
    void watchArgument(QWidget* widget,int callBegin,int index){widget->setProperty("expression_call",callBegin);widget->setProperty("expression_argument",index);widget->installEventFilter(this);}
    TextContext context()const{auto text=editor_->toPlainText();int position=selectedCall_>=0?std::min(selectedCall_,int(text.size())):editor_->textCursor().position();return text_context(meta_,text,position);}
    int selected(const TextContext& ctx)const{for(int i=0;i<int(ctx.info.elements.size());++i)if(ctx.info.elements[i].begin==selectedCall_&&ctx.info.elements[i].open>=0)return i;return containing_call(ctx,editor_->textCursor().position());}
    void replace(TemplateSpan span,const QString& value,bool discrete,bool selectSource){
        if(discrete)checkpoint();changing_=true;auto cursor=editor_->textCursor();cursor.beginEditBlock();cursor.setPosition(span.begin);cursor.setPosition(span.end,QTextCursor::KeepAnchor);cursor.insertText(value);cursor.endEditBlock();if(selectSource){cursor.setPosition(span.begin);cursor.setPosition(span.begin+value.size(),QTextCursor::KeepAnchor);editor_->setTextCursor(cursor);}changing_=false;if(discrete)record();
    }
    void rewriteCall(int begin,const std::function<QString(const TemplateElement&)>& replacement){auto ctx=text_context(meta_,editor_->toPlainText(),begin);for(const auto& node:ctx.info.elements)if(node.begin==begin&&node.open>=0){auto value=replacement(node);replace({node.begin,node.end},value,true,false);selectedCall_=begin;render();return;}}
    void clearArguments(){changing_=true;while(auto* item=argumentsLayout_->takeAt(0)){if(auto* widget=item->widget()){widget->hide();widget->setObjectName({});for(auto* child:widget->findChildren<QWidget*>())child->setObjectName({});widget->deleteLater();}delete item;}changing_=false;}
    QComboBox* selector(QWidget* parent,TextExpected type,const QString& value,const QString& name){auto entries=library_.choices(type);auto* combo=searchable(parent,entries.rows,value,entries.tooltips);combo->setObjectName(name);combo->setProperty("history_ignore",true);combo->setProperty("choice_tab_accept",true);combo->setProperty("choice_document_history",true);combo->setProperty("choice_compact_popup",true);combo->setMinimumWidth(0);combo->setMinimumContentsLength(4);combo->setToolTip(value=="?"?QString{}:entries.tooltips.value(value,value));choice_categories(combo,entries.categories,tr("#LOC_Output_Custom_Search"));if(combo->findData(value)<0){auto caption=value=="?"?QString{}:value;auto info=inspect_template_expression(meta_,value);if(!info.elements.empty()){auto node=info.elements.front();if(node.name=="time"&&info.elements.size()>1&&(info.elements[1].name=="min"||info.elements[1].name=="max")&&!node.arguments.empty()&&info.elements[1].begin==node.arguments[0].begin&&info.elements[1].end==node.arguments[0].end)node={info.elements[1].name,0,int(value.size())};if(node.begin==0&&node.end==value.size())caption=expression_function(node.name)?translated(catalog_,expression_function(node.name)->label_key):field_caption(meta_,catalog_,node.name);}combo->setCurrentIndex(-1);combo->setEditText(caption);}return combo;}
    void focusArgument(int argument){QTimer::singleShot(0,this,[this,argument](){if(auto* numeric=arguments_->findChild<QLineEdit*>("custom.expression.number."+QString::number(argument));numeric&&numeric->isVisible()){numeric->setFocus();numeric->selectAll();}else if(auto* combo=arguments_->findChild<QComboBox*>("custom.expression.argument."+QString::number(argument))){combo->setFocus();if(combo->lineEdit()){combo->lineEdit()->setFocus();combo->lineEdit()->selectAll();}}});}
    void moveTo(int position,bool focus){auto text=editor_->toPlainText();position=std::clamp(position,0,int(text.size()));auto ctx=text_context(meta_,text,position);int call=containing_call(ctx,position);selectedCall_=call<0?-1:ctx.info.elements[call].begin;changing_=true;userSelection_=false;auto cursor=editor_->textCursor();cursor.setPosition(position);editor_->setTextCursor(cursor);changing_=false;render();if(focus){if(call>=0)focusArgument(argument_at(ctx.info.elements[call],position));else editor_->setFocus();}}
    void advance(int start){
        auto text=editor_->toPlainText();auto ctx=text_context(meta_,text,std::clamp(start,0,int(text.size())));if(ctx.bounds.begin<0){render();return;}int missing=text.indexOf('?',std::max(start,ctx.bounds.begin));if(missing<0||missing>=ctx.bounds.end)missing=text.indexOf('?',ctx.bounds.begin);
        if(missing>=ctx.bounds.begin&&missing<ctx.bounds.end){moveTo(missing,true);return;}
        // A completed argument does not jump elsewhere in the document.
        moveTo(start,false);editor_->setFocus();
    }
    void insertValue(TemplateSpan span,QString value){
        auto text=editor_->toPlainText();auto bounds=active_expression(text,span.begin);bool body=bounds.begin<0;
        auto previous=text.mid(span.begin,span.end-span.begin);int bracket=value.indexOf('[');auto name=value.left(bracket);if(!userSelection_&&previous!="?"&&!previous.trimmed().isEmpty()&&bracket>=0&&expression_function(name)){
            auto inspect=inspect_template_expression(meta_,previous);bool series=series_source(meta_,previous),numeric=inspect.error.isEmpty()&&inspect.kind=="number";auto ctx=text_context(meta_,text,span.begin);auto expected=span_type(meta_,ctx,span,text);
            bool timed=expression_event(meta_,previous.trimmed());auto parsed=inspect.elements;if(!parsed.empty()){const auto& first=parsed.front();timed|=series_extremum(meta_,first,previous)&&first.begin==0&&first.end==previous.size()&&numeric;}
            bool wrap=value.endsWith("[?]")&&(name=="min"||name=="max")?series:name=="time"?timed:name=="abs"&&expected==TextExpected::Series?series:numeric;if(wrap){auto scaffold=inspect_template_expression(meta_,value);if(!scaffold.elements.empty()&&!scaffold.elements.front().arguments.empty()){auto first=scaffold.elements.front().arguments.front();
                // Only a placeholder argument absorbs the old value; time[max[?]] keeps its nested extremum.
                if(!value.mid(first.begin,first.end-first.begin).contains('['))value.replace(first.begin,first.end-first.begin,previous);}}
        }
        if(body)value="<<"+value+">>";replace(span,value,true,false);changing_=true;userSelection_=false;auto cursor=editor_->textCursor();cursor.setPosition(span.begin+value.size());editor_->setTextCursor(cursor);changing_=false;int begin=span.begin+(body?2:0);auto ctx=text_context(meta_,editor_->toPlainText(),begin);selectedCall_=-1;for(const auto& node:ctx.info.elements)if(node.begin==begin&&node.open>=0){selectedCall_=begin;break;}if(selectedCall_<0){int call=containing_call(ctx,begin);if(call>=0)selectedCall_=ctx.info.elements[call].begin;}editor_->setFocus();render();
    }
    void editArgument(int callBegin,int index,const QString& value,bool discrete){if(changing_)return;auto ctx=text_context(meta_,editor_->toPlainText(),callBegin);for(const auto& node:ctx.info.elements)if(node.begin==callBegin&&index<int(node.arguments.size())){replace(node.arguments[index],value,discrete,false);selectedCall_=callBegin;if(discrete)advance(node.arguments[index].begin);else{targetArgument(callBegin,index,false);updateStatus();}return;}}
    void chooseArgument(int callBegin,int index,const QString& value){auto ctx=text_context(meta_,editor_->toPlainText(),callBegin);for(const auto& node:ctx.info.elements)if(node.begin==callBegin&&index<int(node.arguments.size())){auto span=node.arguments[index];if(value=="@number"){auto previous=slice(span);editArgument(callBegin,index,literal_number(previous)?previous:QString("0"),true);selectedCall_=callBegin;render();focusArgument(index);}else insertValue(span,value);return;}}
    void updateStatus(){if(status_->property("save_error").toBool())return;auto ctx=context();if(ctx.bounds.begin<0){status_->clear();return;}auto source=slice(ctx.bounds);auto info=inspect_template_expression(meta_,source);QString error=info.error;if(error.isEmpty())try{validate_text_editor(meta_,"<<"+source+">>");}catch(const std::exception& e){error=QString::fromUtf8(e.what());}
        status_->setStyleSheet(error.isEmpty()?QString{}:"color:#bb4040");status_->setText(!error.isEmpty()?(error.startsWith("#LOC_")?translated(catalog_,error.toStdString()):expression_error(catalog_,error)):info.runtime?tr("#LOC_Output_Custom_Expression_AfterRun"):tr("#LOC_Output_Custom_Expression_Preview")+info.preview);
    }
    void render(){
        if(changing_)return;refresh_.stop();const auto text=editor_->toPlainText();auto cursor=editor_->textCursor();bool selection=userSelection_&&cursor.hasSelection();auto ctx=selection?text_context(meta_,text,cursor.selectionStart()):context();int current=selection?-1:selected(ctx);if(current>=0)selectedCall_=ctx.info.elements[current].begin;
        insertion_={cursor.selectionStart(),cursor.selectionEnd()};
        if(!selection&&ctx.bounds.begin>=0&&current>=0){const auto& call=ctx.info.elements[current];if(cursor.selectionStart()>call.open&&!call.arguments.empty()){int arg=argument_at(call,cursor.selectionStart());if(cursor.selectionEnd()<=call.arguments[arg].end&&!cursor.hasSelection())insertion_=call.arguments[arg];}else if(!cursor.hasSelection())insertion_={call.begin,call.end};}
        else if(ctx.bounds.begin>=0&&!cursor.hasSelection())for(const auto& leaf:ctx.info.elements)if(leaf.open<0&&leaf.begin<=cursor.position()&&cursor.position()<=leaf.end){insertion_={leaf.begin,leaf.end};break;}
        insertionType_=selection?selection_type(meta_,ctx,insertion_,text):span_type(meta_,ctx,insertion_,text);
        int callBegin=current>=0?ctx.info.elements[current].begin:-1;
        if(rendered_&&renderedCall_==callBegin&&renderedSelection_==selection&&renderedInsertion_.begin==insertion_.begin&&renderedInsertion_.end==insertion_.end&&renderedType_==insertionType_)return;
        rendered_=true;renderedCall_=callBegin;renderedSelection_=selection;renderedInsertion_=insertion_;renderedType_=insertionType_;WidgetUpdateGuard updates(this);insert_->hidePopup();clearArguments();
        updatePicker();
        QStringList links;if(!selection)for(int i=0;i<int(ctx.info.elements.size());++i){const auto& call=ctx.info.elements[i];if(call.open>=0&&call.begin<=selectedCall_&&selectedCall_<call.end){auto caption=expression_function(call.name)?translated(catalog_,expression_function(call.name)->label_key):field_caption(meta_,catalog_,call.name);links<<"<a href=\""+QString::number(call.begin)+"\">"+caption.toHtmlEscaped()+"</a>";}}path_->setText(links.join("  ›  "));
        if(current>=0){const auto node=ctx.info.elements[current];bool sample=series_field(meta_,node.name),extremum=series_extremum(meta_,node,text);const auto* function=expression_function(node.name);
            if(sample){auto* row=new QWidget(arguments_);auto* layout=new QHBoxLayout(row);layout->setContentsMargins(0,0,0,0);layout->setSpacing(8);auto* label=new QLabel(tr("#LOC_Common_Parameter_Label"),row);label->setFixedWidth(ui_pixels(this,110));layout->addWidget(label);auto* field=selector(row,TextExpected::Quantity,node.name,"custom.expression.quantity");layout->addWidget(field,1);argumentsLayout_->addWidget(row);connect(field,&QComboBox::activated,this,[this,field,node](){auto value=field->currentData().toString();QTimer::singleShot(0,this,[this,value,node](){insertValue({node.begin,node.open},value);});});}
            if(extremum){auto key=QString::number(node.begin)+":"+slice(node.arguments.front());if(key!=rangeKey_){rangeKey_=key;savedBounds_.clear();}if(node.arguments.size()==3)savedBounds_={slice(node.arguments[1]),slice(node.arguments[2])};auto* row=new QWidget(arguments_);auto* layout=new QHBoxLayout(row);layout->setContentsMargins(0,0,0,0);layout->setSpacing(8);auto* label=new QLabel(tr("#LOC_Output_Custom_LimitInterval"),row);label->setFixedWidth(ui_pixels(this,110));layout->addWidget(label);auto* bounded=new Toggle(row);bounded->setObjectName("custom.expression.range");bounded->setProperty("history_ignore",true);bounded->setChecked(node.arguments.size()==3);layout->addWidget(bounded);layout->addStretch();argumentsLayout_->addWidget(row);connect(bounded,&QToolButton::toggled,this,[this,node](bool enabled){rewriteCall(node.begin,[this,enabled](const TemplateElement& current){QStringList args{slice(current.arguments[0])};if(current.arguments.size()==3)savedBounds_={slice(current.arguments[1]),slice(current.arguments[2])};if(enabled)args+=savedBounds_.size()==2?savedBounds_:QStringList{"simulation_start","simulation_end"};return current.name+'['+args.join(',')+']';});});}
            int count=int(node.arguments.size());for(int i=0;i<count&&i<3;++i){auto span=node.arguments[i];auto value=slice(span);auto type=argument_type(meta_,ctx,current,i);QString label=sample?tr("#LOC_Common_Time_Label"):extremum?tr(i==0?"#LOC_Output_Custom_Expression_Series":i==1?"#LOC_Output_Custom_Insert_Start":"#LOC_Output_Custom_Insert_End"):function?argument_name(*function,i,catalog_):tr("#LOC_Output_Custom_Argument_Number");
                auto* row=new QWidget(arguments_);auto* layout=new QHBoxLayout(row);layout->setContentsMargins(0,0,0,0);layout->setSpacing(8);auto* name=new QLabel(label,row);name->setFixedWidth(ui_pixels(this,110));layout->addWidget(name);
                bool numeric=literal_number(value)||value.isEmpty()||value=="?";bool numberAllowed=type==TextExpected::Number||type==TextExpected::Integer||type==TextExpected::Time;QComboBox* combo=nullptr;
                if(type!=TextExpected::Integer||!numeric){combo=selector(row,type==TextExpected::Integer?TextExpected::Number:type,numeric&&numberAllowed?QString("@number"):value,"custom.expression.argument."+QString::number(i));layout->addWidget(combo,1);watchArgument(combo,node.begin,i);}
                Json spec={{"type","float"},{"default",0}};if(type==TextExpected::Time)spec["min"]=0;if((node.name=="round"||node.name=="fixed")&&i==1){spec["type"]="int";spec["min"]=node.name=="fixed"?0:-15;spec["max"]=15;}
                if(numberAllowed&&numeric){
                    auto* number=new NumericEntry(row,spec,catalog_);number->preserve_precision=true;number->setObjectName("custom.expression.number."+QString::number(i));number->setProperty("numeric_characters",type==TextExpected::Time?10:12);number->setFixedWidth(ui_numeric_width(number));number->setText(value!="?"?value:QString{});number->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);layout->addWidget(number);if(!combo)layout->addStretch();input_label_tooltips(name,number);watchArgument(number,node.begin,i);
                    connect(number,&QLineEdit::textChanged,this,[this,node,i](const QString& raw){editArgument(node.begin,i,raw,false);});
                    connect(number,&QLineEdit::returnPressed,this,[this,node,i,number](){if(!number->refreshValidity(true))return;QTimer::singleShot(0,this,[this,node,i](){auto ctx=text_context(meta_,editor_->toPlainText(),node.begin);for(const auto& current:ctx.info.elements)if(current.begin==node.begin&&i<int(current.arguments.size())){checkpoint();advance(current.arguments[i].end);break;}});});
                    connect(number,&QLineEdit::editingFinished,this,[this](){record();});
                }
                argumentsLayout_->addWidget(row);
                if(node.name=="if"&&i==0&&!node.comparison.isEmpty()){
                    auto* comparisonRow=new QWidget(arguments_);auto* comparisonLayout=new QHBoxLayout(comparisonRow);comparisonLayout->setContentsMargins(0,0,0,0);comparisonLayout->setSpacing(8);auto* comparisonLabel=new QLabel(tr("#LOC_Output_Custom_Argument_Operator"),comparisonRow);comparisonLabel->setFixedWidth(ui_pixels(this,110));comparisonLayout->addWidget(comparisonLabel);QList<QPair<QString,QString>> operators;for(const auto& op:text_comparison_operators())operators.push_back({QString::fromStdString(op),QString::fromStdString(op)});auto* comparison=dropdown(comparisonRow,operators,node.comparison,0,false);comparison->setObjectName("custom.expression.comparison");comparison->setProperty("history_ignore",true);comparisonLayout->addWidget(comparison,1);argumentsLayout_->addWidget(comparisonRow);input_label_tooltips(comparisonLabel,comparison);
                    connect(comparison,&QComboBox::activated,this,[this,comparison,node](){auto op=comparison->currentData().toString();QTimer::singleShot(0,this,[this,node,op](){auto ctx=text_context(meta_,editor_->toPlainText(),node.begin);for(const auto& current:ctx.info.elements)if(current.begin==node.begin&&!current.comparison.isEmpty()){insertValue(current.comparison_operator,op);return;}});});
                }
                if(combo)connect(combo,&QComboBox::activated,this,[this,combo,node,i](){auto value=combo->currentData().toString();QTimer::singleShot(0,this,[this,value,node,i](){chooseArgument(node.begin,i,value);});});
            }
            if(node.name=="hypot"){auto* buttons=new QWidget(arguments_);auto* layout=new QHBoxLayout(buttons);layout->setContentsMargins(0,0,0,0);auto* change=new QPushButton(tr(count==2?"#LOC_Output_Custom_Expression_AddArgument":"#LOC_Output_Custom_Expression_RemoveArgument"),buttons);change->setObjectName("custom.expression.argument.count");layout->addStretch();layout->addWidget(change);argumentsLayout_->addWidget(buttons);connect(change,&QPushButton::clicked,this,[this,node](){rewriteCall(node.begin,[this](const TemplateElement& current){QStringList args;for(int i=0;i<std::min(int(current.arguments.size()),2);++i)args<<slice(current.arguments[i]);if(current.arguments.size()==2)args<<"0";return "hypot["+args.join(',')+']';});});}
        }
        argumentsLayout_->addStretch();
        updateStatus();ui_spacing(arguments_);if(auto* h=history())h->watch();
    }
protected:
    bool eventFilter(QObject* watched,QEvent* event)override{if(event->type()==QEvent::FocusIn&&watched->property("expression_argument").isValid())targetArgument(watched->property("expression_call").toInt(),watched->property("expression_argument").toInt(),true);return QWidget::eventFilter(watched,event);}
public:
    InlineTextEditor(QWidget* parent,QPlainTextEdit* editor,const Json& meta,const Json& catalog,QLabel* status):QWidget(parent),editor_(editor),meta_(meta),catalog_(catalog),library_(meta,catalog),status_(status){
        setObjectName("custom.expression.inline");auto* layout=new QVBoxLayout(this);layout->setContentsMargins(0,0,0,0);layout->setSpacing(8);
        insertLabel_=new QLabel(this);insertLabel_->setObjectName("custom.expression.context");insertLabel_->setWordWrap(true);layout->addWidget(insertLabel_);insert_=selector(this,TextExpected::Any,{},"custom.expression.insert");layout->addWidget(insert_);
        path_=new QLabel(this);path_->setObjectName("custom.expression.path");path_->setTextInteractionFlags(Qt::LinksAccessibleByMouse);path_->setWordWrap(true);path_->setMinimumWidth(0);path_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);path_->setMinimumHeight(ui_control_height(this));layout->addWidget(path_);connect(path_,&QLabel::linkActivated,this,[this](const QString& position){moveTo(position.toInt(),false);});
        arguments_=new QWidget(this);arguments_->setObjectName("custom.expression.arguments");argumentsLayout_=new QVBoxLayout(arguments_);argumentsLayout_->setContentsMargins(0,0,0,0);argumentsLayout_->setSpacing(6);layout->addWidget(arguments_);
        layout->addStretch();
        connect(insert_,&QComboBox::activated,this,[this](){auto value=insert_->currentData().toString();auto span=insertion_;QTimer::singleShot(0,this,[this,value,span](){if(value=="@number"){insertValue(span,"0");editor_->setFocus();}else insertValue(span,value);});});
        refresh_.setSingleShot(true);refresh_.setInterval(100);connect(&refresh_,&QTimer::timeout,this,[this](){render();});
        connect(editor_,&QPlainTextEdit::textChanged,this,[this](){rendered_=false;if(!changing_){savedBounds_.clear();rangeKey_.clear();if(editor_->hasFocus()){userSelection_=editor_->textCursor().hasSelection();selectedCall_=-1;refresh_.start();}else render();}});auto positionChanged=[this](){if(!changing_&&editor_->hasFocus()){userSelection_=editor_->textCursor().hasSelection();selectedCall_=-1;refresh_.start(userSelection_?0:100);}};connect(editor_,&QPlainTextEdit::cursorPositionChanged,this,positionChanged);connect(editor_,&QPlainTextEdit::selectionChanged,this,positionChanged);
        new ExpressionAssistance(editor_,meta_,catalog_,library_,[this](TemplateSpan span,const QString& value){insertValue(span,value);});render();
    }
};
// Template body editor with a line-number gutter, matching the line/column shown for problems.
class NumberedTextEdit:public QPlainTextEdit {
    QWidget* gutter_;
    int gutterWidth(){int digits=1;for(int n=std::max(1,blockCount());n>=10;n/=10)++digits;return fontMetrics().horizontalAdvance(QLatin1Char('9'))*std::max(2,digits)+ui_pixels(this,14);}
public:
    NumberedTextEdit(const QString& text,QWidget* parent):QPlainTextEdit(text,parent),gutter_(new QWidget(this)){
        gutter_->setObjectName("custom.template.lines");gutter_->installEventFilter(this);setViewportMargins(gutterWidth(),0,0,0);
        connect(this,&QPlainTextEdit::blockCountChanged,this,[this](int){setViewportMargins(gutterWidth(),0,0,0);});
        connect(this,&QPlainTextEdit::updateRequest,this,[this](const QRect& rect,int dy){if(dy)gutter_->scroll(0,dy);else gutter_->update(0,rect.y(),gutter_->width(),rect.height());});
        connect(this,&QPlainTextEdit::cursorPositionChanged,gutter_,[this](){gutter_->update();});
    }
protected:
    void resizeEvent(QResizeEvent* event)override{QPlainTextEdit::resizeEvent(event);auto area=contentsRect();gutter_->setGeometry(area.left(),area.top(),gutterWidth(),area.height());}
    bool eventFilter(QObject* watched,QEvent* event)override{
        if(watched!=gutter_||event->type()!=QEvent::Paint)return QPlainTextEdit::eventFilter(watched,event);
        QPainter painter(gutter_);painter.fillRect(gutter_->rect(),palette().color(QPalette::AlternateBase));auto block=firstVisibleBlock();int number=block.blockNumber(),current=textCursor().blockNumber();int top=qRound(blockBoundingGeometry(block).translated(contentOffset()).top());const int margin=ui_pixels(gutter_,6);
        while(block.isValid()&&top<=gutter_->height()){int height=qRound(blockBoundingRect(block).height());if(block.isVisible()){auto font=this->font();font.setBold(number==current);painter.setFont(font);painter.setPen(palette().color(number==current?QPalette::Text:QPalette::PlaceholderText));painter.drawText(0,top,gutter_->width()-margin,fontMetrics().height(),Qt::AlignRight|Qt::AlignVCenter,QString::number(number+1));}block=block.next();top+=height;++number;}
        return true;
    }
};
void build_text_editor(QWidget* parent,QVBoxLayout* layout,QPlainTextEdit*& editor,const Json& meta,const Json& catalog,const QString& initial,QLabel* status){
    auto* columns=new QHBoxLayout;columns->setContentsMargins(0,0,0,0);columns->setSpacing(16);editor=new NumberedTextEdit(initial,parent);editor->setObjectName("custom.template");editor->setLineWrapMode(QPlainTextEdit::NoWrap);editor->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);editor->setMinimumWidth(ui_pixels(parent,400));QObject::connect(editor,&QPlainTextEdit::textChanged,status,[status](){status->setProperty("save_error",false);});
    auto* body=new QVBoxLayout;body->setContentsMargins(0,0,0,0);body->setSpacing(6);body->addWidget(editor,1);
    auto* problems=new QLabel(parent);problems->setObjectName("custom.template.problems");problems->setStyleSheet("color:#bb4040");problems->setTextFormat(Qt::RichText);problems->setTextInteractionFlags(Qt::LinksAccessibleByMouse);problems->setWordWrap(true);problems->hide();body->addWidget(problems);
    // A problem link moves the cursor to the reported character.
    QObject::connect(problems,&QLabel::linkActivated,editor,[editor](const QString& target){auto cursor=editor->textCursor();cursor.setPosition(std::clamp(target.toInt(),0,editor->document()->characterCount()-1));editor->setTextCursor(cursor);editor->ensureCursorVisible();editor->setFocus();});
    columns->addLayout(body,1);
    auto* sidebar=new QWidget(parent);sidebar->setObjectName("custom.expression.sidebar");sidebar->setFixedWidth(std::max(ui_pixels(parent,500),parent->fontMetrics().horizontalAdvance(QString(52,'0'))+ui_pixels(parent,40)));auto* panel=new QVBoxLayout(sidebar);panel->setContentsMargins(0,0,0,0);panel->addWidget(new InlineTextEditor(sidebar,editor,meta,catalog,status));columns->addWidget(sidebar);layout->addLayout(columns,1);
}
}
}

