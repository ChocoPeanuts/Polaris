#include "Simulation/sil_source.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#include <regex>
#include <set>
namespace polaris::app {
namespace {
bool space(char c){return std::isspace(static_cast<unsigned char>(c))!=0;}
bool word(char c){return std::isalnum(static_cast<unsigned char>(c))||c=='_';}
std::string collapsed(const std::string& text){// One space where two words meet, none elsewhere.
    std::string result;bool gap=false;for(char c:text){if(space(c)){gap=true;continue;}if(gap&&!result.empty()&&word(c)&&word(result.back()))result+=' ';gap=false;result+=c;}return result;
}
size_t skip_space(const std::string& text,size_t at,size_t end){while(at<end&&space(text[at]))++at;return at;}
size_t matching(const std::string& code,size_t open,size_t end){int depth=0;for(size_t i=open;i<end;++i){if(code[i]=='('||code[i]=='['||code[i]=='{')++depth;else if((code[i]==')'||code[i]==']'||code[i]=='}')&&!--depth)return i;}return std::string::npos;}
struct Range {size_t begin,end;};
std::vector<Range> arguments(const std::string& code,size_t open,size_t close){
    std::vector<Range> result;size_t begin=open+1;int depth=0;for(size_t i=open+1;i<=close;++i){char c=code[i];if(i==close||(c==','&&!depth)){if(skip_space(code,begin,i)<i)result.push_back({begin,i});begin=i+1;continue;}if(c=='('||c=='['||c=='{'||c=='<')++depth;else if((c==')'||c==']'||c=='}'||c=='>')&&depth)--depth;}return result;
}
size_t default_at(const std::string& code,const Range& range){for(size_t i=range.begin;i<range.end;++i)if(code[i]=='=')return i;return range.end;}
std::string type_of(const std::string& code,const Range& range){
    static const std::set<std::string> types={"void","bool","char","short","int","long","float","double","signed","unsigned","const","volatile","auto","struct","enum","class"};
    auto text=collapsed(code.substr(range.begin,default_at(code,range)-range.begin));std::string array;if(auto at=text.find('[');at!=std::string::npos&&text.find('(')==std::string::npos){array="[]";text.resize(at);}
    size_t end=text.size(),begin=end;while(begin&&word(text[begin-1]))--begin;
    if(begin&&begin<end&&!types.count(text.substr(begin))&&text[begin-1]!=':'&&text[begin-1]!='<'){auto rest=text.substr(0,begin);while(!rest.empty()&&rest.back()==' ')rest.pop_back();if(rest!="const"&&rest!="struct"&&rest!="volatile"&&rest!="class"&&rest!="enum")text=rest;}
    return text+array;
}
// The start of the "scope::" parts in front of a name at `start`; `scope` receives them.
size_t scope_begin(const std::string& code,size_t start,size_t head,std::string* scope=nullptr){
    for(;;){size_t i=start;while(i>head&&space(code[i-1]))--i;if(i<head+2||code[i-1]!=':'||code[i-2]!=':')return start;i-=2;while(i>head&&space(code[i-1]))--i;
        const size_t last=i;if(i>head&&code[i-1]=='>'){int depth=0;while(i>head){--i;if(code[i]=='>')++depth;else if(code[i]=='<'&&!--depth)break;}}while(i>head&&word(code[i-1]))--i;
        if(i==last)return start;if(scope)*scope=collapsed(code.substr(i,last-i))+(scope->empty()?"":"::")+*scope;start=i;}
}
// The "(" of the parameters after the word "operator": "()", a symbol or a type stands in between.
size_t operator_parameters(const std::string& code,size_t start,size_t end){
    auto opens=[&](size_t at){at=skip_space(code,at,end);return at<end&&code[at]=='('?at:std::string::npos;};size_t at=skip_space(code,start,end);
    if(at<end&&code[at]=='(')if(auto close=skip_space(code,at+1,end);close<end&&code[close]==')')if(auto open=opens(close+1);open!=std::string::npos)return open;
    size_t last=at;while(last<end&&!space(code[last])&&!word(code[last])&&code[last]!='(')++last;if(last>at)if(auto open=opens(last);open!=std::string::npos)return open;
    last=start;while(last<end&&(word(code[last])||space(code[last])||code[last]==':'||code[last]=='&'||code[last]=='*'))++last;return last>start&&last<end&&code[last]=='('?last:std::string::npos;
}
// Reads "... scope::name(parameters) ..." between begin and end; body is the position of "{" or ";".
bool read_function(const std::string& code,size_t begin,size_t end,bool declaration,const std::string& classes,SilFunction& out){
    size_t head=skip_space(code,begin,end),open=std::string::npos;if(head>=end)return false;int angle=0;
    static const std::regex access(R"(^(?:public|private|protected)\s*:(?!:))");std::smatch label;for(std::string rest=code.substr(head,end-head);std::regex_search(rest,label,access);rest=code.substr(head,end-head)){head=skip_space(code,head+size_t(label.length()),end);if(head>=end)return false;}
    size_t from=std::string::npos;
    for(size_t at=code.find("operator",head);at<end;at=code.find("operator",at+8))if(at==head||!word(code[at-1]))if(open=operator_parameters(code,at+8,end);open!=std::string::npos){from=at;break;}
    if(from==std::string::npos){for(size_t i=head;i<end;++i){char c=code[i];if(c=='=')return false;if(c=='<')++angle;else if(c=='>'&&angle)--angle;else if(c=='('&&!angle){open=i;break;}}if(open==std::string::npos)return false;from=open;while(from>head&&space(code[from-1]))--from;while(from>head&&word(code[from-1]))--from;if(from>head&&code[from-1]=='~')--from;}
    size_t close=matching(code,open,end);if(close==std::string::npos)return false;auto name=collapsed(code.substr(from,open-from));
    static const std::set<std::string> other={"if","for","while","switch","catch","return","sizeof","defined","do","else","alignas","decltype","static_assert","new","delete","__attribute__","__declspec"};if(name.empty()||other.count(name)||std::isdigit(static_cast<unsigned char>(name[0])))return false;
    std::string scope;const size_t start=scope_begin(code,from,head,&scope);
    auto before=collapsed(code.substr(head,start-head));static const std::regex statement(R"(\b(?:typedef|using|return|goto|friend|throw|case)\b)");if(std::regex_search(before,statement))return false;
    auto after=collapsed(code.substr(close+1,end-close-1));
    if(declaration){static const std::regex tail(R"(^(?:const|volatile|noexcept(?:\(.*\))?|override|final|&|&&|->.*|=0|=default|=delete|\s)*$)");if(!std::regex_match(after,tail)||(before.empty()&&classes.empty())||after.find("=delete")!=std::string::npos||after.find("=default")!=std::string::npos)return false;}
    out={};out.scope=classes.empty()?scope:scope.empty()?classes:classes+"::"+scope;out.name=name;out.head=head;out.open=open;out.close=close;out.body=end;
    for(const auto& range:arguments(code,open,close)){auto type=type_of(code,range);if(type=="void")continue;out.types+=(out.types.empty()?"":", ")+type;}
    if(std::regex_search(after,std::regex(R"(^const\b)")))out.types+=out.types.empty()?"const":" const";return true;
}
// The start of the comment lines right above `head`.
size_t with_comment(const std::string& text,const std::string& code,size_t head){
    size_t line=head;while(line&&text[line-1]!='\n')--line;if(skip_space(text,line,head)<head&&skip_space(code,line,head)<head)return head;size_t begin=line;
    while(begin){size_t last=begin-1,first=last;while(first&&text[first-1]!='\n')--first;auto at=skip_space(text,first,last);if(at>=last||text[at]=='#'||skip_space(code,first,last)<last)break;begin=first;}
    // A preprocessor line is blank in `code` too; only lines of a comment count.
    auto found=text.find_first_not_of(" \t\r\n",begin);if(found<line&&text.compare(found,2,"//")&&text.compare(found,2,"/*"))return line;return begin;
}
size_t line_end(const std::string& text,size_t at){while(at<text.size()&&(text[at]==' '||text[at]=='\t'||text[at]=='\r'))++at;return at<text.size()&&text[at]=='\n'?at+1:at;}
std::string without_scope(const std::string& code,const std::string& text,const SilFunction& f){// Everything before the parameter list: words, then the name without its class.
    size_t from=f.open;while(from>f.head&&space(code[from-1]))--from;auto name=collapsed(code.substr(f.head,from-f.head));size_t at=from;std::string tail;while(at>f.head){--at;auto part=collapsed(code.substr(at,from-at));if(part==f.name)break;}
    const size_t start=scope_begin(code,at,f.head);
    return text.substr(f.head,start-f.head);
}
const std::regex& specifiers(){static const std::regex words(R"(\b(?:virtual|static|inline|explicit|extern|constexpr)\b)");return words;}
std::string plain_type(const std::string& before){return collapsed(std::regex_replace(before,specifiers()," "));}
}
std::string sil_code_only(const std::string& text,std::vector<SilDirective>* directives){
    std::string code=text;enum {Plain,Line,Block,String,Char} mode=Plain;bool start=true;
    for(size_t i=0;i<code.size();++i){char c=code[i],n=i+1<code.size()?code[i+1]:0;
        if(mode==Plain){
            if(c=='\n'){start=true;continue;}if(space(c))continue;
            if(c=='/'&&n=='/')mode=Line;else if(c=='/'&&n=='*'){mode=Block;code[i]=' ';code[++i]=' ';continue;}else if(c=='"')mode=String;else if(c=='\''&&(!i||!std::isalnum(static_cast<unsigned char>(text[i-1]))))mode=Char;
            else if(c=='#'&&start){
                if(directives){size_t k=i+1;while(k<text.size()&&(text[k]==' '||text[k]=='\t'))++k;if(!text.compare(k,2,"if"))directives->push_back({i,0});else if(!text.compare(k,2,"el"))directives->push_back({i,1});else if(!text.compare(k,5,"endif"))directives->push_back({i,2});}
                bool block=false;while(i<code.size()&&(code[i]!='\n'||block)){if(code[i]=='\\'&&i+1<code.size()){code[i++]=' ';if(i<code.size()&&code[i]=='\r'){code[i++]=' ';}if(i<code.size()&&code[i]=='\n')++i;else if(i<code.size())code[i++]=' ';continue;}if(!block&&code[i]=='/'&&i+1<code.size()&&code[i+1]=='*')block=true;else if(block&&code[i]=='*'&&i+1<code.size()&&code[i+1]=='/')block=false;if(code[i]!='\n')code[i]=' ';++i;}start=true;continue;}
            start=false;if(mode!=Plain)code[i]=' ';continue;}
        if(c=='\n'){if(mode!=Block){mode=Plain;start=true;}continue;}if(mode==Block&&c=='*'&&n=='/'){code[i]=code[i+1]=' ';++i;mode=Plain;continue;}
        if((mode==String||mode==Char)&&c=='\\'){code[i]=' ';if(n!='\n'&&i+1<code.size())code[++i]=' ';continue;}bool closes=(mode==String&&c=='"')||(mode==Char&&c=='\'');code[i]=' ';if(closes)mode=Plain;}
    return code;
}
SilOutline sil_outline(const std::string& text){
    enum class Kind {Open,Class,Function,Skip,Member};struct Scope {Kind kind;size_t item=0;SilFunction function;};struct State {std::vector<Scope> stack;size_t begin=0;};
    std::vector<SilDirective> directives;const auto code=sil_code_only(text,&directives);SilOutline result;State state;std::vector<State> saved;size_t next=0;
    auto blank=[&](size_t from,size_t to){return skip_space(code,from,to)==to;};size_t guard=0;
    if(!directives.empty()&&directives.front().kind==0&&directives.back().kind==2&&blank(0,directives.front().at)&&blank(directives.back().at,code.size())){int depth=0;guard=1;for(size_t i=0;i+1<directives.size();++i){depth+=directives[i].kind==0?1:directives[i].kind==2?-1:0;if(depth<1||(depth==1&&directives[i].kind==1))guard=0;}}
    auto classes=[&]{std::string name;for(const auto& scope:state.stack)if(scope.kind==Kind::Class)name+=(name.empty()?"":"::")+result.classes[scope.item].name;return name;};
    static const std::regex class_head(R"((?:^|[\s:>;])(class|struct|union)\s+(?:[A-Za-z_]\w*\s+)*?([A-Za-z_]\w*)\s*(?:final\s*)?(?::(?!:)[^;]*)?\s*$)"),transparent(R"(^\s*(?:(?:inline\s+)?namespace\b[\w:\s]*|extern\s*)$)"),open_label(R"(public\s*:(?!:))");
    for(size_t i=0;i<=code.size();++i){
        while(next<directives.size()&&directives[next].at<=i){auto kind=directives[next++].kind;if(kind==0)saved.push_back(state);else if(!saved.empty()){if(kind==1){auto again=saved.back();again.begin=std::max(again.begin,directives[next-1].at);state=std::move(again);}else saved.pop_back();}}
        if(i==code.size())break;char c=code[i];const bool inside=!state.stack.empty()&&(state.stack.back().kind==Kind::Function||state.stack.back().kind==Kind::Skip||state.stack.back().kind==Kind::Member);
        if(inside){if(c=='{')state.stack.push_back({Kind::Skip,0,{}});else if(c=='}'){auto scope=state.stack.back();state.stack.pop_back();const bool outer=state.stack.empty()||state.stack.back().kind==Kind::Open||state.stack.back().kind==Kind::Class;
                if(scope.kind==Kind::Function){scope.function.end=i+1;result.functions.push_back(scope.function);}if(outer&&scope.kind!=Kind::Member)state.begin=i+1;}continue;}
        if(c==';'){SilFunction f;if(read_function(code,state.begin,i,true,classes(),f)){f.end=i+1;f.begin=with_comment(text,code,f.head);result.declarations.push_back(f);}state.begin=i+1;continue;}
        if(c=='}'){if(!state.stack.empty()){if(state.stack.back().kind==Kind::Class)result.classes[state.stack.back().item].close=i;state.stack.pop_back();}state.begin=i+1;continue;}
        if(c==':'&&!state.stack.empty()&&state.stack.back().kind==Kind::Class&&i>=6){auto& item=result.classes[state.stack.back().item];auto from=state.begin;if(item.members==SilClass::npos&&collapsed(code.substr(from,i-from))=="public")item.members=i+1;auto word_before=collapsed(code.substr(from,i-from));if(word_before=="public"||word_before=="private"||word_before=="protected")state.begin=i+1;continue;}
        if(c!='{')continue;auto head=collapsed(code.substr(state.begin,i-state.begin));std::smatch match;SilFunction f;
        if(std::regex_match(head,transparent)){state.stack.push_back({Kind::Open,i,{}});state.begin=i+1;continue;}
        if(read_function(code,state.begin,i,false,classes(),f)){
            auto tail=code.substr(f.close+1,i-f.close-1);auto at=tail.find_last_not_of(" \t\r\n");const auto first=tail.find_first_not_of(" \t\r\n");
            if(first!=std::string::npos&&tail.find(':')!=std::string::npos&&tail[at]!=')'&&tail[at]!='}'&&word(tail[at])&&tail.find("->")==std::string::npos){state.stack.push_back({Kind::Member,0,{}});continue;}// name{value} in an initializer list
            if(tail.find('}')!=std::string::npos||first==std::string::npos||tail[first]!='='){f.begin=with_comment(text,code,f.head);f.conditional=saved.size()>guard;for(const auto& scope:state.stack)if(scope.kind==Kind::Open)f.block=scope.item;state.stack.push_back({Kind::Function,0,f});continue;}}
        if(std::regex_search(head,match,class_head)&&head.find('=')==std::string::npos&&head.find('(')==std::string::npos&&head.find("enum")==std::string::npos){result.classes.push_back({match[2].str(),i,code.size(),SilClass::npos,match[1].str()!="class"});state.stack.push_back({Kind::Class,result.classes.size()-1,{}});state.begin=i+1;continue;}
        state.stack.push_back({Kind::Skip,0,{}});
    }
    std::stable_sort(result.functions.begin(),result.functions.end(),[](const auto& a,const auto& b){return a.head<b.head;});return result;
}
SilPlace sil_declaration(const std::vector<SilFile>& files,const SilFunction& function){
    std::vector<SilPlace> named;size_t bodies=0;for(size_t i=0;i<files.size();++i){auto outline=sil_outline(files[i].text);for(const auto& f:outline.functions)bodies+=f.scope==function.scope&&f.name==function.name;for(const auto& d:outline.declarations)if(d.scope==function.scope&&d.name==function.name){if(d.types==function.types)return {i,d};named.push_back({i,d});}}
    return named.size()==1&&bodies<=1?named[0]:SilPlace{files.size(),{}};
}
bool sil_follow(const std::vector<SilFile>& files,const std::string& before_text,const SilFunction& before,const std::string& after_text,const SilFunction& after,SilEdit& edit){
    auto place=sil_declaration(files,before);if(place.file==files.size())return false;const auto& text=files[place.file].text;const auto code=sil_code_only(text),old_code=sil_code_only(before_text),new_code=sil_code_only(after_text);const auto& d=place.item;
    auto words=without_scope(code,text,d),old_words=without_scope(old_code,before_text,before),new_words=without_scope(new_code,after_text,after);
    if(plain_type(old_words)!=plain_type(new_words)){std::string result;auto type=plain_type(new_words);for(std::sregex_iterator it(words.begin(),words.end(),specifiers()),end;it!=end;++it)result+=it->str()+" ";words=result+type+(type.empty()||!word(type.back())?"":" ");}
    auto list=[](const std::string& source,const std::string& clean,const SilFunction& f){std::vector<std::string> result;for(const auto& range:arguments(clean,f.open,f.close)){auto value=source.substr(range.begin,default_at(clean,range)-range.begin);while(!value.empty()&&space(value.back()))value.pop_back();result.push_back(value.substr(skip_space(value,0,value.size())));}return result;};
    auto parameters=text.substr(d.open,d.close+1-d.open);auto changed=list(after_text,new_code,after);
    if(list(before_text,old_code,before)!=changed){auto old=arguments(code,d.open,d.close);parameters="(";for(size_t i=0;i<changed.size();++i){parameters+=(i?", ":"")+changed[i];if(i<old.size())if(auto at=default_at(code,old[i]);at<old[i].end){auto value=text.substr(at,old[i].end-at);while(!value.empty()&&space(value.back()))value.pop_back();parameters+=" "+value;}}parameters+=")";}
    auto tail=text.substr(d.close+1,d.end-d.close-1);auto constant=[](const std::string& types){return types.size()>=5&&types.compare(types.size()-5,5,"const")==0&&(types.size()==5||types[types.size()-6]==' ');};
    if(constant(before.types)!=constant(after.types))tail=constant(after.types)?" const"+tail:std::regex_replace(tail,std::regex(R"(^\s*const\b)"),"");
    edit={place.file,d.head,d.end,words+after.name+parameters+tail};return edit.text!=text.substr(d.head,d.end-d.head);
}
std::vector<SilEdit> sil_remove(const std::vector<SilFile>& files,size_t file,const SilFunction& function){
    const auto& text=files[file].text;std::vector<SilEdit> edits={{file,function.begin,line_end(text,function.end),{}}};auto place=sil_declaration(files,function);
    if(place.file<files.size())edits.push_back({place.file,place.item.begin,line_end(files[place.file].text,place.item.end),{}});
    std::sort(edits.begin(),edits.end(),[](const SilEdit& a,const SilEdit& b){return a.file!=b.file?a.file>b.file:a.begin>b.begin;});return edits;
}
std::vector<SilEdit> sil_insert(const std::vector<SilFile>& files,const std::string& scope,const std::string& name){
    std::vector<SilOutline> outlines;for(const auto& file:files)outlines.push_back(sil_outline(file.text));auto source=[&](size_t i){const auto& n=files[i].name;auto dot=n.rfind('.');auto suffix=dot==std::string::npos?"":n.substr(dot+1);return suffix=="cpp"||suffix=="cc"||suffix=="cxx"||suffix=="ino";};
    size_t body=files.size(),most=0;for(size_t i=0;i<files.size();++i)if(source(i)){size_t count=1;for(const auto& f:outlines[i].functions)count+=f.scope==scope;if(count>most){most=count;body=i;}}
    auto ending=[](const std::string& text){return text.empty()||text.back()=='\n'?std::string("\n"):std::string("\n\n");};
    const auto leaf=scope.rfind("::")==std::string::npos?scope:scope.substr(scope.rfind("::")+2);
    if(!scope.empty())for(size_t i=0;i<files.size();++i)for(const auto& item:outlines[i].classes)if(item.name==leaf&&item.close<files[i].text.size()){
        const auto& text=files[i].text;const bool inner=body==files.size();auto next=item.members==SilClass::npos?item.open+1:item.members;auto first=skip_space(text,next,item.close),start=first;while(start>next&&(text[start-1]==' '||text[start-1]=='\t'))--start;const auto indent=first<item.close&&text[start-1]=='\n'&&start<first?text.substr(start,first-start):std::string("    ");std::string line=indent+"void "+name+"()"+(inner?" {\n\n"+indent+"}\n":";\n");size_t at=item.members;
        if(at==SilClass::npos){at=item.close;while(at&&text[at-1]!='\n'&&space(text[at-1]))--at;if(!item.is_struct)line="public:\n"+line;if(at&&text[at-1]!='\n')line="\n"+line;}else{auto after=line_end(text,at);if(after>at&&text[after-1]=='\n')at=after;else line="\n"+line;}
        SilEdit declaration{i,at,at,line};if(inner)return {declaration};return {{body,files[body].text.size(),files[body].text.size(),ending(files[body].text)+"void "+scope+"::"+name+"() {\n\n}\n"},declaration};}
    if(body==files.size())body=0;const auto& text=files.at(body).text;return {{body,text.size(),text.size(),ending(text)+(source(body)?"":"inline ")+"void "+(scope.empty()?"":scope+"::")+name+"() {\n\n}\n"}};
}
std::vector<std::string> sil_includes(const std::string& text){
    static const std::regex line(R"(^[ \t]*#[ \t]*include[ \t]*[<"]([^">]+)[">])");std::vector<std::string> result;std::smatch match;
    for(size_t begin=0;begin<text.size();){auto end=std::min(text.find('\n',begin),text.size());if(text.find('#',begin)<end){const auto row=text.substr(begin,end-begin);if(std::regex_search(row,match,line))result.push_back(match[1]);}begin=end+1;}return result;
}
std::set<std::pair<size_t,size_t>> sil_repeated(const std::vector<SilFile>& files,const std::vector<SilOutline>& outlines){
    struct Place {size_t file;const SilFunction* f;bool own;};std::map<std::string,std::vector<Place>> named;std::set<std::pair<size_t,size_t>> result;
    for(size_t i=0;i<files.size();++i)for(const auto& f:outlines.at(i).functions){
        const auto head=files[i].text.substr(f.head,f.open-f.head);auto has=[&](const char* word){return head.find(word)!=std::string::npos;};if(f.conditional||has("template")||std::none_of(f.name.begin(),f.name.end(),[](char c){return std::islower(static_cast<unsigned char>(c));}))continue;// The last: macros.
        auto& places=named[f.scope+"::"+f.name+"("+f.types+")"];const bool own=f.block||has("static")||has("inline")||has("constexpr");
        for(const auto& other:places)if(other.file==i?other.f->block==f.block:!own&&!other.own){result.insert({i,f.begin});result.insert({other.file,other.f->begin});}
        places.push_back({i,&f,own});}
    return result;
}
size_t sil_uses(const std::vector<std::string>& texts,const std::string& name){
    size_t count=0;for(const auto& text:texts){auto code=sil_code_only(text);for(size_t at=code.find(name);at!=std::string::npos;at=code.find(name,at+1)){if(at&&word(code[at-1])&&word(name[0]))continue;auto end=at+name.size();if(word(name.back())&&end<code.size()&&word(code[end]))continue;auto next=skip_space(code,end,code.size());count+=next<code.size()&&code[next]=='(';}}return count;
}
void sil_apply(std::vector<SilFile>& files,const SilEdit& edit){files.at(edit.file).text.replace(edit.begin,edit.end-edit.begin,edit.text);}
}
