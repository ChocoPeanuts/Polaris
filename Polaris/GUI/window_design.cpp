// The design pages: Barrowman optimisation and parachute.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
namespace polaris::desktop {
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
    auto& v=designs_[barrowman?0:1];const bool ok=design_current(barrowman);v.apply->setEnabled(ok);v.export_button->setEnabled(ok&&(!v.export_worker||!v.export_worker->isRunning()));v.status->setText(ok?translated(catalog_,"#LOC_Status_DesignComplete"):v.result.contains("error")?result_error(catalog_,v.result):translated(catalog_,"#LOC_DesignError_NoSolution"));if(ok)v.progress->setValue(1000);for(auto* label:v.values)label->setText("---");if(!ok){for(auto* preview:v.previews)if(preview)static_cast<DesignPreview*>(preview)->setRenderer({});return;}if(barrowman)for(int i=0;i<2;++i)static_cast<DesignPreview*>(v.previews[i])->setRenderer([result=v.result,i](QSize size){return design_picture(result,true,i==0,size);});
    auto fmt=[](const Json& value,const QString& unit={},double scale=1.){return value.is_number()?QString::number(value.get<double>()*scale,'g',6)+(unit.isEmpty()?QString{}:" "+unit):QString("---");};
    if(!barrowman){for(const auto& item:output_.at("design_results").at("parachute_result_items"))v.values[QString::fromStdString(item.at("key"))]->setText(fmt(v.result.value(item.at("value").get<std::string>(),Json{}),QString::fromStdString(item.at("unit")),item.value("scale",1.)));for(int i=0;i<2;++i)static_cast<DesignPreview*>(v.previews[i])->setRenderer([result=v.result,i](QSize size){return design_picture(result,false,i==1,size);});return;}
    design_result_=v.result;auto best=v.result.at("best"),fin=best.at("fin"),aero=best.at("aerodynamics"),conf=best.at("configuration"),drag=best.value("fin_drag",Json::object());auto put=[&](const char* name,const Json& object,const char* key,const QString& unit={},double scale=1.){if(v.values.contains(name))v.values[name]->setText(fmt(object.value(key,Json{}),unit,scale));};
    for(auto pair:std::array<std::pair<const char*,const char*>,10>{{{"root","root_chord_m"},{"tip","tip_chord_m"},{"leading","leading_edge_chord_m"},{"trailing","trailing_edge_axial_m"},{"span","span_m"},{"offset","offset_tail_m"},{"thickness","thickness_m"},{"fin_cg","cg_tail_m"},{"fin_cp","cp_tail_m"},{"sweep","sweep_deg"}}})put(pair.first,fin,pair.second,pair.first==std::string("sweep")?"deg":"mm",pair.first==std::string("sweep")?1.:1000.);
    put("mass",conf,"mass_kg","kg");put("cg",conf,"cg_tail_m","mm",1000);put("fst",conf,"fst_percent","%");put("cp",aero,"cp_tail_m","mm",1000);put("cna",aero,"cna_total","1/rad");put("cmq",aero,"cmq");put("clp",aero,"clp");put("flutter",aero,"flutter_velocity_m_s","m/s");put("fin_mass",fin,"mass_one_kg","kg");put("fin_mass_total",fin,"mass_kg","kg");put("fin_area_one",fin,"area_one_m2","m²");put("fin_cna",fin,"cna","1/rad");put("fin_count",v.result.at("geometry"),"fin_count",translated(catalog_,"#LOC_Common_CountUnit"));double count=v.result["geometry"]["fin_count"];if(count>0){v.values["fin_cna_one"]->setText(fmt(fin.value("cna",Json{}),"1/rad",2/count));v.values["fin_area_total"]->setText(fmt(fin.value("area_one_m2",Json{}),"m²",count));}
    for(auto pair:std::array<std::pair<const char*,const char*>,7>{{{"drag_coefficient","cd_mean"},{"friction_drag","cd_friction"},{"induced_drag","cd_induced_mean"},{"drag_force","drag_force_mean_n"},{"drag_coefficient_max","cd_max"},{"drag_force_max","drag_force_max_n"},{"drag_mach","mach"}}})put(pair.first,pair.first==std::string("drag_mach")?v.result.value("drag_conditions",Json::object()):drag,pair.second,std::string(pair.first).find("force")!=std::string::npos?"N":"");
}
// The lines of the list of changes for the fins of a body.
static QString fin_change_text(const Json& catalog,const Json& before,const Json& after){
    QString text;auto name=[&](const Json& set){return "\n"+translated(catalog,fin_set_title(set.at("id")));};auto find=[](const Json& sets,const Json& id){return std::find_if(sets.begin(),sets.end(),[&](const Json& set){return set.at("id")==id;});};
    for(const auto& set:before)if(find(after,set.at("id"))==after.end())text+=name(set)+": "+translated(catalog,"#LOC_Common_Off");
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
    if(barrowman){auto vehicle=barrowman_simulation_values(v.result,state_);Json payload=Json::object();for(auto it=vehicle.begin();it!=vehicle.end();++it)payload["payload."+it.key()]=it.value();
        vehicle.update(barrowman_shape_values(v.result,state_,false));payload.update(barrowman_shape_values(v.result,state_,true));
        targets={{translated(catalog_,"#LOC_Common_Vehicle_Label"),vehicle},{translated(catalog_,"#LOC_Common_Payload_Label"),payload},{translated(catalog_,"#LOC_Barrowman_Page_Title")+" / "+translated(catalog_,"#LOC_Common_UpperFins_Title"),barrowman_upper_fin_values(v.result,state_)}};
        for(bool of_payload:{false,true}){const auto sets=fin_sets(state_,of_payload);for(const auto& set:*sets)
            targets.push_back({translated(catalog_,of_payload?"#LOC_Common_Payload_Label":"#LOC_Common_Vehicle_Label")+" / "+translated(catalog_,fin_set_title(set.at("id"))),barrowman_fin_set_values(v.result,state_,of_payload,set.at("id"))});}}
    else{const auto& cds=v.result.at("simulator_cds_m2");Json main={{"para.first_cds",cds}};
        // With the detailed main-parachute model on, the design also gives its canopy (inflated) diameter and effective line length.
        Json payload={{"payload.para.cds",cds}};
        for(auto [values,body]:{std::pair<Json*,std::string>{&main,"para."},{&payload,"payload.para."}})if(state_.value(body+"detailed_enabled",Json(false))==true){
            (*values)[body+"canopy_diameter"]=v.result.at("projected_diameter_m").get<double>()*1000;(*values)[body+"line_length"]=v.result.at("line_length_m").get<double>()*1000;}
        targets={{translated(catalog_,"#LOC_Common_MainParachute_Label"),main},
        {translated(catalog_,"#LOC_Common_SecondParachuteName_Label"),Json{{"para.second_cds",cds}}},{translated(catalog_,"#LOC_Common_Payload_Label"),payload},{translated(catalog_,"#LOC_Common_Payload_Label")+" / "+translated(catalog_,"#LOC_Common_SecondParachuteName_Label"),Json{{"payload.para.second_cds",cds}}}};}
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
        Json values;try{values=rounded(targets.at(size_t(std::max(0,target->currentIndex()))).second);}catch(const std::exception& e){message->setText(error_text(catalog_,e.what()));ok->setEnabled(false);dialog.adjustSize();return;}
        QString text=translated(catalog_,"#LOC_Dialog_ImportDesign_Message");
        for(auto it=values.begin();it!=values.end();++it){if(same(it.key(),it.value()))continue;chosen[it.key()]=it.value();if(it.key()==fin_off_key(false)||it.key()==fin_off_key(true))continue;
            if(it.key()==fin_list_key(false)||it.key()==fin_list_key(true)){auto lines=fin_change_text(catalog_,*fin_sets(state_,it.key()==fin_list_key(true)),Json::parse(it.value().get<std::string>()));if(it.key()==fin_list_key(true)&&values.contains(fin_list_key(false)))lines.replace("\n","\n"+translated(catalog_,"#LOC_Common_Payload_Label")+" / ");text+=lines;continue;}
            const auto& field=schema_.field(it.key());auto unit=QString::fromStdString(field.value("unit",std::string{}));
            auto show=[&](const Json& x){if(x.is_boolean())return translated(catalog_,x.get<bool>()?"#LOC_Common_On":"#LOC_Common_Off");if(field.value("base_selector",false)&&x.is_string())return translated(catalog_,x=="Nose"?"#LOC_UI_NoseBase":"#LOC_UI_TailBase");if(field.contains("choice_keys")&&x.is_string()&&field.at("choice_keys").contains(x.get<std::string>()))return translated(catalog_,field.at("choice_keys").at(x.get<std::string>()));return numeric_text(x);};
            text+="\n"+translated(catalog_,field.at("label_key"))+": "+show(state_.at(it.key()))+" → "+show(it.value())+(unit.isEmpty()||unit=="-"||!(field.at("type")=="float"||field.at("type")=="int")?QString{}:" "+unit);}
        if(chosen.empty())text=translated(catalog_,"#LOC_Design_NoChanges");message->setText(text);ok->setEnabled(!chosen.empty());dialog.adjustSize();};
    connect(target,&QComboBox::currentIndexChanged,&dialog,[&](int){refresh();});refresh();ui_spacing(&dialog);
    if(dialog.exec()!=QDialog::Accepted||chosen.empty())return;apply_values(chosen);
    // Mark the values written by the design until each is edited or diverges; kept in the user cache across restarts.
    for(auto it=chosen.begin();it!=chosen.end();++it)design_applied_[it.key()]=it.value();refresh_design_marks();request_cache_save();
}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Common_Settings_Label"),error_text(catalog_,e.what()));}}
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
    bool debug=settings.value("developer_mode",false);view.export_button->setEnabled(false);auto* worker=new QFutureWatcher<Json>(this);view.export_worker=worker;connect(worker,&QFutureWatcher<Json>::finished,this,[this,worker,barrowman,result](){auto response=worker->result();worker->deleteLater();auto& view=designs_[barrowman?0:1];view.export_worker=nullptr;if(response.contains("path")&&view.result==result)view.status->setText(QString::fromStdString(response.at("path")));else if(response.contains("error"))QMessageBox::warning(this,translated(catalog_,"#LOC_Button_ExportResult"),error_text(catalog_,response.at("error").get<std::string>()));view.export_button->setEnabled(design_current(barrowman));});worker->setFuture(QtConcurrent::run([=](){try{return Json{{"path",export_design(result,barrowman,directory,name,debug).toStdString()}};}catch(const std::exception& e){return Json{{"error",e.what()}};}}));
}
}
