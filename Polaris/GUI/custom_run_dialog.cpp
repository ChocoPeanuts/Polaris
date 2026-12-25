#include "GUI/custom_run_dialog.hpp"
#include "GUI/messages.hpp"
#include "GUI/sil_widgets.hpp"
#include "GUI/custom_output_dialog.hpp"
#include "Simulation/fin_sets.hpp"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QFileDialog>
#include <QUuid>
#include <QScrollArea>
#include <QGroupBox>
#include <QSignalBlocker>
#include <QApplication>
#include <QStandardItemModel>
#include <QStyle>

namespace polaris::desktop {
namespace {
QString value_text(const Json& value){return value.is_string()?QString::fromStdString(value.get<std::string>()):numeric_text(value);}
Json variation_specification(Json field,const Json& baseline,const Json& job){if(!field.contains("variation_unit_key"))return field;auto key=field.at("variation_unit_key").get<std::string>();auto mode=baseline.at(key).get<std::string>();for(const auto& row:job.at("overrides"))if(row.at("key")==key&&row.contains("value")&&row.at("value").is_string())mode=row.at("value").get<std::string>();field["unit"]=mode=="percent"?Json("%"):field.at("variation_absolute_unit");return field;}
const Json& application_layout(){static const auto& metadata=resource_json("application_schema.json");return metadata;}
}
CustomRunEditor::CustomRunEditor(const StateSchema& schema,const Json& baseline,Json job,const Json& catalog,QWidget* parent):QDialog(parent),schema_(schema),baseline_(baseline),job_(std::move(job)),catalog_(catalog){
    if(job_.empty())job_={{"id",QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString()},{"name",""},{"mode","Single"},{"enabled",true},{"overrides",Json::array()}};
    job_=normalize_custom_job(schema_,job_);
    output_state_=baseline_;
    const auto chosen=output_switches(baseline_,application_layout());for(const auto& item:application_layout().at("output").at("file_map").items())output_state_[item.key()]=chosen.count(item.key())>0;
    output_state_.update(job_.value("output_settings",Json::object()));output_state_["out.preset"]="Custom";
    // The fin sets follow the other inputs of their body: those of the vehicle stand before the payload.
    Json inputs=Json::array(),fins=custom_fin_fields();auto add_fins=[&](const std::string& page,bool payload){for(auto& item:fins)if(!item.is_null()&&item.at("page")==page&&item.contains("body_key")==payload){inputs.push_back(std::move(item));item=nullptr;}};
    std::string page;bool payload=false;for(const auto& item:custom_input_fields()){const auto next=item.at("page").get<std::string>();const bool body=item.contains("body_key");if(!page.empty()&&(next!=page||body!=payload))add_fins(page,payload);page=next;payload=body;inputs.push_back(item);}
    for(const auto& item:fins)if(!item.is_null())inputs.push_back(item);
    QMap<QString,int> named;for(const auto& item:inputs){
        auto key=item.at("key").get<std::string>();if(!setting_defined(schema_,key))continue;const auto& field=setting_field(schema_,key);auto label=translated(catalog_,item.value("label_key",field.at("label_key").get<std::string>()));
        if(item.contains("parent_label_key"))label=translated(catalog_,item.at("parent_label_key"))+" / "+label;
        const auto section=translated(catalog_,item.value("section_key",std::string{})),body=translated(catalog_,item.value("body_key",std::string{}));auto unit=field.contains("variation_unit_key")?std::string{}:field.value("unit",std::string{});auto code=QString::fromStdString(key);
        // Page, body and section are the menus; the text names the last two, and the page only where the rest would be the same.
        auto& path=categories_[code];path<<translated(catalog_,item.contains("category_key")?item.at("category_key"):application_layout().at("pages").at(item.value("page",field.value("page",std::string{}))).at("title_key"));
        for(const auto& part:{body,section})if(!part.isEmpty()&&part!=path.back())path<<part;
        all_choices_.push_back({path.mid(1).join(" / ")+(path.size()>1?" / ":"")+label+(unit.empty()?QString{}:" ["+translated(catalog_,unit)+"]"),code});++named[all_choices_.back().first];
    }
    for(auto& choice:all_choices_)if(named.value(choice.first)>1)choice.first=categories_.value(choice.second).front()+" / "+choice.first;
    for(auto& row:job_["overrides"]){auto type=setting_field(schema_,row.at("key").get<std::string>()).at("type").get<std::string>();if(type!="float"&&type!="int")continue;auto value=row.value("value",Json(""));auto raw=value_text(value);bool offset=raw.startsWith('+')||raw.startsWith('-');if(raw.startsWith('=')){raw.remove(0,1);offset=false;}row["operation"]=offset?"offset":"set";if(row.contains("value"))row["value"]=raw.toStdString();}
    setObjectName("custom.run.editor");setWindowTitle(translated(catalog_,"#LOC_CustomRun_Edit"));resize(ui_pixels(this,1000),ui_pixels(this,650));setMinimumSize(ui_pixels(this,760),ui_pixels(this,440));
    auto* layout=new QVBoxLayout(this);auto* form=new QGridLayout;name_=new QLineEdit(QString::fromStdString(job_.value("name",std::string{})),this);name_->setObjectName("custom.run.name");form->addWidget(new QLabel(translated(catalog_,"#LOC_Common_Name_Label"),this),0,0);form->addWidget(name_,0,1);
    QList<QPair<QString,QString>> modes;for(const char* mode:{"Single","Grid","Monte Carlo"})modes.push_back({translated(catalog_,std::string(mode)=="Single"?"#LOC_Common_Single_Label":std::string(mode)=="Grid"?"#LOC_Common_Grid_Label":"#LOC_Common_MonteCarlo_Label"),mode});mode_=dropdown(this,modes,QString::fromStdString(job_.value("mode",std::string("Single"))),0,false);mode_->setObjectName("custom.run.mode");form->addWidget(new QLabel(translated(catalog_,"#LOC_Simulation_Simulation_Mode_Label"),this),1,0);form->addWidget(mode_,1,1);layout->addLayout(form);
    auto* scroll=new QScrollArea(this);scroll->setObjectName("custom.run.scroll");scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);auto* sections=new QWidget(scroll);auto* sectionLayout=new QVBoxLayout(sections);sectionLayout->setContentsMargins(0,0,0,0);scroll->setWidget(sections);layout->addWidget(scroll,1);
    auto* group=new QGroupBox(translated(catalog_,"#LOC_CustomRun_Overrides"),sections);auto* content=new QVBoxLayout(group);
    rows_=new ReorderTable(group);rows_->setObjectName("custom.run.overrides");rows_->setColumnCount(4);rows_->setHorizontalHeaderLabels({"",translated(catalog_,"#LOC_Common_Parameter_Label"),translated(catalog_,"#LOC_Common_Value_Label"),""});rows_->verticalHeader()->hide();rows_->setShowGrid(false);rows_->setSelectionMode(QAbstractItemView::NoSelection);rows_->setEditTriggers(QAbstractItemView::NoEditTriggers);rows_->setColumnWidth(0,ui_pixels(this,28));rows_->horizontalHeader()->setSectionResizeMode(1,QHeaderView::Fixed);rows_->setColumnWidth(1,ui_pixels(this,340));rows_->horizontalHeader()->setSectionResizeMode(2,QHeaderView::Stretch);rows_->setColumnWidth(3,ui_pixels(this,40));ui_cards(rows_);content->addWidget(rows_,1);auto* addButton=new QPushButton(translated(catalog_,"#LOC_CustomRun_AddOverride"),group);addButton->setObjectName("custom.run.override.add");content->addWidget(addButton,0,Qt::AlignLeft);rows_->setMinimumHeight(ui_pixels(this,160));rows_->setMaximumHeight(ui_pixels(this,320));sectionLayout->addWidget(group);
    auto* output=new QGroupBox(translated(catalog_,"#LOC_Common_Output_Label"),sections);auto* outputLayout=new QVBoxLayout(output);auto* enable=new QHBoxLayout;override_output_=new Toggle(output,true);override_output_->setObjectName("custom.run.override_output");override_output_->setChecked(job_.value("override_output",false));enable->addWidget(override_output_);auto* enableLabel=new QLabel(translated(catalog_,"#LOC_CustomRun_OverrideOutput_Label"),output);enableLabel->setToolTip(translated(catalog_,"#LOC_CustomRun_OverrideOutput_Tooltip"));enable->addWidget(enableLabel);enable->addStretch();outputLayout->addLayout(enable);
    output_body_=new QWidget(output);output_body_->setObjectName("custom.run.output");output_layout_=new QVBoxLayout(output_body_);output_layout_->setContentsMargins(0,0,0,0);
    build_output();outputLayout->addWidget(output_body_);sectionLayout->addWidget(output);sectionLayout->addStretch();
    connect(override_output_,&QToolButton::toggled,this,[this](bool enabled){job_["override_output"]=enabled;refresh_output();});
    connect(mode_,&QComboBox::currentIndexChanged,this,[this](){job_["mode"]=mode_->currentData().toString().toStdString();rebuild();build_output();error_->clear();});refresh_output();
    error_=new QLabel(this);error_->setObjectName("custom.run.error");error_->setWordWrap(true);layout->addWidget(error_);auto* buttons=new QHBoxLayout;buttons->addStretch();auto* ok=new QPushButton(translated(catalog_,"#LOC_Button_Save"),this);ok->setObjectName("custom.run.save");auto* cancel=new QPushButton(translated(catalog_,"#LOC_Button_Cancel"),this);buttons->addWidget(ok);buttons->addWidget(cancel);layout->addLayout(buttons);connect(addButton,&QPushButton::clicked,this,[this](){add();});connect(ok,&QPushButton::clicked,this,[this](){save();});connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
    rows_->reordered=[this](int from,int to){move_row(job_["overrides"],from,to);rebuild();if(history_)history_->record();};rebuild();ui_spacing(this);history_=new DialogHistory(this,catalog_,[this](){return history_state();},[this](const Json& state){restore_history(state);});
}
Json CustomRunEditor::history_state(){auto draft=job_;draft.erase("output_settings");draft["name"]=name_->text().toStdString();draft["mode"]=mode_->currentData().toString().toStdString();draft["override_output"]=override_output_->isChecked();return {{"job",std::move(draft)},{"output",custom_output_settings(schema_,output_state_)}};}
void CustomRunEditor::restore_history(const Json& state){
    job_=state.at("job");output_state_.update(state.at("output"));{QSignalBlocker nameBlock(name_),modeBlock(mode_),outputBlock(override_output_);name_->setText(QString::fromStdString(job_.at("name")));mode_->setCurrentIndex(mode_->findData(QString::fromStdString(job_.at("mode"))));override_output_->setChecked(job_.at("override_output").get<bool>());}rebuild();build_output();error_->clear();
}
QList<QPair<QString,QString>> CustomRunEditor::choices(const std::string& current)const{
    QList<QPair<QString,QString>> entries;std::set<std::string> used;for(const auto& row:job_.at("overrides"))used.insert(row.at("key"));
    for(const auto& entry:all_choices_){auto key=entry.second.toStdString();if(key==current||(!used.count(key)&&custom_override_applicable(key,mode_->currentData().toString().toStdString())))entries.push_back(entry);}
    if(!current.empty()&&setting_defined(schema_,current)&&!custom_override_allowed(schema_,current))entries.prepend({translated(catalog_,"#LOC_CustomRun_UnavailableOverride")+" / "+translated(catalog_,setting_field(schema_,current).at("label_key")),QString::fromStdString(current)});return entries;
}
void CustomRunEditor::add(){
    auto options=choices();if(options.empty())return;std::string key="launch.elevation";bool found=false;for(const auto& option:options)found|=option.second==QString::fromStdString(key);if(!found)key=options.front().second.toStdString();
    job_["overrides"].push_back({{"key",key},{"operation","set"},{"value",setting_value(baseline_,key)}});rebuild();
}
void CustomRunEditor::rebuild(){WidgetUpdateGuard updates(rows_);
    rows_->setRowCount(0);rows_->setRowCount(int(job_.at("overrides").size()));for(size_t i=0;i<job_.at("overrides").size();++i){int row=int(i);auto& spec=job_["overrides"][i];auto key=spec.at("key").get<std::string>();auto field=variation_specification(setting_field(schema_,key),baseline_,job_);auto type=field.at("type").get<std::string>();bool numeric=type=="int"||type=="float";rows_->setItem(row,0,new QTableWidgetItem("≡"));auto* selector=searchable(rows_,choices(key),QString::fromStdString(key));selector->setObjectName(QString("custom.run.key.%1").arg(i));bool invalid=!has_setting(baseline_,key)||!custom_override_allowed(schema_,key)||!custom_override_applicable(key,mode_->currentData().toString().toStdString());selector->setProperty("mode_invalid",invalid);if(invalid){selector->setStyleSheet("QComboBox {border:1px solid #bb4040;}");selector->setToolTip(translated(catalog_,"#LOC_CustomRun_ModeOverride"));if(auto* model=qobject_cast<QStandardItemModel*>(selector->model()))if(auto* item=model->item(selector->currentIndex()))item->setEnabled(false);}choice_categories(selector,categories_,translated(catalog_,"#LOC_Output_Custom_Search"));rows_->setCellWidget(row,1,centered_cell(selector,Qt::AlignVCenter));
        connect(selector,&QComboBox::currentIndexChanged,this,[this,i,selector](){auto key=selector->currentData().toString().toStdString();if(key.empty()||!setting_defined(schema_,key))return;if(key==job_["overrides"][i].at("key"))return;job_["overrides"][i]={{"key",key},{"operation","set"},{"value",setting_value(baseline_,key)}};QTimer::singleShot(0,this,[this](){rebuild();});});
        auto* holder=new QWidget(rows_);auto* line=new QHBoxLayout(holder);line->setContentsMargins(4,2,4,2);line->setSpacing(6);
        if(numeric&&!custom_override_set_only(key)){auto* operation=new ReferenceButton(holder,{{translated(catalog_,"#LOC_CustomRun_Set"),"set"},{translated(catalog_,"#LOC_CustomRun_Offset"),"offset"}},true);operation->setObjectName(QString("custom.run.operation.%1").arg(i));operation->setAccessibleName(translated(catalog_,"#LOC_CustomRun_Operation"));operation->setValue(QString::fromStdString(spec.value("operation",std::string("set"))));operation->changed=[this,i](const QString& value){job_["overrides"][i]["operation"]=value.toStdString();if(auto* number=dynamic_cast<NumericEntry*>(rows_->cellWidget(int(i),2)->findChild<QLineEdit*>()))number->refreshValidity(true);};line->addWidget(operation);}
        auto value=spec.value("value",Json(""));
        if(key=="sil.active"){// The SIL programs this condition runs, chosen with check marks.
            auto* programs=new QToolButton(holder);programs->setObjectName(QString("custom.run.value.%1").arg(i));programs->setPopupMode(QToolButton::InstantPopup);programs->setFixedWidth(ui_pixels(this,320));auto* menu=new SilCheckMenu(programs);programs->setMenu(menu);line->addWidget(programs);line->addStretch();
            auto chosen=std::make_shared<std::vector<std::string>>();try{for(const auto& id:Json::parse(value_text(value).toStdString()))chosen->push_back(id.get<std::string>());}catch(const std::exception&){}
            auto codes=sil_codes(baseline_);auto show=[this,programs,chosen,codes](){QStringList names;for(const auto& code:*codes)if(std::find(chosen->begin(),chosen->end(),code.at("id").get<std::string>())!=chosen->end())names<<QString::fromStdString(code.at("name"));auto text=names.isEmpty()?translated(catalog_,"#LOC_SIL_NoPrograms"):names.join(QString::fromUtf8("、"));programs->setText(programs->fontMetrics().elidedText(text,Qt::ElideRight,ui_pixels(this,290)));programs->setToolTip(text);};
            for(const auto& code:*codes){auto id=code.at("id").get<std::string>();auto* action=menu->addAction(QString::fromStdString(code.at("name")));action->setCheckable(true);action->setChecked(std::find(chosen->begin(),chosen->end(),id)!=chosen->end());connect(action,&QAction::toggled,this,[this,i,id,chosen,show](bool on){auto found=std::find(chosen->begin(),chosen->end(),id);if(on&&found==chosen->end())chosen->push_back(id);else if(!on&&found!=chosen->end())chosen->erase(found);job_["overrides"][i]["value"]=Json(*chosen).dump();show();if(history_)history_->record();});}show();
        }
        else if(type=="bool"){auto* toggle=new Toggle(holder,true);toggle->setChecked(value.get<bool>());toggle->setObjectName(QString("custom.run.value.%1").arg(i));line->addWidget(toggle);line->addStretch();connect(toggle,&QToolButton::toggled,this,[this,i](bool value){job_["overrides"][i]["value"]=value;});}
        else if(field.contains("choices")||field.value("base_selector",false)){QList<QPair<QString,QString>> options;Json values=field.value("choices",Json::array({"Tail","Nose"}));for(const auto& item:custom_input_fields())if(item.at("key")==key&&item.contains("choices"))values=item.at("choices");for(const auto& v:values){auto code=v.get<std::string>();options.push_back({field.value("base_selector",false)?translated(catalog_,code=="Tail"?"#LOC_UI_TailBase":"#LOC_UI_NoseBase"):field.contains("choice_keys")&&field.at("choice_keys").contains(code)?translated(catalog_,field.at("choice_keys").at(code)):QString::fromStdString(code),QString::fromStdString(code)});}auto* choice=searchable(holder,options,value_text(value));choice->setObjectName(QString("custom.run.value.%1").arg(i));line->addWidget(choice);connect(choice,&QComboBox::currentIndexChanged,this,[this,i,choice](){job_["overrides"][i]["value"]=choice->currentData().toString().toStdString();auto key=job_["overrides"][i].at("key").get<std::string>();if(key.rfind("uncertainty.",0)==0&&key.size()>5&&key.compare(key.size()-5,5,"_unit")==0)QTimer::singleShot(0,this,[this](){rebuild();});});}
        else {if(numeric&&field.contains("display_prefix"))line->addWidget(new QLabel(QString::fromStdString(field.at("display_prefix")),holder));QLineEdit* entry=numeric?new NumericEntry(holder,field,catalog_):new QLineEdit(holder);entry->setText(value_text(value));if(auto* number=dynamic_cast<NumericEntry*>(entry)){number->value_transform=[this,i,key](const QString& raw){auto value=raw.trimmed();const auto& item=job_["overrides"].at(i);if(value.isEmpty()&&item.contains("reference"))return setting_value(baseline_,key);bool fixed=value.startsWith('=');if(fixed)value.remove(0,1);if(!fixed&&item.value("operation",std::string("set"))=="offset"){bool ok;double delta=value.toDouble(&ok);if(!ok)throw std::invalid_argument("Invalid number");return Json(setting_number(schema_,baseline_,key)+delta);}return Json(value.toStdString());};number->refreshValidity();}if(numeric){entry->setProperty("numeric_control",true);if(spec.contains("reference"))entry->setPlaceholderText(translated(catalog_,"#LOC_CustomRun_CurrentValue"));}entry->setObjectName(QString("custom.run.value.%1").arg(i));line->addWidget(entry,1);connect(entry,&QLineEdit::textEdited,this,[this,i](const QString& value){job_["overrides"][i]["value"]=value.toStdString();});connect(entry,&QLineEdit::editingFinished,this,[this,i,entry](){job_["overrides"][i]["value"]=entry->text().toStdString();});if(type=="path"){full_value_tooltip(entry);auto* browse=new QPushButton(translated(catalog_,"#LOC_Button_Browse"),holder);line->addWidget(browse);connect(browse,&QPushButton::clicked,this,[this,i,entry](){auto path=QFileDialog::getOpenFileName(this,translated(catalog_,"#LOC_Common_File"));if(!path.isEmpty()){job_["overrides"][i]["value"]=path.toStdString();entry->setText(path);}});}auto unit=field.value("unit",std::string{});if(!unit.empty())line->addWidget(new QLabel(translated(catalog_,unit),holder));}
        auto reference=custom_reference_key(key);if(!reference.empty()){
            auto* base=new ReferenceButton(holder,{{translated(catalog_,"#LOC_UI_TailBase"),"Tail"},{translated(catalog_,"#LOC_UI_NoseBase"),"Nose"}});base->setObjectName(QString("custom.run.reference.%1").arg(i));base->setValue(QString::fromStdString(position_reference(spec.value("reference",setting_value(baseline_,reference)),reference)));line->addWidget(base);
            base->changed=[this,i](const QString& value){job_["overrides"][i]["reference"]=value.toStdString();};
        }
        line->addStretch();rows_->setCellWidget(row,2,holder);auto* remove=remove_button(rows_,catalog_);remove->setObjectName(QString("custom.run.remove.%1").arg(i));rows_->setCellWidget(row,3,centered_cell(remove));connect(remove,&QToolButton::clicked,this,[this,i](){job_["overrides"].erase(job_["overrides"].begin()+i);rebuild();});rows_->setRowHeight(row,ui_pixels(this,UiMetrics::row_height));
    }no_default_buttons(this);ui_spacing(rows_);
    rows_->setFixedHeight(5*ui_pixels(this,UiMetrics::row_height)+rows_->horizontalHeader()->sizeHint().height()+2*rows_->frameWidth());rows_->parentWidget()->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);
    int valueWidth=0;for(int row=0;row<rows_->rowCount();++row)valueWidth=std::max(valueWidth,rows_->cellWidget(row,2)->minimumSizeHint().width());
    rows_->setMinimumWidth(rows_->columnWidth(0)+rows_->columnWidth(1)+valueWidth+rows_->columnWidth(3)+2*rows_->frameWidth()+rows_->style()->pixelMetric(QStyle::PM_ScrollBarExtent));
    layout()->invalidate();setMinimumWidth(std::max(ui_pixels(this,760),layout()->minimumSize().width()));
}
void CustomRunEditor::build_output(){WidgetUpdateGuard updates(output_body_);
    if(output_files_){output_layout_->removeWidget(output_files_);delete output_files_;}output_toggles_.clear();
    output_files_=output_file_groups(output_body_,schema_,application_layout(),catalog_,{mode_->currentData().toString()},baseline_.value("__runtime",Json::object()).value("developer_mode",false),
        [this](const std::string& key,Toggle* toggle){output_toggles_[QString::fromStdString(key)]=toggle;connect(toggle,&QToolButton::toggled,this,[this,key](bool value){output_state_[key]=value;});},
        [this](QVBoxLayout* layout,const std::string& mode,const std::string& group){if(mode=="Single"&&group=="CustomOutput")layout->addWidget(new CustomOutputList(layout->parentWidget(),application_layout(),catalog_,[this](){auto current=baseline_;try{auto draft=job_;draft["override_output"]=false;draft["mode"]=mode_->currentData().toString().toStdString();current=custom_effective_state(schema_,baseline_,draft);}catch(const std::exception&){}current.update(custom_output_settings(schema_,output_state_));return current;},[this](const std::string& value){output_state_["out.custom_outputs"]=value;if(history_)history_->record();}));});
    output_layout_->addWidget(output_files_);ui_spacing(output_files_);refresh_output();
}
void CustomRunEditor::refresh_output(){
    output_body_->setVisible(override_output_->isChecked());
    for(auto it=output_toggles_.begin();it!=output_toggles_.end();++it){QSignalBlocker block(it.value());it.value()->setChecked(output_state_.value(it.key().toStdString(),false));}
}
void CustomRunEditor::save(){
    if(auto* focused=qobject_cast<QLineEdit*>(QApplication::focusWidget()))focused->clearFocus();job_["name"]=name_->text().trimmed().toStdString();job_["mode"]=mode_->currentData().toString().toStdString();
    job_["override_output"]=override_output_->isChecked();job_["output_settings"]=custom_output_settings(schema_,output_state_);
    try{auto saved=normalize_custom_job(schema_,job_);validate_custom_jobs(schema_,baseline_,Json::array({saved}),false);custom_effective_state(schema_,baseline_,saved);job_=std::move(saved);accept();}catch(const std::exception& e){error_->setText(error_text(catalog_,e.what()));}
}
}

