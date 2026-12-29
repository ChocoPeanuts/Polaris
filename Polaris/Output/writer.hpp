#pragma once
#include "Simulation/landing_area.hpp"
#include <QDateTime>
#include "Simulation/environment.hpp"
#include <QImage>
#include <QColor>
#include <QFont>
#include <set>
#include <limits>
#include <mutex>
class QPainter;
class QXmlStreamWriter;
namespace polaris::desktop {
QString simulation_output_name(const Json& state,const QDateTime& now=QDateTime::currentDateTime());
QString reserve_output_directory(const QString& root,const QString& name);
struct Series {QString name,unit,axis="left";State x,y;QColor color;Qt::PenStyle style=Qt::SolidLine;};
struct PlotBand {double start,end;QString label;};
// A non-finite bound is automatic.
struct PlotRange {double minimum=std::numeric_limits<double>::quiet_NaN(),maximum=std::numeric_limits<double>::quiet_NaN();};
struct PlotAxis {double lower=0,upper=1,step=.2;State ticks;QString label(double)const;};
PlotAxis plot_axis(double minimum,double maximum,bool zero_minimum=false,int intervals=8,double padding=.05);
QFont plot_font(int pixel_size=20,QFont::Weight weight=QFont::Normal);
// Dot, XMark, Diamond and Triangle are markers without a line (filled dot; outlined x, diamond and triangle).
inline const QColor zone_ink("#555555");
enum class LegendSymbol {Line,Area,Point,Cross,Dot,XMark,Diamond,Triangle};
// lines: labelled vertical lines (events). equal_axes: one metre is equally long on both axes.
struct PlotLine {double x;QString label;};
struct PlotMarker {double x,y;QString label;QColor color;LegendSymbol symbol=LegendSymbol::Cross;};
struct PlotOptions {bool time_axis=false;std::vector<PlotBand> bands;bool show_legend=true;PlotRange x_range,left_range,right_range;QString title;std::vector<PlotLine> lines;std::vector<PlotMarker> markers;bool equal_axes=false;};
struct PlotLegendEntry {QString label;QColor color;Qt::PenStyle style=Qt::SolidLine;LegendSymbol symbol=LegendSymbol::Line;};
QSizeF plot_legend_size(const QFont&,const std::vector<PlotLegendEntry>&,double max_width);
void draw_plot_legend(QPainter&,const QPointF&,const std::vector<PlotLegendEntry>&,double max_width);
struct OutputColumn {std::string quantity;size_t component=0;bool total=false;double scale=1.;std::string dense_quantity()const;};
OutputColumn output_column(const Json&,const std::string&);
// Same text as QString::number(v,'g',precision), formatted with std::to_chars (several times faster).
QString number_text(double v,int precision=17);
QString output_unit(const std::string&);
QString branch_caption(const std::string& scope);
// The name of a trajectory in file names, and back. file_scope: the trajectory a standard file shows.
QString branch_file(const std::string& scope);
std::string file_branch(const QString& name);
std::string file_scope(const QString& file);
void start_kml(QXmlStreamWriter&,const QString& name={},const QString& extension={});// Up to the open <Document>.
void kml_landing_zones(QXmlStreamWriter&,const std::vector<LandingZone>&);
QString zone_caption(const std::string& name);
bool landing_branch_enabled(const Json& state,const std::string& branch);
// Name and unit of a result or a sampled input in the files, from its key: apogee_altitude_m -> {apogee_altitude, m}.
std::pair<std::string,std::string> output_variable(const std::string& key);
// Keys of the calculation in the files: hard and soft are the ballistic and the parachute descent.
std::string output_name(std::string);
QString report_section(const QString& title);
QString report_row(const QString& label,const QString& value);
// The readable name of a sampled input with its unit.
QString sample_axis_label(const std::string& key);
// Why a calculated flight has no landing (empty when every trajectory landed), and result.txt of a run that stopped.
QString early_termination(const Core&,const RunConfig&);
// An error of the calculation in the files; a dictionary key becomes its English text.
QString error_caption(const std::string& error);
QString failure_text(const Json& state,const Json& result);
QString csv_field(QString);
QByteArray csv_bytes(const QString&);// UTF-8. Text beyond ASCII gets the byte order mark: without it Excel shows wrong letters.
QString custom_series_label(const Json& metadata,const Json& series);
Json active_output_metadata(const Json&,const Json& state);
QString custom_output_filename(const Json&);
// `more` gives further rows for a part of the flight: "clear", "ascent", a trajectory, or "before " and a trajectory.
QString flight_summary_text(const Json&,const std::vector<LandingZone>& zones={},const std::function<QString(const std::string&)>& more={});
struct OutputContext {
    const Core& core;const RunConfig& config;const Json& state;const Json& metadata;
    // write_outputs generates files on worker threads. Every lazy cache (samples, columns, plot times,
    // discontinuities) is guarded by this mutex; evaluations themselves run outside it.
    mutable std::mutex cache_mutex;
    struct CachedSample{unsigned mask;EvaluationRow row;};
    mutable std::map<std::tuple<std::string,double,int>,CachedSample> samples;
    mutable size_t sample_bytes=0;
    mutable std::map<std::string,OutputColumn> column_cache;
    mutable std::map<std::string,State> plot_time_cache;
    mutable std::set<double> phase_boundaries;
    mutable bool boundaries_ready=false;
    // Returned by value: another thread may replace or evict the cached entry.
    EvaluationRow cached_evaluation(const std::string& scope,double time,int side,unsigned mask)const;
    EvaluationRow evaluate_row(const std::string& scope,double time,int side,unsigned mask)const;
    void evaluate_many(const std::string&,const State&,unsigned,const std::function<void(size_t,const EvaluationRow&)>&)const;
    std::pair<double,double> range(const std::string&)const;
    bool available(const std::string&)const;
    const OutputColumn& resolved_column(const std::string&)const;
    double column(const std::string&,const std::string&,double,int side=0)const;
    double point(const Json&,const std::string&)const;
    State times(const std::string&,const Json* interval=nullptr)const;
    const std::set<double>& discontinuities()const;
    State plot_times(const std::string&,const Json* interval=nullptr)const;
    State csv_times(const std::string&)const;
    Series quantity_series(const std::string& scope,const std::string& x,const std::string& y,const Json* interval=nullptr)const;
    Series series(const std::string&,const std::string&,const std::string&,const Json* interval=nullptr)const;
    QString text(const QString&)const;
};
QImage plot_image(const std::vector<Series>&,const QString& x_label,const QString& left_label={},const QString& right_label={},const PlotOptions& options={});
void write_png(QIODevice*,const QImage&);
void save_output_bytes(const QString&,const QByteArray&);
void save_output_image(const QString&,const QImage&);
void validate_template(const Json&,const QString&);
struct TextFunction {const char* name;const char* label_key;int minimum,maximum;std::vector<const char*> arguments={};};
const std::vector<TextFunction>& text_functions();
const std::vector<std::string>& text_comparison_operators();
struct TemplateSpan {int begin=0,end=0;};
struct TemplateElement {QString name;int begin=0,end=0,open=-1;bool closed=false;std::vector<TemplateSpan> arguments;QString comparison;TemplateSpan comparison_operator;};
struct TemplateInspection {std::vector<TemplateElement> elements;QString error,preview,kind;int error_position=0;bool runtime=false;};
// Tolerant source ranges support editing; validation/evaluation use the same
// authoritative typed parser as saved TXT, with no flight evaluation for preview.
TemplateInspection inspect_template_expression(const Json&,const QString&);
using TextOutputs=std::map<QString,QString>;
void write_outputs(const OutputContext&,const QString& directory,const QStringList& selected,const std::function<void(const QString&)>& status={},TextOutputs* staged=nullptr);
void persist_text_outputs(const QString&,const TextOutputs&,const std::function<bool()>& cancel={});
QStringList selected_files(const Json& state,const Json& application_metadata,const std::string& mode);
// The output switches (out.content.*) that are on: those of the chosen preset, or the ones set one by one (out.preset Custom).
std::set<std::string> output_switches(const Json& state,const Json& metadata);
// The built-in preset with exactly these switches, or an empty text.
std::string output_preset(const std::set<std::string>& switches,const Json& metadata);
bool sil_output_selected(const Json& state,const Json& application_metadata,const std::string& mode={});
struct TrajectoryPoint {double time;Vec3 position;};
struct TrajectoryMarker {double time;Vec3 position;QStringList codes;};
struct TrajectoryPlot {std::vector<TrajectoryPoint> path,before_separation;std::vector<TrajectoryMarker> markers;Vec3 minimum{},maximum{};double tick_step=1,elevation_deg=15,azimuth_deg=45;bool payload=false;QString title;};
struct StandardPlot {std::vector<Series> series;QString x_label="Time from ignition [s]",y_label;PlotOptions options{true,{}};};
struct CustomPlot {std::vector<Series> series;QString x_label,left_label,right_label;PlotOptions options;};
CustomPlot custom_plot_data(const OutputContext&,const Json&);
TrajectoryPlot trajectory_plot_data(const OutputContext&,const std::string& scope);
StandardPlot standard_plot_data(const OutputContext&,const QString&,const std::string& scope);
std::function<QImage()> standard_plot(const OutputContext&,const QString& filename,const std::string& scope);
QImage trajectory_comparison_image(const std::vector<std::pair<QString,TrajectoryPlot>>&);
double student_t_975(size_t degrees_of_freedom);
Json collection_statistics(const Json& records,const Json& metadata);
Json collection_convergence(const Json& records,const Json& metadata);
Json landing_ellipses(const Json& records);
struct MonteCarloComparisonGroup{QString name;const Json* cases;const Json* ellipses;};
QImage monte_carlo_comparison_image(const std::vector<MonteCarloComparisonGroup>&);
// highlighted: per point in x/y, the best case of a search run (score response only).
struct MonteCarloScatterPanel {std::string parameter;QString x_label;State x,y,missing_x,trend_x,trend_y;std::vector<char> highlighted;size_t missing_inputs=0;int trend_degree=0;double r_squared=std::numeric_limits<double>::quiet_NaN();};
struct MonteCarloScatter {QString title,y_label;size_t cases=0,valid=0;bool search=false;std::vector<MonteCarloScatterPanel> panels;};
MonteCarloScatter monte_carlo_scatter_data(const StateSchema&,const Json& state,const Json& records,const std::string& summary_key);
QImage monte_carlo_scatter_image(const MonteCarloScatter&);
// The Monte Carlo files without and with the comparison: those of the dispersion or those of the search for the targets.
QStringList collection_files(const Json& state,const QStringList& selected);
void check_targets(const StateSchema&,const Json& state);// Matching targets needs one that is on.
// Matching targets with a sampled input: Monte Carlo searches toward them.
bool comparison_search(const StateSchema&,const Json& state);
// Score of each record (lower is closer; NaN when it does not reach a target quantity). nominal: the record of the nominal flight.
State comparison_scores(const StateSchema&,const Json& state,const Json& nominal,const std::vector<const Json*>& records);
void write_collection_outputs(const StateSchema&,const Json& state,const Json& records,
    const Json& nominal,const Json& metadata,uint64_t seed,
    const QString& directory,const QStringList& selected,
    const std::function<void(const QString&)>& status={},const Json* statistics=nullptr,const Json* ellipses=nullptr);
}
