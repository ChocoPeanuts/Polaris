// The design calculations: the fin optimisation beside the fin sets, and the parachute page.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
namespace polaris::desktop {
namespace {
class DesignPreview:public QWidget {
public:
    explicit DesignPreview(QWidget* parent,QSize extent):QWidget(parent),extent_(extent){}
    // Re-render at the on-screen pixel size instead of shrinking the export bitmap, which dropped thin lines and text.
    void setRenderer(std::function<QImage(QSize)> render){render_=std::move(render);image_={};update();}
    QSize sizeHint()const override{return {600,height(600)};}
protected:
    // The height follows the width given; tabs and sections do not carry a height for a width.
    void resizeEvent(QResizeEvent* event)override{QWidget::resizeEvent(event);if(const int wanted=height(std::min(width(),ui_pixels(this,900)));wanted!=QWidget::height())setFixedHeight(wanted);}
    void paintEvent(QPaintEvent*)override{QPainter painter(this);painter.fillRect(rect(),Qt::white);if(!render_)return;auto size=extent_.scaled(this->size(),Qt::KeepAspectRatio);if(size.isEmpty())return;
        const double ratio=devicePixelRatioF();const QSize pixels(qRound(size.width()*ratio),qRound(size.height()*ratio));if(image_.size()!=pixels){image_=render_(pixels);image_.setDevicePixelRatio(ratio);}
        painter.drawImage(QPoint((width()-size.width())/2,(QWidget::height()-size.height())/2),image_);}
private:int height(int width)const{return width*extent_.height()/extent_.width();}
    QSize extent_;QImage image_;std::function<QImage(QSize)> render_;
};
}
void Window::build_design_page(QVBoxLayout* layout,int kind){
    const bool fins=fin_page(kind);const QString name=kind==Parachute?"parachute":kind==PayloadFins?"payload":"vehicle";auto& view=designs_[kind];auto* pane=layout->parentWidget();auto* actions=new QWidget(pane);actions->setObjectName("design."+name+".actions");auto* grid=new QGridLayout(actions);grid->setContentsMargins(12,12,12,12);grid->setHorizontalSpacing(12);grid->setVerticalSpacing(8);grid->setColumnStretch(0,1);grid->setColumnStretch(1,1);
    view.progress=new StableProgressBar(actions);view.progress->setFixedHeight(ui_pixels(this,18));view.progress->setRange(0,1000);view.progress->setTextVisible(false);grid->addWidget(view.progress,0,0,1,2);view.status=new QLabel(translated(catalog_,"#LOC_Status_Ready"),actions);view.status->setWordWrap(true);view.status->setObjectName("design."+name+".status");grid->addWidget(view.status,1,0,1,2);view.run=new QPushButton(translated(catalog_,"#LOC_Button_Run"),actions);view.run->setObjectName("design."+name+".run");grid->addWidget(view.run,2,0,1,2);view.apply=new QPushButton(translated(catalog_,"#LOC_Button_ImportResult"),actions);view.apply->setObjectName("design."+name+".apply");view.export_button=new QPushButton(translated(catalog_,"#LOC_Button_ExportResult"),actions);view.apply->setEnabled(false);view.export_button->setEnabled(false);grid->addWidget(view.apply,3,0);grid->addWidget(view.export_button,3,1);
    layout->addWidget(actions);
    connect(view.run,&QPushButton::clicked,this,[this,kind](){design(kind);});connect(view.apply,&QPushButton::clicked,this,[this,kind](){design_apply(kind);});connect(view.export_button,&QPushButton::clicked,this,[this,kind](){design_export(kind);});
    auto* results=new QGroupBox(translated(catalog_,fins?"#LOC_FinDesign_Compare_Title":"#LOC_Common_DesignResult_Title"),pane);results->setObjectName("design."+name+".results");auto* cells=new QGridLayout(results);cells->setContentsMargins(10,20,10,10);cells->setHorizontalSpacing(20);cells->setVerticalSpacing(8);layout->addWidget(results);
    if(fins){
        auto cell=[&](const QString& text,int row,int column){auto* made=new QLabel(text,results);if(column)made->setAlignment(Qt::AlignRight|Qt::AlignVCenter);cells->addWidget(made,row,column);return made;};
        cell(translated(catalog_,"#LOC_FinDesign_Before"),0,1);cell(translated(catalog_,"#LOC_FinDesign_After"),0,2);int row=1;
        for(const auto& item:output_.at("design_results").at("fin_items")){const auto key=QString::fromStdString(item.at("path"));cell(translated(catalog_,item.at("label")),row,0);for(auto [column,labels]:{std::pair{1,&view.before},{2,&view.values}}){auto* made=cell("---",row,column);made->setMinimumWidth(made->fontMetrics().horizontalAdvance(QString(14,'0')));(*labels)[key]=made;}++row;}
        cells->setColumnStretch(3,1);
    }else{int i=0;for(const auto& item:output_.at("design_results").at("parachute_result_items")){auto* label=new QLabel(translated(catalog_,item.at("label")),results);label->setToolTip(translated(catalog_,item.at("tooltip")));cells->addWidget(label,i/2,(i%2)*2);auto* value=new QLabel("---",results);view.values[QString::fromStdString(item.at("key"))]=value;cells->addWidget(value,i/2,(i%2)*2+1);++i;}cells->setColumnStretch(1,1);cells->setColumnStretch(3,1);}
    {int i=0;for(const char* title:fins?std::initializer_list<const char*>{"#LOC_Barrowman_Preview_FinBlueprint"}:std::initializer_list<const char*>{"#LOC_ParachuteDesign_Preview_Overview","#LOC_ParachuteDesign_Preview_Pattern"}){auto* group=new QGroupBox(translated(catalog_,title),pane);auto* content=new QVBoxLayout(group);auto* preview=new DesignPreview(group,design_picture_size(fins,fins||i==1));preview->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);content->addWidget(preview);view.previews[i++]=preview;layout->addWidget(group);}}
    view.worker=new QFutureWatcher<Json>(this);connect(view.worker,&QFutureWatcher<Json>::finished,this,[this,kind](){auto& v=designs_[kind];v.result=v.worker->result();v.run->setText(translated(catalog_,"#LOC_Button_Run"));v.run->setEnabled(true);if(fin_page(kind))refresh_structure();else refresh_design(kind);});
}
// The optimisation tab beside the fin sets of a body: the set to design, its material, the ranges and the conditions, then the result.
void Window::build_fin_design(QVBoxLayout* layout,bool payload){
    auto& view=designs_[payload?PayloadFins:VehicleFins];auto* pane=layout->parentWidget();auto* line=new QHBoxLayout;line->setSpacing(12);line->addWidget(new QLabel(translated(catalog_,"#LOC_FinDesign_Set_Label"),pane));
    QList<QPair<QString,QString>> sets;for(const auto& id:fin_set_ids())sets.push_back({translated(catalog_,fin_set_title(id)),QString::fromStdString(id)});view.set=new ChoiceButtons(pane,sets);view.set->setObjectName(payload?"design.payload.set":"design.vehicle.set");view.set->setValue(QString::fromStdString(view.fin));
    view.set->changed=[this,payload](const QString& id){choose_fin(payload,id.toStdString());};line->addWidget(view.set);line->addStretch();layout->addLayout(line);
    view.note=new QLabel(pane);view.note->setWordWrap(true);view.note->setProperty("muted",true);layout->addWidget(view.note);
    // The settings of the payload are its own, under the same names.
    Json nodes=output_.at("design_results").at("fin_inputs");std::function<void(Json&)> own=[&](Json& node){if(node.is_array()){for(auto& each:node)own(each);return;}for(const char* key:{"key","key_min","key_max"})if(node.contains(key))node[key]="payload."+node.at(key).get<std::string>();for(const char* key:{"children","items"})if(node.contains(key))own(node[key]);};if(payload)own(nodes);
    render_nodes(layout,nodes);build_design_page(layout,payload?PayloadFins:VehicleFins);
}
void Window::choose_fin(bool payload,const std::string& id){
    auto& view=designs_[payload?PayloadFins:VehicleFins];if(view.worker&&view.worker->isRunning()){view.set->setValue(QString::fromStdString(view.fin));return;}if(view.fin!=id)view.result=Json::object();view.fin=id;if(view.set)view.set->setValue(QString::fromStdString(id));structure_timer_.start(0);
}
void Window::design(int kind){
    auto& view=designs_[kind];if(view.worker->isRunning()){view.cancel->store(true);view.run->setEnabled(false);return;}commit_focused_edit();if(auto* focus=qobject_cast<QLineEdit*>(QApplication::focusWidget()))focus->clearFocus();view.cancel=std::make_shared<std::atomic<bool>>(false);view.input=state_;view.applied=Json::object();view.result=Json::object();view.apply->setEnabled(false);view.export_button->setEnabled(false);view.progress->setValue(0);view.status->setText(translated(catalog_,"#LOC_Status_DesignRunning"));view.run->setText(translated(catalog_,"#LOC_Simulation_StopButton"));auto input=view.input;auto schema=schema_;auto cancelled=view.cancel;QPointer<Window> self(this);
    const FinTarget target{kind==PayloadFins,view.fin};
    view.worker->setFuture(QtConcurrent::run([schema,input,cancelled,self,kind,target](){try{return fin_page(kind)?fin_design(schema,input,target,[cancelled](){return cancelled->load();},[self,kind](double fraction){if(self)QMetaObject::invokeMethod(self,[self,kind,fraction](){if(self)self->designs_[kind].progress->setValue(int(fraction*1000));},Qt::QueuedConnection);}):parachute_design(schema,input);}catch(const std::exception& e){return Json{{"success",false},{"error",e.what()}};}}));
}
void Window::invalidate_design(const QString& key){for(int i=0;i<DesignCount;++i)if(fin_page(i)?fin_design_input(key.toStdString(),i==PayloadFins):key.startsWith("pd.")){auto& v=designs_[i];if(v.apply)v.apply->setEnabled(false);if(v.export_button)v.export_button->setEnabled(false);}}
bool Window::design_matches(int kind,const Json& input)const{
    if(input.empty())return false;for(auto it=state_.begin();it!=state_.end();++it)if((fin_page(kind)?fin_design_input(it.key(),kind==PayloadFins):it.key().rfind("pd.",0)==0)&&input.value(it.key(),Json{})!=it.value())return false;return true;
}
// A finished design whose inputs are still those on screen, or those it wrote.
bool Window::design_current(int kind)const{
    const auto& view=designs_[kind];if(!(fin_page(kind)?view.result.value("success",false):view.result.contains("simulator_cds_m2")))return false;return design_matches(kind,view.input)||design_matches(kind,view.applied);
}
void Window::refresh_design(int kind){
    auto& v=designs_[kind];const bool ok=design_current(kind),same=ok||design_matches(kind,v.input);v.apply->setEnabled(ok);v.export_button->setEnabled(ok&&(!v.export_worker||!v.export_worker->isRunning()));
    const auto error=v.result.value("error",std::string{}),fields=std::string(input_error_prefix);QString text;
    if(ok)text=translated(catalog_,"#LOC_Status_DesignComplete");else if(v.result.empty())text=translated(catalog_,"#LOC_Status_Ready");else if(!same)text=translated(catalog_,"#LOC_DesignError_Stale");
    else if(error.rfind(fields,0)==0)text=input_error_message(input_error_names({error.substr(fields.size())}));else text=error.empty()?translated(catalog_,"#LOC_DesignError_NoSolution"):result_error(catalog_,v.result);
    v.status->setText(text);v.progress->setValue(ok?1000:0);for(auto* label:v.values)label->setText("---");if(!ok){for(auto* preview:v.previews)if(preview)static_cast<DesignPreview*>(preview)->setRenderer({});return;}
    if(fin_page(kind)){static_cast<DesignPreview*>(v.previews[0])->setRenderer([result=v.result](QSize size){return design_picture(result,true,true,size);});return;}
    auto fmt=[](const Json& value,const QString& unit={},double scale=1.){return value.is_number()?QString::number(value.get<double>()*scale,'g',6)+(unit.isEmpty()?QString{}:" "+unit):QString("---");};
    for(const auto& item:output_.at("design_results").at("parachute_result_items"))v.values[QString::fromStdString(item.at("key"))]->setText(fmt(v.result.value(item.at("value").get<std::string>(),Json{}),QString::fromStdString(item.at("unit")),item.value("scale",1.)));for(int i=0;i<2;++i)static_cast<DesignPreview*>(v.previews[i])->setRenderer([result=v.result,i](QSize size){return design_picture(result,false,i==1,size);});
}
// The columns before and after. Without a finished design the first one shows the body as entered.
void Window::refresh_fin_design(bool payload){
    const int kind=payload?PayloadFins:VehicleFins;auto& v=designs_[kind];if(!v.run||v.worker->isRunning())return;refresh_design(kind);const bool ok=design_current(kind);Json before,after=ok?v.result.at("best"):Json();
    if(ok)before=v.result.at("before");else try{before=fin_design_now(schema_,state_,{payload,v.fin});}catch(const std::exception&){}
    bool on=false;const auto sets=fin_sets(ok?v.input:state_,payload);for(const auto& set:*sets)on|=set.at("id")==v.fin;v.note->setText(translated(catalog_,on?"#LOC_FinDesign_Included":"#LOC_FinDesign_Excluded").replace("<<1>>",translated(catalog_,fin_set_title(v.fin))));
    auto show=[](const Json& side,const std::string& path,const QString& unit,double scale,int decimals){const Json::json_pointer at(path);if(side.is_null()||!side.contains(at)||!side.at(at).is_number())return QString("---");return QString::number(side.at(at).get<double>()*scale,'f',decimals)+(unit.isEmpty()?QString{}:" "+unit);};
    for(const auto& item:output_.at("design_results").at("fin_items")){const auto path=item.at("path").get<std::string>();const auto key=QString::fromStdString(path),unit=QString::fromStdString(item.at("unit"));const double scale=item.at("scale");const int decimals=item.at("decimals");v.before[key]->setText(show(before,path,unit,scale,decimals));v.values[key]->setText(show(after,path,unit,scale,decimals));}
    // Beside the ranges: the dimensions; the trailing edge in the form its range is entered in.
    const bool angle=state_.at(std::string(fin_design_prefix(payload))+"trailing_edge_mode")=="angle";
    auto* pane=v.run->parentWidget()->parentWidget();const auto middles=pane->findChildren<QWidget*>("range.middle");int wide=0;for(auto* each:middles)if(each->layout())wide=std::max(wide,each->layout()->sizeHint().width());for(auto* each:middles)if(each->width()!=wide||each->minimumWidth()!=wide)each->setFixedWidth(wide);// The columns line up.
    for(auto* label:pane->findChildren<QLabel*>("range.value")){auto name=label->property("result").toString().toStdString();const bool turned=angle&&name=="trailing_edge_axial_m";if(turned)name="sweep_deg";label->setText(show(label->property("after").toBool()?after:before,"/fin/"+name,{},turned?1:1000,turned?2:1));}
}
// The designed fins over the present ones, while the optimisation tab shows a result that was not taken over yet.
std::optional<FinOverlay> Window::fin_overlay()const{
    auto* bodies=findChild<QTabWidget*>("structure.bodies");if(!bodies)return {};const bool payload=bodies->currentIndex()==1;const int kind=payload?PayloadFins:VehicleFins;const auto& v=designs_[kind];auto* tabs=findChild<QTabWidget*>(payload?"structure.fins.payload":"structure.fins.vehicle");
    if(!v.run||v.worker->isRunning()||!tabs||tabs->currentIndex()!=int(fin_set_ids().size())||!design_current(kind)||!design_matches(kind,v.input))return {};
    auto shape=[](const Json& fin){FinShape f;f.count=fin.at("count");f.thickness=fin.at("thickness_m");f.root=fin.at("root_chord_m");f.tip=fin.at("tip_chord_m");f.trailing=fin.at("trailing_edge_axial_m");f.span=fin.at("span_m");f.offset=fin.at("offset_tail_m");f.azimuth=fin.at("azimuth_deg").get<double>()*pi/180;return f;};
    const auto &best=v.result.at("best"),&conf=best.at("configuration");FinOverlay r;r.payload=payload;r.id=v.fin;r.fin=shape(best.at("fin"));r.cg=conf.at("launch_cg_tail_m");r.cp=best.at("aerodynamics").at("cp_tail_m");r.margin=conf.at("stability_margin_percent");return r;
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
void Window::design_apply(int kind){try{
    // Choose the target if there are several, then list only the values that change, as text (current -> design).
    const bool fins=fin_page(kind);auto& v=designs_[kind];std::vector<std::pair<QString,Json>> targets;
    if(fins)targets={{QString{},fin_design_values(schema_,v.result,design_matches(kind,v.input)?state_:v.input)}};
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
    auto* chooser=new QWidget(&dialog);auto* row=new QHBoxLayout(chooser);row->setContentsMargins(0,0,0,0);row->addWidget(new QLabel(translated(catalog_,"#LOC_Design_Target_Label"),chooser));QList<QPair<QString,QString>> options;for(size_t i=0;i<targets.size();++i)options.push_back({targets[i].first,QString::number(i)});
    auto* target=dropdown(chooser,options,"0",0,false);row->addWidget(target,1);layout->addWidget(chooser);chooser->setVisible(targets.size()>1);
    auto* message=new QLabel(&dialog);message->setWordWrap(true);message->setMinimumWidth(ui_pixels(&dialog,440));message->setMaximumWidth(ui_pixels(&dialog,620));message->setTextInteractionFlags(Qt::TextSelectableByMouse);layout->addWidget(message);
    auto* buttons=new QHBoxLayout;buttons->setSpacing(12);auto* ok=new QPushButton(translated(catalog_,"#LOC_Button_OK"),&dialog);auto* cancel=new QPushButton(translated(catalog_,"#LOC_Button_Cancel"),&dialog);ok->setDefault(true);buttons->addWidget(ok,1);buttons->addWidget(cancel,1);layout->addLayout(buttons);
    connect(ok,&QPushButton::clicked,&dialog,&QDialog::accept);connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);
    Json chosen;auto refresh=[&](){chosen=Json::object();
        Json values;try{values=rounded(targets.at(size_t(std::max(0,target->currentIndex()))).second);}catch(const std::exception& e){message->setText(error_text(catalog_,e.what()));ok->setEnabled(false);dialog.adjustSize();return;}
        QString text=translated(catalog_,"#LOC_Dialog_ImportDesign_Message");
        for(auto it=values.begin();it!=values.end();++it){if(same(it.key(),it.value()))continue;chosen[it.key()]=it.value();if(it.key()==fin_off_key(false)||it.key()==fin_off_key(true))continue;
            if(it.key()==fin_list_key(false)||it.key()==fin_list_key(true)){auto lines=fin_change_text(catalog_,*fin_sets(state_,it.key()==fin_list_key(true)),Json::parse(it.value().get<std::string>()));if(fins&&it.key()==fin_list_key(true))lines.replace("\n","\n"+translated(catalog_,"#LOC_Common_Payload_Label")+" / ");text+=lines;continue;}
            const auto& field=schema_.field(it.key());auto unit=QString::fromStdString(field.value("unit",std::string{}));
            auto show=[&](const Json& x){if(x.is_boolean())return translated(catalog_,x.get<bool>()?"#LOC_Common_On":"#LOC_Common_Off");if(field.value("base_selector",false)&&x.is_string())return translated(catalog_,x=="Nose"?"#LOC_UI_NoseBase":"#LOC_UI_TailBase");if(field.contains("choice_keys")&&x.is_string()&&field.at("choice_keys").contains(x.get<std::string>()))return translated(catalog_,field.at("choice_keys").at(x.get<std::string>()));return numeric_text(x);};
            text+="\n"+(fins&&it.key().rfind("payload.",0)==0?translated(catalog_,"#LOC_Common_Payload_Label")+" / ":QString{})+translated(catalog_,field.at("label_key"))+": "+show(state_.at(it.key()))+" → "+show(it.value())+(unit.isEmpty()||unit=="-"||!(field.at("type")=="float"||field.at("type")=="int")?QString{}:" "+unit);}
        if(chosen.empty())text=translated(catalog_,"#LOC_Design_NoChanges");message->setText(text);ok->setEnabled(!chosen.empty());dialog.adjustSize();};
    connect(target,&QComboBox::currentIndexChanged,&dialog,[&](int){refresh();});refresh();ui_spacing(&dialog);
    if(dialog.exec()!=QDialog::Accepted||chosen.empty())return;apply_values(chosen);if(fins){v.applied=state_;structure_timer_.start(0);}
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
void Window::design_export(int kind){
    const bool fins=fin_page(kind);auto& view=designs_[kind];if(view.export_worker&&view.export_worker->isRunning())return;
    auto result=view.result;auto settings=ui_settings();
    std::string prefix=fins?"barrowman":"parachute_design";
    auto directory=QString::fromStdString(settings.value(prefix+"_export_directory",QDir::homePath().toStdString()));
    auto name=QString::fromStdString(settings.value(prefix+"_export_name",std::string(fins?"FinDesign":"Parachute")));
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
    bool debug=settings.value("developer_mode",false);view.export_button->setEnabled(false);auto* worker=new QFutureWatcher<Json>(this);view.export_worker=worker;connect(worker,&QFutureWatcher<Json>::finished,this,[this,worker,kind,result](){auto response=worker->result();worker->deleteLater();auto& view=designs_[kind];view.export_worker=nullptr;if(response.contains("path")&&view.result==result)view.status->setText(QString::fromStdString(response.at("path")));else if(response.contains("error"))QMessageBox::warning(this,translated(catalog_,"#LOC_Button_ExportResult"),error_text(catalog_,response.at("error").get<std::string>()));view.export_button->setEnabled(design_current(kind));});worker->setFuture(QtConcurrent::run([=](){try{return Json{{"path",export_design(result,fins,directory,name,debug).toStdString()}};}catch(const std::exception& e){return Json{{"error",e.what()}};}}));
}
}
