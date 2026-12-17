#include "GUI/sil_files.hpp"
#include "Simulation/sil_codes.hpp"
#include "Simulation/sil_source.hpp"
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QStringDecoder>
#include <set>

namespace polaris::desktop {
namespace {
constexpr qint64 source_limit=4*1024*1024;
const QStringList sources={"*.c","*.cpp","*.cc","*.cxx"},headers={"*.h","*.hpp","*.hh","*.inl","*.ipp","*.tpp"};
// Libraries often carry a name or a unit in an older encoding; their comments are not worth an error.
QString source_text(const QString& path,bool library=false){
    QFile file(path);if(!file.open(QIODevice::ReadOnly))throw std::runtime_error(file.errorString().toStdString());auto bytes=file.read(source_limit+1);if(bytes.size()>source_limit)throw std::invalid_argument("#LOC_SIL_Error_Size");if(file.error()!=QFileDevice::NoError)throw std::runtime_error(file.errorString().toStdString());
    QStringDecoder decoder(QStringDecoder::Utf8);QString result=decoder(bytes);if(decoder.hasError()&&library)result=QString::fromLatin1(bytes);else if(decoder.hasError())throw std::invalid_argument("#LOC_SIL_Error_Utf8");if(result.contains(QChar(0)))throw std::invalid_argument("#LOC_SIL_Error_Utf8");return result.replace("\r\n","\n");
}
void add(Json& files,const QDir& root,const QString& name,bool library=false){files.push_back({{"name",name.toStdString()},{"text",source_text(root.filePath(name),library).toStdString()}});qint64 size=0;for(const auto& file:files)size+=qint64(file.at("text").get_ref<const std::string&>().size());if(size>source_limit)throw std::invalid_argument("#LOC_SIL_Error_Size");}
QStringList below(const QDir& root,const QString& folder,const QStringList& patterns){QStringList result;if(!root.exists(folder))return result;QDirIterator it(root.filePath(folder),patterns,QDir::Files,QDirIterator::Subdirectories);while(it.hasNext())result<<root.relativeFilePath(it.next());result.sort();return result;}
bool example(const QString& name){static const QRegularExpression other(R"((?:^|/)(?:examples?|extras?|tests?|docs?)/)",QRegularExpression::CaseInsensitiveOption);return other.match(name).hasMatch();}
Json library(const QDir& folder){
    Json files=Json::array();const bool nested=folder.exists("src")&&!below(folder,"src",headers).isEmpty();QDir root=nested?QDir(folder.filePath("src")):folder;
    QStringList names=nested?below(root,".",headers+sources):root.entryList(headers+sources,QDir::Files,QDir::Name);if(!nested)names+=below(root,"utility",headers+sources);
    for(const auto& name:names)if(!example(name))add(files,root,QDir::cleanPath(name),true);
    auto title=folder.dirName();if(folder.exists("library.properties")){static const QRegularExpression line(R"(^\s*name\s*=\s*(\S.*?)\s*$)",QRegularExpression::MultilineOption);if(auto match=line.match(source_text(folder.filePath("library.properties"),true));match.hasMatch())title=match.captured(1);}
    auto imported=sil_function_hashes(files);return {{"name",title.toStdString()},{"files",std::move(files)},{"imported",std::move(imported)}};
}
}
QString sil_function_key(const std::string& file,const std::string& scope,const std::string& name,const std::string& types){return QString::fromStdString(file+" "+scope+"::"+name+"("+types+")");}
Json sil_library_errors(const Json& libraries,const QString& compiler){
    Json result=Json::array();static const QRegularExpression place(R"(^\s*([^/\\:(]+)[/\\]([^:(]+)[:(](\d+)(?:[:,](\d+))?\)?\s*:\s*(?:fatal )?error\b[^:]*:\s*(.*)$)");
    for(const auto& line:compiler.split('\n')){
        auto match=place.match(line);if(!match.hasMatch())continue;const auto name=match.captured(2).replace('\\','/');
        for(const auto& item:libraries)if(match.captured(1).compare(QString::fromStdString(app::sil_library_folder(item.at("name"))),Qt::CaseInsensitive)==0)for(const auto& file:item.at("files"))if(name.compare(QString::fromStdString(file.at("name")),Qt::CaseInsensitive)==0){
            const auto& source=file.at("text").get_ref<const std::string&>();size_t at=0;for(int n=match.captured(3).toInt();n>1&&at<source.size();--n)at=std::min(source.find('\n',at),source.size()-1)+1;
            Json error={{"library",item.at("id")},{"file",file.at("name")},{"key",""},{"hash",sil_text_hash(source)},{"message",match.captured(5).trimmed().toStdString()}};
            auto column=at+size_t(std::max(match.captured(4).toInt()-1,0));while(column<source.size()&&(source[column]==' '||source[column]=='\t'))++column;
            for(const auto& f:app::sil_outline(source).functions)if(column>=f.begin&&column<f.end){error["key"]=sil_function_key(file.at("name"),f.scope,f.name,f.types).toStdString();error["hash"]=sil_text_hash(source.substr(f.begin,f.end-f.begin));break;}
            result.push_back(std::move(error));}}
    return result;
}
Json sil_function_hashes(const Json& files){Json result=Json::object();for(const auto& file:files){const auto& text=file.at("text").get_ref<const std::string&>();for(const auto& f:app::sil_outline(text).functions)result[sil_function_key(file.at("name"),f.scope,f.name,f.types).toStdString()]=sil_text_hash(text.substr(f.begin,f.end-f.begin));}return result;}
std::string sil_text_hash(const std::string& text){return QCryptographicHash::hash(QByteArray::fromStdString(text),QCryptographicHash::Sha1).left(8).toHex().toStdString();}
Json sil_program_files(const QString& path){
    QDir folder=QFileInfo(path).absoluteDir();Json files=Json::array();QDir project=folder;for(int level=0;level<8&&!project.exists("platformio.ini");++level)if(!project.cdUp())break;
    if(project.exists("platformio.ini")&&project.relativeFilePath(QFileInfo(path).absoluteFilePath()).startsWith("src/")){
        auto first=project.relativeFilePath(QFileInfo(path).absoluteFilePath());add(files,project,first);QStringList names=below(project,"src",sources+headers+QStringList{"*.ino"})+below(project,"include",headers);for(const auto& name:below(project,"lib",sources+headers))if(!example(name.mid(4)))names<<name;
        for(const auto& name:names)if(name!=first)add(files,project,name);return files;}
    std::set<QString> read;QStringList waiting{QFileInfo(path).fileName()};static const QRegularExpression include(R"rx(^\s*#\s*include\s*"([^"]+)")rx",QRegularExpression::MultilineOption);
    while(!waiting.isEmpty()){
        auto name=waiting.takeFirst();if(!read.insert(name.toCaseFolded()).second)continue;add(files,folder,name);auto text=QString::fromStdString(files.back().at("text").get<std::string>());const auto base=QFileInfo(name).path();
        for(auto it=include.globalMatch(text);it.hasNext();){auto header=it.next().captured(1);for(const auto& place:{QDir::cleanPath(base+"/"+header),QDir::cleanPath(header)}){if(place.startsWith("..")||QDir::isAbsolutePath(place)||!folder.exists(place))continue;waiting<<place;for(const char* suffix:{"cpp","c"}){auto source=QDir::cleanPath(QFileInfo(place).path()+"/"+QFileInfo(place).completeBaseName()+"."+suffix);if(folder.exists(source))waiting<<source;}break;}}
    }
    return files;
}
Json sil_library_files(const QString& path){
    QDir folder(path);Json result=Json::array(),one=library(folder);if(!one.at("files").empty()){result.push_back(std::move(one));return result;}
    for(const auto& name:folder.entryList(QDir::Dirs|QDir::NoDotAndDotDot,QDir::Name))if(!name.startsWith('.')&&!example(name+"/"))if(auto item=library(QDir(folder.filePath(name)));!item.at("files").empty())result.push_back(std::move(item));return result;
}
}
