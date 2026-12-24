// Checks of the inputs and their messages.
#include "GUI/window_parts.hpp"
#include "Simulation/landing_area.hpp"
namespace polaris::desktop {
bool reference_available(const Json& state,const char* key){auto path=input_path(state.value(key,std::string{}));QFileInfo file(path_string(path));return !path.empty()&&file.isFile()&&file.isReadable();}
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
        else if(auto* date=dynamic_cast<DateTimeInput*>(it.value()))date->setError(errors.value(it.key()).join('\n'));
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
        within("payload.para.attachment_z","payload.structure.length");for(auto key:{"payload.para.canopy_mass","payload.para.canopy_diameter","payload.para.line_length","payload.para.line_stiffness"})positive(key);
        {
            for(const char* key:{"payload.prop.fuel_cg","payload.prop.oxidizer_cg_filled","payload.prop.oxidizer_tank_port"})within(key,"payload.structure.length");
            less_equal("payload.prop.fuel_inner_diameter","payload.prop.fuel_outer_diameter");less_equal("payload.prop.fuel_outer_diameter","payload.structure.diameter");less_equal("payload.prop.fuel_length","payload.structure.length");less_equal("payload.engine.nozzle_exit_diameter","payload.structure.diameter");
            if(state_["payload.engine.thrust_source"]=="Constant"){positive("payload.engine.const_thrust");positive("payload.engine.burn_time");}
        }
        check({"payload.structure.dry_mass","payload.prop.fuel_mass_before_burn","payload.prop.oxidizer_mass_before_burn"},[&](){
            bool propulsion=state_["payload.engine.enabled"]==true,fuel=propulsion&&state_["payload.engine.type"]!="Liquid",oxidizer=propulsion&&state_["payload.engine.type"]=="Solid";
            double structural=n("payload.structure.dry_mass")-(fuel?n("payload.prop.fuel_mass_before_burn"):0)-(oxidizer?n("payload.prop.oxidizer_mass_before_burn"):0);
            if(structural<=0)mark({"payload.structure.dry_mass"},message("#LOC_Input_StructuralMass"));
            check({"payload.para.canopy_mass"},[&](){if(n("payload.para.canopy_mass")>=structural)mark({"payload.para.canopy_mass"},message("#LOC_Recovery_Error_Mass"));});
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
    // A solid motor may put its whole propellant in one of the two; the others burn both.
    for(const std::string body:{"","payload."}){
        const std::string fuel=body+"prop.fuel_mass_",oxidizer=body+"prop.oxidizer_mass_",keys[2][2]={{fuel+"before_burn",fuel+"after_burn"},{oxidizer+"before_burn",oxidizer+"after_burn"}};
        const bool solid=state_[body+"engine.type"]=="Solid";
        check({keys[0][0].c_str(),keys[0][1].c_str(),keys[1][0].c_str(),keys[1][1].c_str()},[&](){
            const double used[2]={n(keys[0][0].c_str())-n(keys[0][1].c_str()),n(keys[1][0].c_str())-n(keys[1][1].c_str())};
            for(int i=0;i<2;++i)if(used[i]<0||(used[i]==0&&(!solid||used[1-i]<=0)))mark({keys[i][0].c_str(),keys[i][1].c_str()},message("#LOC_Input_Consumption"));});
    }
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
    // The model of the magnetic field covers these years.
    if(state_.value("launch.magnetic_declination_mode",std::string{})=="Auto")if(const int year=QString::fromStdString(state_.value("launch.datetime",std::string{})).left(4).toInt();year<2025||year>2029)mark({"launch.datetime"},message("#LOC_Input_MagneticYear"));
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
        const auto& key=it.key();const auto& field=it.value();auto type=field.at("type").get<std::string>();const bool number=type=="float"||type=="int";if((!number&&type!="datetime")||!used(key,field))continue;
        bool invalid=context.contains(QString::fromStdString(key));if(!invalid&&number)try{schema_.numeric_value(key,state_.at(key));}catch(const std::exception&){invalid=true;}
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
    try{landing_zones(state_);}catch(const std::exception&){keys.push_back(landing_zones_key);}
    auto effective=effective_simulation_state(schema_,state_);if(mode=="Grid"){effective["wind.enabled"]=true;effective["wind.model"]="Power Law";}
    if(lost)for(const auto& key:missing_files(effective)){auto code=key.toStdString();if(used(code,schema_.field(code)))*lost<<key;}
    return input_error_names(keys);
}
QString Window::fin_label(const std::string& key)const{
    const auto fin=fin_key(key);return translated(catalog_,fin_set_title(fin->id))+" / "+translated(catalog_,fin_schema().field(fin->field).at("label_key").get<std::string>());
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
}
