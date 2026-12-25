#include "Simulation/sil.hpp"
#include "Simulation/fin_sets.hpp"
#include "Simulation/sil_codes.hpp"
#include "Simulation/sil_source.hpp"
#include "Native/data/sil/board/protocol.hpp"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSharedMemory>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <QUuid>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace polaris::desktop {
namespace {
constexpr double same_time=1e-10;
using Stop=std::shared_ptr<std::atomic<bool>>;
void cancelled(const Stop& stop){if(stop->load())throw Cancelled();}
[[noreturn]] void fail(const Json& code,const char* key,const std::string& text,Json detail=Json::object()){detail["code"]=code.at("id");detail["name"]=code.at("name");detail["key"]=key;throw SilError("SIL "+code.at("name").get<std::string>()+": "+text,std::move(detail));}

QString safe_relative(QString name){
    name.replace('\\','/');if(name.isEmpty()||name.size()>1024||name.startsWith('/'))throw std::runtime_error("Invalid SIL output filename");
    static const QRegularExpression invalid(R"([<>:"|?*\x00-\x1f])"),device("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\.|$)",QRegularExpression::CaseInsensitiveOption);
    for(const auto& part:name.split('/'))if(part.isEmpty()||part=="."||part==".."||part.endsWith('.')||part.endsWith(' ')||invalid.match(part).hasMatch()||device.match(part).hasMatch())throw std::runtime_error("Invalid SIL output filename: "+name.toStdString());return name;
}

// ---- Preparation: one executable per program text, libraries, board and runtime version. ----
struct File {std::string name,text;};
struct Package {std::string name;std::vector<File> files;};// A library: the names of its files are those used in #include.
// The virtual board every program is linked with.
std::vector<File> board_files(const std::string& constants){
    std::vector<File> files={{"polaris_board.h",constants}};QDir folder(path_string(resource_directory()/"sil"/"board"));
    for(const auto& name:folder.entryList(QDir::Files,QDir::Name)){QFile file(folder.filePath(name));if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("SIL runtime resource missing");files.push_back({name.toStdString(),file.readAll().toStdString()});}return files;
}
std::vector<File> files_of(const Json& item){std::vector<File> result;for(const auto& file:item.at("files"))result.push_back({file.at("name").get<std::string>(),file.at("text").get<std::string>()});return result;}
// The libraries the program includes, directly or through another library.
std::vector<Package> used_libraries(const Json& code,const Json& libraries,const std::vector<File>& board){
    std::vector<Package> all,result;for(const auto& library:libraries)all.push_back({library.at("name").get<std::string>(),files_of(library)});
    auto has=[](const std::vector<File>& files,const std::string& name){return std::any_of(files.begin(),files.end(),[&](const File& file){return file.name==name;});};
    std::set<size_t> used;std::vector<std::string> waiting={"Arduino.h"};// A sketch does not name it.
    auto scan=[&](const std::vector<File>& files){for(const auto& file:files)for(auto& name:sil_includes(file.text))if(!has(files,name))waiting.push_back(std::move(name));};scan(files_of(code));
    while(!waiting.empty()){auto name=std::move(waiting.back());waiting.pop_back();if(has(board,name))continue;for(size_t i=0;i<all.size();++i)if(has(all[i].files,name)){if(used.insert(i).second)scan(all[i].files);break;}}
    const auto conflicts=sil_library_conflicts(libraries,Json::array({code}));for(size_t i:used)if(auto found=conflicts.find(libraries[i].at("id").get<std::string>());found!=conflicts.end())fail(code,"#LOC_SIL_Error_LibraryTwice","library is not unique: "+found->second.value,{{"category","library"},{"value",found->second.value}});
    for(size_t i:used)result.push_back(std::move(all[i]));return result;
}
bool source_file(const QString& name){return QStringList{"ino","cpp","cc","cxx","c"}.contains(QFileInfo(name).suffix().toLower());}
// Constants a board package defines for its pins: A0, D4, SDA, LED_BUILTIN...
std::string board_constants(const Json& board){
    std::map<std::string,int> names;names["LED_BUILTIN"]=board.value("led",255);static const QRegularExpression constant("^[AD][0-9]+$");
    static const std::map<std::string,std::vector<const char*>> roles={{"I2C0 SDA",{"SDA","PIN_WIRE0_SDA"}},{"I2C0 SCL",{"SCL","PIN_WIRE0_SCL"}},{"I2C1 SDA",{"SDA1","PIN_WIRE1_SDA"}},{"I2C1 SCL",{"SCL1","PIN_WIRE1_SCL"}},{"SPI0 MISO",{"MISO","PIN_SPI0_MISO"}},{"SPI0 MOSI",{"MOSI","PIN_SPI0_MOSI"}},{"SPI0 SCK",{"SCK","PIN_SPI0_SCK"}},{"SPI0 CS",{"SS","PIN_SPI0_SS"}}};
    for(const char* side:{"left","right"})for(const auto& pin:board.value(side,Json::array())){if(!pin.value("number",Json()).is_number())continue;int number=pin.at("number").get<int>();
        auto add=[&](const std::string& name){if(constant.match(QString::fromStdString(name)).hasMatch())names.emplace(name,number);};add(pin.value("label",std::string{}));
        for(const auto& function:pin.value("functions",Json::array())){auto name=function.get<std::string>();add(name);if(auto found=roles.find(name);found!=roles.end())for(const char* constant_name:found->second)names.emplace(constant_name,number);}}
    std::string text="#pragma once\n";for(const auto& [name,number]:names)text+="constexpr int "+name+"="+std::to_string(number)+";\n";return text;
}
std::string preparation_key(const Json& code,const std::vector<File>& board,const std::vector<Package>& libraries){
    QCryptographicHash hash(QCryptographicHash::Sha256);auto add=[&](const std::string& text){hash.addData(QByteArray::number(qulonglong(text.size()))+":");hash.addData(QByteArrayView(text.data(),qsizetype(text.size())));};add(code.at("files").dump());add("build 12");
    for(const auto& file:board){add(file.name);add(file.text);}for(const auto& library:libraries){add(library.name);for(const auto& file:library.files){add(file.name);add(file.text);}}return hash.result().toHex().toStdString();
}
// First line of the project in a workspace: one made by another way of building starts over.
const std::string workspace_version="# build 12\n";
QString preparation_root(){return user_directory()+"/sil";}
// On PATH, named in shared/sil/cmake.txt, of the build tree, or where the CMake and Visual Studio installers put it.
QString find_cmake(){
    auto found=QStandardPaths::findExecutable("cmake");if(!found.isEmpty())return found;
    QStringList places;if(QFile named(preparation_root()+"/cmake.txt");named.open(QIODevice::ReadOnly))places<<QString::fromUtf8(named.readAll()).trimmed();places<<QString::fromUtf8(development_cmake);
    for(const char* name:{"ProgramFiles","ProgramFiles(x86)"}){const auto root=QDir::fromNativeSeparators(qEnvironmentVariable(name));if(root.isEmpty())continue;places<<root+"/CMake/bin/cmake.exe";
        for(const auto& year:QDir(root+"/Microsoft Visual Studio").entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name|QDir::Reversed))for(const auto& edition:QDir(year.filePath()).entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot))places<<edition.filePath()+"/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe";}
    for(const auto& place:places)if(!place.isEmpty()&&QFileInfo(place).isFile())return place;return {};
}
// Programs are prepared in parallel: mkpath fails when another one creates the same parent at that moment.
bool make_folder(const QString& path){for(int attempt=0;attempt<10;++attempt)if(QDir().mkpath(path))return true;return false;}
std::string executable_hash(const QString& path){QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};QCryptographicHash hash(QCryptographicHash::Sha256);if(!hash.addData(&file))return {};return hash.result().toHex().toStdString();}
bool valid_preparation(const std::string& key,const QString& executable){try{QFile file(QFileInfo(executable).absolutePath()+"/ready.json");if(!file.open(QIODevice::ReadOnly))return false;auto manifest=Json::parse(file.readAll().toStdString());auto digest=executable_hash(executable);return !digest.empty()&&manifest.at("id")==key&&manifest.at("sha256")==digest;}catch(const std::exception&){return false;}}
QString tool_text(const QByteArray& bytes){QStringDecoder utf8(QStringDecoder::Utf8,QStringConverter::Flag::Stateless);QString text=utf8(bytes);return utf8.hasError()?QString::fromLocal8Bit(bytes):text;}
// Returns whether the tool succeeded; its text is appended to `log`.
bool run_tool(const QString& executable,const QStringList& args,const QString& directory,const Stop& stop,QString& log){
    QProcess process;process.setProcessChannelMode(QProcess::MergedChannels);process.setWorkingDirectory(directory);process.start(executable,args);
    if(!process.waitForStarted(5000))throw std::runtime_error("SIL compiler tool could not start: "+executable.toStdString());
#ifdef _WIN32
    // Holds the tool and the compilers it starts, so that all of them stop at once.
    struct Job {HANDLE value=CreateJobObjectW(nullptr,nullptr);~Job(){if(value)CloseHandle(value);}} job;
    if(HANDLE started=OpenProcess(PROCESS_SET_QUOTA|PROCESS_TERMINATE,FALSE,DWORD(process.processId()))){if(job.value)AssignProcessToJobObject(job.value,started);CloseHandle(started);}
    auto stop_tool=[&]{if(job.value)TerminateJobObject(job.value,1);process.kill();process.waitForFinished(1000);};
#else
    auto stop_tool=[&]{process.kill();process.waitForFinished(1000);};
#endif
    QElapsedTimer timer;timer.start();QByteArray output;
    while(!process.waitForFinished(50)){output+=process.readAll();if(stop->load()||timer.elapsed()>180000||output.size()>4*1024*1024){stop_tool();cancelled(stop);throw std::runtime_error("SIL compilation exceeded its time or output limit");}}
    output+=process.readAll();cancelled(stop);log+=tool_text(output);return process.exitStatus()==QProcess::NormalExit&&process.exitCode()==0;
}
// Arduino declares every function of a sketch before its first one, so functions may be used above their definition.
std::string sketch_text(const std::string& name,const std::string& text){
    auto code=sil_code_only(text);
    static const QRegularExpression definition(R"(^\s*((?:[A-Za-z_][\w:<>,]*[\s*&]+)+)([A-Za-z_]\w*)\s*(\([^(){}=;]*\))\s*$)"),keyword(R"(\b(?:struct|class|enum|union|namespace|template|typedef|using|operator|return|else|new)\b)");
    std::string prototypes;size_t first=std::string::npos,begin=0;int depth=0;
    for(size_t i=0;i<code.size();++i){char c=code[i];
        if(c=='{'){if(!depth++){auto match=definition.match(QString::fromStdString(code.substr(begin,i-begin)));if(match.hasMatch()&&!keyword.match(match.captured(1)).hasMatch()){if(first==std::string::npos){first=begin;while(first<i&&std::isspace(static_cast<unsigned char>(code[first])))++first;}prototypes+=match.captured(0).simplified().toStdString()+"; ";}}}
        else if(c=='}'){if(depth&&!--depth)begin=i+1;}else if(c==';'&&!depth)begin=i+1;}
    auto quoted="\""+name+"\"";if(first==std::string::npos)return "#include \"Arduino.h\"\n#line 1 "+quoted+"\n"+text;
    while(first&&text[first-1]!='\n')--first;auto line=std::to_string(1+std::count(text.begin(),text.begin()+ptrdiff_t(first),'\n'));
    return "#include \"Arduino.h\"\n#line 1 "+quoted+"\n"+text.substr(0,first)+"#line "+line+" "+quoted+"\n"+prototypes+"\n#line "+line+" "+quoted+"\n"+text.substr(first);
}
// The compiler of the board, when its Arduino package or SDK is installed. Its messages are the ones seen on the real board.
QString board_compiler(){
    auto found=QStandardPaths::findExecutable("arm-none-eabi-g++");if(!found.isEmpty())return found;
    auto search=[&](const QString& root,const QStringList& levels){QStringList folders{root};for(const auto& level:levels){QStringList next;for(const auto& folder:folders)for(const auto& name:QDir(folder).entryList({level},QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name|QDir::Reversed))next<<folder+"/"+name;folders=next;}for(const auto& folder:folders)if(auto path=QStandardPaths::findExecutable("arm-none-eabi-g++",{folder});!path.isEmpty())return path;return QString{};};
    if(found=search(QDir::homePath()+"/.pico-sdk/toolchain",{"*","bin"});!found.isEmpty())return found;
    return search(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)+"/Arduino15/packages",{"*","tools","*","*","bin"});
}
[[noreturn]] void compile_error(const Json& code,const QString& directory,const QStringList& includes,const QStringList& units,const QString& log,const Stop& stop){
    QString text;auto compiler=board_compiler();QStringList args={"-mcpu=cortex-m0plus","-mthumb","-fsyntax-only","-DPOLARIS_SIL=1","-DARDUINO=10819"};for(const auto& folder:includes)args<<"-I"+folder;
    if(!compiler.isEmpty())for(const auto& unit:units){const bool c=unit.endsWith(".c",Qt::CaseInsensitive);run_tool(compiler,args+QStringList{"-x",c?"c":"c++",c?"-std=gnu17":"-std=gnu++17",unit},directory,stop,text);}
    if(text.trimmed().isEmpty()){QStringList lines;static const QRegularExpression project(R"(\s*\[[^\]]*\.vcxproj\]\s*$)"),problem(R"(\b(?:error|note)\b)");auto prefix=QDir::toNativeSeparators(directory)+"\\";for(auto line:log.split('\n')){line=line.trimmed().remove(project);line.replace(prefix,"",Qt::CaseInsensitive);if(problem.match(line).hasMatch()&&!lines.contains(line))lines<<line;}text=lines.isEmpty()?log.right(16000):lines.join('\n');}
    static const QRegularExpression own(R"((^|[\s(])program[\\/])",QRegularExpression::MultilineOption);text.replace("\r\n","\n");text.replace(own,"\\1");
    static const QRegularExpression missing(R"(([\w+./-]+\.h(?:pp)?): No such file)"),missing_native(R"(C1083:[^'"]*['"]([^'"]+)['"])");auto header=missing.match(text);if(!header.hasMatch())header=missing_native.match(log);
    if(header.hasMatch())fail(code,"#LOC_SIL_Error_Library","library is not available: "+header.captured(1).toStdString(),{{"category","library"},{"value",header.captured(1).toStdString()}});
    fail(code,"#LOC_SIL_Error_Compile","compilation failed\n"+text.right(16000).toStdString(),{{"category","compile"},{"compiler",text.toStdString()}});
}
QString prepare(const Json& code,const std::vector<Package>& libraries,const std::vector<File>& runtime,const Stop& stop){
    auto key=preparation_key(code,runtime,libraries);auto root=preparation_root();auto target=root+"/prepared/"+QString::fromStdString(key)+"/flight_program.exe";
    if(!make_folder(root+"/prepared"))throw std::runtime_error("Cannot create the SIL workspace");
    QLockFile lock(root+"/prepared/"+QString::fromStdString(key)+".lock");while(!lock.tryLock(100))cancelled(stop);if(valid_preparation(key,target)){QFile used(QFileInfo(target).absolutePath()+"/ready.json");if(used.open(QIODevice::ReadWrite))used.setFileTime(QDateTime::currentDateTime(),QFileDevice::FileModificationTime);return target;}
    // Each program keeps its workspace, so a changed source compiles alone.
    auto directory=root+"/build/"+QCryptographicHash::hash(QByteArray::fromStdString(code.at("id").get<std::string>()),QCryptographicHash::Md5).toHex();if(!make_folder(directory))throw std::runtime_error("Cannot reserve the SIL build workspace");
    QLockFile workspace(directory+".lock");while(!workspace.tryLock(100))cancelled(stop);
    QStringList sources,units,includes={"program"};std::set<QString> names;std::map<QString,std::string> files;bool c=false;
    auto put=[&](const QString& folder,const std::string& name,const std::string& text){
        static const QRegularExpression reserved("[;$#()\\[\\]]");QString path;try{path=safe_relative(QString::fromStdString(name));}catch(const std::exception&){}
        if(path.isEmpty()||path.contains(reserved)||!names.insert((folder+"/"+path).toCaseFolded()).second)fail(code,"#LOC_SIL_Error_Source","invalid or repeated source name: "+name);
        path=folder+"/"+path;files[path]=text;return path;};
    // Program: each source is a unit of its own whose messages name the file of the user.
    for(const auto& file:files_of(code)){auto name=QString::fromStdString(file.name);if(!source_file(name)){auto folder=QFileInfo(put("program",file.name,file.text)).path();if(!includes.contains(folder))includes<<folder;continue;}
        if(name.contains('"')||!names.insert("program/"+name.toCaseFolded()).second)fail(code,"#LOC_SIL_Error_Source","invalid or repeated source name: "+file.name);
        auto place=QFileInfo(name).path();units<<put("program",(place=="."?std::string{}:place.toStdString()+"/")+"polaris_unit"+std::to_string(units.size())+".cpp",name.endsWith(".ino",Qt::CaseInsensitive)?sketch_text(file.name,file.text):"#line 1 \""+file.name+"\"\n"+file.text);if(auto folder=QFileInfo(units.back()).path();!includes.contains(folder))includes<<folder;}
    if(units.isEmpty())fail(code,"#LOC_SIL_Error_Source","no source file");
    // A source beside the headers of its folder finds them as on the board.
    for(const auto& file:runtime){auto path=put("board",file.name,file.text);if(source_file(path))sources<<path;}includes<<"board";
    for(const auto& library:libraries){auto folder=QString::fromStdString(sil_library_folder(library.name));while(includes.contains(folder,Qt::CaseInsensitive)||folder.compare("build",Qt::CaseInsensitive)==0)folder+="_";includes<<folder;
        for(const auto& file:library.files){auto path=put(folder,file.name,file.text);if(source_file(path)&&!path.endsWith(".ino",Qt::CaseInsensitive)){sources<<path;c|=path.endsWith(".c",Qt::CaseInsensitive);}}}
    auto quoted=[](const QStringList& list){QStringList result;for(const auto& name:list)result<<"\""+name+"\"";return result.join(' ').toStdString();};
    files["CMakeLists.txt"]=workspace_version+"cmake_minimum_required(VERSION 3.27)\nset(CMAKE_SUPPRESS_REGENERATION ON)\nproject(PolarisFlightProgram LANGUAGES "+std::string(c?"C CXX":"CXX")+")\nadd_executable(flight_program "+quoted(sources+units)+")\ntarget_include_directories(flight_program PRIVATE "+quoted(includes)+")\ntarget_compile_definitions(flight_program PRIVATE POLARIS_SIL=1 ARDUINO=10819)\ntarget_compile_features(flight_program PRIVATE cxx_std_17)\nif(MSVC)\n target_compile_options(flight_program PRIVATE /utf-8 /O2 /fp:strict /EHsc /MT /MP)\n target_compile_definitions(flight_program PRIVATE _CRT_SECURE_NO_WARNINGS)\n# Without a console each flight starts its program in half the time.\n target_link_options(flight_program PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)\nelse()\n target_compile_options(flight_program PRIVATE -O2 -fno-fast-math)\nendif()\n";
    QString cmake=find_cmake(),log;if(cmake.isEmpty())throw std::runtime_error("CMake and a C++ compiler are required to run SIL");
    auto configured=[&]{QFile file(directory+"/ready");return file.open(QIODevice::ReadOnly)?file.readAll().toStdString():std::string{};};// A workspace copied or moved from another folder keeps the paths of that folder in its CMake cache: it starts over.
    const auto place=QDir(directory).absolutePath().toCaseFolded().toStdString();auto placed=[&]{QFile file(directory+"/build/place.txt");return file.open(QIODevice::ReadOnly)&&file.readAll().toStdString()==place;};
    bool fresh=configured().rfind(workspace_version,0)!=0||!placed();auto built=[&]{
        if(fresh&&(!QDir(directory).removeRecursively()||!QDir().mkpath(directory)))throw std::runtime_error("Cannot write the SIL build workspace");
        QDir top(directory);bool headers=false;for(QDirIterator it(directory,QDir::Files,QDirIterator::Subdirectories);it.hasNext();){auto name=top.relativeFilePath(it.next());if(name!="ready"&&!name.startsWith("build/")&&!files.count(name)){headers|=!source_file(name);top.remove(name);}}
        // MSBuild does not track headers below the local application data: a changed one makes every source new.
        for(const auto& [name,text]:files)if(name!="CMakeLists.txt"&&!source_file(name)){QFile file(top.filePath(name));headers|=!file.open(QIODevice::ReadOnly)||file.readAll().toStdString()!=text;}
        if(headers)for(const auto& [name,text]:files)if(source_file(name))if(QFile file(top.filePath(name));file.open(QIODevice::ReadWrite)&&!file.setFileTime(QDateTime::currentDateTime(),QFileDevice::FileModificationTime))throw std::runtime_error("Cannot write the SIL build workspace");
        for(const auto& [name,text]:files){if(!top.mkpath(QFileInfo(name).path()))throw std::runtime_error("Cannot write the SIL build workspace");write_bytes(file_path(directory+"/"+name),text,FileMode::Replace);}// An unchanged file keeps its time.
        log.clear();const auto& project=files.at("CMakeLists.txt");if(configured()!=project){QFile::remove(directory+"/ready");if(!run_tool(cmake,{"-S",".","-B","build"},directory,stop,log)){if(fresh)throw std::runtime_error("SIL compiler could not be configured:\n"+log.right(8000).toStdString());return false;}write_bytes(file_path(directory+"/build/place.txt"),place);write_bytes(file_path(directory+"/ready"),project);}
        return run_tool(cmake,{"--build","build","--config","Release"},directory,stop,log);};
    // A failure without a message of the compiler or linker starts over in an empty workspace.
    static const QRegularExpression reported(R"(\b(?:error C|LNK)\d+)");bool complete=built();if(!complete&&!fresh&&!reported.match(log).hasMatch()){fresh=true;complete=built();}
    if(!complete){QStringList checked=units;for(const auto& path:sources)if(!path.startsWith("board/"))checked<<path;compile_error(code,directory,includes,checked,log,stop);}
    auto executable=directory+"/build/Release/flight_program.exe";if(!QFileInfo::exists(executable))throw std::runtime_error("SIL build did not produce a flight program");
    cancelled(stop);if(!make_folder(QFileInfo(target).absolutePath()))throw std::runtime_error("Cannot save the prepared SIL program");
    if(QFile::exists(target)&&!QFile::remove(target))throw std::runtime_error("Cannot replace the prepared SIL program");if(!QFile::copy(executable,target))throw std::runtime_error("Cannot save the prepared SIL program");
    write_bytes(file_path(QFileInfo(target).absolutePath()+"/ready.json"),Json{{"id",key},{"sha256",executable_hash(target)}}.dump(),FileMode::Replace);return target;
}

// Removes compiled programs and workspaces not used for 30 days, and folders a stopped calculation left behind.
void remove_unused(){
    const auto now=QDateTime::currentDateTime();const QDir root(preparation_root());
    for(const char* kind:{"prepared","build"})for(const auto& item:QDir(root.filePath(kind)).entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot)){const auto path=item.filePath();QFileInfo used(path+(QString(kind)=="build"?"/ready":"/ready.json"));if((used.exists()?used:item).lastModified().daysTo(now)<30)continue;QLockFile lock(path+".lock");if(lock.tryLock(0))QDir(path).removeRecursively();}
    for(const auto& item:root.entryInfoList({"session-*","build-*"},QDir::Dirs|QDir::NoDotAndDotDot))if(item.lastModified().daysTo(now)>=2)QDir(item.filePath()).removeRecursively();
}

QString output_path(const QString& root,const QString& relative){auto base=QDir(root).absolutePath();auto path=QDir::cleanPath(base+"/"+safe_relative(relative));if(!path.startsWith(base+"/",Qt::CaseInsensitive))throw std::runtime_error("SIL output path escaped its directory");if(!QDir().mkpath(QFileInfo(path).absolutePath()))throw std::runtime_error("Cannot create SIL output directory");return path;}

// ---- Wiring of one Arduino program ----
struct Wiring {std::string text;std::vector<double> delays;};
int uart_port(const std::string& bus){return QString::fromStdString(bus).mid(4).toInt()+1;}
Wiring board_wiring(const Json& code,const Json& board,const Json& sensors){
    Wiring wiring;std::ostringstream out;out.imbue(std::locale::classic());out.precision(17);auto group=[&](double delay){auto& all=wiring.delays;auto found=std::find(all.begin(),all.end(),delay);if(found==all.end()){all.push_back(delay);return all.size()-1;}return size_t(found-all.begin());};
    for(int bus:{0,1}){auto n=std::to_string(bus);auto pins=[&](const std::string& name,const std::string& target,std::initializer_list<const char*> roles){out<<"default "<<target;for(auto role:roles)out<<" "<<sil_default_pin(board,name+n+" "+role);out<<"\n";};pins("I2C","i2c"+n,{"SDA","SCL"});pins("SPI","spi"+n,{"MISO","MOSI","SCK","CS"});pins("UART","uart"+std::to_string(bus+1),{"TX","RX"});}
    static const std::map<std::string,int> quantities={{"accel_x",0},{"accel_y",1},{"accel_z",2},{"gyro_x",3},{"gyro_y",4},{"gyro_z",5},{"pressure",6},{"temperature",7}};static const std::map<std::string,std::pair<int,bool>> types={{"int8",{1,true}},{"uint8",{1,false}},{"int16",{2,true}},{"uint16",{2,false}},{"int24",{3,true}},{"uint24",{3,false}},{"int32",{4,true}},{"uint32",{4,false}}};
    for(const auto& part:code.at("parts")){
        const auto& pins=part.at("pins");if(sil_signal(part)){out<<"part "<<part.at("type").get<std::string>()<<" 0 "<<pins.at("PIN").get<int>()<<" -1 -1 -1 "<<(part.value("level",std::string("HIGH"))=="HIGH"?1:0)<<" 0 1 0 0\n";continue;}
        static const Json plain=Json::object();const bool card=sil_card(part);const auto& sensor=card?plain:*sil_find(sensors,part.at("type").get<std::string>());auto roles=sil_part_pins(part,sensors);auto bus=part.at("bus").get<std::string>();const bool uart=bus.rfind("UART",0)==0;double noise[2]={};
        if(uart)for(const auto& row:sensor.at("outputs")){auto quantity=row.value("quantity",std::string{});if(quantity=="position"||quantity=="velocity")noise[quantity=="velocity"]=row.value("noise",0.)*sil_unit_scale(row.value("unit",std::string("m")));}
        out<<"part "<<(card?"sd":uart?"uart":roles.size()==2?"i2c":"spi")<<" "<<(uart?uart_port(bus):bus.back()-'0');for(size_t i=0;i<4;++i)out<<" "<<(i<roles.size()?pins.at(roles[i].role).get<int>():-1);
        out<<" "<<(uart?sensor.value("baud",9600):part.value("address",0))<<" "<<group(sensor.value("delay_ms",0.)*.001)<<" "<<sensor.value("rate_hz",uart?1.:0.)<<" "<<noise[0]<<" "<<noise[1]<<"\n";
        if(uart)out<<"receiver "<<sil_gives(sensor,"position")<<" "<<sil_gives(sensor,"velocity")<<"\n";
        if(sil_oriented(part,sensors)){out<<"mount";for(double value:sil_mount(part))out<<" "<<value;out<<"\n";}
        if(auto time=part.value("failure_s",Json());time.is_number()&&!part.value("failure",std::string{}).empty())out<<"failure "<<std::llround(std::max(0.,time.get<double>()+code.at("power").at("on_s").get<double>())*1e6)<<" "<<(!card&&part.value("failure",std::string{})=="frozen"?"frozen":"silent")<<"\n";
        for(const auto& range:sensor.value("ranges",Json::array())){out<<"range "<<quantities.at(range.at("value").get<std::string>()+"_x")<<" "<<range.at("register").get<int>()<<" "<<range.at("bit").get<int>()<<" "<<range.at("bits").get<int>()<<" "<<range.at("steps").size();for(const auto& step:range.at("steps"))out<<" "<<step[0].get<int>()<<" "<<step[1].get<double>();out<<"\n";}
        for(const auto& row:sensor.value("outputs",Json::array())){auto quantity=quantities.find(row.value("quantity",std::string{}));const bool calibrated=row.value("type",std::string{})=="bme280";auto type=types.find(calibrated?"int16":row.value("type",std::string("int16")));if(calibrated)out<<"bme280\n";if(quantity==quantities.end()||type==types.end())continue;double unit=sil_unit_scale(row.value("unit",std::string{})),scale=sil_range(sensor,quantity->first)?unit:row.value("scale",1.)*unit;bool reg=!calibrated&&row.value("register",Json()).is_number()&&scale!=0;out<<"value "<<quantity->second<<" "<<(reg?row.at("register").get<int>():-1)<<" "<<type->second.first<<" "<<type->second.second<<" "<<(row.value("order",std::string("little"))=="big")<<" "<<(reg?scale:1.)<<" "<<row.value("noise",0.)*unit<<"\n";}
        for(const auto& row:sensor.value("identity",Json::array()))out<<"identity "<<row.at("register").get<int>()<<" "<<row.at("value").get<int>()<<"\n";
    }
    if(board.value("servo_pulse_at_end",false))out<<"pulse_at_end\n";
    if(wiring.delays.empty())wiring.delays.push_back(0);
    for(const auto& row:code.at("outputs")){const bool servo=sil_servo(row);if(sil_surface(sil_target(row.at("target").get<std::string>()))){out<<"output surface "<<row.at("pin").get<int>()<<" 0\n";continue;}out<<"output "<<(servo?"servo ":"digital ")<<row.at("pin").get<int>()<<" "<<(servo?row.at("angle").get<double>():row.value("level",std::string("HIGH"))=="HIGH")<<"\n";}
    wiring.text=out.str();return wiring;
}

// ---- One program running on its own microcontroller during one flight ----
Data data(const Json& j){if(j.is_null())return {};if(j.is_boolean())return j.get<bool>();if(j.is_number())return j.get<double>();if(j.is_string())return j.get<std::string>();if(j.is_array()){Data::Array a;for(const auto& x:j)a.push_back(data(x));return a;}Data::Object o;for(auto it=j.begin();it!=j.end();++it)o[it.key()]=data(it.value());return o;}
Vec3 vec(const EvaluationSample& s,const char* id){auto n=definition(id).offset;return {s.at(n),s.at(n+1),s.at(n+2)};}
struct Reading {Vec3 accel{},gyro{},llh{},velocity{};Quat q={0,0,0,1};double pressure=101325,temperature=15;};
// Times both bodies share: commands reach the other body only through the wiring that separation cuts.
// Programs sample the same motion at the same ticks: `motion` keeps the readings of the query in use.
struct Flight {
    struct Entry {uint64_t query=0;bool payload=false;double time=0;Reading reading;};
    double liftoff=0,separation=INFINITY,geoid=0;long long epoch=0;uint64_t seed=0,query=0;std::vector<Entry> motion;
    Entry* entry(double time){return motion.empty()?nullptr:&motion[size_t(std::llround(time*1000))%motion.size()];}
};
struct Program {Json code,libraries;QString executable;Wiring wiring;std::string folder;};

struct Handle {HANDLE value=nullptr;Handle()=default;~Handle(){if(value)CloseHandle(value);}Handle(const Handle&)=delete;Handle& operator=(const Handle&)=delete;};
// The board runtime receives the motion for many ticks at once and answers its own sensors.
class Device {
    std::shared_ptr<const Program> program_;std::shared_ptr<Flight> flight_;Stop stop_;std::string label_;
    QProcess process_;QSharedMemory motion_;QByteArray buffered_;Handle asked_,answered_,running_;uint32_t seen_=0;bool started_=false,finished_=false,payload_=false;
    static constexpr double step_=.001;static constexpr uint32_t batch_=256;double power_on_=0;uint64_t tick_=0;size_t rejected_=0;
    Reading pad_,last_;
    struct Output {int target;double delay;};std::vector<Output> outputs_;std::vector<SilSurface> surfaces_;double servo_[polaris_sil::surface_count];uint32_t channels_=0;std::map<int,QStringDecoder> decoders_;
    Reading reading(const RunConfig::SensorQuery& query,double time){
        if(time<0)return pad_;time=std::min(time,horizon);auto* shared=flight_->entry(time);if(shared&&shared->query==flight_->query&&shared->payload==payload_&&shared->time==time)return last_=shared->reading;auto row=query(time);if(row.status!=Valid)throw NumericalError("SIL sensor query failed at "+std::to_string(time)+": "+row.error);
        auto r=last_;auto llh=vec(row.sample,"position_llh");auto n=POLARIS_QUANTITY("quaternion").offset;Quat q={row.sample.at(n),row.sample.at(n+1),row.sample.at(n+2),row.sample.at(n+3)};
        const bool oriented=std::isfinite(q[0])&&std::isfinite(q[1])&&std::isfinite(q[2])&&std::isfinite(q[3]);if(oriented)r.q=q;
        auto body=ned_to_body(r.q),earth=ecef_to_ned(llh),rotation=eci_to_ecef(time);r.accel=mul(body,mul(earth,mul(rotation,vec(row.sample,"specific_acceleration_eci"))));
        auto omega=vec(row.sample,"angular_velocity_body");if(std::isfinite(omega[0]))r.gyro=sub(omega,mul(body,mul(earth,Vec3{0,0,earth_rotation})));else r.gyro={0,0,0};
        r.llh=llh;r.velocity=mul(earth,velocity_eci_to_ecef(vec(row.sample,"velocity_eci"),rotation,vec(row.sample,"position_eci")));
        r.pressure=row.sample.at(StaticPressure);if(!std::isfinite(r.pressure)||r.pressure<=0)throw NumericalError("SIL pressure is invalid");
        double temperature=row.sample.at(POLARIS_QUANTITY("temperature").offset);if(std::isfinite(temperature))r.temperature=temperature-273.15;
        if(shared&&oriented&&std::isfinite(temperature))*shared={flight_->query,payload_,time,r};return last_=r;
    }
    std::string stopped_text(){return tool_text(process_.readAllStandardError()).trimmed().toStdString();}
    QByteArray read(size_t size,bool finishing=false){
        QElapsedTimer timer;timer.start();while(size_t(buffered_.size())<size){if(!finishing)cancelled(stop_);buffered_+=process_.readAllStandardOutput();if(size_t(buffered_.size())>=size)break;
            if(process_.state()==QProcess::NotRunning){auto text=stopped_text();fail(program_->code,"#LOC_SIL_Error_Stopped","program stopped: "+text,{{"value",text}});}
            if(timer.elapsed()>(finishing?500:10000))fail(program_->code,"#LOC_SIL_Error_Timeout","program does not respond");process_.waitForReadyRead(10);}
        auto bytes=buffered_.left(qsizetype(size));buffered_.remove(0,qsizetype(size));return bytes;
    }
    template<class T>T read_packet(bool finishing=false){T value;auto bytes=read(sizeof(T),finishing);std::memcpy(&value,bytes.constData(),sizeof(T));return value;}
    void send(const QByteArray& bytes){if(process_.write(bytes)!=bytes.size())fail(program_->code,"#LOC_SIL_Error_Stopped","program input is closed");}
    polaris_sil::Link& link(){return *static_cast<polaris_sil::Link*>(motion_.data());}
    size_t stride()const{return sizeof(polaris_sil::BoardFrame)+program_->wiring.delays.size()*sizeof(polaris_sil::Motion);}
    char* frames(uint32_t first=0){return static_cast<char*>(motion_.data())+polaris_sil::frames_offset+first*stride();}
    void launch(){
        process_.setProcessChannelMode(QProcess::SeparateChannels);motion_.setNativeKey(QSharedMemory::platformSafeKey("polaris-sil-"+QUuid::createUuid().toString(QUuid::Id128)));const auto name=motion_.nativeKey();
        auto event=[&](const char* end){return CreateEventW(nullptr,FALSE,FALSE,reinterpret_cast<const wchar_t*>((name+end).utf16()));};asked_.value=event("-request");answered_.value=event("-response");
        if(!asked_.value||!answered_.value||!motion_.create(qsizetype(polaris_sil::frames_offset+2*batch_*stride())))throw std::runtime_error("Cannot start the SIL flight program");
        new(&link()) polaris_sil::Link;process_.start(program_->executable,{name,QString::number(GetCurrentProcessId())});if(!process_.waitForStarted(5000))throw std::runtime_error("Cannot start the SIL flight program");
        running_.value=OpenProcess(SYNCHRONIZE,FALSE,DWORD(process_.processId()));if(!running_.value)throw std::runtime_error("Cannot start the SIL flight program");started_=true;}
    void request(const polaris_sil::BoardInput& input){link().input=input;polaris_sil::publish(link().request,[&]{SetEvent(asked_.value);});}
    polaris_sil::BoardOutput response(){
        const HANDLE waits[]={answered_.value,running_.value};QElapsedTimer timer;timer.start();
        const bool answered=polaris_sil::receive(link().response,seen_,polaris_sil::looking_turns(link().input.count),[]{YieldProcessor();},[&]{
            auto state=WaitForMultipleObjects(2,waits,FALSE,20);cancelled(stop_);if(state==WAIT_OBJECT_0+1)return false;if(timer.elapsed()>10000)fail(program_->code,"#LOC_SIL_Error_Timeout","program does not respond");return true;});
        if(!answered){process_.waitForFinished(1000);auto text=stopped_text();fail(program_->code,"#LOC_SIL_Error_Stopped","program stopped: "+text,{{"value",text}});}
        auto output=link().output;if(output.marker!=polaris_sil::board_magic||output.log_size>16*1024*1024)throw NumericalError("Invalid SIL program response");return output;
    }
    QByteArray text(const polaris_sil::BoardOutput& output){return !output.log_size?QByteArray{}:output.log_size<=sizeof(polaris_sil::Link::log)?QByteArray(link().log,qsizetype(output.log_size)):read(output.log_size);}
    void signal(size_t row,double time){
        const auto& output=outputs_[row];const bool own=payload_==(output.target==SilIgnition||output.target==SilPayloadParachute);if(std::isfinite(commands[output.target])||(!own&&time>flight_->separation+same_time))return;
        double command=time+output.delay;if(output.target==SilIgnition&&payload_&&std::isfinite(flight_->separation)&&command<flight_->separation-same_time){++rejected_;return;}commands[output.target]=command;
    }
    // Runs `count` ticks of the frames. Returns how many the program took.
    void give(uint32_t count,uint32_t first=0){polaris_sil::BoardInput input;input.count=count;input.first=first;input.groups=uint16_t(program_->wiring.delays.size());request(input);}
    uint32_t exchange(uint32_t count,double start){give(count);return accept(start);}
    // Stores the motion of the ticks from `tick` up to `until`, one batch at most, and returns their number.
    uint32_t prepare(const RunConfig::SensorQuery& query,uint64_t tick,double until,uint32_t first){
        const double start=power_on_+double(tick)*step_;uint32_t count=0;auto* at=frames(first);
        for(double time=start;count<batch_&&time<=until+same_time;time=start+double(++count)*step_){polaris_sil::BoardFrame frame;frame.time_us=(tick+count)*1000;frame.lifted=time>=flight_->liftoff;frame.separated=time>=flight_->separation;at=store(at,frame);for(double delay:program_->wiring.delays)at=store(at,reading(query,time-delay));}
        return count;
    }
    uint32_t accept(double start){
        auto output=response();auto log=text(output);for(qsizetype at=0;at+qsizetype(sizeof(polaris_sil::LogEntry))<=log.size();){polaris_sil::LogEntry entry;std::memcpy(&entry,log.constData()+at,sizeof(entry));at+=sizeof(entry);if(at+qsizetype(entry.size)>log.size())throw NumericalError("Invalid SIL program response");auto decoder=decoders_.try_emplace(entry.port,QStringDecoder::Utf8).first;QString decoded=decoder->second(QByteArrayView(log.constData()+at,entry.size));at+=entry.size;retain(entry.port,decoded.toStdString());}
        tick_+=output.consumed;uint32_t raised=output.channels&~channels_;channels_=output.channels;double time=start+double(output.consumed?output.consumed-1:0)*step_;for(size_t row=0;row<outputs_.size();++row)if(raised>>row&1)signal(row,time);
        for(size_t i=0;i<surfaces_.size();++i)if(!std::isnan(output.servo[i])&&!(servo_[i]==output.servo[i])){servo_[i]=output.servo[i];if(time>flight_->separation-same_time&&payload_!=surfaces_[i].payload)continue;moved=true;if(move)move(surfaces_[i],time,servo_[i]);}return output.consumed;
    }
    template<class T>static char* store(char* at,const T& value){std::memcpy(at,&value,sizeof(T));return at+sizeof(T);}
    static char* store(char* at,const Reading& r){polaris_sil::Motion m;std::copy_n(r.accel.begin(),3,m.acceleration);std::copy_n(r.gyro.begin(),3,m.angular_velocity);m.pressure_pa=r.pressure;m.temperature_c=r.temperature;std::copy_n(r.llh.begin(),3,m.llh);std::copy_n(r.velocity.begin(),3,m.velocity_ned);return store(at,m);}
public:
    // Serial text in order; kept for the monitor and the result files, or until the flight ends without an error.
    struct Line {int port;std::string text;};std::deque<Line> lines;size_t line_bytes=0;bool truncated=false;
    QString artifacts,artifact_error;QStringList files;const bool keep;
    std::function<void(const SilSurface&,double time,double servo_deg)> move;// Set while the program runs along with the integration.
    bool moved=false;double last_tick=-INFINITY;
    double horizon=INFINITY;// End of the motion the solver has calculated; a tick there may round past it.
    double commands[SilEventCount]={INFINITY,INFINITY,INFINITY,INFINITY,INFINITY},applied[SilEventCount]={INFINITY,INFINITY,INFINITY,INFINITY,INFINITY};
    Device(std::shared_ptr<const Program> program,std::shared_ptr<Flight> flight,Stop stop,std::string label,bool keep_log,QString artifact_root):program_(std::move(program)),flight_(std::move(flight)),stop_(std::move(stop)),label_(std::move(label)),artifacts(std::move(artifact_root)),keep(keep_log){
        const auto& code=program_->code;payload_=code.at("body")=="payload";const auto& power=code.at("power");power_on_=-power.value("on_s",0.);
        for(const auto& row:code.at("outputs"))outputs_.push_back({sil_target(row.at("target").get<std::string>()),row.value("delay_ms",0.)*.001});
        std::fill_n(servo_,polaris_sil::surface_count,NAN);for(const auto& row:code.at("outputs"))if(auto surface=sil_surface(row.at("target").get<std::string>());surface&&surfaces_.size()<size_t(polaris_sil::surface_count))surfaces_.push_back(*surface);
    }
    ~Device(){if(process_.state()!=QProcess::NotRunning){process_.kill();process_.waitForFinished(1000);}}
    bool payload()const{return payload_;}const Program& program()const{return *program_;}const std::string& label()const{return label_;}
    bool drives(int target)const{for(const auto& output:outputs_)if(output.target==target)return true;return false;}
    bool moves()const{return !surfaces_.empty();}
    bool moves_payload()const{return std::any_of(surfaces_.begin(),surfaces_.end(),[](const SilSurface& surface){return surface.payload;});}
    // The present servo angles again, for fins that start to follow the program here.
    void repeat(double time){if(move)for(size_t i=0;i<surfaces_.size();++i)if(!std::isnan(servo_[i])&&payload_==surfaces_[i].payload)move(surfaces_[i],time,servo_[i]);}
    bool may_command(int target)const{return drives(target)&&!std::isfinite(commands[target]);}
    double next()const{return power_on_+double(tick_)*step_;}
    void start(const RunConfig::SensorQuery& query){
        if(started_)return;last_=reading(query,0);pad_=last_;auto body=ned_to_body(pad_.q);auto llh=pad_.llh,position=llh_to_ecef(llh);
        auto acceleration=sub(cross(Vec3{0,0,earth_rotation},cross(Vec3{0,0,earth_rotation},position)),gravity(position));pad_.accel=mul(body,mul(ecef_to_ned(llh),acceleration));pad_.gyro={0,0,0};pad_.velocity={0,0,0};last_=pad_;launch();begin();
    }
    void begin(){
        auto id=QCryptographicHash::hash(QByteArray::fromStdString(program_->code.at("id").get<std::string>()),QCryptographicHash::Md5).left(8).toHex().toULongLong(nullptr,16);std::ostringstream head;head.imbue(std::locale::classic());head.precision(17);head<<"seed "<<(flight_->seed^id)<<"\nepoch "<<std::max(0ll,flight_->epoch+(long long)(std::floor(power_on_)))<<"\ngeoid "<<flight_->geoid<<"\n";
        auto text=QByteArray::fromStdString(head.str()+program_->wiring.text);polaris_sil::BoardInput input;input.operation=2;input.size=uint32_t(text.size());send(QByteArray(reinterpret_cast<const char*>(&input),sizeof(input))+text);process_.waitForBytesWritten(5000);accept(0);
    }
    // Runs the ticks up to and including `until`, stopping after a tick that gives a new command. While it runs along with the
    // integration (`move`) it also stops after a tick that moves a surface. Returns whether it stopped.
    bool run(const RunConfig::SensorQuery& query,double until){
        moved=false;auto before=std::count_if(std::begin(commands),std::end(commands),[](double t){return std::isfinite(t);});
        uint32_t ahead=0,first=0;// Ticks prepared while the program ran the ones before them; unused once it gives a command.
        while(next()<=until+same_time){
            cancelled(stop_);if(tick_>=20000000)throw NumericalError("calculation limit reached; check the time steps, inertia, thrust, aerodynamic coefficients and descent inputs");double start=next();const uint32_t count=ahead?ahead:prepare(query,tick_,until,first);
            give(count,first);const auto last=last_;ahead=0;first=batch_-first;
            if(count==batch_&&!move)try{ahead=prepare(query,tick_+count,until,first);}catch(const std::exception&){ahead=0;}
            const uint32_t taken=accept(start);if(taken<count||!ahead){last_=last;ahead=0;}last_tick=start+double(taken-1)*step_;
            if((moved&&move)||std::count_if(std::begin(commands),std::end(commands),[](double t){return std::isfinite(t);})!=before){last_=last;return true;}
        }
        return false;
    }
    void separated(){if(commands[SilIgnition]<flight_->separation-same_time){commands[SilIgnition]=INFINITY;++rejected_;}}
    void retain(int port,std::string text){
        constexpr size_t limit=8*1024*1024,recent=256*1024;if(text.empty())return;if(keep&&line_bytes+text.size()>limit){truncated=true;return;}line_bytes+=text.size();
        if(!lines.empty()&&lines.back().port==port&&lines.back().text.back()!='\n')lines.back().text+=text;else lines.push_back({port,std::move(text)});
        while(!keep&&line_bytes>recent&&lines.size()>1){line_bytes-=lines.front().text.size();lines.pop_front();}
    }
    void finish(bool failed){
        if(finished_)return;finished_=true;
        if(started_&&!artifacts.isEmpty()&&process_.state()==QProcess::Running)try{
            {polaris_sil::BoardInput input;input.operation=1;request(input);}auto archive=read_packet<polaris_sil::Archive>(true);if(archive.marker!=polaris_sil::archive_magic||archive.count>512)throw std::runtime_error("Invalid SIL file archive");size_t total=0;std::set<QString> names;
            for(uint32_t i=0;i<archive.count;++i){auto entry=read_packet<polaris_sil::FileEntry>(true);if(!entry.name_size||entry.name_size>1024||entry.size>16*1024*1024||(total+=size_t(entry.size))>64*1024*1024)throw std::runtime_error("Invalid SIL file size");auto raw=read(entry.name_size,true);auto decoded=QString::fromUtf8(raw);if(decoded.toUtf8()!=raw)throw std::runtime_error("Invalid UTF-8 SIL output filename");auto name=safe_relative(decoded);if(!names.insert(name.toCaseFolded()).second||name.compare("serial_log.txt",Qt::CaseInsensitive)==0)throw std::runtime_error("Invalid or reserved SIL output filename");QByteArray content;content.reserve(qsizetype(entry.size));while(uint64_t(content.size())<entry.size)content+=read(size_t(std::min<uint64_t>(1024*1024,entry.size-uint64_t(content.size()))),true);write_bytes(file_path(output_path(artifacts,name)),std::string_view(content.constData(),size_t(content.size())));files<<name;}
        }catch(const std::exception& error){artifact_error=QString::fromUtf8(error.what());}
        if(process_.state()!=QProcess::NotRunning){if(running_.value){polaris_sil::BoardInput input;input.operation=4;request(input);}process_.closeWriteChannel();if(!process_.waitForFinished(500)){process_.kill();process_.waitForFinished(1000);}}
        if(!keep&&!failed)lines.clear();
    }
    QStringList write_files(const QString& directory)const{
        if(artifacts.isEmpty())return {};if(!artifact_error.isEmpty())throw std::runtime_error(artifact_error.toStdString());QStringList result;
        for(const auto& name:files){QFile file(artifacts+"/"+name);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot read SIL program file");auto bytes=file.readAll();write_bytes(file_path(output_path(directory,name)),std::string_view(bytes.constData(),size_t(bytes.size())));result<<name;}
        std::map<int,std::string> logs;for(const auto& line:lines)logs[line.port]+=line.text;for(const auto& [port,text]:logs){auto name=port?QString("serial%1_log.txt").arg(port):QString("serial_log.txt");write_bytes(file_path(output_path(directory,name)),text);result<<name;}return result;
    }
    Json report()const{
        auto time=[](double t){return std::isfinite(t)?Json(t):Json(nullptr);};Json events=Json::object();for(const auto& output:outputs_)if(!sil_surface(output.target))events[sil_target_ids()[size_t(output.target)]]={{"command_time_s",time(commands[output.target])},{"applied_time_s",time(applied[output.target])}};
        Json result={{"code",program_->code.at("id")},{"name",program_->code.at("name")},{"body",program_->code.at("body")},{"control_ticks",tick_},{"power_on_time_s",power_on_},{"last_tick_time_s",tick_?Json(power_on_+double(tick_-1)*step_):Json(nullptr)},{"events",events},{"program_files",Json::array()}};
        for(const auto& file:files)result["program_files"].push_back(file.toStdString());if(rejected_)result["ignition_rejected_before_separation"]=rejected_;if(truncated)result["serial_log_truncated"]=true;if(!artifact_error.isEmpty())result["output_error"]=artifact_error.toStdString();return result;
    }
    // What the program does with its pins and buses during its first ten seconds on the pad.
    std::string connections(){
        launch();begin();Reading still;still.accel={0,0,9.80665};constexpr uint32_t ticks=10000;
        for(uint32_t done=0;done<ticks;){cancelled(stop_);const uint32_t count=std::min(batch_,ticks-done);auto* at=frames();for(uint32_t i=0;i<count;++i){polaris_sil::BoardFrame frame;frame.time_us=uint64_t(done+i)*1000;at=store(at,frame);for(size_t group=0;group<program_->wiring.delays.size();++group)at=store(at,still);}done+=exchange(count,0);}
        polaris_sil::BoardInput input;input.operation=3;request(input);auto result=text(response()).toStdString();finish(false);return result;
    }
};

// Stops a program whose pins or addresses differ from the wiring: the part it looks for is not where Polaris has it.
void check_wiring(const Program& program,const Json& board,const Json& sensors,const Stop& stop){
    const int led=board.value("led",-1);const auto& code=program.code;auto intact=std::make_shared<Program>(program);{std::istringstream wiring(program.wiring.text);intact->wiring.text.clear();for(std::string row;std::getline(wiring,row);)if(row.rfind("failure ",0)!=0)intact->wiring.text+=row+"\n";}
    Device device(intact,std::make_shared<Flight>(),stop,"check",false,{});std::istringstream lines(device.connections());std::string line;
    std::set<size_t> contact;std::vector<std::vector<int>> i2c,spi,sd,uart;std::set<int> read,servo,written,driven,acting;
    while(std::getline(lines,line)){std::istringstream in(line);std::string word;in>>word;std::vector<int> n;int value;while(in>>value)n.push_back(value);if(n.empty())continue;if(word=="contact")contact.insert(size_t(n[0]));else if(word=="i2c")i2c.push_back(n);else if(word=="spi")spi.push_back(n);else if(word=="sd")sd.push_back(n);else if(word=="uart")uart.push_back(n);else if(word=="read")read.insert(n[0]);else if(word=="servo")servo.insert(n[0]);else if(word=="write"){written.insert(n[0]);if(n[1])driven.insert(n[0]);}else if(word=="acting")acting.insert(n[0]);}
    auto mismatch=[&](const char* list,size_t index,const QString& value){fail(code,"#LOC_SIL_Error_Wiring",std::string(list)+" row "+std::to_string(index+1)+" does not match the program: "+value.toStdString(),{{"list",list},{"index",index},{"value",value.toStdString()}});};
    const auto& parts=code.at("parts");std::set<int> used;auto has=[&](size_t i,const std::vector<int>& n,std::initializer_list<const char*> roles,size_t from){const auto& pins=parts[i].at("pins");for(auto role:roles)if(pins.at(role)!=n[from++])return false;return true;};
    for(const auto& part:parts)for(const auto& pin:part.at("pins"))if(pin.is_number())used.insert(pin.get<int>());
    for(size_t i=0;i<parts.size();++i){
        if(contact.count(i))continue;const auto& part=parts[i];if(sil_signal(part)){for(int pin:read)if(!used.count(pin)){mismatch("parts",i,QString("PIN %1").arg(pin));}continue;}
        auto bus=QString::fromStdString(part.at("bus").get<std::string>());const int number=bus.back().digitValue();const bool card=sil_card(part);
        // An attempt answered by another row is that row's; scanning a whole bus asks for addresses no row has.
        auto taken=[&](const std::vector<int>& n){for(size_t other:contact)if(parts[other].value("bus",std::string{})=="I2C"+std::to_string(n[0])&&parts[other].value("address",0)==n[3])return true;return false;};
        if(bus.startsWith("I2C")){const std::vector<int>* best=nullptr;int score=0;size_t candidates=0;const auto addresses=sil_find(sensors,part.at("type").get<std::string>())->value("addresses",Json::array());
            for(const auto& n:i2c){if(taken(n)||!n[4])continue;bool address=part.at("address")==n[3],known=std::find(addresses.begin(),addresses.end(),n[3])!=addresses.end(),pins=n[0]==number&&has(i,n,{"SDA","SCL"},1);++candidates;int points=address?3:known&&pins?2:known?1:0;if(points>score){score=points;best=&n;}}
            if(best&&candidates<40)mismatch("parts",i,QString("I2C%1, SDA %2, SCL %3, 0x%4").arg((*best)[0]).arg((*best)[1]).arg((*best)[2]).arg((*best)[3],2,16,QChar('0')));}
        else if(card){if(!sd.empty()){const auto& n=sd.front();mismatch("parts",i,QString("SPI%1, CS %2, SCK %3, MISO %4, MOSI %5").arg(n[0]).arg(n[1]).arg(n[2]).arg(n[3]).arg(n[4]));}}
        else if(bus.startsWith("SPI")){if(!spi.empty()){const auto& n=spi.front();mismatch("parts",i,QString("SPI%1, MISO %2, MOSI %3, SCK %4").arg(n[0]).arg(n[1]).arg(n[2]).arg(n[3]));}}
        else if(!uart.empty()){const auto& n=uart.front();mismatch("parts",i,QString("Serial%1, TX %2, RX %3").arg(n[0]).arg(n[1]).arg(n[2]));}
    }
    const auto& outputs=code.at("outputs");std::set<int> listed;for(const auto& row:outputs)listed.insert(row.at("pin").get<int>());
    for(size_t i=0;i<outputs.size();++i){const auto& row=outputs[i];const int pin=row.at("pin").get<int>();const bool wants=sil_servo(row);
        if(wants?driven.count(pin):servo.count(pin))mismatch("outputs",i,QString("PIN %1, %2").arg(pin).arg(wants?"digitalWrite":"Servo"));
        if(!sil_surface(sil_target(row.at("target").get<std::string>()))&&acting.count(int(i))){auto value="PIN "+std::to_string(pin)+", "+(wants?QString::number(row.at("angle").get<double>()).toStdString()+" deg":row.value("level",std::string("HIGH")));fail(code,"#LOC_SIL_Error_Acting","outputs row "+std::to_string(i+1)+" already acts when setup() ends: "+value,{{"list","outputs"},{"index",i},{"value",value}});}
        if(servo.count(pin)||written.count(pin))continue;
        for(const auto* seen:{&servo,&written})for(int other:*seen)if(!listed.count(other)&&!used.count(other)&&other!=led)mismatch("outputs",i,QString("PIN %1").arg(other));}
}

// The programs of one body, seen by the solver as one controller.
class Group final:public RunConfig::Controller {
    const bool payload_;std::shared_ptr<Flight> flight_;std::vector<std::shared_ptr<Device>> devices_,wired_;// wired_: programs of the other body that command this one.
    int target(int output)const{return payload_?(output==1?SilPayloadParachute:output==4?SilIgnition:-1):output>=1&&output<=3?output-1:-1;}
    std::vector<int> targets(int output)const{std::vector<int> result;unsigned mask=output<0?unsigned(-output):output?1u<<(output-1):0u;for(int i=1;i<=4;++i)if((mask&(1u<<(i-1)))&&target(i)>=0)result.push_back(target(i));return result;}
    double first(const std::vector<int>& targets)const{double time=INFINITY;for(const auto* list:{&devices_,&wired_})for(const auto& device:*list)for(int t:targets)time=std::min(time,device->commands[t]);return time;}
    // A payload program stops counting as part of the vehicle at separation and goes on in the payload's group.
    double next(const Device& device)const{double time=device.next();return !payload_&&device.payload()&&time>flight_->separation-same_time?INFINITY:time;}
    // A program on the payload senses the motion there while the payload is still a part of the vehicle.
    RunConfig::SensorQuery view(const Device& device,const RunConfig::SensorQuery& query)const{if(payload_||!device.payload()||!payload_view)return query;return [this,&query](double t){auto row=query(t);return row.status==Valid?payload_view(std::move(row),t):row;};}
    bool following_=false;
public:
    // The servos of one fin set or gimbal (set empty): angle of surface i = (servo angle - neutral[i]) * ratio[i], within +-limit [deg].
    struct Surfaces {bool payload;std::string set;std::vector<std::string> names;std::vector<bool> driven;State neutral,ratio;double limit,rate;std::shared_ptr<SurfaceMotion> motion;};
    std::vector<Surfaces> surfaces;
    Group(bool payload,std::shared_ptr<Flight> flight,std::vector<std::shared_ptr<Device>> devices,std::vector<std::shared_ptr<Device>> wired):payload_(payload),flight_(std::move(flight)),devices_(std::move(devices)),wired_(std::move(wired)){}
    void start(const RunConfig::SensorQuery& query,double liftoff,double)override{++flight_->query;if(!payload_)flight_->liftoff=liftoff;else for(const auto* list:{&devices_,&wired_})for(const auto& device:*list)device->separated();for(const auto& device:devices_)device->start(view(*device,query));}
    double advance(const RunConfig::SensorQuery& query,double until,int output)override{
        auto wanted=targets(output);++flight_->query;
        for(;;){
            Device* device=nullptr;double time=INFINITY;for(const auto& candidate:devices_)if(next(*candidate)<time){device=candidate.get();time=next(*candidate);}double command=first(wanted);
            if(!device||time>until+same_time||time>=command-same_time)break;
            // Never run a program past a command that changes the motion it observes, including one another program may still give.
            double stop=std::min(until,command-2*same_time);for(const auto& other:devices_)if(other.get()!=device)for(int t:wanted)if(other->may_command(t))stop=std::min(stop,std::max(time,next(*other)));
            if(!payload_&&device->payload())stop=std::min(stop,flight_->separation-2*same_time);device->horizon=until;device->run(view(*device,query),stop);
        }
        double command=first(wanted);return command<=until+same_time?command:INFINITY;
    }
    bool moves_surfaces()const override{return std::any_of(devices_.begin(),devices_.end(),[&](const auto& device){return payload_?device->moves_payload():device->moves();});}
    double follow(const RunConfig::SensorQuery& query,double until,unsigned mask)override{
        auto wanted=mask?targets(-int(mask)):std::vector<int>{};++flight_->query;double tick=INFINITY;
        auto given=[&]{return std::count_if(wanted.begin(),wanted.end(),[&](int t){return std::isfinite(first({t}));});};const auto before=given();
        for(const auto& device:devices_)if(device->moves())device->move=[&](const SilSurface& surface,double time,double servo){
            const size_t i=size_t(surface.index);for(const auto& set:surfaces)if(set.payload==surface.payload&&set.set==surface.set)set.motion->command(i,time,std::clamp((servo-set.neutral[i])*set.ratio[i],-set.limit,set.limit)*(pi/180));};
        struct Release {std::vector<std::shared_ptr<Device>>& devices;~Release(){for(const auto& device:devices)device->move={};}} release{devices_};
        if(payload_&&!following_){following_=true;for(const auto& device:devices_)device->repeat(flight_->separation);}
        for(;;){
            Device* device=nullptr;double time=INFINITY;for(const auto& candidate:devices_)if(next(*candidate)<time){device=candidate.get();time=next(*candidate);}
            if(!device||time>until+same_time)return tick;
            // No program runs past a tick at which another one may still change the motion.
            double stop=until;for(const auto& other:devices_)if(other.get()!=device){bool may=other->moves();for(int t:wanted)may|=other->may_command(t);if(may)stop=std::min(stop,std::max(time,next(*other)));}
            if(!payload_&&device->payload())stop=std::min(stop,flight_->separation-2*same_time);device->horizon=until;
            if(device->run(view(*device,query),stop)&&(device->moved||given()!=before))return device->last_tick;
        }
    }
    double pending(int output)const override{int t=target(output);return t<0?INFINITY:first({t});}
    void separation_expected(double time)override{flight_->separation=time;}
    void applied(int output,double time)override{if(output==3)flight_->separation=time;int t=output==3?int(SilSeparation):target(output);if(t>=0)for(const auto* list:{&devices_,&wired_})for(const auto& device:*list)if(std::isfinite(device->commands[t])&&device->commands[t]<=time+.1)device->applied[t]=time;}
    void finish()override{for(const auto& device:devices_)device->finish(std::uncaught_exceptions()>0||std::current_exception()!=nullptr);}
    Data::Object result()const override{Json programs=Json::array();for(const auto& device:devices_)if(device->payload()==payload_)programs.push_back(device->report());return std::get<Data::Object>(data({{"programs",programs}}).value);}
};
}
struct SilProgram::Impl {
    std::unique_ptr<QTemporaryDir> directory;Stop stop;bool capture_output=true;std::vector<std::shared_ptr<const Program>> programs;SilUse use;long long epoch=0;uint64_t seed=0;std::vector<Group::Surfaces> servo;
    mutable std::mutex mutex;std::vector<std::shared_ptr<Device>> devices;std::map<std::string,std::vector<Group::Surfaces>> motions;// motions: of the flights whose files are written
};
SilProgram::SilProgram(const Json& state,std::shared_ptr<std::atomic<bool>> stop,bool capture_output):impl_(std::make_shared<Impl>()){
    auto& impl=*impl_;impl.stop=std::move(stop);impl.capture_output=capture_output;impl.use=sil_use(state);auto codes=sil_codes(state);auto boards=sil_boards(state),sensors=sil_sensors(state),libraries=sil_libraries(state);
    if(auto problems=sil_problems(state);!problems.empty()){auto detail=problems[0];detail["category"]="settings";auto text=QString::fromStdString(resource_json("en.json").at(detail.at("key").get<std::string>()).get<std::string>());text.replace("<<1>>",QString::fromStdString(detail.at("name").get<std::string>())).replace("<<2>>",QString::fromStdString(detail.at("value").get<std::string>()));throw SilError("SIL: "+text.toStdString(),std::move(detail));}
    std::set<QString> folders;std::vector<std::shared_ptr<Program>> programs;
    for(const auto& id:sil_active(state)){
        auto program=std::make_shared<Program>();program->code=*sil_find(*codes,id);
        // Result folder of the program: its name where the file system allows it.
        auto folder=QString::fromStdString(program->code.at("name").get<std::string>());folder.replace(QRegularExpression(R"([<>:"/\\|?*\x00-\x1f])"),"_");while(folder.endsWith('.')||folder.endsWith(' '))folder.chop(1);try{safe_relative(folder);}catch(const std::exception&){folder="program";}auto name=folder;for(int n=2;!folders.insert(name.toCaseFolded()).second;++n)name=folder+QString(" (%1)").arg(n);program->folder=name.toStdString();programs.push_back(std::move(program));
    }
    parallel_for(programs.size(),programs.size(),[&](size_t i){
        auto& program=programs[i];const auto& board=*sil_find(*boards,program->code.at("board").get<std::string>());
        auto runtime=board_files(board_constants(board));auto packages=used_libraries(program->code,*libraries,runtime);program->executable=prepare(program->code,packages,runtime,impl.stop);
        program->libraries=Json::array();for(const auto& library:packages){QCryptographicHash hash(QCryptographicHash::Sha256);for(const auto& file:library.files)hash.addData(QByteArray::fromStdString(file.name+"\n"+file.text));program->libraries.push_back({{"name",library.name},{"sha256",hash.result().toHex().toStdString()}});}
        program->wiring=board_wiring(program->code,board,*sensors);check_wiring(*program,board,*sensors,impl.stop);
    });
    impl.programs.assign(programs.begin(),programs.end());
    auto time=QDateTime::fromString(QString::fromStdString(state.value("launch.datetime",std::string{})),"yyyy/MM/dd HH:mm");impl.epoch=time.isValid()?time.toSecsSinceEpoch():0;
    if(state.value("uncertainty.fixed_seed_enabled",false))impl.seed=uint64_t(settings_schema().numeric_value("uncertainty.seed",state.at("uncertainty.seed")));
    for(bool payload:{false,true}){
        const std::string prefix=payload?"payload.control.tvc_":"control.tvc_",label=payload?"payload_":"";auto control=[&](const char* key){return settings_schema().numeric_value(prefix+key,state.at(prefix+key));};
        const bool* used=impl.use.targets+(payload?SilPayloadTvcX:SilTvcX);if(used[0]||used[1])impl.servo.push_back({payload,"",{label+"tvc_x",label+"tvc_y"},{used[0],used[1]},{control("servo_neutral_x"),control("servo_neutral_y")},{control("servo_ratio_x"),control("servo_ratio_y")},control("max_angle"),control("max_rate")*(pi/180),{}});
        const auto sets=fin_sets(state,payload);for(const auto& set:*sets){const auto id=set.at("id").get<std::string>();const int count=fin_count(set);std::vector<bool> driven;std::vector<std::string> names;
            for(int i=1;i<=count;++i){driven.push_back(impl.use.drives(payload,id,i));names.push_back(label+id+"_fin_"+std::to_string(i));}if(std::none_of(driven.begin(),driven.end(),[](bool on){return on;}))continue;
            impl.servo.push_back({payload,id,names,driven,State(size_t(count),fin_number(set,"servo_neutral")),State(size_t(count),fin_number(set,"servo_ratio")),fin_number(set,"max_angle"),fin_number(set,"max_rate")*(pi/180),{}});}
    }
    static std::once_flag cleaned;std::call_once(cleaned,remove_unused);impl.directory=std::make_unique<QTemporaryDir>(preparation_root()+"/session-XXXXXX");if(!impl.directory->isValid())throw std::runtime_error("Cannot reserve the SIL workspace");
}
void SilProgram::configure(RunConfig& config,const std::string& label,bool monitor){
    auto& impl=*impl_;auto flight=std::make_shared<Flight>();flight->epoch=impl.epoch;flight->seed=impl.seed^QCryptographicHash::hash(QByteArray::fromStdString(label),QCryptographicHash::Md5).left(8).toHex().toULongLong(nullptr,16);
    if(config.surface&&config.surface->height_datum&&config.launcher)flight->geoid=config.surface->height_datum->geoid->at(config.launcher->origin[0],config.launcher->origin[1]);
    std::vector<std::shared_ptr<Device>> all,vehicle,payload,vehicle_wired,payload_wired;
    for(const auto& program:impl.programs){auto root=impl.capture_output?impl.directory->path()+"/files-"+QUuid::createUuid().toString(QUuid::WithoutBraces):QString{};bool keep=monitor||impl.capture_output;auto device=std::make_shared<Device>(program,flight,impl.stop,label,keep,root);all.push_back(device);
        const bool to_vehicle=device->moves()||device->drives(SilMain)||device->drives(SilSecond)||device->drives(SilSeparation),to_payload=device->drives(SilIgnition)||device->drives(SilPayloadParachute);
        if(device->payload()){payload.push_back(device);if(to_vehicle)vehicle.push_back(device);}else{vehicle.push_back(device);if(to_payload)payload_wired.push_back(device);}}
    if(all.size()>1)flight->motion.resize(512);const auto& target=impl.use.targets;
    // One motion for every model that carries a set of fins or the gimbal: the vehicle on the rail, in flight and without the payload, and the payload.
    auto servo=impl.servo;for(auto& set:servo){set.motion=std::make_shared<SurfaceMotion>();set.motion->rate=set.rate;set.motion->commands.resize(set.driven.size());set.motion->start.resize(set.driven.size());set.motion->driven=set.driven;}
    auto motion=[&](bool of_payload,const std::string& id)->std::shared_ptr<SurfaceMotion>{for(const auto& set:servo)if(set.payload==of_payload&&set.set==id)return set.motion;return {};};
    auto drive=[&](std::vector<std::shared_ptr<const ControlFins>>& sets){for(auto& set:sets)if(auto found=motion(set->payload,set->set)){for(size_t i=0;i<set->fins.size();++i)found->start[i]=set->angle(i,0);auto moved=std::make_shared<ControlFins>(*set);moved->motion=std::move(found);set=std::move(moved);}};
    if(!servo.empty()){drive(config.flight->fins);drive(config.detached_flight->fins);drive(config.launcher->fins);if(config.payload_flight)drive(config.payload_flight->fins);if(config.tipoff_launcher&&config.tipoff_launcher->flight!=config.flight)config.tipoff_launcher->flight->fins=config.flight->fins;}
    if(auto found=motion(false,"");found&&config.flight->gimbal){for(size_t i:{0,1})found->start[i]=config.flight->gimbal->angles[i];auto moved=std::make_shared<Gimbal>(*config.flight->gimbal);moved->motion=found;config.flight->gimbal=config.detached_flight->gimbal=config.launcher->gimbal=moved;if(config.tipoff_launcher)config.tipoff_launcher->flight->gimbal=moved;}
    if(auto found=motion(true,"");found&&config.payload_flight&&config.payload_flight->gimbal){for(size_t i:{0,1})found->start[i]=config.payload_flight->gimbal->angles[i];auto moved=std::make_shared<Gimbal>(*config.payload_flight->gimbal);moved->motion=found;config.payload_flight->gimbal=moved;}
    auto group=[&](bool of_payload,std::vector<std::shared_ptr<Device>> devices,std::vector<std::shared_ptr<Device>> wired){auto result=std::make_shared<Group>(of_payload,flight,std::move(devices),std::move(wired));result->surfaces=servo;return result;};
    if(!vehicle.empty())config.controller=group(false,std::move(vehicle),{});
    if(config.parachute_deployment_mode!="off"){if(target[SilMain])config.parachute_deployment_mode="sil";if(config.second_parachute_enabled&&target[SilSecond])config.second_parachute_mode="sil";}
    if(config.payload_flight){if(!payload.empty()||!payload_wired.empty())config.payload_controller=group(true,std::move(payload),std::move(payload_wired));if(target[SilSeparation])config.payload_separation_mode="sil";config.payload_ignition_sil=target[SilIgnition];if(config.payload_parachute_enabled&&target[SilPayloadParachute])config.payload_parachute_mode="sil";}
    std::lock_guard<std::mutex> lock(impl.mutex);impl.devices.insert(impl.devices.end(),all.begin(),all.end());if(impl.capture_output&&!servo.empty())impl.motions[label]=servo;
}
QStringList SilProgram::writeArtifacts(const QString& directory,const std::string& target,const std::string& label)const{
    std::vector<std::shared_ptr<Device>> devices;{std::lock_guard<std::mutex> lock(impl_->mutex);for(const auto& device:impl_->devices)if(device->label()==label)devices.push_back(device);}
    QStringList files;for(const auto& device:devices){auto prefix=QString::fromStdString(target+"/"+device->program().folder);for(const auto& name:device->write_files(QFileInfo(output_path(directory,prefix+"/.entry")).absolutePath()))files<<prefix+"/"+name;}
    // The angles the programs gave, every 0.01 s of the time they ran.
    std::vector<Group::Surfaces> motions;{std::lock_guard<std::mutex> lock(impl_->mutex);if(auto found=impl_->motions.find(label);found!=impl_->motions.end())motions=found->second;}
    double end=-INFINITY;for(const auto& device:devices)if(device->moves())end=std::max(end,device->last_tick);
    if(!motions.empty()&&end>=0){std::string text="time[s]";for(const auto& set:motions)for(size_t i=0;i<set.driven.size();++i)if(set.driven[i])text+=","+csv_field(QString::fromStdString(set.names[i]+"[deg]")).toStdString();text+="\n";char number[32];
        for(size_t row=0;row<=size_t(end*100+1e-6);++row){const double time=double(row)*.01;std::snprintf(number,sizeof number,"%.2f",time);text+=number;for(const auto& set:motions)for(size_t i=0;i<set.driven.size();++i)if(set.driven[i]){std::snprintf(number,sizeof number,",%.6g",set.motion->at(i,time)*(180/pi));text+=number;}text+="\n";}
        auto name=QString::fromStdString(target+"/control_log.csv");write_bytes(file_path(output_path(directory,name)),csv_bytes(QString::fromStdString(text)).toStdString());files<<name;}
    return files;
}
Json SilProgram::report()const{
    std::lock_guard<std::mutex> lock(impl_->mutex);std::map<std::string,Json> flights;for(const auto& device:impl_->devices){auto& flight=flights[device->label()];if(flight.is_null())flight={{"label",device->label()},{"programs",Json::array()}};flight["programs"].push_back(device->report());}
    Json result={{"programs",Json::array()},{"flights",Json::array()}};for(auto& [label,flight]:flights)result["flights"].push_back(std::move(flight));
    for(const auto& program:impl_->programs){auto code=program->code;for(auto& file:code["files"]){file["sha256"]=QCryptographicHash::hash(QByteArray::fromStdString(file.at("text").get<std::string>()),QCryptographicHash::Sha256).toHex().toStdString();file.erase("text");}code["libraries"]=program->libraries;result["programs"].push_back(std::move(code));}return result;
}
Json SilProgram::monitor(const std::string& failed)const{
    std::lock_guard<std::mutex> lock(impl_->mutex);std::string label=failed;if(label.empty())for(const auto& device:impl_->devices)if(device->keep&&(label.empty()||device->label()<label))label=device->label();
    Json result=Json::array();for(const auto& device:impl_->devices)if(device->label()==label){Json lines=Json::array();for(const auto& line:device->lines)lines.push_back(Json::array({line.port,line.text}));result.push_back({{"code",device->program().code.at("id")},{"lines",std::move(lines)}});}return result;
}
}
