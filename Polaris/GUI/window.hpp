#pragma once
#include "GUI/custom_output_dialog.hpp"
#include "Simulation/run_simulation.hpp"
#include "GUI/log.hpp"
#include "GUI/storage.hpp"
#include "GUI/update.hpp"
#include <QMainWindow>
#include <QProgressBar>
#include <QFutureWatcher>
#include <QStackedWidget>
#include <QTimer>
#include <QElapsedTimer>
#include <QVBoxLayout>
#include <QTranslator>
#include <QLabel>
#include <QPointer>
class QGridLayout;
class QScrollArea;
namespace polaris::desktop {
class SilPage;
class StructureOutline;
struct FinOverlay;
class AreaPage;
class Window:public QMainWindow{
public:
    explicit Window(Storage storage,QWidget* parent=nullptr);
    static std::unique_ptr<Window> open();// With the saved data; an input the window cannot show is set aside.
    // Reads the versions published on GitHub and offers a newer one: at every start, and with the button (asked), which also says when there is none.
    void check_online(bool asked);
    ~Window()override;
protected:
    bool eventFilter(QObject*,QEvent*)override;
    void closeEvent(QCloseEvent*)override;
    void resizeEvent(QResizeEvent*)override;
private:
    StateSchema schema_;Storage storage_;Json state_,newer_=Json::object();const Json &output_,&catalog_;QTranslator qt_translator_;Json ui_cache_;HistoryJournal history_;StateStore store_;
    QMultiMap<QString,QWidget*> fields_;ReorderTable* saves_=nullptr;StatusLabel* status_;QProgressBar* progress_;QPushButton *run_;bool running_=false;QFutureWatcher<Json>* watcher_=nullptr;std::shared_ptr<std::atomic<bool>> cancel_;
    QStackedWidget* pages_;QMap<QString,QWidget*> page_widgets_;QWidget* center_;QWidget *sidebar_=nullptr,*sidebar_body_=nullptr,*sidebar_host_=nullptr,*quick_mc_;
    QWidget *quick_panel_=nullptr,*quick_body_=nullptr,*quick_host_=nullptr;int quick_width_=550;
    QHBoxLayout* body_layout_=nullptr;
    QGridLayout *top_layout_=nullptr,*monitor_layout_=nullptr;QWidget *navigation_=nullptr,*top_actions_=nullptr,*monitor_=nullptr,*monitor_results_=nullptr,*monitor_separator_=nullptr;bool top_wrapped_=false,monitor_compact_=false;
    QLineEdit* save_search_=nullptr;QLabel* save_empty_=nullptr;
    bool sidebar_compact_=false,sidebar_overlay_=false,quick_overlay_=false,sidebar_layout_active_=false,history_replaying_=false;
    quint64 history_reveal_generation_=0;AreaPage* area_page_=nullptr;
    QPushButton *save_action_=nullptr,*save_export_=nullptr,*open_result_=nullptr,*theme_button_=nullptr;QLabel *mode_label_,*elapsed_label_;ElidedLabel* result_label_;QList<ElidedLabel*> name_previews_;
    QString selected_save_,result_directory_,active_run_mode_;QElapsedTimer elapsed_;QTimer elapsed_timer_,cache_timer_;
    void request_cache_save();
    void apply_values(const Json&);void show_unread(const Json& saved);
    void layout_sidebar();void toggle_panel(bool right);void filter_saves();
    void replay_history(bool redo);void reveal_history(const HistoryEntry&);void reveal_quick(const HistoryEntry&);
    bool working()const;void stop_workers();
    void commit_focused_edit();
    void version_chosen(QComboBox*);
    void language_changed(QComboBox*);
    bool restart_application(bool launcher);
    Json defaults()const;
    // Update from a package ZIP, and the versions shown beside it.
    void refresh_versions();QFutureWatcher<QString>* update_worker_=nullptr;std::shared_ptr<std::atomic<bool>> update_cancel_;int update_progress_=-1;
    using UpdateJob=std::function<void(const QString& replaced,const std::shared_ptr<std::atomic<bool>>&,const std::function<void(double)>&)>;
    bool start_update(const PackageInfo&,UpdateJob);QString version_label(const QString& version,bool developer,bool latest,bool online)const;
    bool developer_versions_shown()const;void offer_update(bool asked);std::vector<OnlineItem> online_;struct OnlineResult{std::vector<OnlineItem> items;QString error;};QFutureWatcher<OnlineResult>* online_worker_=nullptr;std::shared_ptr<std::atomic<bool>> online_cancel_;
    bool restart_prepared_=false;
    void normalize_file_source(const QString&);QStringList normalize_file_sources();void show_file_fallback(const QStringList& keys,bool run=false);
    void apply_reference_file(const QString&,const QString&);
    size_t progress_job_=0;int progress_phase_=0;size_t progress_cases_completed_=0;quint64 run_generation_=0;
    // Values written by a design result, framed in blue until edited or changed. Kept in the user cache; loading settings clears them.
    std::map<std::string,Json> design_applied_;void refresh_design_marks();void clear_design_mark(const QString&);
    enum Design {VehicleFins,PayloadFins,DesignCount};
    // input: the state the result belongs to; applied: the one after it was taken over.
    struct DesignView {Json result=Json::object(),input=Json::object(),applied=Json::object();std::string fin="lower";ChoiceButtons* set=nullptr;QMap<QString,QLabel*> before,change;QPushButton *run=nullptr,*apply=nullptr,*export_button=nullptr;QLabel* status=nullptr;QProgressBar* progress=nullptr;QMap<QString,QLabel*> values;QWidget* preview=nullptr;QFutureWatcher<Json> *worker=nullptr,*export_worker=nullptr;std::shared_ptr<std::atomic<bool>> cancel;};
    DesignView designs_[DesignCount];CustomOutputList* custom_list_=nullptr;
    SilPage* sil_pages_[2]={};// Of the vehicle and of the payload.
    // Structure and control pages: what follows the bodies and their fin sets.
    StructureOutline* outline_=nullptr;std::map<std::string,Toggle*> fin_toggles_[2];QTimer structure_timer_;
    void body_node(QVBoxLayout*,const Json& node,const std::string& kind);void refresh_fins();void refresh_structure();void refresh_outline();std::array<std::optional<BodySummary>,2> summaries_;void show_outline();void show_sil(bool payload);SilPage* changed_sil_page();
    void drop_fields(QWidget* owner);void align_labels(QWidget* root);void fill_height(QScrollArea*);QString fin_label(const std::string& key)const;
    QWidget* custom_comparisons_=nullptr;
    void refresh_custom_comparisons();
    void refresh_input_validity();
    // Cross-field input errors by field key (the scalar range of each field is checked by the schema).
    QMap<QString,QStringList> input_context_errors();
    // The run inputs in error, by display name; empty when the run can start.
    QStringList run_input_errors(QStringList* lost=nullptr);
    // The path keys of the calculation inputs whose File choice has no readable file.
    static QStringList missing_files(const Json& state);
    QStringList input_error_names(const std::vector<std::string>& keys);QString input_error_message(const QStringList& names);
    void show_input_error(const QStringList& names);void show_calculation_error(const QString& message);void show_status_error(bool error);
    // The sign label before an uncertainty width: "±", or "+" for a width drawn on the positive side only.
    QMultiMap<QString,QPointer<QLabel>> variation_signs_;void refresh_variation_signs();QMultiMap<QString,QPointer<QLabel>> sigma_labels_;
    std::function<void(int,const QPoint&)> save_menu_;
    void build_design_page(QVBoxLayout*,int);void build_fin_design(QVBoxLayout*,bool payload);void choose_fin(bool payload,const std::string& id);void invalidate_design(const QString&);void design_apply(int);void design_export(int);void refresh_design(int);void refresh_fin_design(bool payload);bool design_current(int)const;bool design_matches(int,const Json& input)const;std::optional<FinOverlay> fin_overlay()const;
    void build_settings_page(QVBoxLayout*);void coordinate_picker(const QString&,const QString&);
    QWidget* custom_list(QWidget*);QWidget* output_files(QWidget*);
    // The output switches and their presets: the built-in ones, and those the user registered (shared by all vehicles).
    Json output_presets_;QString output_preset_name_;QList<QPointer<QComboBox>> output_choices_;
    QWidget* output_preset_choice(QWidget*,bool compact);void set_output_switches(const std::set<std::string>&,const std::string& target={});void refresh_output_presets();
    void register_output_preset(const QString& renamed={});void edit_output_presets(const std::function<void(Json&)>&);
    ReorderTable* custom_jobs_=nullptr;QLabel* custom_jobs_empty_=nullptr;
    QWidget* custom_jobs_panel(QWidget*);void refresh_custom_jobs();void edit_custom_job(const std::string& id={},const std::string& group={});void custom_job_menu(int,const QPoint&);
    std::vector<std::string> custom_rows_;// The run or group shown in each row.
    void enable_custom_row(int,bool);void fold_custom_group(int);void move_custom_row(int from,int group,int after);void add_custom_group();void delete_custom_row(const std::string& id);
    void design(int);
    QWidget* make_field(const QString&,QWidget*,const Json& node=Json::object(),bool compact=false);
    void render_nodes(QVBoxLayout*,const Json&,bool compact=false);
    void load_page(const QString&);void select_page(const QString&);void update_previews();void refresh_uncertainty();void sync_field(const QString&,QWidget* except=nullptr);
    void save_slot();void clear_save_selection();void update_save_action();void finish_run(const Json&);
    void build();QWidget* page(const QString&);void apply_state(const Json* previous=nullptr,QWidget* added=nullptr);void update_field(const QString&,const Json&);void refresh_enabled();void refresh_saves();Json ui_settings()const;bool debug_mode()const;void run();void progress(const Progress&);void apply_theme(const QString&);bool save_cache(bool notify=true);void import_state();void load_state(const QString&);void export_state();
};
}
