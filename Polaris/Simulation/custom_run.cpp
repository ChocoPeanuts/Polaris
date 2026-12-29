#include "Simulation/custom_run.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/sil_codes.hpp"
#include "Output/writer.hpp"
#include "Simulation/monte_carlo.hpp"
#include <QFileInfo>
#include <QXmlStreamWriter>
#include <QXmlStreamReader>
#include <QRegularExpression>
#include <QDateTime>
#include <set>
#include <algorithm>
#include <unordered_map>
#include <cmath>
#include <sstream>
#include <locale>
#include <mutex>

namespace polaris::desktop {
namespace {
QString text(const Json& value){return value.is_string()?QString::fromStdString(value.get<std::string>()):QString::fromStdString(value.dump());}
QString cell(const Json& value){return value.is_null()||value==""?QString("N/A"):csv_field(text(value));}
void stopped(const std::shared_ptr<std::atomic<bool>>& cancel){if(cancel->load())throw Cancelled();}
void save(const QString& path,const QByteArray& bytes){save_output_bytes(path,bytes);}
void image(const QString& path,const QImage& pixels){save_output_image(path,pixels);}
bool finite(const Json& x){return x.is_number()&&std::isfinite(x.get<double>());}
// The unit of an input in the files; an empty text for text and switches.
std::string input_unit(const Json& field){auto type=field.at("type");if(type!="float"&&type!="int")return {};auto unit=field.value("unit",std::string{});for(auto [from,to]:std::initializer_list<std::pair<std::string,const char*>>{{"\u00b2","^2"},{"\u00b3","^3"}})if(auto at=unit.find(from);at!=std::string::npos)unit.replace(at,from.size(),to);return unit.empty()?"-":unit;}
// Column title of an input: launch.elevation -> launch_elevation[deg].
std::string column_name(const StateSchema& schema,const std::string& key){auto name=key;std::replace(name.begin(),name.end(),'.','_');const auto unit=input_unit(setting_field(schema,key));return unit.empty()?name:name+"["+unit+"]";}
bool grid_wind_key(const std::string& key){return key.rfind("wind.grid_",0)==0||key=="wind.enabled"||key=="wind.model"||key=="wind.single_speed"||key=="wind.single_direction"||key=="wind.file";}
const QColor colors[]={QColor("#1f77b4"),QColor("#d62728"),QColor("#2ca02c"),QColor("#9467bd"),QColor("#ff7f0e"),QColor("#17becf")};
struct Comparison {
    QString x,left,right;PlotOptions options;std::vector<Series> curves;
    std::vector<std::pair<QString,TrajectoryPlot>> paths;std::set<QString> jobs;bool valid=true;
};
void add_series(Comparison& target,std::vector<Series>& series,const QString& name,size_t index){
    const Qt::PenStyle styles[]={Qt::SolidLine,Qt::DashLine,Qt::DotLine,Qt::DashDotLine};size_t component=0;
    for(auto& curve:series){curve.name=name+" / "+curve.name;curve.color=colors[index%6];curve.style=styles[component++%4];target.curves.push_back(std::move(curve));}
    target.jobs.insert(name);
}
void add_curves(Comparison& target,StandardPlot plot,const QString& name,size_t index){
    if(!target.jobs.empty()&&(target.x!=plot.x_label||target.left!=plot.y_label))throw std::invalid_argument("Comparison axes differ");
    target.x=plot.x_label;target.left=plot.y_label;target.options.time_axis=plot.options.time_axis;target.options.title=plot.options.title;
    for(const auto& band:plot.options.bands)target.options.bands.push_back(band);
    add_series(target,plot.series,name,index);
}
Json custom_comparison_specs(const Json& state){
    auto flags=Json::parse(state.value("out.custom_compare_outputs",std::string("{}")));if(!flags.is_object())throw std::invalid_argument("#LOC_Output_Custom_InvalidSettings");
    auto specs=Json::parse(state.value("out.custom_outputs",std::string("[]")));if(!specs.is_array())throw std::invalid_argument("#LOC_Output_Custom_InvalidSettings");Json result=Json::array();std::set<QString> names;
    for(auto spec:specs){if(spec.value("format",std::string{})!="png")continue;auto filename=custom_output_filename(spec);if(!names.insert(filename.toCaseFolded()).second)throw std::invalid_argument("#LOC_Desktop_DuplicateOutput");if(flags.value(filename.toStdString(),false))result.push_back(std::move(spec));}return result;
}
void capture_custom_plots(const OutputContext& context,const Json& specs,const QString& name,size_t index,std::map<QString,Comparison>& plots){
    for(const auto& spec:specs){auto plot=custom_plot_data(context,spec);plot.series.erase(std::remove_if(plot.series.begin(),plot.series.end(),[](const Series& curve){for(size_t i=0;i<std::min(curve.x.size(),curve.y.size());++i)if(std::isfinite(curve.x[i])&&std::isfinite(curve.y[i]))return false;return true;}),plot.series.end());if(plot.series.empty())continue;auto file=custom_output_filename(spec);auto& target=plots[file];if(!target.jobs.empty()&&(target.x!=plot.x_label||target.left!=plot.left_label||target.right!=plot.right_label))throw std::invalid_argument("Comparison axes differ");target.x=plot.x_label;target.left=plot.left_label;target.right=plot.right_label;target.options=plot.options;add_series(target,plot.series,name,index);
    }
}
void capture_plots(const OutputContext& ctx,const QStringList& selected,const QString& name,size_t index,std::map<QString,Comparison>& plots){
    std::set<QString> standard;for(const auto& entry:ctx.metadata.at("output").at("single_comparison_files"))standard.insert(text(entry));
    QStringList files;for(const auto& file:selected)if(standard.count(file)&&ctx.available(file_scope(file)))files<<file;
    // Each graph is evaluated on its own; they are added in the order of the list.
    std::vector<StandardPlot> curves(files.size());std::vector<TrajectoryPlot> paths(files.size());auto spatial=[&](size_t i){return files[qsizetype(i)].endsWith("trajectory_3d.png");};
    parallel_for(curves.size(),simulation_workers(),[&](size_t i){const auto& file=files[qsizetype(i)];const auto scope=file_scope(file);if(spatial(i))paths[i]=trajectory_plot_data(ctx,scope);else curves[i]=standard_plot_data(ctx,file,scope);});
    for(size_t i=0;i<curves.size();++i){auto& target=plots[files[qsizetype(i)]];
        if(spatial(i)){target.paths.push_back({name,std::move(paths[i])});target.jobs.insert(name);}
        else add_curves(target,std::move(curves[i]),name,index);
    }
}
const std::string wind_speed_column="wind_speed[m/s]",wind_direction_column="wind_direction[deg]";
QString range_kml(const Json& rows){
    QString out;QXmlStreamWriter xml(&out);start_kml(xml);
    size_t begin=0,jobIndex=0;
    while(begin<rows.size()){
        auto name=text(rows[begin].at("job"));size_t end=begin+1;while(end<rows.size()&&text(rows[end].at("job"))==name)++end;
        xml.writeStartElement("Folder");xml.writeTextElement("name",name);
        // Directions keep the case order, which is the sweep order from Start clockwise (spec 1.310), so a sweep across north stays one line.
        std::map<double,std::vector<std::pair<double,const Json*>>> speeds;
        for(size_t i=begin;i<end;++i){auto direction=std::fmod(rows[i].at(wind_direction_column).get<double>(),360.);if(direction<0)direction+=360.;auto& line=speeds[rows[i].at(wind_speed_column).get<double>()];if(std::none_of(line.begin(),line.end(),[&](const auto& p){return p.first==direction;}))line.emplace_back(direction,&rows[i]);}
        for(const auto& [speed,directions]:speeds){
            xml.writeStartElement("Placemark");xml.writeTextElement("name",QString::number(speed,'g',17)+" m/s");
            xml.writeStartElement("Style");xml.writeStartElement("LineStyle");auto color=colors[jobIndex%6];xml.writeTextElement("color",QString("ff%1%2%3").arg(color.blue(),2,16,QChar('0')).arg(color.green(),2,16,QChar('0')).arg(color.red(),2,16,QChar('0')));xml.writeTextElement("width","3");xml.writeEndElement();xml.writeEndElement();
            xml.writeStartElement("ExtendedData");for(auto it=rows[begin].at("conditions").begin();it!=rows[begin].at("conditions").end();++it){if(it.key()==wind_direction_column)continue;xml.writeStartElement("Data");xml.writeAttribute("name",QString::fromStdString(it.key()));xml.writeTextElement("value",it.key()==wind_speed_column?QString::number(speed,'g',17):text(it.value()));xml.writeEndElement();}xml.writeEndElement();
            QStringList coordinates;for(const auto& [direction,row]:directions)coordinates<<text(row->at("lng"))+","+text(row->at("lat"))+",0";
            // Close only a complete direction sweep. Partial sweeps retain their open ends.
            bool closed=false;if(directions.size()>2){auto gap=[](double from,double to){double x=std::fmod(to-from,360.);return x<0?x+360:x;};double step=gap(directions[0].first,directions[1].first);closed=std::abs(gap(directions.back().first,directions.front().first)-step)<1e-7;for(size_t k=1;closed&&k<directions.size();++k)closed=std::abs(gap(directions[k-1].first,directions[k].first)-step)<1e-7;}
            if(closed||coordinates.size()==1)coordinates<<coordinates.front();
            xml.writeStartElement("LineString");xml.writeTextElement("tessellate","1");xml.writeTextElement("altitudeMode","clampToGround");xml.writeTextElement("coordinates",coordinates.join(' '));xml.writeEndElement();xml.writeEndElement();
        }
        xml.writeEndElement();begin=end;++jobIndex;
    }
    xml.writeEndElement();xml.writeEndElement();xml.writeEndDocument();QXmlStreamReader verify(out);while(!verify.atEnd())verify.readNext();if(verify.hasError())throw std::runtime_error("Invalid landing range KML");return out;
}
}

const Json& custom_input_groups(){
    static const Json groups=[](){Json result=Json::array();auto& metadata=resource_json("application_schema.json");for(const auto& group:metadata.at("navigation"))if(group.value("custom_overrides",false))result.push_back(group);return result;}();return groups;
}
const Json& custom_input_fields(){
    static const Json fields=[](){
        Json result=Json::array();auto& metadata=resource_json("application_schema.json");
        // The fin sets stand where the page shows them: fin_sets, control_fins and fin_widths each stand for the fields of their page.
        auto add_fins=[&](const std::string& page,const Json& body,const Json& section){for(const auto& id:fin_set_ids())for(auto it=fin_schema().fields().begin();it!=fin_schema().fields().end();++it){
            const auto& field=it.key();if(field=="position_base"||it.value().at("page")!=page)continue;Json item={{"key",fin_key(!body.is_null(),id,field)},{"page",page},{"section_key",fin_set_title(id)}};
            if(field=="trailing_mode"){item["parent_label_key"]=it.value().at("label_key");item["label_key"]="#LOC_Simulation_Simulation_Mode_Label";}
            if(page=="uncertainty"){item["section_key"]=section;item["parent_label_key"]=fin_set_title(id);}
            if(!body.is_null())item["body_key"]=body;result.push_back(std::move(item));}};
        for(const auto& group:custom_input_groups())for(const auto& page:group.at("pages")){
            Json body;// The title of the payload while its inputs are read.
            std::function<void(const Json&,const std::string&)> visit=[&](const Json& nodes,const std::string& section){
                for(const auto& node:nodes){
                    if(node.contains("bodies")){for(const auto& of:node.at("bodies")){body=of.at("body")=="payload"?of.at("title_key"):Json();if(of.contains("enable_key"))visit(Json::array({Json{{"key",of.at("enable_key")}}}),{});visit(of.at("sections"),{});}body=Json();continue;}
                    if(node.value("layout",std::string{})=="fin_sets"||node.value("layout",std::string{})=="control_fins"){add_fins(page,body,section);continue;}
                    auto title=node.value("title_key",section);
                    if(node.contains("key")){auto item=node;item["page"]=page;item["section_key"]=node.value("layout",std::string{})=="toggle_section"?title:section;if(!body.is_null())item["body_key"]=body;result.push_back(std::move(item));}
                    if(node.contains("items"))for(const auto& entry:node.at("items")){auto item=entry;item["page"]=page;item["section_key"]=section;if(!body.is_null())item["body_key"]=body;if(node.contains("label_key"))item["parent_label_key"]=node.at("label_key");result.push_back(std::move(item));}
                    if(node.contains("children"))visit(node.at("children"),title);
                }
            };
            visit(metadata.at("pages").at(page.get<std::string>()).at("children"),{});
        }
        result.push_back({{"key","sim.montecarlo_runs"},{"page","uncertainty"},{"category_key",metadata.at("pages").at("uncertainty").at("title_key")},{"section_key","#LOC_Uncertainty_Section_Sampling_Title"}});
        // Variation rows sit in nested sections (Ranges > Airframe, ...); the innermost section names the group, and the section of the payload its body.
        std::function<void(const Json&,const Json&,const Json&)> variations=[&](const Json& nodes,const Json& section,const Json& body){for(const auto& item:nodes){
            if(item.value("layout",std::string{})=="section"){variations(item.value("children",Json::array()),item.at("title_key"),item.contains("body")?item.at("title_key"):body);continue;}
            if(item.value("layout",std::string{})=="fin_widths"){add_fins("uncertainty",body,section);continue;}
            if(item.value("layout",std::string{})!="uncertainty_row")continue;
            auto field=item;field["page"]="uncertainty";field["category_key"]=metadata.at("pages").at("uncertainty").at("title_key");field["section_key"]=section;if(!body.is_null())field["body_key"]=body;result.push_back(field);const auto& spec=resource_json("settings_schema.json").at("fields").at(field.at("key").get<std::string>());if(spec.contains("variation_unit_key")){field["key"]=spec.at("variation_unit_key");field["layout"]="setting";result.push_back(field);}
        }};
        variations(metadata.at("pages").at("uncertainty").at("children"),"",Json());
        result.push_back({{"key","sil.active"},{"page","sil"},{"category_key","#LOC_SIL_Title"},{"section_key",""}});
        return result;
    }();return fields;
}
namespace {
const std::unordered_map<std::string,std::string>& custom_input_index(){
    static const auto index=[](){std::unordered_map<std::string,std::string> result;for(const auto& item:custom_input_fields())result.try_emplace(item.at("key").get<std::string>(),item.value("base_key",std::string{}));return result;}();
    return index;
}
}
const Json& custom_text_inputs(){
    static const Json rows=[](){
        Json result=Json::array();std::set<std::string> pages,used;for(const auto& group:custom_input_groups())for(const auto& page:group.at("pages"))pages.insert(page);
        auto add=[&](Json item){
            const auto key=item.at("key").get<std::string>();if(!setting_defined(settings_schema(),key)||!used.insert(key).second)return;
            const auto& field=setting_field(settings_schema(),key);if(!fin_key(key)){const auto& scopes=field.at("state_scope");if(std::find(scopes.begin(),scopes.end(),"single")==scopes.end())return;}
            const auto type=field.at("type").get<std::string>();auto id="input."+key;std::replace(id.begin(),id.end(),'/','.');
            item["identifier"]=id;item["kind"]=type=="bool"?"boolean":type=="int"||type=="float"?"number":"text";if(!item.contains("label_key"))item["label_key"]=field.at("label_key");result.push_back(std::move(item));
        };
        for(const auto& item:custom_input_fields()){
            if(!pages.count(item.at("page").get<std::string>()))continue;add(item);
            const auto key=item.at("key").get<std::string>(),base=custom_reference_key(key);if(base.empty())continue;
            auto reference=item;reference["key"]=base;reference["parent_label_key"]=item.contains("label_key")?item.at("label_key"):setting_field(settings_schema(),key).at("label_key");reference["label_key"]="#LOC_Output_Custom_Insert_Reference";add(std::move(reference));
        }
        return result;
    }();return rows;
}
std::string custom_reference_key(const std::string& key){if(auto fin=fin_key(key))return fin->field=="position"?key+"_base":std::string{};const auto& index=custom_input_index();auto found=index.find(key);return found==index.end()?std::string{}:found->second;}
bool custom_output_setting_allowed(const StateSchema& schema,const std::string& key){
    return schema.has_field(key)&&(key=="out.custom_outputs"||key.rfind("out.content.common.",0)==0||key.rfind("out.content.single.",0)==0||key.rfind("out.content.grid.",0)==0||key.rfind("out.content.montecarlo.",0)==0);
}
QString custom_input_caption(const std::string& key){
    static const auto captions=[](){std::unordered_map<std::string,QString> result;const auto& catalog=resource_json("en.json");auto text=[&](const Json& item,const char* key){auto value=item.value(key,std::string{});return value.empty()?QString{}:QString::fromStdString(catalog.at(value));};
        for(const auto& item:custom_input_fields()){auto key=item.at("key").get<std::string>();if(!setting_defined(settings_schema(),key))continue;QStringList parts;for(const auto& part:{text(item,"body_key"),text(item,"section_key"),text(item,"parent_label_key"),item.contains("label_key")?text(item,"label_key"):text(setting_field(settings_schema(),key),"label_key")})if(!part.isEmpty()&&!parts.contains(part))parts<<part;result.try_emplace(key,parts.join(" / "));}
        return result;}();
    auto found=captions.find(key);return found==captions.end()?QString::fromStdString(key):found->second;
}
Json custom_output_settings(const StateSchema& schema,const Json& state){Json result=Json::object();for(auto it=state.begin();it!=state.end();++it)if(custom_output_setting_allowed(schema,it.key()))result[it.key()]=it.value();return result;}
Json normalize_custom_job(const StateSchema& schema,Json job){
    if(!job.contains("overrides")||!job.at("overrides").is_array())throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");
    if(job.contains("override_output")&&!job.at("override_output").is_boolean())throw std::invalid_argument("#LOC_CustomRun_InvalidOutput");
    if(job.contains("output_settings")){auto& settings=job.at("output_settings");if(!settings.is_object())throw std::invalid_argument("#LOC_CustomRun_InvalidOutput");
        for(auto it=settings.begin();it!=settings.end();++it)if(!custom_output_setting_allowed(schema,it.key()))throw std::invalid_argument("#LOC_CustomRun_InvalidOutput");}
    std::set<std::string> existing;Json rows=Json::array();rows.get_ref<Json::array_t&>().reserve(job.at("overrides").size());
    for(auto item:job.at("overrides")){
        auto key=item.at("key").get<std::string>();if(!existing.insert(key).second||!custom_override_allowed(schema,key))throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");
        auto requested=item.value("operation",std::string("set"));if(requested!="set"&&requested!="offset")throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");
        if(item.contains("value")){
            auto type=setting_field(schema,key).at("type").get<std::string>();
            if(type=="int"||type=="float"){
                auto value=text(item.at("value")).trimmed();auto operation=item.value("operation",std::string{});
                if(custom_override_set_only(key)){if(operation=="offset")throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");if(value.startsWith('='))value.remove(0,1);if(value.startsWith('+')||value.startsWith('-'))value.prepend('=');}
                else if(operation=="offset"){if(!value.startsWith('+')&&!value.startsWith('-'))value.prepend('+');}
                else if(operation=="set"||item.at("value").is_number()){if(value.startsWith('+')||value.startsWith('-'))value.prepend('=');}
                else if(!operation.empty())throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");
                if(value.isEmpty()&&item.contains("reference"))item.erase("value");else item["value"]=value.toStdString();
            }else if(item.value("operation",std::string("set"))!="set")throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");
        }
        item.erase("operation");rows.push_back(std::move(item));
    }
    job["overrides"]=std::move(rows);return job;
}
QStringList selected_single_comparisons(const Json& state,const Json& metadata){
    QStringList files;const auto& map=metadata.at("output").at("single_comparison_files");for(const auto& file:selected_files(state,metadata,"Custom"))if(map.contains(file.toStdString()))files<<text(map.at(file.toStdString()));
    files.removeDuplicates();return files;
}
namespace {bool fin_width(const std::string& key){auto fin=fin_key(key);return fin&&fin_schema().field(fin->field).at("page")=="uncertainty";}}
bool custom_override_set_only(const std::string& key){return fin_width(key)||key=="sim.montecarlo_runs"||key.rfind("uncertainty.",0)==0;}
bool custom_override_applicable(const std::string& key,const std::string& mode){
    if(key.rfind("wind.grid_",0)==0)return mode=="Grid";
    if(fin_width(key)||key=="sim.montecarlo_runs"||key.rfind("uncertainty.",0)==0)return mode=="Monte Carlo";
    if(key=="wind.enabled"||key=="wind.model"||key=="wind.file"||key.rfind("wind.single_",0)==0)return mode!="Grid";
    return true;
}
bool custom_override_allowed(const StateSchema& schema,const std::string& key){if(auto fin=fin_key(key))return setting_defined(schema,key)&&fin->field!="position_base";return schema.has_field(key)&&custom_input_index().count(key)!=0;}
Json custom_jobs(const Json& state){auto jobs=Json::parse(state.value("sim.custom_jobs",std::string("[]")));if(!jobs.is_array()||jobs.size()>100)throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");return jobs;}
Json custom_outline(const Json& state){
    auto saved=Json::parse(state.value("sim.custom_groups",std::string("[]")));if(!saved.is_array())throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");
    std::set<std::string> free,groups;const auto jobs=custom_jobs(state);for(const auto& job:jobs)free.insert(job.at("id").get<std::string>());Json result=Json::array();
    auto take=[&](const Json& id){return id.is_string()&&free.erase(id.get<std::string>());};
    for(const auto& node:saved){if(!node.is_object())throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");
        if(node.contains("job")){if(take(node.at("job")))result.push_back({{"job",node.at("job")}});continue;}
        auto group=Json{{"id",node.at("id").get<std::string>()},{"name",node.at("name").get<std::string>()},{"enabled",node.at("enabled").get<bool>()},{"jobs",Json::array()}};if(!groups.insert(group.at("id")).second)throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");
        for(const auto& id:node.at("jobs"))if(take(id))group["jobs"].push_back(id);result.push_back(std::move(group));}
    for(const auto& job:jobs)if(take(job.at("id")))result.push_back({{"job",job.at("id")}});return result;
}
Json custom_runs(const Json& state){
    const auto jobs=custom_jobs(state);Json result=Json::array();
    auto add=[&](const Json& id,bool enabled){for(const auto& job:jobs)if(job.at("id")==id){result.push_back(job);if(!enabled)result.back()["enabled"]=false;return;}};
    for(const auto& node:custom_outline(state))if(node.contains("job"))add(node.at("job"),true);else for(const auto& id:node.at("jobs"))add(id,node.at("enabled").get<bool>());return result;
}
namespace {bool setting_is(const Json& state,const std::string& key,const char* value){return has_setting(state,key)&&setting_value(state,key)==value;}}
Json custom_effective_state(const StateSchema& schema,const Json& baseline,const Json& job){
    auto mode=job.at("mode").get<std::string>();if(mode!="Single"&&mode!="Grid"&&mode!="Monte Carlo")throw std::invalid_argument("#LOC_CustomRun_InvalidMode");
    Json out=baseline;out.erase("__output_directory");out["sim.mode"]=mode;std::set<std::string> keys;
    if(!job.at("overrides").is_array())throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");
    auto normalized=normalize_custom_job(schema,job);
    auto overrides=normalized.at("overrides");
    auto numeric=[&](const Json& item){auto key=item.at("key").get<std::string>();if(!setting_defined(schema,key))return false;auto type=setting_field(schema,key).at("type");return type=="float"||type=="int";};
    std::stable_sort(overrides.begin(),overrides.end(),[&](const Json& a,const Json& b){return !numeric(a)&&numeric(b);});
    for(const auto& item:overrides){
        auto key=item.at("key").get<std::string>();if(!custom_override_allowed(schema,key)||!keys.insert(key).second)throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");
        if(!has_setting(out,key))throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");if(!custom_override_applicable(key,mode))throw std::invalid_argument("#LOC_CustomRun_ModeOverride");
        const auto& field=setting_field(schema,key);auto type=field.at("type").get<std::string>();
        auto reference=custom_reference_key(key);if(item.contains("reference")){if(reference.empty())throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");set_setting(out,reference,position_reference(item.at("reference"),reference));}
        if(!item.contains("value")&&!item.contains("reference"))throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");
        auto value=item.value("value",setting_value(out,key));
        if(type=="float"||type=="int"){
            if(!value.is_string()&&!value.is_number())throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");
            try {
                auto raw=text(value).trimmed();bool offset=item.contains("value")&&(raw.startsWith('+')||raw.startsWith('-'));if(raw.startsWith('=')){offset=false;raw.remove(0,1);}
                if(offset){std::istringstream stream(raw.toStdString());stream.imbue(std::locale::classic());double delta;stream>>delta;if(!stream||!(stream>>std::ws).eof()||!std::isfinite(delta))throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");value=setting_number(schema,out,key)+delta;}
                else value=raw.toStdString();
            }catch(const std::exception&){auto trial=out;set_setting(trial,key,"unfinished");if(setting_is(effective_simulation_state(schema,trial),key,"unfinished"))throw;value=item.value("value",setting_value(out,key));}
        }
        if(type=="bool"){if(!value.is_boolean())throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");}
        else if(type!="float"&&type!="int"){if(!value.is_string())throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");if(field.contains("choices")&&std::find(field.at("choices").begin(),field.at("choices").end(),value)==field.at("choices").end())throw std::invalid_argument("#LOC_CustomRun_InvalidOverride");}
        set_setting(out,key,value);
    }
    auto effective=effective_simulation_state(schema,out);for(const auto& key:keys){auto type=setting_field(schema,key).at("type");if((type=="float"||type=="int")&&setting_value(out,key)==setting_value(effective,key))set_setting(out,key,setting_number(schema,out,key));}
    auto slug=resource_json("application_schema.json").at("output").at("mode_slugs").at(mode).get<std::string>();out["out.content."+slug+".sil"]=sil_output_selected(baseline,resource_json("application_schema.json"));
    out["__sil_export"]=sil_output_selected(baseline,resource_json("application_schema.json"));
    if(normalized.value("override_output",false)){
        if(!normalized.contains("output_settings"))throw std::invalid_argument("#LOC_CustomRun_InvalidOutput");
        out["out.preset"]="Custom";out["out.custom_outputs"]="[]";
        const auto prefix=mode=="Single"?"out.content.single.":mode=="Grid"?"out.content.grid.":"out.content.montecarlo.";
        for(auto it=out.begin();it!=out.end();++it)if(it.key().rfind("out.content.single.",0)==0||it.key().rfind("out.content.grid.",0)==0||it.key().rfind("out.content.montecarlo.",0)==0)it.value()=false;
        for(auto it=normalized.at("output_settings").begin();it!=normalized.at("output_settings").end();++it){auto value=it.value();const auto& field=schema.field(it.key());auto type=field.at("type").get<std::string>();
            if(it.key().rfind("out.content.common.",0)!=0&&it.key().rfind(prefix,0)!=0&&!(mode=="Single"&&it.key()=="out.custom_outputs"))continue;
            if(type=="float"||type=="int")value=schema.numeric_value(it.key(),value);
            else if(type=="bool"){if(!value.is_boolean())throw std::invalid_argument("#LOC_CustomRun_InvalidOutput");}
            else if(!value.is_string()||(field.contains("choices")&&std::find(field.at("choices").begin(),field.at("choices").end(),value)==field.at("choices").end()))throw std::invalid_argument("#LOC_CustomRun_InvalidOutput");
            out[it.key()]=std::move(value);
        }
        auto specs=Json::parse(out.value("out.custom_outputs",std::string("[]")));if(!specs.is_array())throw std::invalid_argument("#LOC_CustomRun_InvalidOutput");std::set<QString> names;for(const auto& spec:specs)if(!names.insert(custom_output_filename(spec).normalized(QString::NormalizationForm_KC).toCaseFolded()).second)throw std::invalid_argument("#LOC_Desktop_DuplicateOutput");
    }
    return out;
}
void validate_custom_jobs(const StateSchema& schema,const Json& baseline,const Json& jobs,bool require_enabled){
    if(!jobs.is_array()||jobs.size()>100)throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");std::set<QString> names,ids;size_t enabled=0;
    for(const auto& job:jobs){
        if(!job.is_object())throw std::invalid_argument("#LOC_CustomRun_InvalidJobs");auto name=text(job.at("name"));auto id=text(job.at("id"));
        if(name.trimmed()!=name||name.isEmpty()||name.size()>100||name=="."||name==".."||name.endsWith('.')||name.contains(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1f]"))||name.contains(QRegularExpression("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)",QRegularExpression::CaseInsensitiveOption))||name.compare("result.txt",Qt::CaseInsensitive)==0||name.compare("debug_log.txt",Qt::CaseInsensitive)==0||name.endsWith(".csv",Qt::CaseInsensitive)||name.endsWith(".kml",Qt::CaseInsensitive)||name.endsWith(".png",Qt::CaseInsensitive))throw std::invalid_argument("#LOC_CustomRun_InvalidName");
        if(id.isEmpty()||!ids.insert(id).second||!names.insert(name.normalized(QString::NormalizationForm_KC).toCaseFolded()).second)throw std::invalid_argument("#LOC_CustomRun_DuplicateName");
        if(!job.value("enabled",true))continue;++enabled;custom_effective_state(schema,baseline,job);
    }
    if(require_enabled&&!enabled)throw std::invalid_argument("#LOC_CustomRun_Empty");
}

Json run_custom(const StateSchema& schema,Json baseline,const Json& metadata,const QString& cache,std::shared_ptr<std::atomic<bool>> cancel,const std::function<void(const Progress&)>& report){
    // Deferred callbacks also run during failure recovery, after the try scope exits.
    // Keep their referenced inputs and plot storage alive until pending is destroyed.
    auto files=std::make_shared<RunFiles>(baseline);QString directory;Json outcomes=Json::array(),active=Json::array();std::vector<Json> inputs;std::vector<std::map<QString,Comparison>> jobPlots;std::vector<double> flown;std::mutex reporting;std::vector<DeferredOutput> pending;QStringList warnings,errors,generated;Json silError;std::string stage="prepare";auto started=QDateTime::currentDateTimeUtc();bool aborted=false,ended_early=false;
    auto selected=selected_files(baseline,metadata,"Custom");auto comparisons=selected_single_comparisons(baseline,metadata);auto customComparisons=custom_comparison_specs(baseline);
    // The value of an input as the report shows it: the number with its unit and the base of a position.
    auto applied=[&](const Json& item){const auto key=item.at("key").get<std::string>();const auto& value=item.at("applied_value");const auto unit=input_unit(setting_field(schema,key));auto shown=value.is_boolean()?QString(value.get<bool>()?"Enabled":"Disabled"):text(value);if(bool number=false;!unit.empty()){const double x=shown.toDouble(&number);if(number)shown=number_text(x,10);}if(shown.isEmpty())shown="N/A";if(!unit.empty()&&unit!="-")shown+=" ["+QString::fromStdString(unit)+"]";if(item.contains("applied_reference"))shown+=" from "+text(item.at("applied_reference"));return shown;};
    auto summary_report=[&](bool success){
        QString s="Polaris Custom Result\n=====================\n\n"+report_section("Run")+report_row("Polaris Version",QString::fromStdString(version_label()))+report_row("Status",aborted?"ABORTED":success?"SUCCESS":"FAILED");
        if(ended_early)s+=report_row("Termination","Ended early")+report_row("Early Termination Cause",errors.isEmpty()?QString("Unknown error"):error_caption(errors.back().toStdString()));
        s+=report_row("Started (UTC)",started.toString(Qt::ISODateWithMs))+report_row("Finished (UTC)",QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        for(const auto& row:outcomes){s+='\n'+report_section(text(row.at("name")))+report_row("Mode",text(row.at("mode")))+report_row("Status",row.value("success",false)?"SUCCESS":row.value("aborted",false)?"ABORTED":"FAILED");
            const auto early=row.value("early_termination",std::string{});if(row.value("ended_early",false)||!early.empty())s+=report_row("Termination","Ended early")+report_row("Early Termination Cause",!early.empty()?QString::fromStdString(early):row.value("aborted",false)?QString("Cancelled by the user"):error_caption(row.value("error",std::string("Unknown error"))));else if(row.contains("error"))s+=report_row("Error",error_caption(row.at("error").get<std::string>()));
            for(const auto& item:row.at("overrides"))s+=report_row(custom_input_caption(item.at("key").get<std::string>()),applied(item));
            if(row.contains("cases")){size_t valid=0,open=0;for(const auto& record:row.at("cases")){valid+=record.value("simulation_success",false);open+=!record.value("early_termination",std::string{}).empty();}s+=report_row("Cases",QString::number(row.at("cases").size()))+report_row("Valid Cases",QString::number(valid));if(open)s+=report_row("Cases Ended Early",QString::number(open));}
            if(row.at("mode")=="Monte Carlo"&&row.contains("sampler"))s+=report_row("Seed",text(row.at("sampler").at("seed")));
            if(row.contains("summary"))s+='\n'+flight_summary_text(row.at("summary"));}
        QStringList failures;for(const auto& error:errors)failures<<error_caption(error.toStdString());
        for(auto [title,lines]:{std::pair{"Generated Files",&generated},{"Warnings",&warnings},{"Errors",&failures}})s+='\n'+report_section(title)+(lines->isEmpty()?QString("None"):lines->join('\n'))+'\n';return s;};
    try{
        files->start();directory=files->directory;stopped(cancel);report({"prepare"});auto jobs=custom_runs(baseline);validate_custom_jobs(schema,baseline,jobs);auto environment=load_environment(cache,[cancel](){return cancel->load();});
        for(const auto& job:jobs){if(!job.value("enabled",true))continue;stopped(cancel);auto input=custom_effective_state(schema,baseline,job);
            auto preflight=input;if(job.at("mode")=="Grid"){preflight["wind.enabled"]=true;preflight["wind.model"]="Power Law";preflight["wind.single_speed"]=0.;preflight["wind.single_direction"]=0.;grid_case_count(schema,input);}
            else if(job.at("mode")=="Monte Carlo"){auto count=schema.numeric_value("sim.montecarlo_runs",input.at("sim.montecarlo_runs"));if(count<1||count>10000)throw std::invalid_argument("Invalid Monte Carlo case count");check_targets(schema,input);}
            preflight["sim.mode"]="Single";auto resolved=environment.resolve(schema,preflight);environment.config(resolved);
            if(job.at("mode")=="Monte Carlo"){
                SamplingDomain domain(schema,preflight,resolved);
                domain.draw(0,1,false);
                if(input.value("uncertainty.fixed_seed_enabled",false))schema.numeric_value("uncertainty.seed",input.at("uncertainty.seed"));
            }
            input["__custom_job"]=true;if(job.at("mode")=="Monte Carlo"&&selected.contains("montecarlo_landing_comparison.png"))input["__custom_mc_comparison"]=true;active.push_back(normalize_custom_job(schema,job));inputs.push_back(std::move(input));
        }
        stopped(cancel);std::map<QString,Comparison> plots;std::vector<std::string> columns;
        for(const auto& job:active)if(job.at("mode")=="Grid")for(const auto& item:job.at("overrides")){auto key=item.at("key").get<std::string>();if(grid_wind_key(key)||key.rfind("out.",0)==0||key.rfind("sim.",0)==0||key.rfind("uncertainty.",0)==0)continue;if(std::find(columns.begin(),columns.end(),key)==columns.end())columns.push_back(key);auto reference=custom_reference_key(key);if(!reference.empty()&&std::find(columns.begin(),columns.end(),reference)==columns.end())columns.push_back(reference);}
        files->log("PREPARED",std::to_string(inputs.size())+" jobs");stage="simulation";pending.resize(inputs.size());jobPlots.resize(inputs.size());flown.resize(inputs.size());
        // Neighbouring Single jobs fly side by side; the other jobs use every worker themselves, and a SIL build stops the jobs after it.
        auto alone=[&](size_t i){return active[i].at("mode")!="Single"||sil_use(inputs[i]).any;};
        auto fly=[&](size_t i,size_t begin,size_t end){
            auto& input=inputs[i];auto name=text(active[i].at("name"));if(files->developer())input["__output_directory"]=(directory+"/"+name).toStdString();files->log("JOB_START",name.toStdString());
            auto progress=[&,i,begin,end,name](const Progress& value){auto p=value;if(files->developer())files->progress(name.toStdString()+" / "+p.phase,"fraction="+std::to_string(p.fraction)+" completed="+std::to_string(p.completed)+" total="+std::to_string(p.total));
                if(p.phase=="output"){p.detail=name+(p.detail.isEmpty()?QString{}:" / "+p.detail);p.fraction=double(i)/inputs.size();report(p);return;}
                std::lock_guard<std::mutex> lock(reporting);size_t job=i;
                if(p.phase=="compute"){flown[i]=p.fraction;double sum=0;for(size_t k=begin;k<end;++k)sum+=flown[k];job=std::min(begin+size_t(sum),end-1);p.fraction=sum-double(job-begin);}
                else if(p.phase=="prepare"&&i!=begin)return;
                p.job_index=job;p.job_count=inputs.size();p.job_name=text(active[job].at("name"));report(p);};
            auto captured=[&,i,name](const OutputContext& ctx,const QStringList&){if(!comparisons.empty())capture_plots(ctx,comparisons,name,i,jobPlots[i]);if(!customComparisons.empty())capture_custom_plots(ctx,customComparisons,name,i,jobPlots[i]);};
            return run_job(schema,input,metadata,cache,cancel,progress,captured,&pending[i]);};
        auto keep=[&](size_t i,Json result){const auto& input=inputs[i];result["sil_enabled"]=sil_use(input).any;if(!result.contains("sil_error")&&std::any_of(outcomes.begin(),outcomes.end(),[](const Json& job){return job.contains("sil_monitor");}))result.erase("sil_monitor");result["name"]=active[i].at("name");result["id"]=active[i].at("id");result["mode"]=active[i].at("mode");result["overrides"]=active[i].at("overrides");for(auto& item:result["overrides"]){auto key=item.at("key").get<std::string>();item["applied_value"]=setting_value(input,key);item["key"]=key;auto reference=custom_reference_key(key);if(!reference.empty())item["applied_reference"]=setting_value(input,reference);}outcomes.push_back(std::move(result));
            if(outcomes.back().value("aborted",false))throw Cancelled();
            if(outcomes.back().value("failure_category",std::string{})=="sil_compile"){stage="sil_compile";silError=outcomes.back().value("sil_error",Json());throw std::runtime_error(outcomes.back().value("error",std::string("SIL build failed")));}};
        for(size_t begin=0,end=0;begin<inputs.size();begin=end){
            end=begin+1;if(!alone(begin))while(end<inputs.size()&&!alone(end))++end;stopped(cancel);
            std::vector<Json> results(end-begin);parallel_for(results.size(),simulation_workers(),[&](size_t k){results[k]=fly(begin+k,begin,end);});
            for(size_t k=0;k<results.size();++k)keep(begin+k,std::move(results[k]));
        }
        stopped(cancel);stage="output";report({"output"});
        stopped(cancel);files->begin_output();files->ensure();directory=files->directory;files->log("OUTPUT_START");
        for(size_t i=0;i<inputs.size();++i){
            stopped(cancel);auto name=text(active[i].at("name"));if(pending[i]){auto task=std::move(pending[i]);outcomes[i].update(task(directory+"/"+name));}
            if(outcomes[i].value("aborted",false))throw Cancelled();if(!outcomes[i].value("success",false))errors<<name+": "+text(outcomes[i].value("error",Json("Job failed")));
            else for(auto& [file,source]:jobPlots[i]){auto& target=plots[file];if(target.jobs.empty()){target=std::move(source);continue;}if(target.x!=source.x||target.left!=source.left||target.right!=source.right){target.valid=false;errors<<"Comparison definitions differ: "+file;continue;}target.jobs.insert(source.jobs.begin(),source.jobs.end());for(auto& curve:source.curves)target.curves.push_back(std::move(curve));for(auto& path:source.paths)target.paths.push_back(std::move(path));target.options.bands.insert(target.options.bands.end(),source.options.bands.begin(),source.options.bands.end());}
        }
        QStringList skipped;std::vector<std::pair<QString,const Comparison*>> drawn;for(const auto& [name,plot]:plots){if(!plot.valid)continue;if(plot.jobs.size()<2)skipped<<name;else drawn.emplace_back("compare_"+name,&plot);}
        parallel_for(drawn.size(),simulation_workers(),[&](size_t i){stopped(cancel);const auto& [file,plot]=drawn[i];image(directory+"/"+file,plot->paths.empty()?plot_image(plot->curves,plot->x,plot->left,plot->right,plot->options):trajectory_comparison_image(plot->paths));});for(const auto& row:drawn)generated<<row.first;
        if(!skipped.isEmpty())warnings<<"Comparison skipped (fewer than two applicable Single jobs): "+skipped.join(", ");
        const std::array<std::string,4> branches={"hard","soft","payload_hard","payload_soft"};
        for(const auto& branch:branches){auto csv=branch_file(branch)+"_landing_point.csv",kml="landing_range_"+branch_file(branch)+".kml";if(!selected.contains(csv)&&!selected.contains(kml))continue;Json rows=Json::array();bool complete=true,haveGrid=false;size_t flying=0;// Cases that had not landed at the end time: they have no point, and are no failure.
            for(size_t i=0;i<inputs.size();++i){if(active[i].at("mode")!="Grid"||!landing_branch_enabled(inputs[i],branch))continue;haveGrid=true;const auto& result=outcomes[i];if(!result.value("success",false)){complete=false;continue;}
                for(const auto& record:result.at("cases")){auto s=record.value("summary",Json::object());auto lat=s.value(branch+"_landing_latitude_deg",Json(nullptr)),lng=s.value(branch+"_landing_longitude_deg",Json(nullptr)),time=s.value(branch+"_landing_time_s",Json(nullptr));if(!record.value("success",false)){complete=false;continue;}if(!finite(lat)||!finite(lng)||!finite(time)){++flying;continue;}
                    Json conditions=Json::object();for(const auto& key:columns){if(!has_setting(inputs[i],key)){conditions[column_name(schema,key)]=nullptr;continue;}auto v=setting_value(inputs[i],key);const auto& f=setting_field(schema,key);if(f.at("type")=="float"||f.at("type")=="int")try{v=setting_number(schema,inputs[i],key);}catch(const std::exception&){if(setting_value(effective_simulation_state(schema,inputs[i]),key)==v)throw;}conditions[column_name(schema,key)]=v;}conditions[wind_speed_column]=record.at("samples").at("wind_speed_m_s");conditions[wind_direction_column]=record.at("samples").at("wind_direction_deg");rows.push_back({{"job",active[i].at("name")},{"case_id",record.at("case_id")},{wind_speed_column,conditions.at(wind_speed_column)},{wind_direction_column,conditions.at(wind_direction_column)},{"conditions",conditions},{"lat",lat},{"lng",lng}});
                }
            }
            stopped(cancel);if(!haveGrid){warnings<<"Not applicable: "+csv+" / "+kml;continue;}if(!complete){errors<<"Incomplete Grid landing results: "+branch_caption(branch);continue;}
            if(flying)warnings<<QString("No landing before the end time: %1, %2 Grid cases").arg(branch_caption(branch)).arg(flying);if(rows.empty())continue;
            if(selected.contains(csv)){QStringList header;for(const auto& key:columns)header<<csv_field(QString::fromStdString(column_name(schema,key)));header<<QString::fromStdString(wind_speed_column)<<QString::fromStdString(wind_direction_column)<<"latitude[deg]"<<"longitude[deg]";QString contents=header.join(',')+'\n';for(const auto& row:rows){QStringList values;const auto& conditions=row.at("conditions");for(const auto& key:columns)values<<cell(conditions.at(column_name(schema,key)));values<<cell(conditions.at(wind_speed_column))<<cell(conditions.at(wind_direction_column))<<cell(row.at("lat"))<<cell(row.at("lng"));contents+=values.join(',')+'\n';}save(directory+"/"+csv,csv_bytes(contents));generated<<csv;}
            if(selected.contains(kml)){save(directory+"/"+kml,range_kml(rows).toUtf8());generated<<kml;}
        }
        if(selected.contains("montecarlo_comparison.csv")||selected.contains("montecarlo_landing_comparison.png")){
            static const Json empty=Json::array();bool csvSelected=selected.contains("montecarlo_comparison.csv"),pngSelected=selected.contains("montecarlo_landing_comparison.png");std::vector<MonteCarloComparisonGroup> groups;groups.reserve(inputs.size());QString table;
            const std::vector<std::string> fields={"variable","unit","count","missing_count","mean","std_sample","min","p05","p50","p95","max"};
            QStringList header={"job_name","requested_cases","completed_cases","successful_cases","failed_cases","uncompleted_cases","seed","status","overrides"};for(const auto& field:fields)header<<QString::fromStdString(field);if(csvSelected)table=header.join(',')+'\n';bool haveMC=false;
            for(size_t i=0;i<inputs.size();++i){if(active[i].at("mode")!="Monte Carlo")continue;stopped(cancel);haveMC=true;const auto& outcome=outcomes[i];const auto& cases=outcome.contains("cases")?outcome.at("cases"):empty;size_t successful=0;for(const auto& row:cases)successful+=row.value("success",false);size_t requested=size_t(schema.numeric_value("sim.montecarlo_runs",inputs[i].at("sim.montecarlo_runs")));
                QString status=outcome.value("success",false)?"SUCCESS":outcome.value("aborted",false)?"ABORTED":"FAILED";if(csvSelected){
                auto sampler=outcome.value("sampler",Json::object());
                QStringList changes;for(const auto& item:outcome.at("overrides"))changes<<custom_input_caption(item.at("key").get<std::string>())+" = "+applied(item);
                QStringList prefix={cell(active[i].at("name")),QString::number(requested),QString::number(cases.size()),QString::number(successful),QString::number(cases.size()-successful),QString::number(requested>cases.size()?requested-cases.size():0),cell(sampler.value("seed",Json(nullptr))),status,csv_field(changes.isEmpty()?QString("N/A"):changes.join("; "))};
                const auto& stats=outcome.contains("statistics")?outcome.at("statistics"):empty;
                auto append=[&](const Json& stat){auto values=prefix;for(const auto& field:fields)values<<cell(stat.value(field,Json(nullptr)));table+=values.join(',')+'\n';};if(stats.empty())append(Json::object());else for(const auto& stat:stats)append(stat);}
                if(pngSelected)groups.push_back({text(active[i].at("name"))+(status=="SUCCESS"?QString{}:" ["+status+"]"),&cases,outcome.contains("landing_ellipses")?&outcome.at("landing_ellipses"):nullptr});
            }
            if(haveMC){stopped(cancel);if(selected.contains("montecarlo_comparison.csv")){save(directory+"/montecarlo_comparison.csv",csv_bytes(table));generated<<"montecarlo_comparison.csv";}if(selected.contains("montecarlo_landing_comparison.png")){auto pixels=monte_carlo_comparison_image(groups);if(pixels.isNull())warnings<<"Comparison skipped (no landing points): montecarlo_landing_comparison.png";else{image(directory+"/montecarlo_landing_comparison.png",pixels);generated<<"montecarlo_landing_comparison.png";}}}
        }
        bool success=errors.empty();for(const auto& result:outcomes)success&=result.value("success",false);stopped(cancel);if(selected.contains("result.txt")){save(directory+"/result.txt",summary_report(success).toUtf8());generated<<"result.txt";}
        Json result={{"success",success},{"directory",directory.toStdString()},{"jobs",outcomes},{"generated_files",generated.join(" | ").toStdString()},{"warnings",warnings.join('\n').toStdString()}};if(!success)result["error"]=errors.empty()?"One or more Custom jobs failed":errors.join('\n').toStdString();return files->result(std::move(result));
    }catch(const Cancelled&){aborted=true;errors<<"Cancelled by the user";}catch(const std::exception& error){errors<<QString::fromUtf8(error.what());}
    // Only a developer version keeps what a run that ended early leaves: the SIL logs of the finished jobs, and the cause.
    ended_early=true;
    if(files->developer()&&!directory.isEmpty()){
        if(sil_output_selected(baseline,metadata))for(size_t i=0;i<outcomes.size();++i)if(pending[i]&&outcomes[i].value("sil_enabled",false))try{auto task=std::move(pending[i]);outcomes[i].update(task(directory+"/"+text(active[i].at("name"))));}catch(const std::exception& error){errors.prepend(QString::fromUtf8(error.what()));}
        if(!QFileInfo::exists(directory+"/result.txt"))try{save(directory+"/result.txt",summary_report(false).toUtf8());}catch(const std::exception& error){errors.prepend(QString::fromUtf8(error.what()));}
    }
    Json result={{"success",false},{"aborted",aborted},{"ended_early",true},{"failure_category",stage},{"error",errors.join('\n').toStdString()},{"jobs",outcomes}};if(!silError.is_null())result["sil_error"]=silError;return files->result(std::move(result));
}
}
