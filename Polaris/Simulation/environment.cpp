#include "Simulation/environment.hpp"
#include <QtEndian>
#include <QtCore/private/qzipreader_p.h>
#include <QFile>
#include <QDir>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QEventLoop>
#include <cmath>
#include <cstring>
#include <mutex>
#include <condition_variable>
#include <list>
#include <set>
#include <charconv>
#include <cctype>
#include <chrono>
#include <map>
#include <tuple>
namespace polaris::desktop {
QString path_string(const std::filesystem::path& path){return QString::fromUtf8(path.u8string().c_str());}
std::filesystem::path file_path(const QString& text){return std::filesystem::u8path(text.toUtf8().toStdString());}
namespace {
QByteArray read(const QString& file){QFile f(file);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error(("Cannot read "+file).toStdString());return f.readAll();}
std::shared_ptr<GeoidGrid> isg(QByteArray raw,const QString& model,const std::function<bool()>& cancelled){
    auto raw_stop=raw.indexOf("end_of_head");if(raw_stop<0||raw_stop>32768)throw std::invalid_argument("ISG header missing");QString text=QString::fromUtf8(raw.left(raw_stop));int stop=text.size();QMap<QString,QString> fields;
    for(const auto& line:text.left(stop).split('\n')){auto match=QRegularExpression("^\\s*([^:=]+?)\\s*[:=]\\s*(.*?)\\s*$").match(line);if(match.hasMatch())fields[match.captured(1).trimmed().toLower()]=match.captured(2).trimmed();}
    QMap<QString,QString> required={{"model name",model},{"data units","meters"},{"data format","grid"},{"data ordering","N-to-S, W-to-E"},{"coord type","geodetic"},{"coord units","dms"},{"isg format","2.0"}};
    for(auto it=required.begin();it!=required.end();++it)if(fields[it.key()]!=it.value())throw std::invalid_argument("Unsupported ISG metadata");
    auto angle=[&](const QString& key){auto nums=QRegularExpression("[-+]?\\d+(?:\\.\\d+)?").globalMatch(fields[key]);QList<double> v;while(nums.hasNext())v.push_back(nums.next().captured().toDouble());if(v.size()!=3||v[1]<0||v[1]>=60||v[2]<0||v[2]>=60)throw std::invalid_argument("Invalid ISG angle");return v[0]+v[1]/60+v[2]/3600;};
    bool okr,okc,okn;size_t rows=fields["nrows"].toULongLong(&okr),cols=fields["ncols"].toULongLong(&okc);double nodata=fields["nodata"].toDouble(&okn),north=angle("lat max"),south=angle("lat min"),west=angle("lon min"),east=angle("lon max"),dy=angle("delta lat"),dx=angle("delta lon");
    if(!okr||!okc||!okn||rows<2||cols<2||rows>100000||cols>100000||rows>50000000/cols||std::abs(north-south-(rows-1)*dy)>1e-9||std::abs(east-west-(cols-1)*dx)>1e-9)throw std::invalid_argument("Invalid ISG extent");
    auto newline=raw.indexOf('\n',raw_stop+11);if(newline<0)throw std::invalid_argument("Missing ISG data");State values;values.reserve(rows*cols);const char* at=raw.constData()+newline+1;const char* end=raw.constData()+raw.size();while(at<end){while(at<end&&std::isspace(static_cast<unsigned char>(*at)))++at;if(at==end)break;double v;auto result=std::from_chars(at,end,v);if(result.ec!=std::errc()||result.ptr==at||!std::isfinite(v)||(result.ptr<end&&!std::isspace(static_cast<unsigned char>(*result.ptr)))||values.size()>=rows*cols)throw std::invalid_argument("Invalid ISG value");values.push_back(v==nodata?std::numeric_limits<double>::quiet_NaN():v);at=result.ptr;if(values.size()%65536==0&&cancelled&&cancelled())throw Cancelled();}
    return std::make_shared<GeoidGrid>(north,west,dy,dx,rows,cols,std::move(values));
}
// A GSI tile is read from the cache or downloaded and cached. A tile the service reports as absent (HTTP 404, sea or outside the
// source's coverage) leaves a marker file <y>.none next to where the tile would be. While online the service is still asked every
// time; the marker only answers "no data" when no answer can be had (offline, timeout, server error), so a site that ran once online
// runs offline with the same result. Without a marker such a failure stays an error: a failure is never taken for sea.
State tile(const QString& root,const std::string& source,int zoom,int x,int y,const std::function<bool()>& cancel){
    QString base=QString::fromStdString(source)+"/"+QString::number(zoom)+"/"+QString::number(x)+"/"+QString::number(y),rel=base+".txt",file=root+"/"+rel,absent=root+"/"+base+".none";QByteArray bytes;
    if(QFile::exists(file))bytes=read(file);else {
        if(cancel&&cancel())throw Cancelled();QNetworkAccessManager manager;QNetworkRequest request(QUrl("https://cyberjapandata.gsi.go.jp/xyz/"+rel));request.setRawHeader("User-Agent",QByteArray("Polaris/")+application_version);auto* reply=manager.get(request);QEventLoop loop;QTimer timeout,poll;timeout.setSingleShot(true);timeout.start(15000);poll.start(50);
        QObject::connect(reply,&QNetworkReply::finished,&loop,&QEventLoop::quit);QObject::connect(&timeout,&QTimer::timeout,&loop,[&](){reply->abort();loop.quit();});QObject::connect(&poll,&QTimer::timeout,&loop,[&](){if(cancel&&cancel()){reply->abort();loop.quit();}});loop.exec();if(cancel&&cancel())throw Cancelled();
        int status=reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if(status==404){if(!QFile::exists(absent)){QDir().mkpath(QFileInfo(absent).absolutePath());try{write_bytes(file_path(absent),std::string_view("404\n"));}catch(const std::exception&){if(!QFile::exists(absent))throw;}}return {};}
        if(reply->error()!=QNetworkReply::NoError){if(QFile::exists(absent))return {};throw NumericalError(("GSI tile download failed: "+reply->errorString()).toStdString());}
        bytes=reply->readAll();
        // Cache only validated tiles below; failed/malformed responses remain failures.
    }
    auto lines=QString::fromUtf8(bytes).trimmed().split('\n');if(lines.size()!=256)throw NumericalError("Invalid GSI tile rows");State data;data.reserve(65536);
    for(const auto& line:lines){auto cells=line.trimmed().split(',');if(cells.size()!=256)throw NumericalError("Invalid GSI tile columns");for(const auto& cell:cells){auto value=cell.trimmed();if(value.isEmpty()||value.compare("e",Qt::CaseInsensitive)==0)data.push_back(std::numeric_limits<double>::quiet_NaN());else{bool ok;double n=value.toDouble(&ok);if(!ok||!std::isfinite(n))throw NumericalError("Invalid GSI tile value");data.push_back(n);}}}
    if(!QFile::exists(file)){QDir().mkpath(QFileInfo(file).absolutePath());try{write_bytes(file_path(file),std::string_view(bytes.constData(),size_t(bytes.size())));}catch(const std::exception&){if(!QFile::exists(file))throw;}QFile::remove(absent);}return data;
}
TileLoader shared_tiles(const QString& folder,const std::function<bool()>& stop){
    // Tiles in memory, shared by the runs on one cache folder. The lock covers only the table: a download runs outside it, and a
    // request for a tile another worker is fetching waits for that one tile (cancellable), so cached tiles stay readable meanwhile.
    // At most 64 tiles are kept; the one used longest ago goes first.
    using Key=std::tuple<std::string,int,int,int>;
    struct Tiles {std::mutex mutex;std::condition_variable ready;std::list<Key> recent;std::map<Key,std::pair<State,std::list<Key>::iterator>> data;std::set<Key> loading;};
    static std::mutex pool_mutex;static std::map<QString,std::weak_ptr<Tiles>> pools;std::shared_ptr<Tiles> shared;{std::lock_guard<std::mutex> lock(pool_mutex);auto root=QDir(folder).absolutePath();shared=pools[root].lock();if(!shared){shared=std::make_shared<Tiles>();pools[root]=shared;}for(auto it=pools.begin();it!=pools.end();)if(it->second.expired())it=pools.erase(it);else ++it;}
    return [shared,root=folder,stop](const std::string& src,int z,int x,int y){
        auto key=std::make_tuple(src,z,x,y);std::unique_lock<std::mutex> lock(shared->mutex);
        for(;;){if(stop&&stop())throw Cancelled();
            if(auto it=shared->data.find(key);it!=shared->data.end()){shared->recent.splice(shared->recent.begin(),shared->recent,it->second.second);return it->second.first;}
            if(!shared->loading.count(key))break;shared->ready.wait_for(lock,std::chrono::milliseconds(20));}
        shared->loading.insert(key);lock.unlock();State data;
        try{data=tile(root,src,z,x,y,stop);}catch(...){lock.lock();shared->loading.erase(key);shared->ready.notify_all();throw;}
        lock.lock();shared->loading.erase(key);
        if(shared->data.size()>=64){shared->data.erase(shared->recent.back());shared->recent.pop_back();}
        shared->recent.push_front(key);shared->data.emplace(key,std::make_pair(data,shared->recent.begin()));shared->ready.notify_all();return data;
    };
}
}
Environment load_environment(const QString& cache,std::function<bool()> cancel){
    Environment result;result.cancel=std::move(cancel);result.terrain_cache=qEnvironmentVariable("POLARIS_TERRAIN_CACHE",cache+"/gsi");QString source=qEnvironmentVariable("POLARIS_GEOID_DATA",cache+"/geoid/JPGEO2024_isg.zip");
    result.tiles=shared_tiles(result.terrain_cache,result.cancel);
    if(source.compare("disabled",Qt::CaseInsensitive)==0){result.metadata={{"status","disabled_explicitly"}};return result;}
    if(!QFile::exists(source)){if(qEnvironmentVariableIsSet("POLARIS_GEOID_DATA"))throw std::runtime_error("Configured geoid data is unavailable");result.metadata={{"status","model_unavailable"},{"limitation","orthometric altitude is used as ellipsoid altitude; no guessed geoid correction"}};return result;}
    static std::timed_mutex grid_mutex;std::unique_lock<std::timed_mutex> grid_lock(grid_mutex,std::defer_lock);while(!grid_lock.try_lock_for(std::chrono::milliseconds(20)))if(result.cancel&&result.cancel())throw Cancelled();
    if(result.cancel&&result.cancel())throw Cancelled();struct CachedGrid{QString fingerprint;std::string hash;std::shared_ptr<HeightDatum> datum;};static std::map<QString,CachedGrid> grid_cache;
    QFileInfo info(source);auto path=info.canonicalFilePath();auto fingerprint=QString::number(info.size())+":"+QString::number(info.lastModified().toMSecsSinceEpoch());auto cached=grid_cache.find(path);
    if(cached!=grid_cache.end()&&cached->second.fingerprint==fingerprint){result.datum=cached->second.datum;result.metadata={{"status","converted"},{"source_sha256",cached->second.hash},{"source_path",source.toStdString()}};return result;}
    QFile input(source);if(!input.open(QIODevice::ReadOnly))throw std::runtime_error("Cannot read geoid ZIP");QCryptographicHash digest(QCryptographicHash::Sha256);while(!input.atEnd()){if(result.cancel&&result.cancel())throw Cancelled();auto bytes=input.read(1024*1024);if(bytes.isEmpty()&&input.error()!=QFile::NoError)throw std::runtime_error("Cannot read geoid ZIP");digest.addData(bytes);}auto hash=digest.result().toHex().toStdString();
    QZipReader zip(source);QString geo,correction;for(const auto& item:zip.fileInfoList()){auto name=QFileInfo(item.filePath).fileName();if(name=="JPGEO2024.isg")geo=item.filePath;if(name=="Hrefconv2024.isg")correction=item.filePath;}
    if(geo.isEmpty()||correction.isEmpty())throw std::runtime_error("Geoid ZIP is incomplete");result.datum=std::make_shared<HeightDatum>(isg(zip.fileData(geo),"JPGEO2024",result.cancel),isg(zip.fileData(correction),"Hrefconv2024",result.cancel));if(zip.status()!=QZipReader::NoError)throw std::runtime_error("Invalid geoid ZIP");
    if(grid_cache.size()>=2&&grid_cache.find(path)==grid_cache.end())grid_cache.erase(grid_cache.begin());grid_cache[path]={fingerprint,hash,result.datum};result.metadata={{"status","converted"},{"source_sha256",hash},{"source_path",source.toStdString()}};return result;
}
double coordinate_altitude(const QString& cache,double latitude,double longitude,std::function<bool()> cancel){Surface surface;surface.gsi=true;surface.load_tile=shared_tiles(qEnvironmentVariable("POLARIS_TERRAIN_CACHE",cache+"/gsi"),cancel);return surface.resolved_height(latitude,longitude);}
Json Environment::resolve(const StateSchema& schema,const Json& state,const std::filesystem::path& source) const {
    Json env={{"format","polaris.environment/1"},{"height_datum",nullptr}};
    auto coordinate=[&](const char* key){auto found=state.find(key);return schema.numeric_value(key,found==state.end()?schema.field(key).at("default"):*found);};
    if(datum)env["height_offset_m"]=datum->offset(coordinate("launch.latitude"),coordinate("launch.longitude"));
    return resolve_gui_state(schema,state,env,source,tiles,cancel);
}
RunConfig Environment::config(const StateSchema& schema,const Json& state,const std::filesystem::path& source)const{return config(resolve(schema,state,source));}
RunConfig Environment::config(const Json& resolved)const {
    auto config=read_run_config(resolved,tiles);for(auto model:{config.flight,config.detached_flight})model->height_datum=datum;
    config.launcher->height_datum=datum;config.surface->height_datum=datum;if(config.payload_flight)config.payload_flight->height_datum=datum;config.cancel=cancel;
    // The launch point may not lie below the surface (a flat model or the DEM at the launch point): the flight would start underground.
    const auto& origin=config.launcher->origin;if(origin[2]<config.surface->resolved_height(origin[0],origin[1])-1e-6)throw std::invalid_argument(std::string(input_error_prefix)+"launch.altitude");
    return config;
}
double egm96_height(double latitude,double longitude,double ellipsoid,const QString& resource){
    static std::mutex mutex;std::lock_guard<std::mutex> lock(mutex);static QByteArray bytes;static QString loaded;if(loaded!=resource){auto candidate=read(resource);if(QCryptographicHash::hash(candidate,QCryptographicHash::Sha256).toHex()!="c02a6eb70a7a78efebe5adf3ade626eb75390e170bb8b3f36136a2c28f5326a0")throw std::runtime_error("EGM96 grid integrity failure");bytes=std::move(candidate);loaded=resource;}
    if(bytes.size()!=40+721*1440*4||!std::isfinite(latitude)||!std::isfinite(longitude)||std::abs(latitude)>90||std::abs(longitude)>180)throw std::invalid_argument("Invalid EGM96 coordinate/grid");
    double y=(latitude+90)*4,x=std::fmod((longitude+180)*4,1440.);size_t r=std::min(size_t(std::floor(y)),size_t(719)),c=size_t(std::floor(x)),c1=(c+1)%1440;double fy=y-r,fx=x-c;
    auto value=[&](size_t row,size_t col){auto bits=qFromBigEndian<quint32>(reinterpret_cast<const uchar*>(bytes.constData()+40+(row*1440+col)*4));float v;std::memcpy(&v,&bits,4);return double(v);};
    double top=value(r,c)*(1-fx)+value(r,c1)*fx,bottom=value(r+1,c)*(1-fx)+value(r+1,c1)*fx;return ellipsoid-(top*(1-fy)+bottom*fy);
}
}
