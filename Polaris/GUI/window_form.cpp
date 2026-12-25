// Makes the input fields of a page and keeps them in step with the state.
#include "GUI/window_parts.hpp"
#include <QStyleOptionSlider>
namespace polaris::desktop {
void Window::refresh_enabled(){auto b=[&](const char* key){auto v=state_.value(key,Json(false));return v.is_boolean()?v.get<bool>():v==1;};auto mode=state_.value("sim.mode",std::string("Single"));
    auto rules=Json::object();auto enable=[&](const char* key,bool value){rules[key]=value;};
    // Input availability follows the selected input method or model only (constant/file, timer/altitude, auto/manual, the engine mode, ...).
    // Switches that only choose whether a feature is used (wind, parachute, payload, propulsion, ...) never lock inputs, so conditions
    // can be prepared before use; the calculation ignores the inputs of features that are off. Exceptions by request: the reference
    // pressure follows altitude correction, the fixed seed follows its switch, and the minimum time step follows the dynamic time step.
    bool engineFile=state_["engine.thrust_source"]=="File",windFile=state_["wind.model"]=="File";
    enable("engine.const_thrust",!engineFile);enable("engine.burn_time",!engineFile);enable("engine.altitude_correction",engineFile);enable("engine.reference_pressure",engineFile&&b("engine.altitude_correction"));enable("uncertainty.seed",b("uncertainty.fixed_seed_enabled"));
    enable("wind.single_direction",!windFile);enable("wind.single_speed",!windFile);// The power law also drives the Grid wind profile, so its inputs stay editable with a wind file.
    enable("uncertainty.distribution",state_["comparison.mode"]!="Input");
    enable("launch.magnetic_declination",state_["launch.magnetic_declination_mode"]=="Manual");
    for(const std::string kind:{"cd","cna","cp"}){const bool constant=state_["aero."+kind+"_source"]=="Constant";rules["aero.const_"+kind]=constant;if(kind=="cp")enable("aero.const_cp_base",constant);}
    for(const char* key:{"aero.clp","aero.cmq","aero.cnr"})rules[key]=state_["aero.damping_source"]=="Constant";
    // The engine mode decides the propellants: a solid motor has no oxidizer, and only a liquid fuel is in a tank.
    for(const std::string body:{"","payload."}){
        const auto prop=body+"prop.";const bool tank=state_[body+"engine.type"]=="Liquid",oxidizer=state_[body+"engine.type"]!="Solid";
        for(const char* key:{"oxidizer_mass_before_burn","oxidizer_mass_after_burn","oxidizer_cg_filled","oxidizer_cg_filled_base","oxidizer_tank_port","oxidizer_tank_port_base"})rules[prop+key]=oxidizer;
        for(const char* key:{"fuel_tank_port","fuel_tank_port_base"})rules[prop+key]=tank;
        for(const char* key:{"fuel_outer_diameter","fuel_inner_diameter","fuel_length"})rules[prop+key]=!tank;
    }
    // A mark at the angles a program moves: the entered one holds until its first command.
    const auto use=sil_use(state_);QSet<QString> moving;auto driven=[&](const std::string& key,bool moved){if(moved)moving<<QString::fromStdString(key);};
    driven("control.tvc_x",use.targets[SilTvcX]);driven("control.tvc_y",use.targets[SilTvcY]);driven("payload.control.tvc_x",use.targets[SilPayloadTvcX]);driven("payload.control.tvc_y",use.targets[SilPayloadTvcY]);
    for(bool payload:{false,true}){const auto sets=fin_sets(state_,payload);for(const auto& set:*sets){const auto id=set.at("id").get<std::string>();for(int i=1;i<=fin_count(set);++i)driven(fin_key(payload,id,"angle_"+std::to_string(i)),use.drives(payload,id,i));}}
    for(auto* mark:findChildren<QLabel*>("sil.mark")){bool any=false;for(const auto& key:mark->property("keys").toStringList())any|=moving.contains(key);mark->setVisible(any);}
    enable("para.first_timer_after_ignition",state_["para.mode"]=="Timer");enable("para.second_timer_after_first_deploy",state_["para.second_mode"]=="Timer");enable("para.second_open_altitude",state_["para.second_mode"]=="Altitude");
    enable("payload.separation_timer_after_ignition",state_["payload.separation_mode"]=="Timer");
    bool payloadFile=state_["payload.engine.thrust_source"]=="File";
    for(auto it=schema_.fields().begin();it!=schema_.fields().end();++it){const auto& k=it.key();
        if(k.rfind("payload.",0)!=0||k=="payload.enabled")continue;
        bool available=true;
        if(k=="payload.engine.const_thrust"||k=="payload.engine.burn_time")available=!payloadFile;
        if(k=="payload.engine.altitude_correction")available=payloadFile;
        if(k=="payload.engine.reference_pressure")available=payloadFile&&b("payload.engine.altitude_correction");
        if(k=="payload.para.open_altitude")available=state_["payload.para.mode"]=="Altitude";
        if(k=="payload.para.timer_after_separation")available=state_["payload.para.mode"]=="Timer";
        if(k=="payload.para.second_timer_after_first_deploy")available=state_["payload.para.second_mode"]=="Timer";
        if(k=="payload.para.second_open_altitude")available=state_["payload.para.second_mode"]=="Altitude";
        for(const std::string kind:{"cd","cna","cp"})if(k=="payload.aero.const_"+kind||k=="payload.aero.const_"+kind+"_base")available=state_["payload.aero."+kind+"_source"]=="Constant";
        if(k=="payload.aero.clp"||k=="payload.aero.cmq"||k=="payload.aero.cnr")available=state_["payload.aero.damping_source"]=="Constant";
        rules[k]=available&&rules.value(k,true);
    }
    for(auto* group:findChildren<QGroupBox*>()){auto key=group->property("visible_by").toString();if(!key.isEmpty())if(const auto code=key.toStdString();has_setting(state_,code)){const auto value=setting_value(state_,code),wanted=Json(group->property("visible_value").toString().toStdString());group->setVisible(wanted==""?value==true:value==wanted);}}
    // The value the shape gives, beside the choice of its source or in place of the entry.
    for(auto* stack:findChildren<QStackedWidget*>("choice.stack"))if(const auto code=stack->property("history_controller").toString().toStdString();has_setting(state_,code))stack->setCurrentIndex(std::max(0,int(stack->property("values").toStringList().indexOf(QString::fromStdString(setting_value(state_,code).get<std::string>())))));
    auto enabled=[&](const std::string& key){return rules.value(key,true);};
    for(auto it=fields_.begin();it!=fields_.end();++it)it.value()->setEnabled(enabled(it.key().toStdString()));
    // Visit the widget tree once, rather than once for every registered input.
    for(auto* button:findChildren<QPushButton*>()){auto key=button->property("enabled_by").toString();if(!key.isEmpty())button->setEnabled(enabled(key.toStdString()));}
    for(const auto& link:fileSources){bool available=reference_available(state_,link.path);for(auto* widget:fields_.values(link.source))if(auto* choice=dynamic_cast<ChoiceButtons*>(widget))choice->setChoiceEnabled("File",available);}
    if(quick_mc_)quick_mc_->setVisible(mode=="Monte Carlo");for(auto* stack:findChildren<QStackedWidget*>("output.mode.files"))stack->setCurrentIndex(mode=="Single"?0:mode=="Grid"?1:2);for(auto* stack:findChildren<QStackedWidget*>("range.trailing"))stack->setCurrentIndex(state_[stack->property("history_controller").toString().toStdString()]=="angle"?1:0);
}
namespace {
// The wheel scrolls the page and never changes the value.
class PageSlider:public QSlider{public:using QSlider::QSlider;protected:void wheelEvent(QWheelEvent* event)override{event->ignore();}};
// Slider that also reports value changes made while its signals are blocked (state sync, Undo/Redo), for an attached readout.
// The handle marks the boundary between two shares: the groove left of it (left share) is drawn in `left`, the part right of it
// (right share) in `right`. The value is the right share in steps; the appearance is inverted so the handle sits at the boundary.
// It draws its own groove and tick marks (one per step, longer at both ends and the middle): the application style sheet hides the
// native ticks and colours only one side.
class BalanceSlider:public PageSlider{public:using PageSlider::PageSlider;std::function<void(int)> changed;QColor left,right;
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
    QSlider* slider=nullptr;if(kind=="slider_entry_row"){slider=new PageSlider(Qt::Horizontal,box);slider->setFixedWidth(ui_pixels(this,150));double resolution=node.value("integer",false)?1.:node.value("resolution",.01);slider->setProperty("resolution",resolution);slider->setRange(int(std::round(node.value("from_",0.)/resolution)),int(std::round(node.value("to",1.)/resolution)));reg(slider,key);if(!node.value("entry_first",false))row->addWidget(slider);connect(slider,&QSlider::sliderPressed,this,[this,key](){history_.begin_edit(setting_store(state_,key.toStdString()));});connect(slider,&QSlider::sliderReleased,this,[this,key](){history_.finish_edit(setting_store(state_,key.toStdString()),state_);request_cache_save();});connect(slider,&QSlider::valueChanged,this,[this,key,resolution](int value){update_field(key,QString::number(value*resolution,'g',12).toStdString());});}
    if(kind=="error_field"||kind=="uncertainty_row"){auto* sign=new QLabel(translated(catalog_,"#LOC_UI_PlusMinus"),box);sign->setObjectName("sign."+key);row->addWidget(sign);variation_signs_.insert(key,sign);}
    if(type=="bool"){auto* toggle=new Toggle(box);toggle->setFixedSize(ui_pixels(this,52),ui_pixels(this,28));control=toggle;connect(toggle,&QToolButton::toggled,this,[this,key,compact](bool value){QScopedValueRollback<bool> origin(history_.quick,compact);update_field(key,value);});}
    else if(item.contains("choices")){
        QList<QPair<QString,QString>> choices;const auto& values=node.contains("choices")?node.at("choices"):item.at("choices");for(const auto& value:values){auto v=value.get<std::string>();if(code=="out.preset"&&v=="Custom")continue;// The dropdown beside it.
            choices.push_back({item.contains("choice_keys")&&item.at("choice_keys").contains(v)?translated(catalog_,item.at("choice_keys").at(v)):QString::fromStdString(v),QString::fromStdString(v)});}
        auto* choice=new ChoiceButtons(box,choices);control=choice;choice->changed=[this,key,compact](const QString& value){QScopedValueRollback<bool> origin(history_.quick,compact);update_field(key,value.toStdString());};
        if(compact){auto buttons=choice->findChildren<QToolButton*>();int buttonWidth=code=="out.preset"?ui_pixels(this,64):0;for(auto* button:buttons)buttonWidth=std::max(buttonWidth,button->fontMetrics().horizontalAdvance(button->text())+ui_pixels(this,12));for(auto* button:buttons)button->setFixedWidth(buttonWidth);choice->setFixedWidth(buttonWidth*buttons.size()+choice->layout()->spacing()*std::max(0,int(buttons.size())-1));}
    }else if(type=="datetime"||kind=="datetime_now"){auto* date=new DateTimeInput(box);date->setProperty("calendar_title",translated(catalog_,"#LOC_DatePicker_Title"));control=date;date->changed=[this,key](const QString& value){update_field(key,value.toStdString());};}
    else{
        QLineEdit* entry=(type=="float"||type=="int")?new NumericEntry(box,item,catalog_):new QLineEdit(box);control=entry;entry->setMinimumWidth(ui_pixels(this,24));int chars=12;if(item.contains("entry_max_width")&&item["entry_max_width"].is_number_integer())chars=item["entry_max_width"].get<int>();if(node.contains("width")&&node["width"].is_number_integer()){chars=node["width"].get<int>();entry->setProperty("numeric_characters",chars);}if(!full)entry->setFixedWidth(entry->fontMetrics().horizontalAdvance(QString(chars,'0'))+ui_pixels(this,14));entry->installEventFilter(this);if(type=="path")full_value_tooltip(entry);
        if(key.endsWith("bw.fin_count")||key.endsWith("/count"))if(auto* numeric=dynamic_cast<NumericEntry*>(entry))numeric->extra_validation=[this](double value){return std::floor(value)==value?QString{}:translated(catalog_,"#LOC_Input_Integer");};
        connect(entry,&QLineEdit::textEdited,this,[this,key,entry](const QString& value){const auto code=key.toStdString();if(history_replaying_||!has_setting(state_,code))return;history_.begin_edit(setting_store(state_,code));entry->setProperty("state_edited",true);set_setting(state_,code,value.toStdString());if(!dynamic_cast<NumericEntry*>(entry))sync_field(key,entry);update_previews();});connect(entry,&QLineEdit::editingFinished,this,[this,key,entry,compact,availability=type=="path"](){QScopedValueRollback<bool> origin(history_.quick,compact);const auto code=key.toStdString(),stored=setting_store(state_,code);if(history_replaying_||!has_setting(state_,code))return;if(!entry->property("state_edited").toBool()){history_.finish_edit(stored,state_);return;}clear_design_mark(key);history_.begin_edit(stored);entry->setProperty("state_edited",false);if(dynamic_cast<NumericEntry*>(entry)){set_setting(state_,code,entry->text().toStdString());sync_field(key,entry);}normalize_file_source(key);history_.finish_edit(stored,state_);if(stored!=code)refresh_fins();structure_timer_.start(0);if(!dynamic_cast<NumericEntry*>(entry))entry->setToolTip({});if(availability)refresh_enabled();refresh_input_validity();invalidate_design(key);request_cache_save();});
    }
    reg(control,key);row->addWidget(control,full?1:0);if(code=="out.preset")row->addWidget(output_preset_choice(box,compact));if(slider&&node.value("entry_first",false))row->addWidget(slider);auto unit=item.value("unit",std::string{});if(!unit.empty()&&type!="path"&&node.value("show_unit",true)&&!(kind=="uncertainty_row"&&item.contains("variation_unit_key")))row->addWidget(new QLabel(translated(catalog_,unit),box));
    if(kind=="base_toggle_field"){auto base=node.value("base_key",code+"_base");bool component=code.rfind("payload.",0)==0&&code!="payload.mount_position";if(code.find('/')!=std::string::npos)base=code+"_base";auto* choice=new ReferenceButton(box,{{translated(catalog_,component?"#LOC_Payload_RearBase":"#LOC_UI_TailBase"),"Tail"},{translated(catalog_,component?"#LOC_Payload_FrontBase":"#LOC_UI_NoseBase"),"Nose"}});reg(choice,QString::fromStdString(base));row->addSpacing(2);row->addWidget(choice);choice->changed=[this,base](const QString& value){update_field(QString::fromStdString(base),value.toStdString());};}
    if(type=="path"){auto* browse=new QPushButton(translated(catalog_,"#LOC_Button_Browse"),box);browse->setObjectName("browse."+key);browse->setProperty("enabled_by",key);browse->setFixedWidth(browse->fontMetrics().horizontalAdvance(QString(8,'0'))+ui_pixels(this,8));row->addWidget(browse);connect(browse,&QPushButton::clicked,this,[this,key,compact](){QScopedValueRollback<bool> origin(history_.quick,compact);auto path=key=="out.directory"?QFileDialog::getExistingDirectory(this,translated(catalog_,"#LOC_Common_File"),QString::fromStdString(state_.value(key.toStdString(),std::string{}))):QFileDialog::getOpenFileName(this,translated(catalog_,"#LOC_Common_File"));if(!path.isEmpty()){if(key=="out.directory")update_field(key,path.toStdString());else apply_reference_file(key,path);}});}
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
                auto* content=new QWidget(sections->pages());auto* body=new QVBoxLayout(content);
                body->setContentsMargins(0,0,0,0);body->setSpacing(12);
                render_nodes(body,section.value("children",Json::array()),compact);body->addStretch();
                sections->addSection(content);
            }
            layout->addWidget(sections);continue;
        }
        if(kind=="outline"||kind=="body_sections"||kind=="fin_sets"||kind=="control_fins"||kind=="fin_widths"||kind=="sil"||kind=="landing_zones"){grid=nullptr;nextRow=0;body_node(layout,node,kind);continue;}
        if(kind=="choice_stack_row"){// One entry per value of a choice, and the choice behind it.
            const int row=nextRow++;auto* box=new QWidget(parent);auto* line=new QHBoxLayout(box);line->setContentsMargins(0,0,0,0);line->setSpacing(6);auto* stack=new QStackedWidget(box);stack->setFrameShape(QFrame::NoFrame);stack->setObjectName("choice.stack");const auto mode=node.at("mode_key").get<std::string>();stack->setProperty("history_controller",QString::fromStdString(mode));QStringList values;
            for(const auto& item:node.at("items")){values<<QString::fromStdString(item.at("value"));stack->addWidget(make_field(QString::fromStdString(item.at("key")),stack,{{"show_unit",false}},compact));}stack->setProperty("values",values);stack->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);line->addWidget(stack);
            const auto& field=setting_field(schema_,mode);QList<QPair<QString,QString>> choices;for(const auto& value:field.at("choices"))choices.push_back({translated(catalog_,field.at("choice_keys").at(value.get<std::string>())),QString::fromStdString(value)});
            const auto name=QString::fromStdString(mode);auto* choice=new ReferenceButton(box,choices);choice->setObjectName(name);choice->setProperty("state_key",name);fields_.insert(name,choice);choice->changed=[this,name](const QString& value){update_field(name,value.toStdString());};line->addWidget(choice);line->addStretch();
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
        if(kind=="range_group"||kind=="minmax_row"||kind=="fst_minmax_row"||kind=="range_toggle_row"||kind=="range_header"||kind=="components_row"){
            auto key=node.value("key_min",std::string{});if(kind=="fst_minmax_row")key=node.at("items")[0].at("key");auto* box=new QWidget(parent);auto* ranges=new QHBoxLayout(box);ranges->setContentsMargins(0,0,0,0);ranges->setSpacing(6);
            // The dimension before the design (0) on the left of its range, the one after it (1) and their difference (2) on the right, under their headings.
            auto side=[&](int which,const QString& text){auto* made=new QLabel(text,box);made->setAlignment(Qt::AlignRight|Qt::AlignVCenter);made->setFixedWidth(std::max(made->fontMetrics().horizontalAdvance(QString(9,'0')),made->sizeHint().width()));if(node.contains("result")){made->setObjectName("range.value");made->setProperty("result",QString::fromStdString(node.at("result")));made->setProperty("side",which);}ranges->addWidget(made);};const bool sided=node.contains("result");
            if(kind=="range_header"){side(0,translated(catalog_,"#LOC_FinDesign_Before"));ranges->addSpacing(ui_pixels(this,8));auto* middle=new QWidget(box);middle->setObjectName("range.middle");ranges->addWidget(middle);side(1,translated(catalog_,"#LOC_FinDesign_After"));side(2,translated(catalog_,"#LOC_FinDesign_Change"));ranges->addStretch();form()->addWidget(box,row,1);continue;}
            auto* outer=ranges;if(sided){side(0,"---");ranges->addSpacing(ui_pixels(this,8));auto* middle=new QWidget(box);middle->setObjectName("range.middle");ranges->addWidget(middle);ranges=new QHBoxLayout(middle);ranges->setContentsMargins(0,0,0,0);ranges->setSpacing(6);}
            Json items=node.value("items",Json::array());if(items.empty())for(const char* name:{"key_min","key_max"})if(node.contains(name))items.push_back({{"key",node[name]},{"label_key",std::string(name)=="key_min"?"#LOC_Common_Min":"#LOC_Common_Max"}});
            bool leadingLabel=kind=="fst_minmax_row"||kind=="components_row";if(kind=="components_row")key=items.at(0).at("key");
            auto makeRanges=[&](const Json& values,QWidget* owner){auto* entries=new QWidget(owner);auto* line=new QHBoxLayout(entries);line->setContentsMargins(0,0,0,0);line->setSpacing(6);int entryIndex=0;for(const auto& entry:values){QLabel* text=nullptr;auto caption=translated(catalog_,entry.value("label_key",std::string{}));if((!leadingLabel||entryIndex>0)&&!caption.isEmpty()){text=label(caption,entry.at("key"),entry);line->addWidget(text);}++entryIndex;Json options={{"show_unit",false}};if(entry.contains("width"))options["width"]=entry.at("width");if(entry.contains("layout"))options["layout"]=entry.at("layout");auto* field=make_field(QString::fromStdString(entry.at("key")),entries,options,compact);field->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);if(text)input_label_tooltips(text,field);line->addWidget(field);}if(!values.empty()){auto u=node.value("unit",setting_field(schema_,values[0].at("key").get<std::string>()).value("unit",std::string{}));if(!u.empty())line->addWidget(new QLabel(QString::fromStdString(u),entries));if(node.value("sil_mark",false)){QStringList keys;for(const auto& entry:values)keys<<QString::fromStdString(entry.at("key"));auto* mark=new QLabel(translated(catalog_,"#LOC_SIL_Mark"),entries);mark->setObjectName("sil.mark");mark->setProperty("keys",keys);mark->hide();line->addWidget(mark);}}return entries;};
            if(kind=="range_group")ranges->addWidget(label(translated(catalog_,node.value("label_key",std::string{})),key,node));
            if(kind=="range_toggle_row"){const auto edge=key.substr(0,key.find("_edge_"));auto* stack=new QStackedWidget(box);stack->setContentsMargins(0,0,0,0);stack->setFrameShape(QFrame::NoFrame);stack->setObjectName("range.trailing");stack->setProperty("history_controller",QString::fromStdString(edge+"_edge_mode"));stack->addWidget(makeRanges(items,stack));auto angles=items;angles[0]["key"]=edge+"_edge_angle_min";angles[1]["key"]=edge+"_edge_angle_max";stack->addWidget(makeRanges(angles,stack));stack->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Preferred);ranges->addWidget(stack);auto* choice=new ReferenceButton(box,{{translated(catalog_,"#LOC_Barrowman_EdgeLength"),"length"},{translated(catalog_,"#LOC_Barrowman_EdgeAngle"),"angle"}});auto name=QString::fromStdString(edge+"_edge_mode");choice->setObjectName(name);choice_tooltips(choice,schema_.field(name.toStdString()),catalog_);choice->setProperty("state_key",name);fields_.insert(name,choice);ranges->addWidget(choice);choice->changed=[this,name](const QString& value){update_field(name,value.toStdString());};}else ranges->addWidget(makeRanges(items,box));ranges->addStretch();if(sided){ranges=outer;side(1,"---");side(2,"---");ranges->addStretch();}auto* g=form();if(kind=="range_group")g->addWidget(box,row,0,1,3);else{if(leadingLabel){auto* left=new QWidget(parent);auto* line=new QHBoxLayout(left);line->setContentsMargins(0,0,0,0);auto* text=label(translated(catalog_,node.value("label_key",std::string{})),key,node);if(kind=="fst_minmax_row"||kind=="components_row")input_label_tooltips(text,box);line->addWidget(text);line->addStretch();auto* first=label(translated(catalog_,items[0].value("label_key",std::string("#LOC_Common_Min"))),key,items[0]);if(auto* field=box->findChild<QWidget*>("field."+QString::fromStdString(key)))input_label_tooltips(first,field);line->addWidget(first);g->addWidget(left,row,0);}else g->addWidget(label(translated(catalog_,node.value("label_key",std::string{})),key,node),row,0);g->addWidget(box,row,1);}continue;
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
QWidget* Window::output_files(QWidget* parent){
    return output_file_groups(parent,schema_,output_,catalog_,{"Single","Grid","Monte Carlo","Custom"},
        [this](const std::string& key,Toggle* toggle){fields_.insert(QString::fromStdString(key),toggle);connect(toggle,&QToolButton::toggled,this,[this,key](bool value){auto switches=output_switches(state_,output_);if(value)switches.insert(key);else switches.erase(key);set_output_switches(switches,key);});},
        [this](QVBoxLayout* layout,const std::string& mode,const std::string& group){
            auto* owner=layout->parentWidget();
            if(mode=="Single"&&group=="Animation"){Json nodes=Json::array();Json coordinates=Json::array();for(const auto& axis:{std::string("X"),std::string("Y"),std::string("Z")})coordinates.push_back({{"key",std::string("out.animation_camera_")+char(std::tolower(axis[0]))},{"label_key","#LOC_Output_Custom_Insert_"+axis},{"width",8}});nodes.push_back({{"layout","components_row"},{"label_key","#LOC_Output_Animation_CameraPosition_Label"},{"tooltip_key","#LOC_Output_Animation_CameraPosition_Tooltip"},{"items",coordinates}});nodes.push_back({{"key","out.animation_fps"}});render_nodes(layout,nodes);}
            if(mode=="Single"&&group=="CustomOutput")layout->addWidget(custom_list(owner));
            if(mode=="Custom"&&group=="SingleComparison"){auto* box=new QGroupBox(translated(catalog_,"#LOC_Common_CustomOutput_Label"),owner);box->setObjectName("output.custom.comparisons");custom_comparisons_=box;new QGridLayout(box);layout->addWidget(box);refresh_custom_comparisons();}
        });
}
QWidget* Window::page(const QString& name){
    // Built where it stays: moving a finished page to another parent would style every widget of it again.
    auto* scroll=name=="structure"||name=="control"?new SectionScroll(pages_):new QScrollArea(pages_);auto* pane=new QWidget(scroll->viewport());pane->setObjectName("page."+name);auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(10,0,10,8);layout->setSpacing(16);const auto& meta=output_.at("pages").at(name.toStdString());auto* header=new QWidget(pane);header->setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);auto* head=new QVBoxLayout(header);head->setContentsMargins(6,14,6,14);head->setSpacing(4);auto* title=new QLabel(translated(catalog_,meta.value("title_key",name.toStdString())),header);auto font=title->font();font.setFamily("Yu Gothic UI");font.setPointSize(16);font.setBold(true);title->setFont(font);head->addWidget(title);layout->addWidget(header);if(name!="settings")render_nodes(layout,meta.value("children",Json::array()));if(name=="settings")build_settings_page(layout);layout->addStretch();scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);scroll->setWidget(pane);scroll->setObjectName("scroll."+name);ui_spacing(pane);align_labels(pane);if(name=="control")fill_height(scroll);return scroll;
}
void Window::sync_field(const QString& key,QWidget* except){if(!has_setting(state_,key.toStdString()))return;const auto value=setting_value(state_,key.toStdString());auto text=value.is_string()?QString::fromStdString(value.get<std::string>()):QString::fromStdString(value.dump());for(auto* widget:fields_.values(key)){if(widget==except)continue;QSignalBlocker block(widget);if(auto* choice=dynamic_cast<ReferenceButton*>(widget))choice->setValue(text);else if(auto* date=dynamic_cast<DateTimeInput*>(widget))date->setValue(text);else if(auto* segmented=dynamic_cast<ChoiceButtons*>(widget))segmented->setValue(text);else if(auto* toggle=qobject_cast<QToolButton*>(widget))toggle->setChecked(value.is_boolean()?value.get<bool>():value==1);else if(auto* combo=qobject_cast<QComboBox*>(widget))combo->setCurrentIndex(combo->findData(text));else if(auto* slider=qobject_cast<QSlider*>(widget)){bool ok;double v=text.toDouble(&ok);if(ok&&std::isfinite(v))slider->setValue(int(std::round(std::clamp(v/slider->property("resolution").toDouble(),double(slider->minimum()),double(slider->maximum())))));}else if(auto* entry=qobject_cast<QLineEdit*>(widget)){entry->setProperty("state_edited",false);if(auto* numeric=dynamic_cast<NumericEntry*>(entry))numeric->setValue(value);else{entry->setText(text);entry->setToolTip({});}}}}
void Window::refresh_uncertainty(){
    for(const auto& p:uncertainty_parameters(state_)){
        auto spec=setting_field(schema_,p.width);spec["unit"]=uncertainty_width_unit(p,state_);
        for(auto* widget:fields_.values(QString::fromStdString(p.width)))if(auto* entry=dynamic_cast<NumericEntry*>(widget))entry->setSpecification(spec);
    }
}

void Window::update_previews(){refresh_uncertainty();auto mode=running_?active_run_mode_.toStdString():state_.value("sim.mode",std::string("Single"));auto name=simulation_output_name(state_);for(auto* label:name_previews_)label->setText(name);if(mode_label_){auto shown=translated(catalog_,mode=="Single"?"#LOC_Common_Single_Label":mode=="Grid"?"#LOC_Common_Grid_Label":mode=="Custom"?"#LOC_Common_Custom_Label":"#LOC_Common_MonteCarlo_Label");if(sil_use(state_).any)shown=translated(catalog_,"#LOC_SIL_ModeFormat").replace("<<1>>",shown);mode_label_->setText(translated(catalog_,"#LOC_Status_ModeFormat").replace("<<1>>",shown));}}
}
