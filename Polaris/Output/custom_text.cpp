#include "Output/writer.hpp"
#include "Output/io.hpp"
#include "Simulation/fin_sets.hpp"
#include <QThread>
#include <QRegularExpression>
#include <QDateTime>
#include <algorithm>
#include <cmath>
#include <string_view>
namespace polaris::desktop {
const std::vector<TextFunction>& text_functions(){
    static const std::vector<TextFunction> functions={
        {"abs","#LOC_Output_Custom_Function_Abs",1,1},
        {"pow","#LOC_Output_Custom_Function_Pow",2,2,{"#LOC_Output_Custom_Argument_Base","#LOC_Output_Custom_Argument_Exponent"}},
        {"sqrt","#LOC_Output_Custom_Function_Sqrt",1,1},
        {"hypot","#LOC_Output_Custom_Function_Hypot",2,3},
        {"min","#LOC_Output_Custom_Function_Min",2,512},
        {"max","#LOC_Output_Custom_Function_Max",2,512},
        {"if","#LOC_Output_Custom_Function_If",2,2,{"#LOC_Output_Custom_Argument_A","#LOC_Output_Custom_Argument_B"}},
        {"round","#LOC_Output_Custom_Function_Round",2,2,{"#LOC_Output_Custom_Argument_Number","#LOC_Output_Custom_Argument_Digits"}},
        {"floor","#LOC_Output_Custom_Function_Floor",1,1},
        {"ceil","#LOC_Output_Custom_Function_Ceil",1,1},
        {"trunc","#LOC_Output_Custom_Function_Trunc",1,1},
        {"fixed","#LOC_Output_Custom_Function_Fixed",2,2,{"#LOC_Output_Custom_Argument_Number","#LOC_Output_Custom_Argument_Digits"}},
        {"time","#LOC_Output_Custom_Function_Time",1,1,{"#LOC_Output_Custom_Argument_Event"}},
        {"sin_deg","#LOC_Output_Custom_Function_SinDeg",1,1},
        {"cos_deg","#LOC_Output_Custom_Function_CosDeg",1,1},
        {"tan_deg","#LOC_Output_Custom_Function_TanDeg",1,1},
        {"asin_deg","#LOC_Output_Custom_Function_AsinDeg",1,1},
        {"acos_deg","#LOC_Output_Custom_Function_AcosDeg",1,1},
        {"atan_deg","#LOC_Output_Custom_Function_AtanDeg",1,1},
        {"atan2_deg","#LOC_Output_Custom_Function_Atan2Deg",2,2,{"#LOC_Output_Custom_Insert_Y","#LOC_Output_Custom_Insert_X"}},
        {"sin_rad","#LOC_Output_Custom_Function_SinRad",1,1},
        {"cos_rad","#LOC_Output_Custom_Function_CosRad",1,1},
        {"tan_rad","#LOC_Output_Custom_Function_TanRad",1,1},
        {"asin_rad","#LOC_Output_Custom_Function_AsinRad",1,1},
        {"acos_rad","#LOC_Output_Custom_Function_AcosRad",1,1},
        {"atan_rad","#LOC_Output_Custom_Function_AtanRad",1,1},
        {"atan2_rad","#LOC_Output_Custom_Function_Atan2Rad",2,2,{"#LOC_Output_Custom_Insert_Y","#LOC_Output_Custom_Insert_X"}}
    };return functions;
}
const std::vector<std::string>& text_comparison_operators(){static const std::vector<std::string> operators={"<",">","=","=<","=>","<>"};return operators;}
namespace {
std::pair<std::string,int> comparison_token(std::string_view source){
    std::pair<std::string,int> result;for(const auto& op:text_comparison_operators())if(source.substr(0,op.size())==op&&int(op.size())>result.second)result={op,int(op.size())};
    if(source.substr(0,2)=="<=")return {"=<",2};if(source.substr(0,2)==">=")return {"=>",2};return result;
}
enum Kind{Number,Text,Boolean,SeriesKind,EventKind,Extreme};
struct Node{std::string op,name;Kind kind=Number;double literal=0;std::vector<Node> args;};
bool numeric(Kind kind){return kind==Number||kind==Extreme;}
int precision(double value,bool fixed){
    if(!std::isfinite(value)||std::trunc(value)!=value||value<(fixed?0:-15)||value>15)
        throw std::invalid_argument(fixed?"Custom TXT fixed: digits must be an integer from 0 to 15":"Custom TXT round: digits must be an integer from -15 to 15");
    return int(value);
}
double scalar(const std::string& name,const std::vector<double>& a){
    const double x=a[0];double result=NAN;
    if(name=="pow"){
        if((x==0&&a[1]<=0)||(x<0&&std::trunc(a[1])!=a[1]))throw std::invalid_argument("Custom TXT pow: invalid real-valued power");
        result=std::pow(x,a[1]);
    }else if(name=="sqrt")result=std::sqrt(x);
    else if(name=="hypot")result=a.size()==3?std::hypot(x,a[1],a[2]):std::hypot(x,a[1]);
    else if(name=="min")result=*std::min_element(a.begin(),a.end());
    else if(name=="max")result=*std::max_element(a.begin(),a.end());
    else if(name=="round"){
        int digits=precision(a[1],false);double scale=std::pow(10.,digits);
        // Avoid overflow and a scaling round-trip when the requested decimal
        // resolution is finer than the representable spacing of the value.
        result=std::abs(x)>=0x1p52/scale?x:std::round(x*scale)/scale;
    }else if(name=="floor")result=std::floor(x);
    else if(name=="ceil")result=std::ceil(x);
    else if(name=="trunc")result=std::trunc(x);
    else {
        bool degrees=name.size()>4&&name.substr(name.size()-4)=="_deg";auto function=name.substr(0,name.size()-4);
        double angle=degrees?std::remainder(x,360.)*(pi/180.):x;
        if(function=="sin")result=std::sin(angle);
        else if(function=="cos")result=std::cos(angle);
        else if(function=="tan"){
            if(degrees?std::abs(std::remainder(x,180.))==90.:std::abs(std::remainder(x,pi))==pi/2.)throw std::invalid_argument("Custom TXT tan: undefined at an odd multiple of a right angle");
            result=std::tan(angle);
        }else {
            if(function=="asin")result=std::asin(x);
            else if(function=="acos")result=std::acos(x);
            else if(function=="atan")result=std::atan(x);
            else if(function=="atan2"){
                if(x==0&&a[1]==0)throw std::invalid_argument("Custom TXT atan2: direction of a zero vector is undefined");
                result=std::atan2(x,a[1]);
            }
            if(degrees)result*=180./pi;
        }
    }
    if(!std::isfinite(result))throw std::invalid_argument("Custom TXT "+name+": invalid domain or non-finite result");
    return result==0?0:result;
}
struct Parser {
    const Json& meta;std::string text;size_t at=0,tokens=0;
    void space(){while(at<text.size()&&std::isspace(static_cast<unsigned char>(text[at])))++at;}
    char next(){space();return at<text.size()?text[at]:0;}
    bool take(char c){if(next()==c){++at;if(++tokens>512)throw std::invalid_argument("Template token limit");return true;}return false;}
    // Where a time is expected, an event name stands for its time (apogee = time[apogee]).
    // In a time position (X[T], min/max bounds) an event or an extremum stands for its time.
    static Node event_time(Node node){return node.kind==EventKind||node.kind==Extreme?Node{"time","",Number,0,{std::move(node)}}:node;}
    Node expression(int depth=0,int precedence=0){auto node=primary(depth);for(;;){char op=next();int rank=(op=='+'||op=='-')?1:(op=='*'||op=='/')?2:0;if(rank<=precedence)return node;take(op);auto rhs=expression(depth+1,rank);if((node.kind!=Number&&node.kind!=Extreme)||(rhs.kind!=Number&&rhs.kind!=Extreme))throw std::invalid_argument("Arithmetic requires numeric values");node={"arithmetic",std::string(1,op),Number,0,{node,rhs}};}}
    Node primary(int depth){if(depth>=32)throw std::invalid_argument("Template nesting limit");if(next()=='+'||next()=='-'){char sign=next();take(sign);auto node=primary(depth+1);if(!numeric(node.kind))throw std::invalid_argument("Unary signs require numeric values");if(sign=='-'){if(node.op=="number")node.literal=-node.literal;else node={"arithmetic","-",Number,0,{Node{"number","",Number,0,{}},node}};}return node;}
        if(take('(')){auto node=expression(depth+1);if(!take(')'))throw std::invalid_argument("Missing ')' in template");return node;}space();if(std::isdigit(static_cast<unsigned char>(next()))||next()=='.'){char* end;double v=std::strtod(text.c_str()+at,&end);if(end==text.c_str()+at||!std::isfinite(v))throw std::invalid_argument("Invalid template number");at=size_t(end-text.c_str());return {"number","",Number,v,{}};}
        size_t begin=at;while(at<text.size()&&(std::isalnum(static_cast<unsigned char>(text[at]))||text[at]=='_'||text[at]=='.'))++at;if(at==begin)throw std::invalid_argument("Invalid template syntax");std::string name=text.substr(begin,at-begin);for(auto& c:name)c=char(std::tolower(static_cast<unsigned char>(c)));std::vector<Node> args;bool called=take('[');
        if(name=="if"){
            if(!called)throw std::invalid_argument("Custom TXT if: comparison requires brackets");auto lhs=expression(depth+1);space();auto op=comparison_token(std::string_view(text).substr(at));if(!op.second)throw std::invalid_argument("Custom TXT if: invalid comparison operator");at+=op.second;if(++tokens>512)throw std::invalid_argument("Template token limit");auto rhs=expression(depth+1);if(!numeric(lhs.kind)||!numeric(rhs.kind))throw std::invalid_argument("Custom TXT if: comparison requires numeric values");if(!take(']'))throw std::invalid_argument("Custom TXT if: expected one comparison and closing ']'");return {"compare",op.first,Boolean,0,{std::move(lhs),std::move(rhs)}};
        }
        if(called){do{args.push_back(expression(depth+1));}while(take(','));if(!take(']'))throw std::invalid_argument("Missing ']' in template");}
        if((name=="min"||name=="max")&&!args.empty()&&args[0].kind==SeriesKind){if(!called||(args.size()!=1&&args.size()!=3))throw std::invalid_argument("Extremum requires a series and optional time bounds");for(size_t i=1;i<args.size();++i){args[i]=event_time(std::move(args[i]));if(args[i].kind!=Number)throw std::invalid_argument("Invalid extremum time bound");}return {name,"",Extreme,0,args};}
        if(name=="time"){if(!called||args.size()!=1||(args[0].kind!=Extreme&&args[0].kind!=EventKind))throw std::invalid_argument("time requires event or extremum");return {name,"",Number,0,args};}
        if(name=="abs"){if(!called||args.size()!=1||args[0].kind==EventKind||args[0].kind==Text||args[0].kind==Boolean)throw std::invalid_argument("Invalid abs argument");return {name,"",args[0].kind==SeriesKind?SeriesKind:Number,0,args};}
        for(const auto& function:text_functions())if(name==function.name){
            if(!called||args.size()<size_t(function.minimum)||args.size()>size_t(function.maximum))throw std::invalid_argument("Custom TXT "+name+": invalid argument count");
            for(const auto& arg:args)if(!numeric(arg.kind))throw std::invalid_argument("Custom TXT "+name+": arguments must be numeric values");
            if((name=="round"||name=="fixed")&&args[1].op=="number")precision(args[1].literal,name=="fixed");
            return {name=="fixed"?"fixed":"scalar",name,name=="fixed"?Text:Number,0,std::move(args)};
        }
        if(meta.at("templates").contains(name)){auto item=meta.at("templates").at(name);auto kind=item.at("kind").get<std::string>();Kind type=kind=="series"?SeriesKind:kind=="text"?Text:kind=="boolean"?Boolean:Number;if(type==SeriesKind){
                // X[T] samples X at T (an event, a time in s, or the time of an extremum).
                if(called){if(args.size()!=1)throw std::invalid_argument("Series sample requires one time");args[0]=event_time(std::move(args[0]));if(args[0].kind!=Number)throw std::invalid_argument("Series sample requires one time");}return {called?"sample":"series",name,called?Number:SeriesKind,0,args};}if(called)throw std::invalid_argument("Metadata field is not callable");return {"metadata",name,type,0,{}};}
        std::string code=name;for(auto& c:code)c=char(std::toupper(static_cast<unsigned char>(c)));if(!called&&(meta.at("scoped_events").contains(name)||meta.at("events").contains(code)))return {"event",name,EventKind,0,{}};
        throw std::invalid_argument("Unknown template field: "+name);
    }
    Node parse(){if(text.size()>4096)throw std::invalid_argument("Template expression limit");auto node=expression();space();if(at!=text.size()||node.kind==SeriesKind||node.kind==EventKind)throw std::invalid_argument("Template field needs a value, time or extremum");return node;}
};
struct Value{double number=NAN,time=NAN;QString text;bool textual=false;};
double event_time(const OutputContext& ctx,const std::string& name){
    if(ctx.metadata.at("scoped_events").contains(name)){auto dot=name.find('.');auto scope=name.substr(0,dot);if(!ctx.available(scope))return NAN;
        try{return ctx.point({{"kind","event"},{"value",name.substr(dot+1)}},scope);}catch(const std::invalid_argument&){return NAN;}
    }
    std::string code=name;for(auto& c:code)c=char(std::toupper(static_cast<unsigned char>(c)));
    // Recovery impact is still a recovery event when its speed exceeds the
    // soft-landing threshold and the solver records HARD_LANDING.
    for(const auto& e:ctx.core.events){
        bool matches=code=="SOFT_LANDING"?(e.source=="parachute"&&(e.code=="SOFT_LANDING"||e.code=="HARD_LANDING")):
            e.code==code&&(code!="HARD_LANDING"||e.source!="parachute");
        if(matches)return e.time;
    }return NAN;
}
Value evaluate(const OutputContext& ctx,const Node& node){
    if(node.op=="number")return {node.literal};if(node.op=="event")return {NAN,event_time(ctx,node.name)};
    if(node.op=="metadata"){
        if(node.name.rfind("input.",0)==0){
            const auto key=ctx.metadata.at("templates").at(node.name).at("key").get<std::string>();const auto fin=fin_key(key);
            // The inputs of a payload or a fin set that is switched off have no part in the flight.
            if(fin?setting_store(ctx.state,key)!=fin_list_key(fin->payload):!ctx.state.contains(key))return {};
            if(key.rfind("payload.",0)==0&&key!="payload.enabled"&&ctx.state.value("payload.enabled",Json(true))!=true)return {};
            const auto value=setting_value(ctx.state,key);if(node.kind==Boolean)return {NAN,NAN,value.is_boolean()?(value.get<bool>()?QString("True"):QString("False")):QString("N/A"),true};if(node.kind==Text)return {NAN,NAN,QString::fromStdString(value.is_string()?value.get<std::string>():value.dump()),true};if(value.is_boolean())return {value.get<bool>()?1.:0.};if(value.is_number())return {value.get<double>()};if(value.is_string()){bool ok;double n=QString::fromStdString(value.get<std::string>()).toDouble(&ok);return {ok?n:NAN};}return {};}
        auto run=ctx.core.diagnostics.find("run_metadata");auto runtime=run==ctx.core.diagnostics.end()?Json::object():to_json(run->second);
        if(node.kind==Text){QString text;if(node.name=="model_name"||node.name=="output_title")text=QString::fromStdString(ctx.state.value("__output_title",ctx.state.value("out.name",std::string("TEST"))));else if(node.name=="launch_datetime")text=QString::fromStdString(ctx.state.value("launch.datetime",std::string{}));else if(node.name=="run_datetime"||node.name=="finished_datetime"){auto stamp=QDateTime::fromString(QString::fromStdString(runtime.value(node.name=="run_datetime"?"executed_at_utc":"completed_at_utc",std::string{})),Qt::ISODate);text=stamp.isValid()?stamp.toLocalTime().toString("yyyy/MM/dd HH:mm:ss"):QString("N/A");}return {NAN,NAN,text,true};}
        if(node.name=="duration")return {runtime.value("calculation_duration_s",NAN)};
        if(node.name=="initial_true_azimuth")return {ctx.config.azimuth_deg};
        auto found=ctx.core.summary.find(node.name);if(found!=ctx.core.summary.end()){auto value=to_json(found->second);if(value.is_number())return {value.get<double>()};}return {};
    }
    if(node.op=="sample"){auto item=ctx.metadata.at("templates").at(node.name);auto t=evaluate(ctx,node.args[0]).number;if(t<0)throw std::invalid_argument("Negative sample time");return {std::isfinite(t)?ctx.column(item.at("scope"),item.at("column"),t):NAN};}
    if(node.op=="abs"){auto value=evaluate(ctx,node.args[0]);value.number=std::abs(value.number);return value;}
    if(node.op=="time"){auto value=evaluate(ctx,node.args[0]);return {value.time};}
    if(node.op=="compare"){double a=evaluate(ctx,node.args[0]).number,b=evaluate(ctx,node.args[1]).number;if(!std::isfinite(a)||!std::isfinite(b))return {};bool result=node.name=="<"?a<b:node.name==">"?a>b:node.name=="="?a==b:node.name=="=<"?a<=b:node.name=="=>"?a>=b:a!=b;return {NAN,NAN,result?QString("true"):QString("false"),true};}
    if(node.op=="scalar"||node.op=="fixed"){
        std::vector<double> args;args.reserve(node.args.size());bool missing=false;
        for(const auto& arg:node.args){auto value=evaluate(ctx,arg).number;missing|=!std::isfinite(value);args.push_back(value);}
        int digits=0;if(node.op=="fixed"||node.name=="round")if(std::isfinite(args[1]))digits=precision(args[1],node.op=="fixed");
        if(missing)return {};
        if(node.op=="fixed"){
            auto text=QString::number(scalar("round",args),'f',digits);
            if(text.startsWith('-')&&text.mid(1).toDouble()==0)text.remove(0,1);
            return {NAN,NAN,text,true};
        }
        return {scalar(node.name,args)};
    }
    if(node.op=="arithmetic"){auto a=evaluate(ctx,node.args[0]).number,b=evaluate(ctx,node.args[1]).number;if(!std::isfinite(a)||!std::isfinite(b))return {};if(node.name=="/"&&b==0)throw std::invalid_argument("Custom TXT arithmetic: division by zero");double result=node.name=="+"?a+b:node.name=="-"?a-b:node.name=="*"?a*b:a/b;if(!std::isfinite(result))throw std::invalid_argument("Custom TXT arithmetic: non-finite result");return {result};}
    if(node.op=="min"||node.op=="max"){
        auto source=node.args[0];bool absolute=false;while(source.op=="abs"){absolute=true;source=source.args[0];}const auto& item=ctx.metadata.at("templates").at(source.name);auto scope=item.at("scope").get<std::string>(),column=item.at("column").get<std::string>();if(!ctx.available(scope))return {};auto bounds=ctx.range(scope);
        if(node.args.size()==3){auto start=evaluate(ctx,node.args[1]).number,end=evaluate(ctx,node.args[2]).number;if(!std::isfinite(start)||!std::isfinite(end))return {};if(start<0||end<start)throw std::invalid_argument("Invalid extremum interval");bounds.first=std::max(bounds.first,start);bounds.second=std::min(bounds.second,end);if(bounds.second<bounds.first)return {};}
        auto mapping=output_column(ctx.metadata,column);auto quantity=mapping.dense_quantity();
        auto values=ctx.core.evaluation->registered_extrema(scope,{quantity},bounds.first,bounds.second,node.op=="max",absolute);
        if(scope=="payload_soft"&&!ctx.core.payload_soft.empty()&&bounds.first<ctx.core.payload_soft.front()->times.front()){
            auto prefix=ctx.core.evaluation->registered_extrema("payload_hard",{quantity},bounds.first,std::min(bounds.second,ctx.core.payload_soft.front()->times.front()),node.op=="max",absolute);
            if(!prefix.empty()&&prefix[0].valid&&(values.empty()||!values[0].valid||
                (node.op=="max"?prefix[0].value>values[0].value:prefix[0].value<values[0].value)||
                (prefix[0].value==values[0].value&&prefix[0].time<values[0].time)))values=std::move(prefix);
        }
        if(values.empty()||!values[0].valid)return {};return {values[0].value*mapping.scale,values[0].time};
    }
    throw std::invalid_argument("Unsupported template operation");
}
std::vector<std::tuple<int,int,Node>> parse(const Json& metadata,const QString& text){
    if(text.isEmpty()||text.size()>250000)throw std::invalid_argument("Invalid template size");
    // Compact operator/operand pairs extend a numeric tag. Spaces and prose end
    // this shorthand, so ordinary text such as <<2>> / <<4>> stays literal.
    static const QRegularExpression tail(R"(([+*/-])(<<(?:[^<>\r\n]|<(?!<)|>(?!>))+>>|[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)(?![\w.]))");
    std::vector<std::tuple<int,int,Node>> fields;int cursor=0;
    while(cursor<text.size()){
        int a=text.indexOf("<<",cursor),stray=text.indexOf(">>",cursor);if(stray>=0&&(a<0||stray<a))throw std::invalid_argument("Unexpected template delimiter");if(a<0)break;
        int b=text.indexOf(">>",a+2);if(b<0)throw std::invalid_argument("Unclosed template delimiter");auto field=text.mid(a+2,b-a-2).trimmed();auto node=Parser{metadata,field.toStdString()}.parse();int finish=b+2;
        {
            QString combined='('+field+')';
            for(;;){auto match=tail.match(text,finish,QRegularExpression::NormalMatch,QRegularExpression::AnchorAtOffsetMatchOption);if(!match.hasMatch())break;auto operand=match.captured(2);combined+=match.captured(1)+'('+(operand.startsWith("<<")?operand.mid(2,operand.size()-4):operand)+')';finish=match.capturedEnd();if(combined.size()>4096)throw std::invalid_argument("Template expression limit");}
            if(finish!=b+2)node=Parser{metadata,combined.toStdString()}.parse();
        }
        fields.emplace_back(a,finish,std::move(node));cursor=finish;
    }return fields;
}
}
void validate_template(const Json& metadata,const QString& text){parse(metadata,text);}
TemplateInspection inspect_template_expression(const Json& metadata,const QString& text){
    TemplateInspection out;
    if(text.size()>4096||text.toUtf8().size()>4096){out.error="Template expression limit";out.error_position=std::min(4096,int(text.size()));return out;}
    // This scan only locates editable names and arguments, including incomplete
    // calls. It never accepts or evaluates syntax on the parser's behalf.
    struct Frame{QChar delimiter;int element,start;};std::vector<Frame> stack;
    auto span=[&](int first,int last){while(first<last&&text[first].isSpace())++first;while(last>first&&text[last-1].isSpace())--last;return TemplateSpan{first,last};};
    for(int i=0;i<text.size();){
        if(text[i].isLetter()||text[i]=='_'){
            int begin=i++;while(i<text.size()&&(text[i].isLetterOrNumber()||text[i]=='_'||text[i]=='.'))++i;
            int end=i;while(i<text.size()&&text[i].isSpace())++i;
            TemplateElement element{text.mid(begin,end-begin).toLower(),begin,end};
            if(i<text.size()&&text[i]=='['){element.open=i;element.end=text.size();int index=int(out.elements.size());out.elements.push_back(element);stack.push_back({'[',index,i+1});++i;}
            else out.elements.push_back(element);
        }else if(!stack.empty()&&stack.back().delimiter=='['&&out.elements[stack.back().element].name=="if"&&out.elements[stack.back().element].comparison.isEmpty()&&comparison_token(text.mid(i,2).toStdString()).second){auto& frame=stack.back();auto op=comparison_token(text.mid(i,2).toStdString());auto& element=out.elements[frame.element];element.arguments.push_back(span(frame.start,i));element.comparison=QString::fromStdString(op.first);element.comparison_operator={i,i+op.second};frame.start=i+=op.second;}
        else if(text[i]=='('){stack.push_back({'(',-1,i+1});++i;}
        else if(text[i]==','&&!stack.empty()&&stack.back().delimiter=='['){auto& frame=stack.back();out.elements[frame.element].arguments.push_back(span(frame.start,i));frame.start=++i;}
        else if(text[i]==']'&&!stack.empty()&&stack.back().delimiter=='['){auto frame=stack.back();stack.pop_back();auto& element=out.elements[frame.element];element.arguments.push_back(span(frame.start,i));element.end=++i;element.closed=true;}
        else if(text[i]==')'&&!stack.empty()&&stack.back().delimiter=='('){stack.pop_back();++i;}
        else ++i;
    }
    for(const auto& frame:stack)if(frame.element>=0)out.elements[frame.element].arguments.push_back(span(frame.start,text.size()));
    Parser parser{metadata,text.toStdString()};
    try{
        auto node=parser.parse();out.kind=node.kind==Text?"text":node.kind==Boolean?"boolean":"number";
        std::function<bool(const Node&)> dependent=[&](const Node& n){if(n.op=="metadata"||n.op=="sample"||n.op=="series"||n.op=="event"||n.op=="time"||n.kind==Extreme)return true;for(const auto& child:n.args)if(dependent(child))return true;return false;};
        out.runtime=dependent(node);
        if(!out.runtime){Core core;RunConfig config;Json state=Json::object();auto value=evaluate(OutputContext{core,config,state,metadata},node);out.preview=value.textual?value.text:QString::number(value.number,'g',12);}
    }catch(const std::exception& error){out.error=QString::fromUtf8(error.what());out.error_position=QString::fromUtf8(parser.text.data(),int(std::min(parser.at,parser.text.size()))).size();}
    return out;
}
QString OutputContext::text(const QString& source)const{auto fields=parse(metadata,source);
    // Fields are independent (the context caches are thread-safe), so they are evaluated in parallel and joined in
    // template order. A value that does not exist in this run is written as N/A; a calculation failure is reported for
    // the first failing field in that order, as with one-by-one evaluation.
    std::vector<QString> values(fields.size());std::vector<std::exception_ptr> errors(fields.size());
    parallel_for(fields.size(),size_t(std::clamp(QThread::idealThreadCount()-1,1,16)),[&](size_t i){try{auto value=evaluate(*this,std::get<2>(fields[i]));values[i]=value.textual?value.text:std::isfinite(value.number)?QString::number(value.number==0?0.:value.number,'g',12):QString();if(values[i].isEmpty())values[i]="N/A";}catch(const std::invalid_argument&){values[i]="N/A";}catch(...){errors[i]=std::current_exception();}});
    for(const auto& error:errors)if(error)std::rethrow_exception(error);
    QString result;int cursor=0;for(size_t i=0;i<fields.size();++i){const auto& [begin,end,node]=fields[i];result+=source.mid(cursor,begin-cursor);result+=values[i];cursor=end;}result+=source.mid(cursor);return result;}
}
