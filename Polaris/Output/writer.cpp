#include <charconv>
#include "Output/writer.hpp"
#include "Simulation/custom_run.hpp"
#include "Simulation/fin_sets.hpp"
#include "Output/animation.hpp"
#include "GUI/state.hpp"
#include "Simulation/request.hpp"
#include <QPainter>
#include <QFontMetricsF>
#include <QImageWriter>
#include <QPainterPath>
#include <QFile>
#include <QDir>
#include <QBuffer>
#include <QImageReader>
#include <QRegularExpression>
#include <QXmlStreamWriter>
#include <cmath>
#include <set>
#include <QtConcurrent>
#include <QThreadPool>
#include <QThread>
#include <QFileInfo>
#include <deque>
#include <future>
namespace polaris::desktop {
QString simulation_output_name(const Json& state,const QDateTime& now){
    auto clean=[](QString value){static const QRegularExpression invalid("[\\\\/:*?\"<>|]+"),spaces("\\s+"),edges("^[._-]+|[._-]+$");value=value.trimmed();value.replace(invalid,"_");value.replace(spaces,"_");value.remove(edges);return value;};
    QStringList parts;if(state.value("out.timestamp_date",true))parts<<now.toString("yyMMdd");if(state.value("out.timestamp_time",false))parts<<now.toString("HHmm");
    if(state.value("out.timestamp_mode",true)){auto mode=clean(QString::fromStdString(state.value("sim.mode",std::string("Single"))).toLower());if(mode=="monte_carlo")mode="montecarlo";if(!mode.isEmpty())parts<<mode;}
    auto name=clean(QString::fromStdString(state.value("out.name",std::string{})));if(!name.isEmpty())parts<<name;return parts.isEmpty()?"result":parts.join('_');
}
QString reserve_output_directory(const QString& root,const QString& name){if(name.isEmpty()||name=="."||name==".."||name.endsWith('.')||name.endsWith(' ')||name.contains(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"))||name.contains(QRegularExpression("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)",QRegularExpression::CaseInsensitiveOption)))throw std::invalid_argument("Invalid output name");if(!QDir().mkpath(root))throw std::runtime_error("Cannot create output root");for(size_t i=0;;++i){auto path=QDir(root).absoluteFilePath(name+(i?"_"+QString::number(i):QString{}));std::error_code error;if(std::filesystem::create_directory(file_path(path),error))return path;if(error&&error!=std::errc::file_exists)throw std::system_error(error);}}

// Precision 17 and above selects the shortest text that reads back as the same value.
QString number_text(double v,int precision){if(!std::isfinite(v))return QString::number(v,'g',precision);if(v==0)v=0; /* Qt writes -0 as "0". */char buffer[48];auto written=precision>=17?std::to_chars(buffer,buffer+sizeof(buffer),v):std::to_chars(buffer,buffer+sizeof(buffer),v,std::chars_format::general,precision);return QString::fromLatin1(buffer,int(written.ptr-buffer));}
void save_output_bytes(const QString& path,const QByteArray& bytes){write_bytes(file_path(path),std::string_view(bytes.constData(),size_t(bytes.size())));}
void save_output_image(const QString& path,const QImage& image){if(image.isNull())throw std::runtime_error("Empty output image");QByteArray bytes;QBuffer buffer(&bytes);if(!buffer.open(QIODevice::WriteOnly))throw std::runtime_error("Cannot allocate PNG buffer");write_png(&buffer,image);buffer.close();QBuffer verify(&bytes);verify.open(QIODevice::ReadOnly);QImageReader reader(&verify,"png");if(reader.size()!=image.size())throw std::runtime_error("PNG verification failed");save_output_bytes(path,bytes);}
namespace {
std::string scope_name(std::string scope){if(scope!="hard"&&scope!="soft"&&scope!="payload_hard"&&scope!="payload_soft"&&scope!="launcher")throw std::invalid_argument("Unknown output trajectory: "+scope);return scope;}
struct LogInterval {double begin,end;bool open_end=false;};
LogInterval log_interval(const OutputContext& ctx,const std::string& scope){auto [begin,end]=ctx.range(scope);bool open=false;if(scope=="launcher")for(const auto& event:ctx.core.events)if(event.code=="LAUNCH_CLEAR"&&event.time==end)open=true;return {begin,end,open};}
bool trajectory_event(const FlightEvent& event,const std::string& scope,double deployment){if(event.code=="HARD_LANDING"&&(scope=="hard"||scope=="soft"))return (scope=="soft")== (event.source=="parachute");return !(scope=="soft"&&event.code=="APOGEE"&&event.time>deployment);}
QString format(double v,int precision=12){return std::isfinite(v)?number_text(v,precision):QString("N/A");}
void write(const QString& file,const QString& text){save_output_bytes(file,text.toUtf8());}
void save_image(const QString& file,const QImage& image){save_output_image(file,image);}
QString caption(const Json& metadata,const std::string& column,bool units=true){static const Json& catalog=resource_json("en.json");for(auto it=metadata.at("templates").begin();it!=metadata.at("templates").end();++it)if(it.value().contains("column")&&it.value().at("column").is_string()&&it.value().at("column").get<std::string>()==column){auto key=it.value().at("label_key").get<std::string>();if(catalog.contains(key))return QString::fromStdString(catalog.at(key).get<std::string>())+(units?" ["+output_unit(column)+"]":QString{});}throw std::invalid_argument("Missing output column label: "+column);}
QString trajectory_caption(const std::string& scope){static const Json& catalog=resource_json("en.json");return QString::fromStdString(catalog.at("#LOC_Output_Custom_Scope_"+scope).get<std::string>());}
QString event_caption(const Json& metadata,const std::string& code){return QString::fromStdString(metadata.at("events").value(code,code));}
}
void start_kml(QXmlStreamWriter& xml,const QString& name,const QString& extension){
    xml.setAutoFormatting(true);xml.writeStartDocument();xml.writeStartElement("kml");xml.writeDefaultNamespace("http://www.opengis.net/kml/2.2");if(!extension.isEmpty())xml.writeNamespace(extension,"gx");xml.writeStartElement("Document");if(!name.isEmpty())xml.writeTextElement("name",name);
}
void kml_landing_zones(QXmlStreamWriter& xml,const std::vector<LandingZone>& zones){
    for(const auto& zone:zones){
        xml.writeStartElement("Placemark");xml.writeTextElement("name",zone_caption(zone.name));xml.writeStartElement("Style");xml.writeStartElement("LineStyle");xml.writeTextElement("color","ff00ffff");xml.writeTextElement("width","3");xml.writeEndElement();xml.writeEndElement();
        QString coordinates;for(const auto& p:landing_zone_outline(zone))coordinates+=format(p[1],15)+","+format(p[0],15)+",0 ";
        xml.writeStartElement("LineString");xml.writeTextElement("tessellate","1");xml.writeTextElement("altitudeMode","clampToGround");xml.writeTextElement("coordinates",coordinates.trimmed());xml.writeEndElement();xml.writeEndElement();}
}
QString zone_caption(const std::string& name){return name.empty()?QString("Landing Area"):"Landing Area "+QString::fromStdString(name);}
bool landing_branch_enabled(const Json& state,const std::string& branch){
    const bool payload=branch.rfind("payload_",0)==0;if(payload&&!state.value("payload.enabled",false))return false;
    return branch=="soft"?state.value("para.enabled",false):branch!="payload_soft"||state.value("payload.para.enabled",false);
}
std::string output_name(std::string name){
    for(auto [from,to]:std::initializer_list<std::pair<std::string,const char*>>{{"hard","ballistic"},{"soft","parachute"}})for(size_t at=0;(at=name.find(from,at))!=std::string::npos;){
        auto bound=[&](size_t i){return i>=name.size()||name[i]=='_'||name[i]=='.';};if((at==0||bound(at-1))&&bound(at+from.size()))name.replace(at,from.size(),to);++at;}
    return name;
}
std::pair<std::string,std::string> output_variable(const std::string& key){
    std::string name=key,unit="-";
    for(auto [tail,shown]:std::initializer_list<std::pair<std::string,const char*>>{{"_m_s2","m/s^2"},{"_m_s","m/s"},{"_m2","m^2"},{"_mm","mm"},{"_kg","kg"},{"_deg","deg"},{"_pa","Pa"},{"_s","s"},{"_m","m"},{"_n","N"}})if(key.size()>tail.size()&&key.compare(key.size()-tail.size(),tail.size(),tail)==0){name=key.substr(0,key.size()-tail.size());unit=shown;break;}
    if(unit=="-"&&name.find("percent_of_nominal")!=std::string::npos)unit="%";if(name=="cna_offset"||name=="payload_cna_offset")unit="1/rad";
    for(auto [from,to]:std::initializer_list<std::pair<const char*,const char*>>{{"landing_velocity","landing_ground_speed"},{"air_velocity","airspeed"},{"max_velocity","max_airspeed"},{"_percent_of_nominal","_scale"}})if(auto at=name.find(from);at!=std::string::npos)name.replace(at,std::string(from).size(),to);
    return {output_name(name),unit};
}
// The trajectories in file names: hard and soft are the ballistic and the parachute descent.
QString branch_file(const std::string& scope){return scope=="hard"?"ballistic":scope=="soft"?"parachute":scope=="payload_hard"?"payload_ballistic":"payload_parachute";}
std::string file_branch(const QString& name){for(const char* scope:{"hard","soft","payload_hard","payload_soft"})if(branch_file(scope)==name)return scope;return {};}
std::string file_scope(const QString& file){
    for(const char* scope:{"payload_soft","payload_hard","soft"})if(file.startsWith(branch_file(scope)+"_"))return scope;return "hard";}
QString branch_caption(const std::string& scope){return scope=="hard"?"Ballistic":scope=="soft"?"Parachute":scope=="payload_hard"?"Payload Ballistic":scope=="payload_soft"?"Payload Parachute":"Launcher";}
QString report_section(const QString& title){return title+'\n'+QString(title.size(),'-')+'\n';}
QString report_row(const QString& label,const QString& value){return label.leftJustified(40)+" : "+value+'\n';}
QString early_termination(const Core& core,const RunConfig& c){
    // Every trajectory ends at its landing or at the end time of a forced end; a flight that exceeds the limit without one is an error, not a result.
    const auto end=std::find_if(core.events.begin(),core.events.end(),[](const FlightEvent& event){return event.code=="SIMULATION_END";});if(!c.forced_end_enabled||end==core.events.end()||end->time<c.end_time_s-1e-9)return {};
    const auto summary=to_json(core.summary);auto landed=[&](const char* scope){return summary.value(std::string(scope)+"_landing_time_s",Json(nullptr)).is_number();};QStringList open;
    // A body that landed before its parachute opened has no parachute trajectory.
    for(auto [scope,ballistic,flown,opened]:{std::tuple{"hard","hard",true,true},{"soft","hard",c.parachute_deployment_mode!="off",!core.soft.empty()},{"payload_hard","payload_hard",c.payload_flight!=nullptr,true},{"payload_soft","payload_hard",c.payload_flight&&c.payload_parachute_enabled,!core.payload_soft.empty()}})
        if(flown&&!landed(scope)&&(opened||!landed(ballistic)))open<<branch_caption(scope);
    if(open.empty())return {};
    return QString("End time of %1 s reached before %2 (%3)").arg(QString::number(c.end_time_s,'g',10),summary.value("apogee_time_s",Json(nullptr)).is_number()?"landing":"apogee",open.join(", "));
}
// A text of the program in the words of the outputs: a dictionary key inside it (behind the name of a case or a run) becomes its text, and
// the fields behind input_error_prefix become their names.
QString error_caption(const std::string& error){
    static const Json& catalog=resource_json("en.json");static const QRegularExpression fields(QRegularExpression::escape(input_error_prefix)+"([\\w.,-]*)"),key("#LOC_\\w+");
    auto text=QString::fromStdString(error);
    for(auto match=fields.match(text);match.hasMatch();match=fields.match(text)){QStringList names;for(const auto& name:match.captured(1).split(',',Qt::SkipEmptyParts))names<<custom_input_caption(name.toStdString());text.replace(match.capturedStart(),match.capturedLength(),"Check the inputs: "+names.join(", "));}
    for(auto match=key.match(text);match.hasMatch();match=key.match(text,match.capturedStart()+1))if(auto found=catalog.find(match.captured().toStdString());found!=catalog.end())text.replace(match.capturedStart(),match.capturedLength(),QString::fromStdString(found->get<std::string>()));
    return text.trimmed().replace('\n',"; ");
}
QString failure_text(const Json& state,const Json& result){
    const auto mode=state.value("sim.mode",std::string("Single"));const auto title=QString("Polaris %1 Result").arg(mode=="Single"?QString("Simulation"):QString::fromStdString(mode));const bool aborted=result.value("aborted",false);
    return title+'\n'+QString(title.size(),'=')+"\n\n"+report_section("Run")+report_row("Polaris Version",QString::fromStdString(version_label()))+report_row("Model",QString::fromStdString(state.value("out.name",std::string{})))+report_row("Status",aborted?"ABORTED":"FAILED")
        +report_row("Termination","Ended early")+report_row("Early Termination Cause",aborted?QString("Cancelled by the user"):error_caption(result.value("error",std::string("Unknown error"))));
}
namespace {
// NaN when the trajectory or the value does not exist.
double value_at(const OutputContext& ctx,const std::string& scope,const char* column,double time){if(!std::isfinite(time)||!ctx.available(scope))return NAN;auto [begin,end]=ctx.range(scope);if(time<begin||time>end)return NAN;try{return ctx.column(scope,column,time);}catch(const std::invalid_argument&){return NAN;}}
double event_time(const OutputContext& ctx,const char* code){for(const auto& event:ctx.core.events)if(event.code==code)return event.time;return NAN;}
// Body that flies the event: the trajectory used for its position and velocity.
std::string event_scope(const OutputContext& ctx,const FlightEvent& event){
    const auto& code=event.code;if(code.rfind("PAYLOAD_",0)==0&&code!="PAYLOAD_SEPARATION")return code=="PAYLOAD_SOFT_LANDING"||code=="PAYLOAD_SOFT_APOGEE"||code.rfind("PAYLOAD_PARACHUTE",0)==0?"payload_soft":"payload_hard";
    if(code=="HARD_LANDING"||code=="SOFT_LANDING")return event.source=="parachute"?"soft":"hard";
    if(code=="SOFT_APOGEE"||code.rfind("PARACHUTE_",0)==0)return "soft";return event.time>=ctx.core.deployment&&code!="APOGEE"&&ctx.available("soft")&&event.source=="parachute"?"soft":"hard";
}
QString report_value(const Json& value){if(value.is_null())return "N/A";if(value.is_string())return QString::fromStdString(value.get<std::string>());if(value.is_boolean())return value.get<bool>()?"Yes":"No";return QString::fromStdString(value.dump());}
QString fixed_text(double value,int decimals){auto text=QString::number(value,'f',decimals);if(text.startsWith('-')&&text.toDouble()==0)text.remove(0,1);return text;}
QString report_number(const Json& value,const QString& unit,int decimals=3,double scale=1.){if(!value.is_number()||!std::isfinite(value.get<double>()))return "N/A";return fixed_text(value.get<double>()*scale,decimals)+(unit.isEmpty()?QString{}:" ["+unit+"]");}
double state_number(const Json& state,const char* key){auto value=state.value(key,Json());if(value.is_number())return value.get<double>();if(value.is_string()){bool ok=false;auto result=QString::fromStdString(value.get<std::string>()).toDouble(&ok);if(ok)return result;}return NAN;}
QString launch_clear_text(const Json& summary){QString text;for(const auto& item:std::vector<std::tuple<const char*,const char*,const char*,double>>{{"Launcher Clear X+","launch_clear_time_s","s",1.},{"Launcher Clear Acceleration","launch_clear_acceleration_m_s2","m/s^2",1.},{"Launcher Clear Velocity","launch_clear_velocity_m_s","m/s",1.}})text+=report_row(std::get<0>(item),report_number(summary.value(std::get<1>(item),Json(nullptr)),std::get<2>(item),3,std::get<3>(item)));return text;}
struct ReportItem {QString label;double value;QString unit;int decimals=3;QString row()const{return report_row(label,report_number(value,unit,decimals));}};
std::vector<ReportItem> propulsion_items(const OutputContext& ctx,bool payload=false){
    std::vector<ReportItem> items;const auto& engine=*(payload?ctx.config.payload_flight:ctx.config.flight)->mass->engine;const std::string scope=payload?"payload_hard":"hard";
    double burnout=event_time(ctx,payload?"PAYLOAD_BURNOUT":"BURNOUT"),thrust_start=event_time(ctx,payload?"PAYLOAD_IGNITION":"THRUST_START"),liftoff=payload?thrust_start:event_time(ctx,"LIFTOFF"),impulse=NAN;
    if(!payload&&!std::isfinite(thrust_start))thrust_start=0;
    if(std::isfinite(burnout)&&burnout>thrust_start&&ctx.available(scope)){
        State times(engine.times.begin(),engine.times.end());for(size_t i=0;i<=2000;++i)times.push_back(thrust_start+(burnout-thrust_start)*double(i)/2000);times.erase(std::remove_if(times.begin(),times.end(),[&](double t){return t<thrust_start||t>burnout;}),times.end());std::sort(times.begin(),times.end());times.erase(std::unique(times.begin(),times.end()),times.end());
        const auto& thrust=POLARIS_QUANTITY("thrust");impulse=0;double before=NAN,last=NAN;for(double t:times){auto row=ctx.evaluate_row(scope,t,t==burnout?-1:0,thrust.mask);double value=row.status==Valid?row.sample.at(thrust.offset):0.;if(std::isfinite(before))impulse+=.5*(value+before)*(t-last);before=value;last=t;}
    }
    double duration=burnout-thrust_start,average=impulse/duration,mass=value_at(ctx,scope,"mass[kg]",liftoff);
    items.push_back({"Total Impulse",impulse,"N s",1});items.push_back({"Average Thrust",average,"N",1});items.push_back({"Burn Time",duration,"s"});items.push_back({payload?"Mass at Ignition":"Liftoff Mass",mass,"kg"});items.push_back({"Burnout Mass",value_at(ctx,scope,"mass[kg]",burnout),"kg"});items.push_back({"Average Thrust-to-Weight Ratio",average/(mass*9.80665),"-",2});return items;
}
double extreme(const OutputContext& ctx,const std::string& scope,const char* quantity,double begin,double end,bool maximum,double* time=nullptr){
    if(!ctx.available(scope)||!std::isfinite(begin)||!std::isfinite(end)||end<=begin)return NAN;auto found=ctx.core.evaluation->registered_extrema(scope,{quantity},begin,end,maximum);if(found.empty()||!found[0].valid)return NAN;if(time)*time=found[0].time;return found[0].value;
}
std::vector<ReportItem> flight_items(const OutputContext& ctx){
    std::vector<ReportItem> items;double clear=event_time(ctx,"LAUNCH_CLEAR"),apogee=event_time(ctx,"APOGEE"),burnout=event_time(ctx,"BURNOUT"),at=NAN;if(!std::isfinite(apogee))apogee=ctx.available("hard")?ctx.range("hard").second:NAN;
    double acceleration=extreme(ctx,"hard","acceleration_ned.norm",0,apogee,true,&at);items.push_back({"Ascent Max Acceleration X+",at,"s"});items.push_back({"Ascent Max Acceleration",acceleration,"m/s^2"});
    items.push_back({"Static Stability at Launcher Clear",value_at(ctx,"hard","FST[%]",clear),"%",2});at=NAN;double stability=extreme(ctx,"hard","fst",clear,apogee,false,&at);items.push_back({"Ascent Min Static Stability X+",at,"s"});items.push_back({"Ascent Min Static Stability",stability,"%",2});
    at=NAN;double alpha=extreme(ctx,"hard","alpha_total",clear,burnout,true,&at);items.push_back({"Powered Max Total AoA X+",at,"s"});items.push_back({"Powered Max Total AoA",alpha*180/pi,"deg"});
    auto summary=to_json(ctx.core.summary);for(const char* branch:{"hard","soft","payload_hard","payload_soft"}){auto landing=summary.value(std::string(branch)+"_landing_time_s",Json(nullptr));if(!landing.is_number())continue;double t=landing.get<double>(),north=value_at(ctx,branch,"pos_NED_x[m]",t),east=value_at(ctx,branch,"pos_NED_y[m]",t),bearing=std::atan2(east,north)*180/pi;if(bearing<0)bearing+=360;auto name=branch_caption(branch)+" Landing ";
        items.push_back({name+"North",north,"m"});items.push_back({name+"East",east,"m"});items.push_back({name+"Bearing (true)",bearing,"deg",2});}
    return items;
}
std::vector<ReportItem> recovery_items(const OutputContext& ctx){
    std::vector<ReportItem> items;auto branch=[&](const std::string& scope,const QString& name){if(!ctx.available(scope))return;auto [begin,end]=ctx.range(scope);if(scope=="soft")begin=ctx.core.deployment;double second=scope=="soft"?ctx.core.second_deployment:event_time(ctx,"PAYLOAD_PARACHUTE_2_DEPLOY");
        if(std::isfinite(second)&&second<end)items.push_back({name+"Descent Rate at 2nd Opening",value_at(ctx,scope,"vel_NED_z[m/s]",second),"m/s"});
        if(to_json(ctx.core.summary).value(scope+"_landing_time_s",Json(nullptr)).is_number())items.push_back({name+"Landing Descent Rate",value_at(ctx,scope,"vel_NED_z[m/s]",end),"m/s"});
        if(std::isfinite(begin))items.push_back({name+"Max Canopy Drag",extreme(ctx,scope,"canopy_drag",begin,end,true),"N",1});};
    branch("soft","");if(!ctx.config.payload_flight)return items;
    double apogee=event_time(ctx,"PAYLOAD_APOGEE");if(std::isfinite(apogee)){items.push_back({"Payload Apogee X+",apogee,"s"});items.push_back({"Payload Apogee Altitude",value_at(ctx,"payload_hard","altitude[m]",apogee),"m"});}
    branch("payload_soft","Payload ");return items;
}
// The derived values of the flight, for the parts of the flight summary (summary_rows) they belong to.
std::vector<ReportItem> summary_items(const OutputContext& ctx){
    auto items=flight_items(ctx);for(auto& item:recovery_items(ctx))items.push_back(item);
    if(ctx.config.payload_flight&&std::isfinite(ctx.core.separation))items.push_back({"Payload Separation X+",ctx.core.separation,"s"});
    if(std::isfinite(ctx.core.deployment))items.push_back({"1st Parachute Opening X+",ctx.core.deployment,"s"});if(std::isfinite(ctx.core.second_deployment))items.push_back({"2nd Parachute Opening X+",ctx.core.second_deployment,"s"});
    for(auto [label,code]:{std::pair{"Payload Parachute Opening X+","PAYLOAD_PARACHUTE_DEPLOY"},{"Payload 2nd Parachute Opening X+","PAYLOAD_PARACHUTE_2_DEPLOY"}})if(const double time=event_time(ctx,code);std::isfinite(time))items.push_back({label,time,"s"});
    return items;
}
// Groups of the labels that follow a part of the flight summary; a blank line stands between groups.
const std::vector<std::vector<const char*>>& summary_labels(const std::string& part){
    static const std::map<std::string,std::vector<std::vector<const char*>>> labels={
        {"clear",{{"Static Stability at Launcher Clear"}}},
        {"ascent",{{"Ascent Max Acceleration X+","Ascent Max Acceleration"},{"Powered Max Total AoA X+","Powered Max Total AoA"},{"Ascent Min Static Stability X+","Ascent Min Static Stability"}}},
        {"before soft",{{"1st Parachute Opening X+","2nd Parachute Opening X+","Descent Rate at 2nd Opening","Max Canopy Drag"}}},
        {"before payload_hard",{{"Payload Separation X+","Payload Apogee X+","Payload Apogee Altitude"}}},
        {"before payload_soft",{{"Payload Parachute Opening X+","Payload 2nd Parachute Opening X+","Payload Descent Rate at 2nd Opening","Payload Max Canopy Drag"}}},
        {"hard",{{"Ballistic Landing North","Ballistic Landing East","Ballistic Landing Bearing (true)"}}},
        {"soft",{{"Parachute Landing North","Parachute Landing East","Parachute Landing Bearing (true)","Landing Descent Rate"}}},
        {"payload_hard",{{"Payload Ballistic Landing North","Payload Ballistic Landing East","Payload Ballistic Landing Bearing (true)"}}},
        {"payload_soft",{{"Payload Parachute Landing North","Payload Parachute Landing East","Payload Parachute Landing Bearing (true)","Payload Landing Descent Rate"}}}};
    static const std::vector<std::vector<const char*>> none;auto found=labels.find(part);return found==labels.end()?none:found->second;
}
// The numbers of result.txt in its order.
QString summary_csv(const OutputContext& ctx){
    QString text="section,item,value,unit\n";auto add=[&](const char* section,const QString& label,double value,const QString& unit){text+=QString(section)+','+csv_field(label)+','+(std::isfinite(value)?number_text(std::abs(value)<1e-7?0.:value,10):QString("N/A"))+','+unit+'\n';};
    const auto summary=to_json(ctx.core.summary);auto items=summary_items(ctx);
    auto value=[&](const QString& label,const std::string& key){const auto found=summary.value(key,Json(nullptr));add("Flight Summary",label,found.is_number()?found.get<double>():NAN,QString::fromStdString(output_variable(key).second));};
    auto more=[&](const std::string& part){for(const auto& group:summary_labels(part))for(const char* label:group)for(auto it=items.begin();it!=items.end();++it)if(it->label==label){add("Flight Summary",it->label,it->value,it->unit);items.erase(it);break;}};
    auto rows=[&](std::initializer_list<std::pair<const char*,const char*>> list){for(const auto& [key,label]:list)value(label,key);};
    rows({{"launch_clear_time_s","Launcher Clear X+"},{"launch_clear_acceleration_m_s2","Launcher Clear Acceleration"},{"launch_clear_velocity_m_s","Launcher Clear Velocity"}});more("clear");
    rows({{"max_dynamic_pressure_time_s","Ascent Max Q X+"},{"max_dynamic_pressure_altitude_m","Ascent Max Q Altitude"},{"max_dynamic_pressure_pa","Ascent Max Q"},{"max_velocity_time_s","Ascent Max Airspeed X+"},{"max_velocity_altitude_m","Ascent Max Airspeed Altitude"},{"max_velocity_m_s","Ascent Max Airspeed"},{"max_mach_time_s","Ascent Max Mach X+"},{"max_mach_altitude_m","Ascent Max Mach Altitude"},{"max_mach","Ascent Max Mach"}});more("ascent");
    rows({{"apogee_time_s","Apogee X+"},{"apogee_altitude_m","Apogee Altitude"},{"apogee_latitude_deg","Apogee Latitude"},{"apogee_longitude_deg","Apogee Longitude"},{"apogee_downrange_m","Apogee Downrange"},{"apogee_air_velocity_m_s","Apogee Airspeed"}});
    for(const std::string branch:{"hard","soft","payload_hard","payload_soft"}){if(branch.rfind("payload",0)==0&&!ctx.config.payload_flight)continue;more("before "+branch);
        for(auto [suffix,name]:std::initializer_list<std::pair<const char*,const char*>>{{"_landing_time_s"," Landing X+"},{"_landing_altitude_m"," Landing Altitude"},{"_landing_downrange_m"," Landing Downrange"},{"_landing_velocity_m_s"," Landing Ground Speed"},{"_landing_latitude_deg"," Landing Latitude"},{"_landing_longitude_deg"," Landing Longitude"}})value(branch_caption(branch)+name,branch+suffix);
        more(branch);}
    for(const auto& item:items)add("Flight Summary",item.label,item.value,item.unit);
    for(const auto& item:propulsion_items(ctx))add("Vehicle Specifications",item.label,item.value,item.unit);
    if(ctx.config.payload_flight&&ctx.state.value("payload.engine.enabled",false))for(const auto& item:propulsion_items(ctx,true))add("Payload Specifications",item.label,item.value,item.unit);
    return text;
}
QString events_csv(const OutputContext& ctx){
    static const std::vector<const char*> columns={"latitude[deg]","longitude[deg]","altitude[m]","height_above_launch[m]","downrange[m]","pos_NED_x[m]","pos_NED_y[m]","pos_NED_z[m]","vel_NED_x[m/s]","vel_NED_y[m/s]","vel_NED_z[m/s]","vel_NED_total[m/s]","vel_air_total[m/s]","Mach[-]","acc_NED_total[m/s^2]"};
    QString text="time[s],event,trajectory";for(const auto* column:columns)text+=QString(",")+column;text+='\n';
    for(const auto& event:ctx.core.events){auto scope=event_scope(ctx,event);text+=number_text(event.time,12)+','+csv_field(event_caption(ctx.metadata,event.code))+','+(event.code.rfind("SIMULATION_E",0)==0||event.code=="SIMULATION_ABORTED"?QString("-"):branch_caption(scope));for(const auto* column:columns){double value=value_at(ctx,scope,column,event.time);if(std::abs(value)<1e-7)value=0;text+=','+format(value,17);}text+='\n';}
    return text;
}
// The inputs and derived values of one body.
QString specification_text(const OutputContext& ctx,bool payload){
    const auto& state=ctx.state;const auto& flight=*(payload?ctx.config.payload_flight:ctx.config.flight);const auto& mass=*flight.mass;const std::string prefix=payload?"payload.":"";
    auto text_of=[&](const std::string& key){return state.value(prefix+key,std::string{});};auto value=[&](const std::string& key){return state_number(state,(prefix+key).c_str());};
    QString text;auto group=[&](const QString& title){text+=(text.isEmpty()?QString{}:QString("\n"))+title+'\n';};auto row=[&](const QString& label,const QString& shown){text+=report_row("  "+label,shown);};
    auto number=[&](const QString& label,double shown,const char* unit,int decimals=3){row(label,report_number(shown,unit,decimals));};
    const double length=value("structure.length");auto from_tail=[&](double position,const Json& base){return base=="Nose"?length-position:position;};auto position=[&](const std::string& key){return from_tail(value(key),state.value(prefix+key+"_base",Json("Tail")));};
    group("Body");number("Total Length",length,"mm",1);number("Diameter",value("structure.diameter"),"mm",1);
    auto shape=QString::fromStdString(text_of("structure.nose_shape"));if(!shape.isEmpty())shape[0]=shape[0].toUpper();
    if(value("structure.nose_length")>0){row("Nose Shape",shape);number("Nose Length",value("structure.nose_length"),"mm",1);number("Nose Tip Diameter",value("structure.nose_diameter"),"mm",1);}
    if(value("structure.tail_length")>0){number("Tail Length",value("structure.tail_length"),"mm",1);number("Tail Diameter",value("structure.tail_diameter"),"mm",1);}
    const auto sets=app::fin_sets(state,payload);
    for(const auto& set:*sets){
        auto fin=[&](const char* key){return app::fin_number(set,key);};const bool angle=app::fin_value(set,"trailing_mode")=="angle";
        group(set.at("id")=="lower"?"Fin 1":"Fin 2");row("Count",QString::number(app::fin_count(set)));number("Thickness",fin("thickness"),"mm",2);number("Position from Tail",from_tail(fin("position"),app::fin_value(set,"position_base")),"mm",1);
        number("Root Chord",fin("root"),"mm",1);number("Tip Chord",fin("tip"),"mm",1);if(angle)number("Trailing Edge Angle",fin("trailing_angle"),"deg",2);else number("Trailing Edge Offset",fin("trailing"),"mm",1);number("Span",fin("span"),"mm",1);number("Offset Angle",fin("azimuth"),"deg",2);
        if(app::fin_value(set,"control")==true)row("Control Surface","Yes");
    }
    group("Mass");number("Dry Mass",value("structure.dry_mass"),"kg");if(mass.includes_fuel)row("Included in Dry Mass","Fuel");
    number("Dry CG from Tail",position("structure.dry_cg"),"mm",1);number("Roll Moment of Inertia (Izz)",value("structure.inertia_roll"),"kg m^2",5);number("Pitch Moment of Inertia (Ixx)",value("structure.inertia_pitch"),"kg m^2",5);number("Yaw Moment of Inertia (Iyy)",value("structure.inertia_yaw"),"kg m^2",5);
    if(!payload)for(auto [label,key]:{std::pair{"Upper Launch Lug from Tail","structure.upper_lug"},{"Lower Launch Lug from Tail","structure.lower_lug"}})number(label,position(key),"mm",1);
    const auto& engine=*mass.engine;
    if(!payload||state.value("payload.engine.enabled",false)){
        group("Propulsion");row("Engine Type",QString::fromStdString(text_of("engine.type")));for(const auto& item:propulsion_items(ctx,payload))text+=report_row("  "+item.label,report_number(item.value,item.unit,item.decimals));
        number("Propellant Consumed",engine.initial_fuel-engine.final_fuel+engine.initial_oxidizer-engine.final_oxidizer,"kg");if(state.value(prefix+"control.tvc_enabled",false))row("TVC","Yes");
        row("Altitude Thrust Correction",engine.altitude_correction?"Enabled":"Disabled");if(engine.altitude_correction){number("Nozzle Exit Diameter",2000*std::sqrt(engine.exit_area/pi),"mm");number("Reference Ambient Pressure",engine.reference_pressure,"Pa");}
    }
    group("Aerodynamics (Mach 0.3)");
    try{
        const auto b=app::body_summary(settings_schema(),state,payload);auto source=[&](const char* key){const auto chosen=text_of(std::string("aero.")+key+"_source");return QString(chosen=="Shape"?" (from shape)":chosen=="File"?" (file)":" (constant)");};
        auto axes=[&](const QString& label,const std::array<double,2>& values,const char* unit,int decimals,double scale,const char* key){
            const auto x=report_number(values[0],unit,decimals,scale),y=report_number(values[1],unit,decimals,scale);if(x==y)row(label,x+source(key));else{row(label+", Direction X",x+source(key));row(label+", Direction Y",y+source(key));}};
        row("Cd",report_number(b.cd,"-",4)+source("cd"));axes("CP from Tail",b.cp_axis,"mm",1,1000,"cp");axes("CNa",b.cna,"1/rad",3,1,"cna");
        for(auto [label,shown]:{std::pair{"Clp",b.clp},{"Cmq",b.cmq},{"Cnr",b.cnr}})row(label,report_number(0-shown,"-",4)+source("damping"));
        number("CG at Launch from Tail",b.cg*1000,"mm",1);number("Static Stability at Launch",(b.cg-b.cp)/b.length*100,"%",2);
    }catch(const std::exception&){row("Coefficients","N/A");}
    if(payload||state.value("para.enabled",false)){
        group("Recovery");const bool second=state.value(prefix+"para.second_enabled",false);number(second?"1st Parachute CdS":"Parachute CdS",value(payload?"para.cds":"para.first_cds"),"m^2",4);if(second)number("2nd Parachute CdS",value("para.second_cds"),"m^2",4);
    }
    return text;
}
QString result_text(const OutputContext& ctx){
    const auto early=early_termination(ctx.core,ctx.config);auto ended=[&](){return report_row("Status",QString::fromStdString(ctx.core.status))+report_row("Termination",early.isEmpty()?"Landed":"Ended early")+(early.isEmpty()?QString{}:report_row("Early Termination Cause",early));};
    auto events=[&](){QString text;for(const auto& event:ctx.core.events)text+=QString::number(event.time,'f',3).rightJustified(9)+" s | "+event_caption(ctx.metadata,event.code)+'\n';return text.isEmpty()?QString("None\n"):text;};
    const auto profile=ctx.state.value("__profile",std::string{});
    if(profile=="grid_case"||profile=="monte_carlo_case"){// One of many flights: the sampled conditions, the summary and the events.
        const QString title="Polaris "+QString(profile=="grid_case"?"Grid":"Monte Carlo")+" Case Result";QString text=title+'\n'+QString(title.size(),'=')+"\n\n"+report_section("Run");
        text+=report_row("Polaris Version",QString::fromStdString(version_label()))+report_row("Case",QString::fromStdString(ctx.state.value("__case_id",std::string{})))+ended();
        text+='\n'+report_section("Conditions");for(auto it=ctx.state.at("__case_values").begin();it!=ctx.state.at("__case_values").end();++it){const auto label=sample_axis_label(it.key());const auto unit=label.lastIndexOf(" [");text+=report_row(unit>0?label.left(unit):label,report_number(it.value(),unit>0?label.mid(unit+2).chopped(1):QString{},it.value().is_number()&&std::abs(it.value().get<double>())<1?6:3));}
        return text+'\n'+report_section("Flight Summary")+flight_summary_text(to_json(ctx.core.summary),landing_zones(ctx.state))+'\n'+report_section("Events")+events();
    }
    const auto& c=ctx.config;auto summary=to_json(ctx.core.summary),diagnostics=to_json(ctx.core.diagnostics);QString text="Polaris Simulation Result\n=========================\n\n"+report_section("Run");
    text+=report_row("Polaris Version",QString::fromStdString(version_label()));
    text+=report_row("Model",report_value(ctx.state.value("__output_title",ctx.state.value("out.name",Json(nullptr)))));
    text+=report_row("Mode",report_value(ctx.state.value("sim.mode",Json("Single"))));text+=ended();
    auto run=diagnostics.value("run_metadata",Json::object());text+=report_row("Simulation Executed At (UTC)",report_value(run.value("executed_at_utc",Json(nullptr))));text+=report_row("Calculation Duration",report_number(run.value("calculation_duration_s",Json(nullptr)),"s"));
    Json duration=nullptr;for(const auto& event:ctx.core.events)if(event.code=="SIMULATION_END")duration=event.time;text+=report_row("Simulated Flight Duration",report_number(duration,"s"));
    // Time grid (spec 1.312): event times are points of the minimum time step.
    text+=report_row("Maximum Time Step",report_number(c.time_step_s,"s",6));
    text+=report_row("Minimum Time Step",report_number(c.min_time_step_s,"s",8));
    text+='\n'+report_section("Warnings / Errors");bool warning=false;for(const char* key:{"model_warnings","invalid_trajectories"})if(diagnostics.contains(key)&&!diagnostics.at(key).empty()){for(const auto& item:diagnostics.at(key))text+="- "+report_value(item)+'\n';warning=true;}
    if(c.payload_flight&&ctx.core.payload_hard.empty()){text+="Payload separation was not reached: "+report_value(diagnostics.value("payload_separation_reason",Json(nullptr)))+'\n';warning=true;}
    if(ctx.core.status!="SUCCESS"){text+=QString::fromStdString(ctx.core.status+": "+ctx.core.termination)+'\n';warning=true;}if(!warning)text+="None\n";
    // Rows of the summary table are placed at the part of the flight they belong to.
    auto items=summary_items(ctx);
    auto more=[&](const std::string& part){QString rows;
        if(part.rfind("before payload",0)==0&&!c.payload_flight)return rows;if(part=="before payload_soft"&&c.payload_parachute_mode=="off")return rows;
        if(part=="before soft"&&c.parachute_deployment_mode!="off")rows+=report_row("Parachute Mode",QString::fromStdString(c.parachute_deployment_mode));
        if(part=="before payload_soft")rows+=report_row("Payload Parachute Mode",QString::fromStdString(c.payload_parachute_mode));
        for(const auto& group:summary_labels(part)){if(!rows.isEmpty()&&&group!=&summary_labels(part).front())rows+='\n';for(const char* label:group)for(auto it=items.begin();it!=items.end();++it)if(it->label==label){rows+=it->row();items.erase(it);break;}}
        return rows;};
    text+='\n'+report_section("Flight Summary");text+=flight_summary_text(summary,landing_zones(ctx.state),more);
    if(!items.empty()){text+='\n';for(const auto& item:items)text+=item.row();}
    text+='\n'+report_section("Vehicle Specifications")+specification_text(ctx,false);
    if(c.payload_flight)text+='\n'+report_section("Payload Specifications")+specification_text(ctx,true);
    text+='\n'+report_section("Launch / Environment");text+=report_row("Launch Date / Time",report_value(ctx.state.value("launch.datetime",Json(nullptr))));
    text+=report_row("Launch Point","["+report_number(state_number(ctx.state,"launch.latitude"),"",8)+", "+report_number(state_number(ctx.state,"launch.longitude"),"",8)+"] [deg]");text+=report_row("Launch Altitude",report_number(state_number(ctx.state,"launch.altitude"),"m"));text+=report_row("Launch Rail Length",report_number(state_number(ctx.state,"launch.rail_length"),"m"));
    text+=report_row("Initial True Azimuth",report_number(c.azimuth_deg,"deg",2));text+=report_row("Initial Elevation",report_number(c.elevation_deg,"deg",2));
    double magnetic=state_number(ctx.state,"launch.azimuth"),declination=std::remainder(c.azimuth_deg-magnetic,360.);
    if(std::abs(declination)>1e-9){text+=report_row("Initial Magnetic Azimuth",report_number(magnetic,"deg",2));text+=report_row("Applied Magnetic Declination",report_number(declination,"deg",4));}
    bool wind_enabled=ctx.state.value("wind.enabled",false),uv=ctx.state.value("__wind_uv",false);
    if(wind_enabled&&!uv&&ctx.state.value("wind.model",std::string{})=="File"){QFile input(path_string(input_path(ctx.state.value("wind.file",std::string{}))));if(input.open(QIODevice::ReadOnly)){auto header=QString::fromUtf8(input.readLine()).remove(QChar(0xfeff)).remove('"').trimmed().split(',');uv=header.size()>=3&&header[0].trimmed()=="alt[m]"&&header[1].trimmed()=="u[m/s]"&&header[2].trimmed()=="v[m/s]";}}
    text+=report_row("Wind Model",wind_enabled?report_value(ctx.state.value("wind.model",Json(nullptr))):"Disabled");
    if(wind_enabled){double north=value_at(ctx,"hard","vel_NED_x[m/s]",0),speed=NAN,from=NAN;if(std::isfinite(north)){const auto& wind=POLARIS_QUANTITY("wind_ned");auto row=ctx.cached_evaluation("hard",0,0,wind.mask);if(row.status==Valid){double n=row.sample.at(wind.offset),e=row.sample.at(wind.offset+1);speed=std::hypot(n,e);if(speed>0){from=std::atan2(-e,-n)*180/pi;if(from<0)from+=360;}}}text+=report_row("Wind Speed at Launch Point",report_number(speed,"m/s"));text+=report_row("Wind Direction at Launch Point (true)",report_number(from,"deg",2));}
    text+=report_row("Temperature at Launch Point",report_number(state_number(ctx.state,"atmosphere.temperature"),"deg C",2));text+=report_row("Pressure at Launch Point",report_number(state_number(ctx.state,"atmosphere.pressure"),"hPa",2));
    text+=report_row("Surface Model",c.surface->gsi?"GSI terrain":"Constant altitude");QStringList sources;for(const auto& source:c.surface->sources_used)sources<<QString::fromStdString(source);
    if(c.surface->gsi){text+=report_row("Terrain Data Sources",sources.isEmpty()?"N/A":sources.join(", "));text+=report_row("Terrain Data Provider","Geospatial Information Authority of Japan");text+=report_row("Terrain Source URL","https://maps.gsi.go.jp/development/ichiran.html");}
    text+=report_row("Altitude Reference",c.flight->height_datum?"WGS84 ellipsoid height (geoid conversion)":"Input height");
    text+='\n'+report_section("Events");
    text+=events();
    return text;
}
}
QString flight_summary_text(const Json& summary,const std::vector<LandingZone>& zones,const std::function<QString(const std::string&)>& more){auto rows=[&](const std::string& part){return more?more(part):QString{};};QString text=launch_clear_text(summary)+rows("clear")+'\n';auto number=[&](const char* label,const std::string& key,const char* unit,int decimals=3,double scale=1.){text+=report_row(label,report_number(summary.value(key,Json(nullptr)),unit,decimals,scale));};auto point=[&](const char* label,const std::string& prefix){auto lat=summary.value(prefix+"_latitude_deg",Json(nullptr)),lon=summary.value(prefix+"_longitude_deg",Json(nullptr));text+=report_row(label,lat.is_number()&&lon.is_number()?"["+report_number(lat,"",8)+", "+report_number(lon,"",8)+"] [deg]":"N/A");};
    number("Ascent Max Q X+","max_dynamic_pressure_time_s","s");number("Ascent Max Q Altitude","max_dynamic_pressure_altitude_m","m");number("Ascent Max Q","max_dynamic_pressure_pa","Pa");text+='\n';
    number("Ascent Max Airspeed X+","max_velocity_time_s","s");number("Ascent Max Airspeed Altitude","max_velocity_altitude_m","m");number("Ascent Max Airspeed","max_velocity_m_s","m/s");text+='\n';
    number("Ascent Max Mach X+","max_mach_time_s","s");number("Ascent Max Mach Altitude","max_mach_altitude_m","m");number("Ascent Max Mach","max_mach","-");text+='\n';if(const auto ascent=rows("ascent");!ascent.isEmpty())text+=ascent+'\n';
    number("Apogee X+","apogee_time_s","s");number("Apogee Altitude","apogee_altitude_m","m");point("Apogee Point","apogee");number("Apogee Downrange","apogee_downrange_m","m");number("Apogee Airspeed","apogee_air_velocity_m_s","m/s");if(summary.contains("maximum_observed_altitude_m"))number("Maximum Observed Altitude","maximum_observed_altitude_m","m");
    for(const auto& branch:std::vector<std::pair<std::string,QString>>{{"hard","Ballistic Landing"},{"soft","Parachute Landing"},{"payload_hard","Payload Ballistic Landing"},{"payload_soft","Payload Parachute Landing"}}){const auto before=rows("before "+branch.first);if(before.isEmpty()&&branch.first.rfind("payload",0)==0&&!summary.contains(branch.first+"_landing_time_s"))continue;if(!before.isEmpty())text+='\n'+before;text+='\n';auto prefix=branch.first+"_landing";
        if(!summary.value(prefix+"_time_s",Json(nullptr)).is_number()){text+=report_row(branch.second,"N/A");continue;}for(const auto& suffix:std::vector<std::tuple<const char*,const char*,const char*>>{{" X+","_time_s","s"},{" Altitude","_altitude_m","m"},{" Downrange","_downrange_m","m"},{" Ground Speed","_velocity_m_s","m/s"}})number((branch.second+std::get<0>(suffix)).toUtf8().constData(),prefix+std::get<1>(suffix),std::get<2>(suffix));point((branch.second+" Point").toUtf8().constData(),prefix);
        if(!zones.empty()){const auto lat=summary.value(prefix+"_latitude_deg",Json(nullptr)),lon=summary.value(prefix+"_longitude_deg",Json(nullptr));const auto check=lat.is_number()&&lon.is_number()?check_landing(zones,lat.get<double>(),lon.get<double>()):std::nullopt;
            text+=report_row(branch.second+" Area",check?QString(check->inside?"Inside":"Outside")+(check->zone.empty()?QString{}:(check->inside?" (":" (nearest: ")+QString::fromStdString(check->zone)+")"):QString("N/A"));if(check)text+=report_row(branch.second+" Area Margin",report_number(check->margin,"m"));}
        text+=rows(branch.first);}
    return text;
}
std::string OutputColumn::dense_quantity()const{const auto& d=definition(quantity);if(total)return quantity+".norm";if(d.width>1)return quantity+"."+std::string(1,(d.width==4?"xyzw":"xyz")[component]);return quantity;}
QString custom_output_filename(const Json& spec){
    auto name=QString::fromStdString(spec.at("name")),format=QString::fromStdString(spec.at("format"));
    if(format!="txt"&&format!="csv"&&format!="png")throw std::invalid_argument("Unsupported custom output format");
    static const QRegularExpression reserved("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)",QRegularExpression::CaseInsensitiveOption),invalid("[<>:\"/\\\\|?*\\x00-\\x1f]");
    if(name.isEmpty()||name=="."||name==".."||name.contains(reserved)||name.contains(invalid)||name.endsWith('.')||name.endsWith(' '))throw std::invalid_argument("#LOC_Output_Custom_InvalidSettings");
    auto filename=name.endsWith('.'+format,Qt::CaseInsensitive)?name:name+'.'+format;
    static const std::set<QString> built_in=[](){
        std::set<QString> names{"debug_log.txt"};
        const auto& files=resource_json("application_schema.json").at("output").at("file_map");
        for(auto it=files.begin();it!=files.end();++it)
            for(const auto& file:it.value())
                names.insert(QString::fromStdString(file.get<std::string>()).normalized(QString::NormalizationForm_KC).toCaseFolded());
        return names;
    }();
    if(built_in.count(filename.normalized(QString::NormalizationForm_KC).toCaseFolded()))throw std::invalid_argument("#LOC_Output_Custom_InvalidSettings");
    return filename;
}
static Json validated_custom_output_specs(const Json& state){
    auto specs=Json::parse(state.value("out.custom_outputs",std::string("[]")));
    if(!specs.is_array())throw std::invalid_argument("Custom outputs must be an array");
    std::set<QString> names;
    for(const auto& spec:specs){
        auto name=custom_output_filename(spec).normalized(QString::NormalizationForm_KC).toCaseFolded();
        if(!names.insert(name).second)throw std::invalid_argument("#LOC_Desktop_DuplicateOutput");
    }
    return specs;
}
QByteArray csv_bytes(const QString& text){auto bytes=text.toUtf8();if(bytes.size()!=text.size())bytes.prepend("\xEF\xBB\xBF");return bytes;}
QString csv_field(QString s){if(s.contains(',')||s.contains('"')||s.contains('\n')||s.contains('\r')){s.replace('"',"\"\"");s='"'+s+'"';}return s;}
QString output_unit(const std::string& code){auto a=code.rfind('['),b=code.rfind(']');return a==std::string::npos?QString{}:QString::fromStdString(code.substr(a+1,b-a-1));}
// scope_log_columns: columns of the standard logs, which follow the settings. scope_columns: every column for every
// trajectory; custom outputs may select any of them and unavailable values are written as N/A. Under the canopy the lines are not
// modelled, so the calculated attitude is not the one of the descent: attitude_columns are left out there.
Json active_output_metadata(const Json& metadata,const Json& state){auto result=metadata;
    auto listed=[](const Json& list,const Json& column){return std::find(list.begin(),list.end(),column)!=list.end();};auto given=[&](const std::string& scope,const Json& column){return (scope!="soft"&&scope!="payload_soft")||!listed(metadata.at("attitude_columns"),column);};
    auto logs=metadata.at("scope_columns");auto merge=[&](const char* from,const char* to){auto& target=logs[to];for(const auto& column:logs.at(from))if(given(to,column)&&!listed(target,column))target.push_back(column);};
    merge("hard","payload_hard");merge("hard","soft");merge("soft","payload_soft");
    if(!state.value("payload.engine.enabled",false))for(const char* scope:{"payload_hard","payload_soft"}){auto kept=Json::array();for(const auto& column:logs.at(scope)){auto name=column.get<std::string>();bool engine=name.rfind("mdot_",0)==0||name.rfind("moment_jet_damping_",0)==0;for(const char* entry:{"mass_fuel[kg]","mass_oxidizer[kg]","mass_propellant[kg]","cg_propellant[mm]","thrust[N]","Isp[s]"})engine|=name==entry;if(!engine)kept.push_back(column);}logs[scope]=std::move(kept);}
    result["scope_log_columns"]=std::move(logs);
    {
        auto extend=[&](const std::string& from,const std::string& to){
            auto originals=result["templates"];for(auto it=originals.begin();it!=originals.end();++it)if(it.value().contains("scope")&&it.value().at("scope").is_string()&&it.value().at("scope")==from){
                auto id=to+it.key().substr(from.size());if(result["templates"].contains(id)||(it.value().contains("column")&&!given(to,it.value().at("column"))))continue;auto entry=it.value();entry["identifier"]=id;entry["scope"]=to;result["templates"][id]=std::move(entry);
            }
        };
        extend("hard","soft");extend("soft","hard");extend("hard","payload_hard");extend("hard","payload_soft");
    }
    for(const auto& item:custom_text_inputs())result["templates"][item.at("identifier").get<std::string>()]=item;
    auto columns=Json::array();for(const auto& column:metadata.at("columns"))if(column!="Events")columns.push_back(column);
    for(auto& scope:result["scope_columns"].items()){scope.value()=Json::array();for(const auto& column:columns)if(given(scope.key(),column))scope.value().push_back(column);}
    return result;
}
OutputColumn output_column(const Json& meta,const std::string& column){
    if(std::find(meta.at("columns").begin(),meta.at("columns").end(),column)==meta.at("columns").end())throw std::invalid_argument("Unknown output column: "+column);
    auto stop=column.rfind('[');auto name=column.substr(0,stop);
    for(const auto& entry:meta.at("log_columns")){auto key=entry[0].get<std::string>();if(!meta.at("quantity_map").contains(key))continue;auto quantity=meta.at("quantity_map").at(key).get<std::string>();const auto& d=definition(quantity);const auto& names=entry[1];auto unit=output_unit(column);double scale=d.unit=="rad"&&unit=="deg"?180/pi:d.unit=="m"&&unit=="mm"?1000.:1.;
        for(size_t i=0;i<names.size();++i)if(name==names[i].get<std::string>()){if(i>=d.width)throw std::invalid_argument("Invalid output component: "+column);return {quantity,i,false,scale};}
        auto first=names[0].get<std::string>();auto split=first.rfind('_');if(d.width==3&&split!=std::string::npos&&name==first.substr(0,split)+"_total")return {quantity,0,true,scale};
    }
    throw std::invalid_argument("Unknown output column: "+column);
}
void write_png(QIODevice* device,const QImage& image){QImageWriter writer(device,"png");writer.setCompression(11);if(!writer.write(image))throw std::runtime_error(writer.errorString().toStdString());}
namespace {
size_t output_workers(const OutputContext&){return size_t(std::clamp(QThread::idealThreadCount()-1,1,8));}
// Evaluates points on worker threads in blocks (trajectory evaluation is pure) and hands the rows over in order.
void evaluate_points(const OutputContext& context,const std::string& scope,const std::vector<std::pair<double,int>>& points,unsigned mask,const std::function<void(size_t,const EvaluationRow&)>& consume){
    const size_t workers=output_workers(context);std::vector<EvaluationRow> rows;
    for(size_t start=0;start<points.size();start+=4096){size_t count=std::min<size_t>(4096,points.size()-start);rows.assign(count,{});
        if(context.config.cancel&&context.config.cancel())throw Cancelled();
        parallel_for(count,count>=256?workers:1,[&](size_t i){rows[i]=context.evaluate_row(scope,points[start+i].first,points[start+i].second,mask);});
        for(size_t i=0;i<count;++i)consume(start+i,rows[i]);}
}
}
EvaluationRow OutputContext::cached_evaluation(const std::string& scope,double time,int side,unsigned mask)const{
    if(config.cancel&&config.cancel())throw Cancelled();auto key=std::make_tuple(scope,time,side);unsigned combined=mask;
    {std::lock_guard<std::mutex> lock(cache_mutex);auto found=samples.find(key);
        if(found!=samples.end()){if((found->second.mask&mask)==mask)return found->second.row;combined|=found->second.mask;}}
    // Evaluate without the lock. A field's value does not depend on which other fields the mask requests, so a
    // concurrent evaluation of the same point gives the same numbers.
    auto row=evaluate_row(scope,time,side,combined);
    auto bytes=[](const EvaluationRow& value){return sizeof(CachedSample)+128+value.state.capacity()*sizeof(double)+value.sample.registered.capacity()*sizeof(double)+value.error.capacity();};
    std::lock_guard<std::mutex> lock(cache_mutex);auto found=samples.find(key);
    if(found!=samples.end()&&(found->second.mask&combined)==combined)return row;
    size_t old=found==samples.end()?0:bytes(found->second.row),size=bytes(row);
    if(sample_bytes-old+size>64*1024*1024){samples.clear();sample_bytes=0;old=0;}sample_bytes=sample_bytes-old+size;auto& cached=samples[key];cached.mask=combined;cached.row=row;return row;
}
EvaluationRow OutputContext::evaluate_row(const std::string& scope,double time,int side,unsigned mask)const{
    // Output spans separation to landing; the numerical recovery branch still begins at deployment.
    bool prefix=scope=="payload_soft"&&!core.payload_soft.empty()&&(time<core.payload_soft.front()->times.front()||(side<0&&time==core.payload_soft.front()->times.front()));
    return core.evaluation->evaluate(prefix?"payload_hard":scope,time,side,mask);
}
void OutputContext::evaluate_many(const std::string& scope,const State& times,unsigned mask,const std::function<void(size_t,const EvaluationRow&)>& consume)const{
    if(scope!="payload_soft"){core.evaluation->evaluate_many(scope,times,0,mask,consume);return;}
    // CSV input is sorted. Keep its existing batched evaluation path and split only at deployment.
    if(core.payload_soft.empty()){core.evaluation->evaluate_many(scope,times,0,mask,consume);return;}
    auto at=std::lower_bound(times.begin(),times.end(),core.payload_soft.front()->times.front());size_t split=size_t(at-times.begin());
    if(split==0){core.evaluation->evaluate_many(scope,times,0,mask,consume);return;}
    core.evaluation->evaluate_many("payload_hard",State(times.begin(),at),0,mask,consume);
    if(at!=times.end())core.evaluation->evaluate_many(scope,State(at,times.end()),0,mask,[&](size_t i,const EvaluationRow& row){consume(split+i,row);});
}
bool OutputContext::available(const std::string& raw)const{auto s=scope_name(raw);return s=="launcher"?!core.launcher.empty():s=="hard"?!core.hard.empty()||!core.flight.empty():s=="soft"?!core.soft.empty():s=="payload_hard"?!core.payload_hard.empty():s=="payload_soft"?!core.payload_soft.empty():false;}
std::pair<double,double> OutputContext::range(const std::string& raw)const{auto s=scope_name(raw);const auto* values=s=="launcher"?&core.launcher:s=="hard"?&core.hard:s=="soft"?&core.soft:s=="payload_hard"?&core.payload_hard:&core.payload_soft;
    double end=values->empty()?(!core.flight.empty()?core.flight.back()->end_time:0):values->back()->end_time,start=s.rfind("payload",0)==0?(core.payload_hard.empty()?end:core.payload_hard.front()->times.front()):0;return {start,end};}
const OutputColumn& OutputContext::resolved_column(const std::string& code)const{std::lock_guard<std::mutex> lock(cache_mutex);auto found=column_cache.find(code);if(found==column_cache.end())found=column_cache.emplace(code,output_column(metadata,code)).first;return found->second;}
double OutputContext::column(const std::string& raw,const std::string& code,double time,int side)const{auto s=scope_name(raw);const auto& item=resolved_column(code);auto& d=definition(item.dense_quantity());const auto& row=cached_evaluation(s,time,side,d.mask);if(row.status==Failed)throw NumericalError(row.error);if(row.status!=Valid)return NAN;
    return row.sample.at(d.offset)*item.scale;
}
double OutputContext::point(const Json& point,const std::string& raw_scope)const{
    if(point.at("kind")=="time")return point.at("value").get<double>();
    auto name=point.at("value").get<std::string>(),scope=scope_name(raw_scope);auto bounds=range(scope);
    if(name=="simulation_start"||name=="simulation_end"){const auto code=name=="simulation_start"?"SIMULATION_START":"SIMULATION_END";for(const auto& event:core.events)if(event.code==code)return event.time;throw std::invalid_argument("Selected simulation event was not reached: "+name);}
    if(name=="start"||name=="trajectory_start")return bounds.first;if(name=="end"||name=="trajectory_end")return bounds.second;
    auto identifier=scope+"."+name;
    if(!metadata.at("scoped_events").contains(identifier))throw std::invalid_argument("Event is unavailable for trajectory: "+identifier);
    if(name=="landing"){auto key=scope+"_landing_time_s";auto found=core.summary.find(key);if(found!=core.summary.end()){auto value=to_json(found->second);if(value.is_number())return value.get<double>();}}
    else for(const auto& code:metadata.at("scoped_events").at(identifier).at("codes"))for(const auto& event:core.events)if(event.code==code.get<std::string>()&&event.time>=bounds.first-1e-12&&event.time<=bounds.second+1e-12){if(event.code=="HARD_LANDING"&&((scope=="soft")!=(event.source=="parachute")))continue;if(scope=="soft"&&event.code=="APOGEE"&&event.time>core.deployment+1e-12)continue;return event.time;}
    throw std::invalid_argument("Selected interval event was not reached: "+identifier);
}State OutputContext::times(const std::string& scope,const Json* interval)const{auto [begin,end]=range(scope);if(interval){begin=std::max(begin,point(interval->at("start"),scope));end=std::min(end,point(interval->at("end"),scope));}if(end<=begin)throw std::invalid_argument("Empty output interval");double step=config.output_step_s;double sample_count=(end-begin)/step;if(!std::isfinite(sample_count)||sample_count>20000000||sample_count<0)throw std::invalid_argument("Output sampling budget exceeded");size_t count=size_t(std::floor(sample_count));State result;result.reserve(count+2);for(size_t i=0;i<=count;++i)result.push_back(begin+i*step);if(result.back()<end)result.push_back(end);else result.back()=end;return result;}
State OutputContext::csv_times(const std::string& scope)const{
    // Rows are k*output_step only, from the start to the end of the trajectory, both raised to the next row.
    auto interval=log_interval(*this,scope);double step=config.output_step_s;if(!std::isfinite(step)||step<=0)throw std::invalid_argument("Invalid output sampling interval");
    double first=std::round(grid_ceil(interval.begin,step)/step),last=std::round(grid_ceil(interval.end,step)/step)-(interval.open_end?1:0),count=last-first+1;
    if(!std::isfinite(count)||count>20000000)throw std::invalid_argument("Output sampling budget exceeded");
    State result;if(count<=0)return result;result.reserve(size_t(count));for(size_t i=0;i<size_t(count);++i)result.push_back((first+double(i))*step);return result;
}
const std::set<double>& OutputContext::discontinuities()const{
    // Filled once, never changed afterwards, so the returned reference stays valid without the lock.
    std::lock_guard<std::mutex> lock(cache_mutex);
    if(!boundaries_ready){std::set<double> values;for(const auto& phase:core.evaluation->phases){for(const auto& reset:phase.segment->resets)values.insert(reset.time);for(const auto& piece:phase.segment->pieces)if(piece.left_endpoint)values.insert(piece.stop());values.insert(phase.segment->times.front());}phase_boundaries=std::move(values);boundaries_ready=true;}return phase_boundaries;
}
State OutputContext::plot_times(const std::string& scope,const Json* interval)const{
    if(!interval){std::lock_guard<std::mutex> lock(cache_mutex);auto cached=plot_time_cache.find(scope);if(cached!=plot_time_cache.end())return cached->second;}
    auto sample=times(scope,interval);const double begin=sample.front(),end=sample.back();for(double t:discontinuities())if(t>begin&&t<end)sample.push_back(t);std::sort(sample.begin(),sample.end());sample.erase(std::unique(sample.begin(),sample.end()),sample.end());
    // Reuse only default grids, with a separate 2.5 MiB bound for five trajectories.
    if(!interval&&sample.size()<=65536){std::lock_guard<std::mutex> lock(cache_mutex);if(plot_time_cache.size()<5)plot_time_cache.emplace(scope,sample);}return sample;
}
Series OutputContext::quantity_series(const std::string& scope,const std::string& x,const std::string& y,const Json* interval)const{Series result;const auto& xd=definition(x);const auto& yd=definition(y);result.unit=QString::fromStdString(yd.unit);auto sample=plot_times(scope,interval);const auto& boundaries=discontinuities();result.x.reserve(sample.size());result.y.reserve(sample.size());
    // Same-time left/right values show the actual jump. Only unavailable values break the line.
    std::vector<std::pair<double,int>> points;points.reserve(sample.size()+8);for(double t:sample){if(boundaries.count(t)&&t!=sample.front()&&t!=sample.back()){points.push_back({t,-1});points.push_back({t,1});}else points.push_back({t,0});}
    evaluate_points(*this,scope,points,xd.mask|yd.mask,[&](size_t,const EvaluationRow& row){if(row.status==Failed)throw NumericalError(row.error);result.x.push_back(row.status==Valid?row.sample.at(xd.offset):NAN);result.y.push_back(row.status==Valid?row.sample.at(yd.offset):NAN);});return result;
}
QString custom_series_label(const Json& metadata,const Json& series){auto label=QString::fromStdString(series.value("legend",std::string{}));if(!label.trimmed().isEmpty())return label;auto column=series.at("column").get<std::string>();if(std::find(metadata.at("columns").begin(),metadata.at("columns").end(),column)!=metadata.at("columns").end())return caption(metadata,column);return QString::fromStdString(column);}
Series OutputContext::series(const std::string& scope,const std::string& x,const std::string& y,const Json* interval)const{const auto& xc=resolved_column(x);const auto& yc=resolved_column(y);auto result=quantity_series(scope,xc.dense_quantity(),yc.dense_quantity(),interval);result.name=caption(metadata,y,false)+" ("+trajectory_caption(scope_name(scope))+")";result.unit=output_unit(y);if(xc.scale!=1)for(auto& v:result.x)v*=xc.scale;if(yc.scale!=1)for(auto& v:result.y)v*=yc.scale;return result;
}
QString PlotAxis::label(double value)const{
    if(std::abs(value)<step*1e-9)value=0;
    int exponent=int(std::floor(std::log10(step))),decimals=std::max(0,-exponent+(std::abs(step/std::pow(10.,exponent)-2.5)<1e-8?1:0));
    if((std::abs(value)>=1e10)||(step<1e-5)){int digits=std::clamp(int(std::ceil(std::log10(std::max(std::abs(value)/step,1.))))+2,4,17);return QString::number(value,'g',digits);}
    return QString::number(value,'f',std::min(decimals,12));
}
PlotAxis plot_axis(double a,double b,bool zero_minimum,int intervals,double padding){
    if(!std::isfinite(a)||!std::isfinite(b)){a=0;b=1;}if(a>b)std::swap(a,b);
    if(a==b){double d=a==0?.5:std::abs(a)*.005;a-=d;b+=d;}
    double pad=(b-a)*padding;a=zero_minimum?0:a-pad;b+=pad;
    double raw=(b-a)/std::max(intervals,2),power=std::pow(10.,std::floor(std::log10(raw))),ratio=raw/power;
    double step=(ratio<=1?1:ratio<=2?2:ratio<=2.5?2.5:ratio<=5?5:10)*power;
    if(!std::isfinite(step)||step<=0||!std::isfinite(a/step)||!std::isfinite(b/step))throw std::invalid_argument("Plot range cannot be represented");
    // Tick spacing must not expand the visible data interval to distant tick boundaries.
    PlotAxis result;result.step=step;result.lower=a;result.upper=b;
    double first=std::ceil(a/step-1e-10)*step;auto count=std::floor((b-first)/step+1e-10);
    if(count>100)throw std::invalid_argument("Plot tick budget exceeded");
    for(int i=0;i<=count;++i){double tick=first+i*step;if(tick>=a&&tick<=b)result.ticks.push_back(tick);}return result;
}
namespace {
struct LegendLayout{QSizeF size;std::vector<double> heights;};
QFont legend_font(QFont font){if(font.pixelSize()>0)font.setPixelSize(std::max(1,int(std::lround(font.pixelSize()*.9))));else font.setPointSizeF(std::max(1.,font.pointSizeF()*.9));return font;}
LegendLayout legend_layout(const QFont& font,const std::vector<PlotLegendEntry>& entries,double maximum){
    LegendLayout result;QFontMetricsF metrics(font);double textWidth=std::max(80.,maximum-60),height=12,width=0;
    for(const auto& entry:entries){auto bounds=metrics.boundingRect(QRectF(0,0,textWidth,10000),Qt::TextWordWrap,entry.label);double row=std::max(metrics.lineSpacing(),bounds.height())+3;result.heights.push_back(row);height+=row;width=std::max(width,bounds.width());}
    result.size=QSizeF(std::min(maximum,std::max(100.,width+60)),height);return result;
}
}
QSizeF plot_legend_size(const QFont& font,const std::vector<PlotLegendEntry>& entries,double maximum){return entries.empty()?QSizeF{}:legend_layout(legend_font(font),entries,maximum).size;}
void draw_plot_legend(QPainter& painter,const QPointF& at,const std::vector<PlotLegendEntry>& entries,double maximum){
    if(entries.empty())return;painter.save();painter.setFont(legend_font(painter.font()));auto layout=legend_layout(painter.font(),entries,maximum);painter.setPen(QPen(QColor("#bcbcbc"),1));painter.setBrush(Qt::white);painter.drawRoundedRect(QRectF(at,layout.size),4,4);double y=at.y()+6;
    for(size_t i=0;i<entries.size();++i){const auto& entry=entries[i];double middle=y+layout.heights[i]/2;QPointF a(at.x()+10,middle),b(at.x()+42,middle);painter.setPen(QPen(entry.color,2,entry.style));painter.setBrush(Qt::NoBrush);
        if(entry.symbol==LegendSymbol::Area){painter.setPen(QColor("#aaaaaa"));painter.setBrush(entry.color);painter.drawRect(QRectF(a-QPointF(0,5),QSizeF(32,10)));}
        else if(entry.symbol==LegendSymbol::Cross){auto center=(a+b)/2;painter.drawLine(center-QPointF(5,0),center+QPointF(5,0));painter.drawLine(center-QPointF(0,5),center+QPointF(0,5));}
        else if(entry.symbol==LegendSymbol::Dot){painter.setPen(Qt::NoPen);painter.setBrush(entry.color);painter.drawEllipse((a+b)/2,4,4);}
        else if(entry.symbol==LegendSymbol::XMark){auto center=(a+b)/2;painter.drawLine(center-QPointF(6,6),center+QPointF(6,6));painter.drawLine(center+QPointF(-6,6),center+QPointF(6,-6));}
        else if(entry.symbol==LegendSymbol::Diamond){auto center=(a+b)/2;painter.drawPolygon(QPolygonF{center+QPointF(0,-7),center+QPointF(7,0),center+QPointF(0,7),center+QPointF(-7,0)});}
        else if(entry.symbol==LegendSymbol::Triangle){auto center=(a+b)/2;painter.drawPolygon(QPolygonF{center+QPointF(0,-7),center+QPointF(-6,5),center+QPointF(6,5)});}
        else {painter.drawLine(a,b);if(entry.symbol==LegendSymbol::Point){painter.setBrush(Qt::white);painter.drawEllipse((a+b)/2,3,3);}}
        painter.setPen(Qt::black);painter.drawText(QRectF(at.x()+50,y,layout.size.width()-60,layout.heights[i]),Qt::AlignLeft|Qt::AlignVCenter|Qt::TextWordWrap,entry.label);y+=layout.heights[i];
    }painter.restore();
}
QFont plot_font(int pixel_size,QFont::Weight weight){QFont font("Segoe UI");font.setPixelSize(pixel_size);font.setWeight(weight);return font;}
QImage plot_image(const std::vector<Series>& series,const QString& x_label,const QString& left_label,const QString& right_label,const PlotOptions& options){
    const QColor colors[]={QColor("#2878b5"),QColor("#df8126"),QColor("#4b9b63"),QColor("#bd4760"),QColor("#8061a8")};auto font=plot_font(20);std::vector<PlotLegendEntry> legend;double xmin=INFINITY,xmax=-INFINITY,lmin=INFINITY,lmax=-INFINITY,rmin=INFINITY,rmax=-INFINITY;bool right=false;
    for(size_t n=0;n<series.size();++n){const auto& row=series[n];right|=row.axis=="right";if(!row.name.isEmpty())legend.push_back({row.name,row.color.isValid()?row.color:colors[n%5],row.style});for(size_t i=0;i<std::min(row.x.size(),row.y.size());++i)if(std::isfinite(row.x[i])&&std::isfinite(row.y[i])){xmin=std::min(xmin,row.x[i]);xmax=std::max(xmax,row.x[i]);auto& low=row.axis=="right"?rmin:lmin;auto& high=row.axis=="right"?rmax:lmax;low=std::min(low,row.y[i]);high=std::max(high,row.y[i]);}}
    for(const auto& band:options.bands)if(!band.label.isEmpty())legend.push_back({band.label,QColor("#dedede"),Qt::SolidLine,LegendSymbol::Area});
    for(const auto& marker:options.markers){if(!std::isfinite(marker.x)||!std::isfinite(marker.y))continue;legend.push_back({marker.label,marker.color,Qt::SolidLine,marker.symbol});xmin=std::min(xmin,marker.x);xmax=std::max(xmax,marker.x);lmin=std::min(lmin,marker.y);lmax=std::max(lmax,marker.y);}
    if(options.equal_axes&&std::isfinite(xmin)&&std::isfinite(lmin)){
        // The drawing area is about 1080 by 650 pixels; widen the shorter span to the same metres per pixel.
        double perPixel=std::max({(xmax-xmin)/1080.,(lmax-lmin)/650.,1./650.});auto widen=[&](double& a,double& b,double pixels){double add=(perPixel*pixels-(b-a))/2;a-=add;b+=add;};widen(xmin,xmax,1080);widen(lmin,lmax,650);}
    auto x=plot_axis(xmin,xmax,false,8,options.time_axis?0.:.05),left=plot_axis(lmin,lmax),other=plot_axis(rmin,rmax);
    // A fixed bound replaces the automatic one without padding; a single bound beyond the data keeps the automatic span.
    auto ranged=[](const PlotAxis& axis,const PlotRange& range){bool low=std::isfinite(range.minimum),high=std::isfinite(range.maximum);if(!low&&!high)return axis;double a=low?range.minimum:axis.lower,b=high?range.maximum:axis.upper;if(!(a<b)){if(low&&high)return axis;double span=axis.upper-axis.lower;if(low)b=a+span;else a=b-span;}return plot_axis(a,b,false,8,0.);};
    x=ranged(x,options.x_range);left=ranged(left,options.left_range);other=ranged(other,options.right_range);QFontMetricsF metrics(font);auto label_width=[&](const PlotAxis& axis){double width=0;for(double t:axis.ticks)width=std::max(width,metrics.horizontalAdvance(axis.label(t)));return width;};double lm=std::max(100.,label_width(left)+50),rm=right?std::max(100.,label_width(other)+50):std::max(16.,label_width(x)/2+4);
    if(!options.show_legend)legend.clear();const int titleHeight=options.title.isEmpty()?0:38;QRectF area(lm,20+titleHeight,1200-lm-rm,650);double legendWidth=std::min(520.,area.width()*.6);auto legendSize=plot_legend_size(font,legend,legendWidth);bool below=legendSize.height()>area.height()-20;int height=760+titleHeight+(below?int(std::ceil(legendSize.height()))+20:0);
    QImage image(1200,height,QImage::Format_RGB32);image.fill(Qt::white);QPainter p(&image);p.setRenderHint(QPainter::Antialiasing);p.setFont(font);auto px=[&](double value){return area.left()+(value-x.lower)/(x.upper-x.lower)*area.width();};auto py=[&](double value,const PlotAxis& axis){return area.bottom()-(value-axis.lower)/(axis.upper-axis.lower)*area.height();};
    for(double tick:x.ticks){double pos=px(tick);p.setPen(QColor("#dddddd"));p.drawLine(QPointF(pos,area.top()),QPointF(pos,area.bottom()));p.setPen(Qt::black);p.drawText(QRectF(pos-65,area.bottom()+8,130,24),Qt::AlignCenter,x.label(tick));}
    for(double tick:left.ticks){double pos=py(tick,left);p.setPen(QColor("#dddddd"));p.drawLine(QPointF(area.left(),pos),QPointF(area.right(),pos));p.setPen(Qt::black);p.drawText(QRectF(38,pos-12,lm-46,24),Qt::AlignRight|Qt::AlignVCenter,left.label(tick));}
    if(right)for(double tick:other.ticks){double pos=py(tick,other);p.setPen(Qt::black);p.drawText(QRectF(area.right()+8,pos-12,rm-46,24),Qt::AlignLeft|Qt::AlignVCenter,other.label(tick));}
    p.setPen(Qt::NoPen);p.setBrush(QColor(120,120,120,38));for(const auto& band:options.bands)p.drawRect(QRectF(px(band.start),area.top(),px(band.end)-px(band.start),area.height()).intersected(area));p.setBrush(Qt::NoBrush);
    for(size_t n=0;n<series.size();++n){const auto& row=series[n];const auto& axis=row.axis=="right"?other:left;QPainterPath path;bool active=false;for(size_t i=0;i<std::min(row.x.size(),row.y.size());++i){if(!std::isfinite(row.x[i])||!std::isfinite(row.y[i])){active=false;continue;}QPointF point(px(row.x[i]),py(row.y[i],axis));if(active)path.lineTo(point);else path.moveTo(point);active=true;}p.setPen(QPen(row.color.isValid()?row.color:colors[n%5],1.8,row.style));p.setClipRect(area);p.drawPath(path);p.setClipping(false);}
    
    std::vector<QRectF> lineLabels;
    if(!options.lines.empty()){p.save();p.setFont(plot_font(14));QFontMetricsF small(p.font());double previous=-INFINITY,offset=0;auto lines=options.lines;std::sort(lines.begin(),lines.end(),[](const PlotLine& a,const PlotLine& b){return a.x<b.x;});
        for(const auto& line:lines){double at=px(line.x);if(!(at>=area.left()-.5&&at<=area.right()+.5))continue;double length=small.horizontalAdvance(line.label)+10;if(at-previous>=small.height())offset=0;else if(offset+length>area.height())offset=0;
            p.setPen(QPen(QColor("#707070"),1,Qt::DashLine));p.drawLine(QPointF(at,area.top()),QPointF(at,area.bottom()));p.save();p.translate(at,area.top()+offset+4);p.rotate(90);p.setPen(QColor("#505050"));bool inside=at-area.left()<small.height()+4;lineLabels.push_back(QRectF(inside?at:at-small.height(),area.top()+offset,small.height()+2,length));p.drawText(QRectF(0,inside?-small.height()-1:1,length,small.height()),Qt::AlignLeft|Qt::AlignVCenter,line.label);p.restore();previous=at;offset+=length;}
        p.restore();}
    p.setPen(Qt::black);for(const auto& marker:options.markers)if(std::isfinite(marker.x)&&std::isfinite(marker.y)){QPointF c(px(marker.x),py(marker.y,left));p.setPen(QPen(marker.color,2));p.setBrush(Qt::NoBrush);switch(marker.symbol){case LegendSymbol::Dot:p.setBrush(marker.color);p.drawEllipse(c,5,5);break;case LegendSymbol::XMark:p.drawLine(c-QPointF(8,8),c+QPointF(8,8));p.drawLine(c+QPointF(-8,8),c+QPointF(8,-8));break;case LegendSymbol::Diamond:p.drawPolygon(QPolygonF{c+QPointF(0,-9),c+QPointF(9,0),c+QPointF(0,9),c+QPointF(-9,0)});break;case LegendSymbol::Triangle:p.drawPolygon(QPolygonF{c+QPointF(0,-10),c+QPointF(-9,7),c+QPointF(9,7)});break;default:p.drawLine(c-QPointF(9,0),c+QPointF(9,0));p.drawLine(c-QPointF(0,9),c+QPointF(0,9));}p.setBrush(Qt::NoBrush);}
    QPointF legendAt(area.left()+10,below?760+titleHeight:area.top()+10);if(!below&&!legend.empty()){size_t best=std::numeric_limits<size_t>::max();const double l0=area.left()+10,l1=area.right()-legendSize.width()-10,t0=area.top()+10,t1=area.bottom()-legendSize.height()-10;std::vector<QPointF> places{{l0,t0},{l1,t0},{l0,t1},{l1,t1}};for(int row=0;row<=8;++row)for(int column=0;column<=8;++column)places.emplace_back(l1+(l0-l1)*column/8,t0+(t1-t0)*row/8);for(auto corner:places){QRectF box(corner,legendSize);size_t hits=0;for(const auto& label:lineLabels)hits+=box.intersects(label)?40:0;const QRectF clear=box.adjusted(-4,-4,4,4);for(const auto& row:series){QPointF last;bool joined=false;for(size_t i=0;i<std::min(row.x.size(),row.y.size());i+=std::max<size_t>(1,row.x.size()/256)){if(!std::isfinite(row.x[i])||!std::isfinite(row.y[i])){joined=false;continue;}QPointF at(px(row.x[i]),py(row.y[i],row.axis=="right"?other:left));int steps=joined?int(std::clamp(QLineF(last,at).length()/8,1.,128.)):1;for(int k=1;k<=steps;++k)hits+=clear.contains(joined?last+(at-last)*(double(k)/steps):at);last=at;joined=true;}}if(hits<best){best=hits;legendAt=corner;}}}draw_plot_legend(p,legendAt,legend,legendWidth);
    p.setPen(Qt::black);p.drawRect(area);p.setFont(plot_font(24,QFont::DemiBold));p.drawText(QRectF(area.left(),705+titleHeight,area.width(),34),Qt::AlignCenter,x_label);if(titleHeight){p.setFont(plot_font(26,QFont::DemiBold));p.drawText(QRectF(0,10,1200,40),Qt::AlignCenter,options.title);}
    auto axis_label=[&](const QString& label,double at,int rotation){auto f=plot_font(24,QFont::DemiBold);while(f.pixelSize()>16&&QFontMetricsF(f).horizontalAdvance(label)>area.height()-20)f.setPixelSize(f.pixelSize()-1);p.save();p.setFont(f);p.translate(at,area.center().y());p.rotate(rotation);p.drawText(QRectF(-area.height()/2,-18,area.height(),36),Qt::AlignCenter,label);p.restore();};axis_label(left_label,25,-90);if(!right_label.isEmpty())axis_label(right_label,1175,90);return image;
}
bool sil_output_selected(const Json& state,const Json& metadata,const std::string& requested){if(!state.value("__sil_export",true))return false;auto mode=requested.empty()?state.value("sim.mode",std::string("Single")):requested;auto preset=state.value("out.preset",std::string("Standard"));if(preset=="Custom"){auto slug=metadata.at("output").at("mode_slugs").at(mode).get<std::string>();return state.value("out.content."+slug+".sil",state.value("out.content.common.sil",true));}for(const auto& file:metadata.at("output").at("mode_preset_files").at(mode).at(preset))if(file=="SIL")return true;return false;}
QStringList selected_files(const Json& state,const Json& metadata,const std::string& mode){QStringList result;auto preset=state.value("out.preset",std::string("Standard"));if(preset!="Custom"){for(const auto& file:metadata.at("output").at("mode_preset_files").at(mode).at(preset))if(file!="SIL")result.push_back(QString::fromStdString(file));return result;}
    auto slug=metadata.at("output").at("mode_slugs").at(mode).get<std::string>();
    for(auto it=metadata.at("output").at("file_map").begin();it!=metadata.at("output").at("file_map").end();++it)if((it.key().rfind("out.content.common.",0)==0||it.key().rfind("out.content."+slug+".",0)==0)&&state.value(it.key(),false))for(const auto& name:it.value())if(name!="SIL")result.push_back(QString::fromStdString(name));result.removeDuplicates();return result;
}
namespace {
std::set<std::string> preset_switches(const std::string& preset,const Json& output){
    std::set<std::string> result;
    for(const auto& [mode,slug]:output.at("mode_slugs").items()){
        const auto prefix="out.content."+slug.get<std::string>()+".";const auto& files=output.at("mode_preset_files").at(mode).at(preset);
        for(const auto& [key,names]:output.at("file_map").items())if(key.rfind(prefix,0)==0||key.rfind("out.content.common.",0)==0)
            if(std::any_of(names.begin(),names.end(),[&](const Json& name){return std::find(files.begin(),files.end(),name)!=files.end();}))result.insert(key);}
    return result;
}
}
std::set<std::string> output_switches(const Json& state,const Json& metadata){
    const auto& output=metadata.at("output");const auto preset=state.value("out.preset",std::string("Standard"));if(preset!="Custom")return preset_switches(preset,output);
    std::set<std::string> result;for(const auto& item:output.at("file_map").items())if(state.value(item.key(),false))result.insert(item.key());return result;
}
std::string output_preset(const std::set<std::string>& switches,const Json& metadata){
    for(const char* preset:{"Minimum","Standard","Full"})if(preset_switches(preset,metadata.at("output"))==switches)return preset;return {};
}
namespace {
QByteArray csv_table(const OutputContext& context,const std::string& scope,const Json& columns){
    struct Entry{OutputColumn column;const QuantityDefinition* quantity=nullptr;bool event=false,time=false;};std::vector<Entry> entries;entries.reserve(columns.size());unsigned mask=0;QStringList header;header.reserve(qsizetype(columns.size()));
    for(const auto& c:columns){auto name=c.get<std::string>();header<<csv_field(name=="Events"?"event":name=="FST[%]"?"static_stability[%]":QString::fromStdString(name));if(name=="Events")entries.push_back({{},nullptr,true});else {auto col=context.resolved_column(name);auto& q=definition(col.dense_quantity());entries.push_back({col,&q,false,name=="time[s]"});mask|=q.mask;}}
    std::string text=header.join(',').toStdString()+'\n';
    if(!context.available(scope)){for(size_t i=0;i<entries.size();++i)text+=std::string(i?",":"")+(entries[i].event?"-":"N/A");text+='\n';return QByteArray(text.data(),qsizetype(text.size()));}
    auto sample=context.csv_times(scope);std::set<std::string> codes;auto event_scope=scope=="launcher"?"hard":scope;
    for(const auto& event:context.metadata.at("plot_events").at(event_scope)){auto id=event_scope+"."+event[0].get<std::string>();if(context.metadata.at("scoped_events").contains(id))for(const auto& c:context.metadata.at("scoped_events").at(id).at("codes"))codes.insert(c.get<std::string>());}
    // Rows stay on the output step. An event is written on the first row at or after it, with its exact time in the label.
    // The last row can lie past the end of the trajectory (landing between two rows); it holds the state at the end.
    auto interval=log_interval(context,scope);const State rows=sample;for(double& t:sample)t=std::clamp(t,interval.begin,interval.end);
    std::vector<QString> labels(rows.size());
    for(const auto& event:context.core.events){if(rows.empty()||!codes.count(event.code)||!trajectory_event(event,scope,context.core.deployment)||event.time<interval.begin||event.time>interval.end||(interval.open_end&&event.time>=interval.end))continue;
        const double step=context.config.output_step_s;size_t row=size_t(std::clamp(std::round((grid_ceil(event.time,step)-rows.front())/step),0.,double(rows.size()-1)));
        if(std::abs(rows[row]-event.time)<=1e-9)sample[row]=event.time; // the state at the event itself, not a rounding error before it
        auto& label=labels[row];if(!label.isEmpty())label+="; ";label+=event_caption(context.metadata,event.code)+" (X+"+fixed_text(event.time,3)+" s)";}
    // Rows are formatted straight into UTF-8 with the shortest text that reads back as the same value.
    std::vector<std::string> event_text(rows.size());for(size_t i=0;i<rows.size();++i)event_text[i]=labels[i].isEmpty()?std::string("-"):csv_field(labels[i]).toStdString();
    auto row_text=[&](const EvaluationRow& row,size_t index){
        if(row.status==Failed)throw NumericalError(row.error);std::string line;line.reserve(entries.size()*24);char buffer[40];
        for(size_t i=0;i<entries.size();++i){if(i)line+=',';const auto& e=entries[i];
            if(e.event)line+=event_text[index];
            else{double value=e.time?rows[index]:(row.status==Valid?row.sample.at(e.quantity->offset):NAN)*e.column.scale;
                if(!std::isfinite(value))line+="N/A";else{if(std::abs(value)<1e-7)value=0; /* rounding noise and -0 */auto written=e.time?std::to_chars(buffer,buffer+sizeof(buffer),value,std::chars_format::general,12):std::to_chars(buffer,buffer+sizeof(buffer),value);line.append(buffer,written.ptr);}}
        }line+='\n';return line;
    };
    text.reserve(text.size()+sample.size()*entries.size()*20);const size_t workers=output_workers(context);
    auto bytes=[&](){return QByteArray(text.data(),qsizetype(text.size()));};
    // A single-core machine keeps the sequential evaluate_many path.
    if(workers<2){context.evaluate_many(scope,sample,mask,[&](size_t i,const EvaluationRow& row){text+=row_text(row,i);});return bytes();}
    // Each row is evaluated and formatted on the worker threads (evaluation is pure); rows are joined in time order.
    // evaluate_row picks the same branch as evaluate_many (payload_hard before the payload deployment).
    for(size_t start=0;start<sample.size();start+=4096){size_t count=std::min<size_t>(4096,sample.size()-start);std::vector<std::string> lines(count);
        if(context.config.cancel&&context.config.cancel())throw Cancelled();
        parallel_for(count,count>=256?workers:1,[&](size_t i){double t=sample[start+i];lines[i]=row_text(context.evaluate_row(scope,t,0,mask),start+i);});
        for(const auto& line:lines)text+=line;}return bytes();
}
void kml(const OutputContext& ctx,const QString& file,const std::string& scope){
    QString output;QXmlStreamWriter xml(&output);start_kml(xml,branch_caption(scope)+" Trajectory");
    // Without a datum the simulator uses input orthometric heights directly.
    // Subtracting EGM96 only at export would move that fallback below sea level.
    bool converted=bool(ctx.config.flight->height_datum);auto geoid=converted?path_string(resource_directory()/"egm96_15.gtx"):QString{};
    const auto& llh=POLARIS_QUANTITY("position_llh");auto coordinate=[&](const EvaluationRow& row)->QString{if(row.status==Failed)throw NumericalError(row.error);if(row.status!=Valid)return {};double lat=row.sample.at(llh.offset),lon=row.sample.at(llh.offset+1),h=row.sample.at(llh.offset+2);if(!std::isfinite(lat)||!std::isfinite(lon)||!std::isfinite(h))return {};double height=converted?egm96_height(lat,lon,h,geoid):h;return format(lon,15)+","+format(lat,15)+","+format(height,15);};
    auto color=scope=="hard"?"ff0000ff":scope=="soft"?"ffff7800":scope=="payload_hard"?"ff00a5ff":"ff00c800"; // KML colours are aabbggrr.
    xml.writeStartElement("Style");xml.writeAttribute("id","path");xml.writeStartElement("LineStyle");xml.writeTextElement("color",color);xml.writeTextElement("width","3");xml.writeEndElement();xml.writeEndElement();
    xml.writeStartElement("Style");xml.writeAttribute("id","point");xml.writeStartElement("IconStyle");xml.writeTextElement("color",color);xml.writeTextElement("scale","0.9");xml.writeEndElement();xml.writeEndElement();
    xml.writeStartElement("Placemark");xml.writeTextElement("name",branch_caption(scope));xml.writeTextElement("styleUrl","#path");xml.writeStartElement("LineString");xml.writeTextElement("altitudeMode","absolute");QString coordinates;
    std::vector<std::pair<double,int>> points;for(double t:ctx.times(scope))points.push_back({t,0});
    evaluate_points(ctx,scope,points,llh.mask,[&](size_t,const EvaluationRow& row){auto text=coordinate(row);if(!text.isEmpty())coordinates+=text+" ";});
    xml.writeTextElement("coordinates",coordinates.trimmed());xml.writeEndElement();xml.writeEndElement();
    auto [begin,end]=ctx.range(scope);bool payload=scope.rfind("payload",0)==0;std::set<std::string> written;
    auto placemark=[&](const QString& name,double time){auto text=coordinate(ctx.cached_evaluation(scope,time,0,llh.mask));if(text.isEmpty())return;xml.writeStartElement("Placemark");xml.writeTextElement("name",name+" (X+"+fixed_text(time,2)+" s)");xml.writeTextElement("styleUrl","#point");xml.writeStartElement("Point");xml.writeTextElement("altitudeMode","absolute");xml.writeTextElement("coordinates",text);xml.writeEndElement();xml.writeEndElement();};
    if(!payload)placemark("Launch Point",begin);
    for(const auto& event:ctx.core.events){const auto& code=event.code;
        bool shown=payload?code=="PAYLOAD_SEPARATION"||code=="PAYLOAD_APOGEE"||code==(scope=="payload_soft"?"PAYLOAD_SOFT_LANDING":"PAYLOAD_HARD_LANDING")||(scope=="payload_soft"&&code=="PAYLOAD_PARACHUTE_DEPLOY")
            :code=="APOGEE"||code=="PAYLOAD_SEPARATION"||((code=="HARD_LANDING"||code=="SOFT_LANDING")&&(event.source=="parachute")==(scope=="soft"))||(scope=="soft"&&(code=="PARACHUTE_1_DEPLOY"||code=="PARACHUTE_2_DEPLOY"));
        if(!shown||event.time<begin||event.time>end||!trajectory_event(event,scope,ctx.core.deployment)||!written.insert(code).second)continue;
        placemark(event_caption(ctx.metadata,code),event.time);}
    kml_landing_zones(xml,landing_zones(ctx.state));xml.writeEndElement();xml.writeEndElement();xml.writeEndDocument();write(file,output);
}
}
void persist_text_outputs(const QString& directory,const TextOutputs& files,const std::function<bool()>& cancel){if(files.empty())return;if(cancel&&cancel())throw Cancelled();if(!QDir().mkpath(directory))throw std::runtime_error("Cannot create case output directory");std::set<QString> directories{QDir(directory).absolutePath()};for(const auto& [name,text]:files){if(cancel&&cancel())throw Cancelled();auto file=directory+"/"+name;auto parent=QFileInfo(file).absolutePath();if(directories.insert(parent).second&&!QDir().mkpath(parent))throw std::runtime_error("Cannot create output subdirectory");write(file,text);}}
CustomPlot custom_plot_data(const OutputContext& context,const Json& spec){
    CustomPlot result;result.options.show_legend=spec.value("show_legend",true);std::map<QString,std::string> axes;auto x=spec.value("x",std::string("time[s]"));
    for(const auto& row:spec.at("series")){auto col=row.at("column").get<std::string>(),scope=scope_name(row.value("scope",std::string("hard")));auto unit=output_unit(col);if(!axes.count(unit)){if(axes.size()==2)throw std::invalid_argument("More than two Y units");axes[unit]=axes.empty()?"left":"right";}context.resolved_column(col);context.resolved_column(x);Series curve;const auto& allowed=context.metadata.at("scope_columns").at(scope);auto given=[&](const std::string& column){return std::find(allowed.begin(),allowed.end(),column)!=allowed.end();};
        if(context.available(scope)&&given(col)&&given(x))try{curve=context.series(scope,x,col,spec.contains("interval")?&spec.at("interval"):nullptr);}catch(const std::invalid_argument&){curve={};} // the interval is not reached
        bool valid=false;for(size_t i=0;i<std::min(curve.x.size(),curve.y.size())&&!valid;++i)valid=std::isfinite(curve.x[i])&&std::isfinite(curve.y[i]);
        curve.axis=QString::fromStdString(axes[unit]);curve.name=custom_series_label(context.metadata,row)+(valid?"":" (N/A)");result.series.push_back(std::move(curve));}
    auto labels=spec.value("axis_labels",Json::object());result.x_label=QString::fromStdString(labels.value("x",std::string{})).trimmed().isEmpty()?caption(context.metadata,x):QString::fromStdString(labels.at("x"));result.left_label=QString::fromStdString(labels.value("left",std::string{}));if(axes.size()==2)result.right_label=QString::fromStdString(labels.value("right",std::string{}));
    // axis_ranges={x|left|right:{min?,max?}} in each axis' display unit; a missing bound is automatic.
    auto ranges=spec.value("axis_ranges",Json::object());if(!ranges.is_object())throw std::invalid_argument("Invalid axis range");
    for(auto [name,target]:std::initializer_list<std::pair<const char*,PlotRange*>>{{"x",&result.options.x_range},{"left",&result.options.left_range},{"right",&result.options.right_range}}){if(!ranges.contains(name))continue;const auto& range=ranges.at(name);if(!range.is_object())throw std::invalid_argument("Invalid axis range");for(auto [bound,value]:std::initializer_list<std::pair<const char*,double*>>{{"min",&target->minimum},{"max",&target->maximum}})if(range.contains(bound)&&!range.at(bound).is_null()){if(!range.at(bound).is_number()||!std::isfinite(range.at(bound).get<double>()))throw std::invalid_argument("Invalid axis range");*value=range.at(bound).get<double>();}if(target->minimum>=target->maximum)throw std::invalid_argument("Invalid axis range");}
    if(axes.size()<2)result.options.right_range={};return result;
}
void write_outputs(const OutputContext& context,const QString& directory,const QStringList& selected,const std::function<void(const QString&)>& status,TextOutputs* staged){auto specs=validated_custom_output_specs(context.state);if(!staged)QDir().mkpath(directory);auto sink=[&](const QString& file,const QString& text){if(context.config.cancel&&context.config.cancel())throw Cancelled();if(staged)(*staged)[directory.isEmpty()?file.mid(1):QDir(directory).relativeFilePath(file)]=text;else write(file,text);};
    auto sink_bytes=[&](const QString& file,const QByteArray& bytes){if(context.config.cancel&&context.config.cancel())throw Cancelled();if(staged)(*staged)[directory.isEmpty()?file.mid(1):QDir(directory).relativeFilePath(file)]=QString::fromUtf8(bytes);else save_output_bytes(file,bytes);};QThreadPool workers;const int workerThreads=std::clamp(QThread::idealThreadCount()-1,1,16);workers.setMaxThreadCount(workerThreads);
    // Every file is generated by its own task on the worker pool (staged case snapshots stay inline: their cases already
    // run in parallel). data: an exception from generating the content, rethrown unchanged after naming the file, as when
    // files were generated here one by one; error: an image rendering/saving failure; file: the failing file when one task
    // writes several.
    struct TaskResult{QString error;std::exception_ptr data;QString file;};struct Pending{QString path;QFuture<TaskResult> future;};std::deque<Pending> pending;std::set<QString> image_names;
    auto report=[&](const TaskResult& result,const QString& path){if(result.data){if(status)status(QFileInfo(result.file.isEmpty()?path:result.file).fileName());std::rethrow_exception(result.data);}if(!result.error.isEmpty()){if(status)status(QFileInfo(path).fileName());throw std::runtime_error(result.error.toStdString());}};
    auto finish_one=[&](){auto task=std::move(pending.front());pending.pop_front();report(task.future.result(),task.path);};
    auto submit=[&](const QString& file,std::function<TaskResult()> work){
        if(staged){report(work(),file);return;}
        // At most workerThreads tasks run at once; the queue only holds small closures, so it can be deep.
        if(pending.size()>=256)finish_one();
        pending.push_back({file,QtConcurrent::run(&workers,std::move(work))});};
    auto task=[&](const QString& file,std::function<void()> body){submit(file,[body=std::move(body)](){try{body();return TaskResult{};}catch(...){return TaskResult{{},std::current_exception(),{}};}});};
    // prepare evaluates the plot data on the worker and returns the renderer (an empty renderer writes no file).
    auto deferred_image=[&](const QString& file,std::function<std::function<QImage()>()> prepare){if(staged)throw std::logic_error("Image output cannot be staged as text");if(!image_names.insert(file).second)throw std::runtime_error("Duplicate output: "+file.toStdString());
        submit(file,[file,prepare=std::move(prepare)](){std::function<QImage()> render;try{render=prepare();}catch(...){return TaskResult{{},std::current_exception(),{}};}if(!render)return TaskResult{};
            try{save_image(file,render());return TaskResult{};}catch(const std::exception& e){return TaskResult{file+": "+QString::fromUtf8(e.what()),nullptr,{}};}});};
    std::vector<std::pair<QString,std::string>> animations;
    auto scope_of=[](const QString& filename){return file_scope(filename);};
    auto animation_file=[](const QString& filename){return filename.endsWith("ballistic_animation.blend")||filename.endsWith("ballistic_animation.kmz");};
    // The longest tasks (animations, custom outputs) are queued first so they do not start last; queue order does not
    // change any file's content.
    for(const auto& filename:selected){if(!animation_file(filename))continue;auto scope=scope_of(filename);if(std::string(scope)!="hard"&&!context.available(scope))continue;if(status)status(filename);animations.push_back({directory+"/"+filename,scope});}
    // Looked up once, by the first animation that needs it: the elevation may have to be downloaded, which must not hold up the other files.
    const auto camera=std::async(std::launch::deferred,[&context]{return ground_camera_location(context);}).share();
    for(const auto& [file,scope]:animations)submit(file,[&context,file,scope,camera](){try{(file.endsWith(".kmz")?write_kmz:write_blend)(context,file,scope,camera.get());return TaskResult{};}catch(...){return TaskResult{{},std::current_exception(),file};}});
    for(const auto& spec:specs){if(!spec.value("enabled",true))continue;QString filename=custom_output_filename(spec),fmt=QString::fromStdString(spec.at("format"));auto file=directory+"/"+filename;if(status)status(filename);
        if(fmt=="txt")task(file,[&context,&sink,file,spec](){sink(file,context.text(QString::fromStdString(spec.at("template"))));});
        else if(fmt=="csv"){auto scope=scope_name(spec.value("scope",std::string("hard")));task(file,[&context,&sink_bytes,file,spec,scope](){Json columns=Json::array();for(const auto& c:spec.at("columns"))if(c!="Events")context.resolved_column(c.get<std::string>());for(const auto& c:context.metadata.at("columns"))if(const auto& allowed=context.metadata.at("scope_columns").at(scope);std::find(spec.at("columns").begin(),spec.at("columns").end(),c)!=spec.at("columns").end()&&(c=="Events"||std::find(allowed.begin(),allowed.end(),c)!=allowed.end()))columns.push_back(c);if(columns.empty())throw std::invalid_argument("No CSV quantities selected");sink_bytes(file,csv_table(context,scope,columns));});}
        else if(fmt=="png")deferred_image(file,[&context,spec]()->std::function<QImage()>{auto plot=custom_plot_data(context,spec);return [plot=std::move(plot)](){return plot_image(plot.series,plot.x_label,plot.left_label,plot.right_label,plot.options);};});
    }
    for(const auto& filename:selected){if(animation_file(filename))continue;if(status)status(filename);auto file=directory+"/"+filename;auto scope=scope_of(filename);
        if(std::string(scope)!="hard"&&!context.available(scope))continue;
        if(filename=="state.json")task(file,[&context,&sink,file](){const auto& schema=settings_schema();sink(file,QString::fromStdString(schema.payload(context.state,application_version,context.state.value("__profile",std::string("single")),context.state.value("__mode",std::string{}),context.state.value("__case_id",Json(nullptr)),context.state.value("__case_values",Json::object())).dump(2)));});
        else if(filename=="result.txt")task(file,[&context,&sink,file](){sink(file,result_text(context));});
        else if(filename.endsWith(".kml"))task(file,[&context,file,scope=std::string(scope)](){kml(context,file,scope);});
        else if(filename.endsWith("_log.csv")){std::string branch=scope;if(!context.available(branch))continue;task(file,[&context,&sink_bytes,file,branch](){Json columns=Json::array();const auto& allowed=context.metadata.at("scope_log_columns").at(branch);for(const auto& c:context.metadata.at("columns"))if(c=="Events"||std::find(allowed.begin(),allowed.end(),c)!=allowed.end())columns.push_back(c);sink_bytes(file,csv_table(context,branch,columns));});}
        else if(filename=="summary.csv")task(file,[&context,&sink,file](){sink(file,summary_csv(context));});
        else if(filename=="events.csv")task(file,[&context,&sink,file](){sink(file,events_csv(context));});
        else if(filename=="landing_point.csv")task(file,[&context,&sink,file](){
            QString text="trajectory,time[s],latitude[deg],longitude[deg],altitude[m],downrange[m],north[m],east[m],bearing[deg],ground_speed[m/s]";auto summary=to_json(context.core.summary);const auto zones=landing_zones(context.state);text+=zones.empty()?"\n":",inside_area,area_margin[m]\n";
            for(const char* branch:{"hard","soft","payload_hard","payload_soft"}){
                if(std::string(branch).rfind("payload",0)==0&&!context.config.payload_flight)continue;
                auto number=[&](const char* suffix){auto value=summary.value(std::string(branch)+suffix,Json(nullptr));return value.is_number()?value.get<double>():NAN;};
                double time=number("_landing_time_s"),north=value_at(context,branch,"pos_NED_x[m]",time),east=value_at(context,branch,"pos_NED_y[m]",time),bearing=std::atan2(east,north)*180/pi;if(bearing<0)bearing+=360;
                text+=branch_caption(branch)+','+format(time,12);for(double value:{number("_landing_latitude_deg"),number("_landing_longitude_deg"),number("_landing_altitude_m"),number("_landing_downrange_m"),north,east,bearing,number("_landing_velocity_m_s")})text+=','+format(std::abs(value)<1e-7?0.:value,17);
                if(!zones.empty()){const auto check=check_landing(zones,number("_landing_latitude_deg"),number("_landing_longitude_deg"));text+=check?QString(",%1,%2").arg(int(check->inside)).arg(check->margin,0,'g',12):QString(",N/A,N/A");}text+='\n';
            }sink(file,text);
        });
        else if(filename=="thrust.csv")task(file,[&context,&sink,file](){
    auto engine=context.config.flight->mass->engine;bool corrected=engine->altitude_correction;QString text=corrected?"time[s],thrust[N],original_thrust[N]\n":"time[s],thrust[N]\n";State times=engine->times;double begin=times.front(),end=corrected?std::min(times.back(),context.range("hard").second):times.back(),step=context.config.output_step_s;times.erase(std::remove_if(times.begin(),times.end(),[&](double t){return t>end;}),times.end());times.push_back(end);double samples=(end-begin)/step;if(!std::isfinite(samples)||samples>20000000||samples<0)throw std::invalid_argument("Thrust CSV sampling budget exceeded");size_t count=size_t(std::floor(samples));for(size_t i=0;i<=count;++i)times.push_back(begin+i*step);std::sort(times.begin(),times.end());times.erase(std::unique(times.begin(),times.end()),times.end());
    const auto& thrust=POLARIS_QUANTITY("thrust");const auto& original=POLARIS_QUANTITY("original_thrust");for(size_t i=0;i<times.size();++i){int side=i+1==times.size()?-1:0;auto engineValue=engine->at(times[i],side);double value=engineValue.thrust;if(corrected){auto row=context.cached_evaluation("hard",times[i],side,thrust.mask|original.mask);if(row.status!=Valid)throw NumericalError("Thrust CSV query failed");value=row.sample.at(thrust.offset);}text+=format(times[i],17)+","+format(value,17);if(corrected)text+=","+format(engineValue.thrust,17);text+='\n';}sink(file,text);
});
        else if(filename=="wind.csv")task(file,[&context,&sink,file](){QString text="alt[m],u[m/s],v[m/s]\n";auto w=context.config.flight->wind;for(size_t i=0;i<w->heights.size();++i)text+=format(w->heights[i],17)+","+format(w->east[i],17)+","+format(w->north[i],17)+'\n';sink(file,text);});
        else if(filename=="cd.csv"||filename=="cna.csv"||filename=="cp.csv")task(file,[&context,&sink,file,filename](){
            auto& flight=*context.config.flight;const auto& curve=filename=="cd.csv"?flight.cd:filename=="cna.csv"?flight.cna:flight.cp;
            QString text=filename=="cd.csv"?"Mach[-],Cd[-]\n":filename=="cna.csv"?"Mach[-],CNa[1/rad]\n":"Mach[-],CP_tail[mm]\n";double scale=filename=="cp.csv"?1000.:1.;
            if(curve.knots.empty())text+="0,"+format(curve.at(0)*scale,17)+"\n1,"+format(curve.at(1)*scale,17)+'\n';else for(size_t i=0;i<curve.knots.size();++i)text+=format(curve.knots[i],17)+","+format(curve.values[i]*scale,17)+'\n';sink(file,text);
        });
        else if(filename.endsWith(".png")){auto branch=filename=="parachute_velocity_ned.png"?"soft":filename=="landing_map.png"||filename=="wind_profile.png"?"hard":scope;if(!context.available(branch))continue;
            deferred_image(file,[&context,filename,branch=std::string(branch)](){return standard_plot(context,filename,branch);});}
        else throw std::invalid_argument("Output serializer not yet implemented: "+filename.toStdString());
    }
    while(!pending.empty())finish_one();
}
}
