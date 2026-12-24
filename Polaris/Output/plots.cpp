#include "Output/writer.hpp"
#include <QPainter>
#include <QPainterPath>
#include <cmath>
#include <set>
namespace polaris::desktop {
namespace {
double event_time(const OutputContext& ctx,const char* code){for(const auto& event:ctx.core.events)if(event.code==code)return event.time;return NAN;}
QString event_name(const OutputContext& ctx,const std::string& code){return QString::fromStdString(ctx.metadata.at("events").value(code,code));}
QString plot_title(const QString& file){
    static const std::map<QString,QString> titles={{"mach","Mach Number"},{"dynamic_pressure","Dynamic Pressure"},{"angle_of_attack","Angle of Attack"},{"static_stability","Static Stability"},{"mass","Vehicle Mass"},{"force","Thrust and Axial Force"},{"propellant_mass","Propellant Mass"},{"mass_flow","Propellant Mass Flow"},{"cg_cp","CG and CP"},{"attitude","Attitude"},{"air_velocity","Air Velocity (BODY)"},{"angular_velocity","Angular Velocity (BODY)"},{"parachute_velocity_ned","Parachute Descent Velocity (NED)"},{"velocity_ned","Velocity (NED)"},{"position_ned","Position (NED)"},{"acceleration_body","Acceleration (BODY)"},{"ballistic_trajectory","Altitude - Ballistic"},{"parachute_trajectory","Altitude - Parachute"},{"payload_ballistic_trajectory","Payload Altitude - Ballistic"},{"payload_parachute_trajectory","Payload Altitude - Parachute"},{"payload_ballistic_velocity_ned","Payload Velocity (NED) - Ballistic"},{"payload_parachute_velocity_ned","Payload Velocity (NED) - Parachute"},{"payload_ballistic_position_ned","Payload Position (NED) - Ballistic"},{"recovery_loads","Recovery Loads"},{"recovery_line","Suspension Line Extension"},{"recovery_canopy_velocity_ned","Canopy Velocity (NED)"},{"recovery_suspension_angle","Suspension Line Angles"}};
    auto name=file.chopped(4);auto found=titles.find(name);if(found!=titles.end())return found->second;
    for(auto [prefix,label]:std::initializer_list<std::pair<const char*,const char*>>{{"payload_ballistic_","Payload %1 - Ballistic"},{"payload_parachute_","Payload %1 - Parachute"},{"parachute_","%1 - Parachute"}})if(name.startsWith(prefix)){found=titles.find(name.mid(QString(prefix).size()));if(found!=titles.end())return QString(label).arg(found->second);}
    return name;
}
Series registered(const OutputContext& ctx,const std::string& scope,const std::string& x,const std::string& y,const QString& label,double scale=1,double offset=0,const Json* interval=nullptr){
    auto curve=ctx.quantity_series(scope,x,y,interval);curve.name=label;if(scale!=1||offset!=0)for(auto& v:curve.y)v=v*scale+offset;return curve;
}
}
TrajectoryPlot trajectory_plot_data(const OutputContext& ctx,const std::string& scope){
    TrajectoryPlot result;result.payload=scope.rfind("payload_",0)==0;bool soft=scope=="soft"||scope=="payload_soft";
    result.title=branch_caption(scope)+" Flight Trajectory";
    const auto& ned=POLARIS_QUANTITY("position_ned");const auto& altitude=POLARIS_QUANTITY("altitude");
    auto position=[&](const std::string& branch,double t){const auto& row=ctx.cached_evaluation(branch,t,0,ned.mask|altitude.mask);if(row.status==Failed)throw NumericalError(row.error);return row.status==Valid?Vec3{row.sample.at(ned.offset+1),row.sample.at(ned.offset),result.payload?ctx.core.evaluation->origin.llh[2]-row.sample.at(ned.offset+2):row.sample.at(altitude.offset)}:Vec3{NAN,NAN,NAN};};
    auto times=ctx.times(scope);size_t count=std::min(times.size(),size_t(5000));for(size_t i=0;i<count;++i){size_t index=count==1?0:i*(times.size()-1)/(count-1);auto p=position(scope,times[index]);if(std::all_of(p.begin(),p.end(),[](double v){return std::isfinite(v);}))result.path.push_back({times[index],p});}
    if(result.path.size()<2)throw std::invalid_argument("Trajectory has fewer than two valid points");
    result.minimum=result.maximum=result.path.front().position;
    auto include=[&](const TrajectoryPoint& row){for(int i=0;i<3;++i){result.minimum[i]=std::min(result.minimum[i],row.position[i]);result.maximum[i]=std::max(result.maximum[i],row.position[i]);}};
    for(const auto& row:result.path)include(row);for(const auto& row:result.before_separation)include(row);
    for(int i=0;i<3;++i){double margin=.05*std::max(result.maximum[i]-result.minimum[i],1.);result.minimum[i]-=margin;result.maximum[i]+=margin;}
    double raw=std::max({result.maximum[0]-result.minimum[0],result.maximum[1]-result.minimum[1],result.maximum[2]-result.minimum[2]})/7.,power=std::pow(10.,std::floor(std::log10(raw))),normalized=raw/power;result.tick_step=(normalized<=1?1:normalized<=2?2:normalized<=5?5:10)*power;
    std::map<double,TrajectoryMarker> markers;const std::set<std::string> ignored={"SIMULATION_START","IGNITION","THRUST_START","SIMULATION_END","UPPER_LUG_CLEAR"};
    for(const auto& event:ctx.core.events){const auto& code=event.code;if(event.time<result.path.front().time-1e-9||event.time>result.path.back().time+1e-9)continue;
        if((code=="APOGEE"&&soft&&event.time>ctx.core.deployment+1e-12)||(code=="SOFT_APOGEE"&&!soft))continue;
        if(result.payload){if(code!="PAYLOAD_SEPARATION"&&code!="PAYLOAD_PARACHUTE_DEPLOY"&&code!="PAYLOAD_PARACHUTE_FULL_OPEN"&&code!="PAYLOAD_PARACHUTE_2_DEPLOY"&&code!="PAYLOAD_PARACHUTE_2_FULL_OPEN"&&code!=(soft?"PAYLOAD_SOFT_LANDING":"PAYLOAD_HARD_LANDING"))continue;}
        else if(code.rfind("PAYLOAD_",0)==0||ignored.count(code)||(soft?code=="HARD_LANDING":code=="SOFT_LANDING"||code.rfind("PARACHUTE_",0)==0))continue;
        double key=std::round(event.time*1e9)/1e9;auto& marker=markers[key];marker.time=event.time;marker.position=position(scope,event.time);auto text=QString::fromStdString(code);if(!marker.codes.contains(text))marker.codes<<text;
    }
    for(auto& entry:markers){auto& marker=entry.second;if(marker.codes.contains("PARACHUTE_1_DEPLOY"))marker.codes.removeAll("PARACHUTE_1_FULL_OPEN");if(marker.codes.contains("PAYLOAD_PARACHUTE_DEPLOY"))marker.codes.removeAll("PAYLOAD_PARACHUTE_FULL_OPEN");for(auto& code:marker.codes)code=event_name(ctx,code.toStdString());if(std::isfinite(marker.position[2]))result.markers.push_back(std::move(marker));}return result;
}
namespace {
QImage trajectory_image(const TrajectoryPlot& data,const std::vector<std::pair<QString,TrajectoryPlot>>* comparisons=nullptr){
    QImage image(1600,1440,QImage::Format_RGB32);image.fill(Qt::white);QPainter painter(&image);painter.setRenderHint(QPainter::Antialiasing);
    double a=data.azimuth_deg*pi/180,e=data.elevation_deg*pi/180;Vec3 u{-std::sin(a),std::cos(a),0},v{-std::sin(e)*std::cos(a),-std::sin(e)*std::sin(a),std::cos(e)},w{std::cos(e)*std::cos(a),std::cos(e)*std::sin(a),std::sin(e)},center{};double span=0;for(int i=0;i<3;++i){center[i]=(data.minimum[i]+data.maximum[i])*.5;span=std::max(span,data.maximum[i]-data.minimum[i]);}double distance=3*span;
    auto raw=[&](const Vec3& p){Vec3 r=sub(p,center);double scale=distance/(distance-dot(r,w));return QPointF(dot(r,u)*scale,-dot(r,v)*scale);};
    std::array<Vec3,8> corners;QRectF bounds;for(int i=0;i<8;++i){for(int j=0;j<3;++j)corners[i][j]=(i&(1<<j))?data.maximum[j]:data.minimum[j];auto p=raw(corners[i]);if(i==0)bounds=QRectF(p,QSizeF(.000001,.000001));else bounds=bounds.united(QRectF(p,QSizeF(.000001,.000001)));}
    QRectF area(130,105,1310,1140);double scale=std::min(area.width()/bounds.width(),area.height()/bounds.height());auto project=[&](const Vec3& p){return area.center()+(raw(p)-bounds.center())*scale;};
    auto line=[&](Vec3 p,Vec3 q){painter.drawLine(project(p),project(q));};
    painter.setPen(QPen(QColor("#d4d4d4"),1));for(auto face:std::array<std::array<int,4>,3>{{{{0,1,3,2}},{{0,1,5,4}},{{0,2,6,4}}}}){QPolygonF polygon;for(int index:face)polygon<<project(corners[index]);painter.setBrush(QColor("#f4f4f4"));painter.drawPolygon(polygon);}painter.setBrush(Qt::NoBrush);
    auto font=plot_font(25);painter.setFont(font);
    for(int axis=0;axis<3;++axis){for(double tick=std::ceil(data.minimum[axis]/data.tick_step)*data.tick_step;tick<=data.maximum[axis]+data.tick_step*1e-10;tick+=data.tick_step){Vec3 p=data.minimum,q=p;p[axis]=q[axis]=tick;int other=(axis+1)%3;q[other]=data.maximum[other];painter.setPen(QPen(QColor("#d2d2d2"),1));line(p,q);other=(axis+2)%3;q=p;q[other]=data.maximum[other];line(p,q);painter.setPen(QColor("#555555"));auto point=project(p);painter.drawText(QRectF(point+QPointF(axis==0?-91:axis==1?6:-108,axis==0?26:axis==1?12:-17),QSizeF(96,34)),Qt::AlignCenter,QString::number(std::abs(tick)<data.tick_step*1e-9?0.:tick,'g',6));}}
    painter.setPen(QPen(QColor("#777777"),1.2));for(int i=0;i<8;++i)for(int j=0;j<3;++j)if(!(i&(1<<j)))line(corners[i],corners[i|(1<<j)]);
    auto path=[&](const std::vector<TrajectoryPoint>& points,const QColor& color,Qt::PenStyle style,int projection){QPainterPath curve;bool active=false;for(const auto& point:points){auto p=point.position;if(projection==0)p[2]=data.minimum[2];else if(projection==1)p[1]=data.minimum[1];else if(projection==2)p[0]=data.minimum[0];if(!std::isfinite(p[0])||!std::isfinite(p[1])||!std::isfinite(p[2])){active=false;continue;}auto location=project(p);if(active)curve.lineTo(location);else curve.moveTo(location);active=true;}painter.setPen(QPen(color,2.4,style));painter.drawPath(curve);};
    painter.save();painter.setClipRect(area.adjusted(-50,-30,50,30));auto style=data.payload?Qt::SolidLine:Qt::DashLine;if(!comparisons){if(data.payload)path(data.before_separation,Qt::red,Qt::DotLine,-1);path(data.path,QColor("#1f77b4"),style,0);path(data.path,QColor("#ff7f0e"),style,1);path(data.path,QColor("green"),style,2);path(data.path,Qt::red,Qt::SolidLine,-1);}else{size_t index=0;const QColor palette[]={QColor("#1f77b4"),QColor("#d62728"),QColor("#2ca02c"),QColor("#9467bd"),QColor("#ff7f0e"),QColor("#17becf")};for(const auto& entry:*comparisons){auto color=palette[index++%6];path(entry.second.before_separation,color,Qt::DotLine,-1);path(entry.second.path,color,Qt::SolidLine,-1);}}painter.restore();
    const QColor colors[]={QColor("purple"),QColor("#17becf"),QColor("goldenrod"),QColor("#e377c2"),QColor("brown"),QColor("olive")};font.setPixelSize(23);painter.setFont(font);std::vector<QRectF> labels;int n=0;for(const auto& marker:data.markers){auto point=project(marker.position);auto color=colors[n++%6];painter.setPen(QPen(Qt::black,.8));painter.setBrush(color);painter.drawEllipse(point,5,5);painter.setPen(color);auto text=marker.codes.join(" / ");auto rect=QFontMetricsF(font).boundingRect(QRectF(0,0,440,300),Qt::TextWordWrap,text);rect.moveBottomLeft(point+QPointF(9,-5));if(rect.right()>image.width()-20)rect.moveRight(image.width()-20);if(rect.left()<20)rect.moveLeft(20);if(rect.top()<70)rect.moveTop(70);for(size_t attempt=0;attempt<labels.size();++attempt){bool overlap=false;for(const auto& used:labels)if(rect.adjusted(-2,-2,2,2).intersects(used)){rect.translate(0,rect.height()+3);overlap=true;break;}if(!overlap)break;}if(rect.bottom()>image.height()-30)rect.moveBottom(image.height()-30);labels.push_back(rect);painter.drawText(rect,Qt::AlignLeft|Qt::AlignVCenter|Qt::TextWordWrap,text);}

    painter.setPen(Qt::black);font=plot_font(30,QFont::DemiBold);painter.setFont(font);auto east=project(corners[1]),north=project(corners[2]),origin=project(corners[0]);painter.drawText(QRectF((east+origin)*.5+QPointF(-250,68),QSizeF(500,44)),Qt::AlignCenter,"East [m]");painter.drawText(QRectF((north+origin)*.5+QPointF(-150,130),QSizeF(500,44)),Qt::AlignCenter,"North [m]");painter.save();painter.translate(area.center().x()+bounds.width()*scale/2+120,area.center().y());painter.rotate(-90);painter.drawText(QRectF(-500,-20,1000,40),Qt::AlignCenter,"Altitude [m]");painter.restore();if(!data.title.isEmpty()){font.setPixelSize(32);painter.setFont(font);painter.drawText(QRectF(area.center().x()-600,18,1200,46),Qt::AlignCenter,data.title);}painter.end();
    // Like the reference bbox_inches="tight", discard unused canvas without distorting the physical axes.
    int left=image.width(),right=0,top=image.height(),bottom=0;for(int y=0;y<image.height();++y){const auto* pixels=reinterpret_cast<const QRgb*>(image.constScanLine(y));for(int x=0;x<image.width();++x)if((pixels[x]&0x00ffffff)!=0x00ffffff){left=std::min(left,x);right=std::max(right,x);top=std::min(top,y);bottom=std::max(bottom,y);}}return image.copy(QRect(QPoint(left,top),QPoint(right,bottom)).adjusted(-12,-12,12,12).intersected(image.rect()));
}
}
QImage trajectory_comparison_image(const std::vector<std::pair<QString,TrajectoryPlot>>& plots){
    if(plots.empty())throw std::invalid_argument("No comparison trajectories");auto data=plots.front().second;data.title.clear();data.markers.clear();
    for(const auto& entry:plots)for(int i=0;i<3;++i){data.minimum[i]=std::min(data.minimum[i],entry.second.minimum[i]);data.maximum[i]=std::max(data.maximum[i],entry.second.maximum[i]);}
    double span=std::max({data.maximum[0]-data.minimum[0],data.maximum[1]-data.minimum[1],data.maximum[2]-data.minimum[2]});auto ticks=plot_axis(0,span,false,7,0);data.tick_step=ticks.step;return trajectory_image(data,&plots);
}
StandardPlot standard_plot_data(const OutputContext& ctx,const QString& file,const std::string& raw_scope){std::string scope=raw_scope;if(file=="parachute_velocity_ned.png")scope="soft";StandardPlot result;auto& curves=result.series;auto& ylabel=result.y_label;
    static const std::map<QString,QString> softPlots={{"parachute_attitude.png","attitude.png"},{"parachute_angular_velocity.png","angular_velocity.png"},{"parachute_acceleration_body.png","acceleration_body.png"},{"parachute_air_velocity.png","air_velocity.png"},
        {"payload_ballistic_attitude.png","attitude.png"},{"payload_ballistic_angle_of_attack.png","angle_of_attack.png"},{"payload_ballistic_acceleration_body.png","acceleration_body.png"},{"payload_parachute_attitude.png","attitude.png"},{"payload_parachute_angle_of_attack.png","angle_of_attack.png"},{"payload_parachute_acceleration_body.png","acceleration_body.png"}};
    auto alias=softPlots.find(file);if(alias!=softPlots.end()){auto plot=standard_plot_data(ctx,alias->second,scope);plot.options.title=plot_title(file);return plot;}
    result.options.title=plot_title(file);
    // Times stay relative to ignition; the axis starts at liftoff, at separation (payload) or at the parachute opening.
    auto [begin,end]=ctx.range(scope);bool payload=scope.rfind("payload_",0)==0;if(file=="parachute_velocity_ned.png")begin=ctx.core.deployment;else if(!payload){double liftoff=event_time(ctx,"LIFTOFF");if(liftoff>begin&&liftoff<end)begin=liftoff;}
    const Json interval={{"start",{{"kind","time"},{"value",begin}}},{"end",{{"kind","time"},{"value",end}}}};
    for(const auto& event:ctx.core.events){const auto& code=event.code;if(event.time<begin||event.time>end)continue;bool parachute=scope=="soft"||scope=="payload_soft";
        bool shown=payload?code=="PAYLOAD_APOGEE"||code=="PAYLOAD_IGNITION"||code=="PAYLOAD_BURNOUT"||(parachute&&(code=="PAYLOAD_PARACHUTE_DEPLOY"||code=="PAYLOAD_PARACHUTE_2_DEPLOY")):code=="LAUNCH_CLEAR"||code=="BURNOUT"||(code=="APOGEE"&&!(parachute&&event.time>ctx.core.deployment+1e-12))||code=="PAYLOAD_SEPARATION"||(parachute&&(code=="PARACHUTE_1_DEPLOY"||code=="PARACHUTE_2_DEPLOY"));
        if(shown)result.options.lines.push_back({event.time,event_name(ctx,code)});}
    auto scalar=[&](const char* id,const QString& label,const QString& unit,double scale=1){curves.push_back(registered(ctx,scope,"time",id,label,scale,0,&interval));ylabel=unit;};
    auto vector=[&](const std::string& id,const QString& unit,const QStringList& labels=QStringList{"X","Y","Z"}){const char* axes[]={"x","y","z"};for(int i=0;i<3;++i)curves.push_back(registered(ctx,scope,"time",id+"."+axes[i],labels[i],1,0,&interval));ylabel=unit;};
    if(file=="ballistic_trajectory.png"||file=="parachute_trajectory.png"||file=="payload_ballistic_trajectory.png"||file=="payload_parachute_trajectory.png"){
        auto altitude=registered(ctx,scope,"time","altitude",{},1,0,&interval);ylabel="Altitude [m]";
        if(scope.rfind("payload_",0)==0){altitude.name=branch_caption(scope);curves.push_back(std::move(altitude));ylabel="Altitude [m]";return result;}
        auto thrust=registered(ctx,"hard","time","thrust",{});double maximum=0;for(double v:thrust.y)if(std::isfinite(v))maximum=std::max(maximum,v);double cutoff=-INFINITY;for(size_t i=0;i<thrust.y.size();++i)if(thrust.y[i]>std::max(1.,.01*maximum))cutoff=thrust.x[i];
        Series continuous=altitude;continuous.x.clear();continuous.y.clear();for(size_t i=0;i<altitude.x.size();++i)if(std::isfinite(altitude.x[i])){continuous.x.push_back(altitude.x[i]);continuous.y.push_back(altitude.y[i]);}
        size_t powered=1;while(powered<continuous.x.size()&&continuous.x[powered]<=cutoff)++powered;size_t deploy=continuous.x.size()-1;if(scope=="soft"){auto found=std::upper_bound(continuous.x.begin(),continuous.x.end(),ctx.core.deployment);deploy=found==continuous.x.begin()?0:size_t(found-continuous.x.begin()-1);powered=std::min(powered,deploy+1);}
        auto phase=[&](size_t begin,size_t end,const QString& label,const QColor& color){if(begin>=end)return;Series s;s.name=label;s.color=color;size_t count=std::min(end-begin,size_t(5000));for(size_t i=0;i<count;++i){size_t j=begin+(count==1?0:i*(end-begin-1)/(count-1));s.x.push_back(continuous.x[j]);s.y.push_back(continuous.y[j]);}curves.push_back(std::move(s));};
        phase(0,powered,"Powered flight",Qt::red);phase(powered-1,deploy+1,"Ballistic flight",QColor("#1f77b4"));if(scope=="soft")phase(deploy,continuous.x.size(),"Parachute descent",QColor("#2ca02c"));return result;
    }
    if(file=="mach.png")scalar("mach","Mach","Mach [-]");
    else if(file=="dynamic_pressure.png")scalar("dynamic_pressure","Dynamic pressure","Dynamic pressure [Pa]");
    else if(file=="angle_of_attack.png")scalar("alpha","Angle of attack","Angle of attack [deg]",180/pi);
    else if(file=="static_stability.png")scalar("fst","Static stability","Static stability [%]");
    else if(file=="mass.png")scalar("mass","Total vehicle mass","Mass [kg]");
    else if(file=="force.png"){scalar("thrust","Thrust","Force [N]");scalar("drag","Axial aerodynamic force","Force [N]");}
    else if(file=="propellant_mass.png"){scalar("propellant_mass","Total propellant mass","Propellant mass [kg]");scalar("fuel_mass","Fuel mass","Propellant mass [kg]");scalar("oxidizer_mass","Oxidizer mass","Propellant mass [kg]");}
    else if(file=="mass_flow.png"){scalar("propellant_flow","Total propellant mass flow","Mass flow [kg/s]");scalar("fuel_flow","Fuel mass flow","Mass flow [kg/s]");scalar("oxidizer_flow","Oxidizer mass flow","Mass flow [kg/s]");}
    else if(file=="cg_cp.png"){scalar("cg_tail","CG (from tail)","Position [mm]",1000);scalar("cp_tail","CP (from tail)","Position [mm]",1000);for(auto& curve:curves)curve.unit="mm";}
    else if(file=="attitude.png"){
        vector("attitude","Attitude [deg]",{"Azimuth","Elevation","Roll"});const auto& t=curves[1].x;const auto& elevation=curves[1].y;size_t first=t.size();
        for(size_t i=0;i<t.size();++i){bool singular=std::isfinite(t[i])&&std::abs(elevation[i])>=85;if(singular&&first==t.size())first=i;if(first<t.size()&&(!singular||i+1==t.size())){size_t last=singular?i:i-1;double left=t[first],right=t[last];if(first&&std::isfinite(t[first-1]))left=(left+t[first-1])/2;if(last+1<t.size()&&std::isfinite(t[last+1]))right=(right+t[last+1])/2;result.options.bands.push_back({left,right,result.options.bands.empty()?"Euler singularity region (|Elevation| >= 85 deg)":QString{}});first=t.size();}}
        for(int c:{0,2}){double previous=NAN;for(size_t i=0;i<t.size();++i){double value=curves[c].y[i];if(std::abs(elevation[i])>=85||(std::isfinite(previous)&&std::abs(value-previous)>180))curves[c].y[i]=NAN;previous=value;}}
    }
    else if(file=="air_velocity.png")vector("air_velocity_body","Air velocity [m/s]",{"BODY-X","BODY-Y","BODY-Z"});
    else if(file=="angular_velocity.png")vector("angular_velocity_body","Angular velocity [rad/s]",{"BODY-X","BODY-Y","BODY-Z"});
    else if(file=="parachute_velocity_ned.png"||file=="payload_ballistic_velocity_ned.png"||file=="payload_parachute_velocity_ned.png")vector("velocity_ned","Velocity [m/s]",{"North","East","Down"});
    else if(file=="velocity_ned.png")vector("velocity_ned","Velocity [m/s]",{"North","East","Down"});
    else if(file=="position_ned.png")vector("position_ned","Position [m]",{"North","East","Down"});
    else if(file=="payload_ballistic_position_ned.png")vector("position_ned","Position [m]",{"North","East","Down"});
    else if(file=="acceleration_body.png")vector("acceleration_body","Acceleration [m/s²]",{"BODY-X","BODY-Y","BODY-Z"});
    else if(file=="recovery_loads.png"){scalar("line_tension","Line tension","Force [N]");scalar("canopy_drag","Canopy aerodynamic drag","Force [N]");}
    else if(file=="recovery_line.png")scalar("line_extension","Line extension","Extension [m]");
    else if(file=="recovery_canopy_velocity_ned.png")vector("canopy_velocity_ned","Velocity [m/s]",{"North","East","Down"});
    else if(file=="recovery_suspension_angle.png"){scalar("line_inclination","Line from upward vertical","Angle [deg]");scalar("body_line_angle","Body nose axis to line","Angle [deg]");}
    else throw std::invalid_argument("Unsupported standard plot: "+file.toStdString());
    return result;
}
// Evaluate the trajectory data now (the output context is single-threaded) and return a pure renderer
// that the writer may run on an encoder thread together with PNG compression.
std::function<QImage()> standard_plot(const OutputContext& ctx,const QString& file,const std::string& scope){
    if(file=="landing_map.png"){
        auto map=std::make_shared<StandardPlot>();map->options={};map->options.title="Landing Map";map->options.equal_axes=true;map->options.markers.push_back({0,0,"Launch Point",Qt::black,LegendSymbol::Triangle});
        const std::pair<const char*,QColor> branches[]={{"hard",QColor("#d62728")},{"soft",QColor("#1f77b4")},{"payload_hard",QColor("#ff7f0e")},{"payload_soft",QColor("#2ca02c")}};
        const double lat=settings_schema().numeric_value("launch.latitude",ctx.state.at("launch.latitude")),lon=settings_schema().numeric_value("launch.longitude",ctx.state.at("launch.longitude"));
        for(const auto& zone:landing_zones(ctx.state)){Series curve;curve.name=zone_caption(zone.name);curve.color=zone_ink;curve.style=Qt::DashLine;for(const auto& p:landing_zone_outline(zone)){const auto q=landing_offset(p[0],p[1],lat,lon);curve.x.push_back(q[0]);curve.y.push_back(q[1]);}map->series.push_back(std::move(curve));}
        for(const auto& [branch,color]:branches){if(!ctx.available(branch))continue;auto curve=ctx.quantity_series(branch,"position_ned.y","position_ned.x");curve.name=branch_caption(branch)+" Ground Track";curve.color=color;
            if(!curve.x.empty()&&ctx.core.summary.count(std::string(branch)+"_landing_time_s"))map->options.markers.push_back({curve.x.back(),curve.y.back(),branch_caption(branch)+" Landing",color,LegendSymbol::XMark});map->series.push_back(std::move(curve));}
        return [map](){return plot_image(map->series,"East [m]","North [m]",{},map->options);};
    }
    if(file=="wind_profile.png"){
        auto profile=std::make_shared<StandardPlot>();profile->options={};profile->options.title="Wind Profile";double apogee=event_time(ctx,"APOGEE"),end=ctx.range("hard").second;if(!std::isfinite(apogee)||apogee>end)apogee=end;
        const Json interval={{"start",{{"kind","time"},{"value",0.}}},{"end",{{"kind","time"},{"value",apogee}}}};const char* ids[]={"wind_ned.norm","wind_ned.y","wind_ned.x"};const char* names[]={"Speed","Toward east","Toward north"};
        for(int i=0;i<3;++i){auto curve=ctx.quantity_series("hard",ids[i],"altitude",&interval);curve.name=names[i];if(i)curve.style=Qt::DashLine;profile->series.push_back(std::move(curve));}
        return [profile](){return plot_image(profile->series,"Wind velocity [m/s]","Altitude [m]",{},profile->options);};
    }
    if(file.endsWith("trajectory_3d.png"))return [data=trajectory_plot_data(ctx,scope)](){return trajectory_image(data);};auto data=standard_plot_data(ctx,file,scope);const QColor colors[]={QColor("#1f77b4"),QColor("#ff7f0e"),QColor("#2ca02c"),QColor("#d62728"),QColor("#9467bd")};for(size_t i=0;i<data.series.size();++i)if(!data.series[i].color.isValid())data.series[i].color=colors[i%5];return [data=std::move(data)](){return plot_image(data.series,data.x_label,data.y_label,{},data.options);};}
}
