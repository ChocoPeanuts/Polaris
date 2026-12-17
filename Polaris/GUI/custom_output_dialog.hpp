#pragma once
#include "GUI/widgets.hpp"
namespace polaris::desktop {

class CustomOutputList:public QWidget {
public:
    CustomOutputList(QWidget*,const Json& metadata,const Json& catalog,std::function<Json()> state,std::function<void(const std::string&)> changed);
    void refresh();
private:
    const Json& metadata_;const Json& catalog_;std::function<Json()> state_;std::function<void(const std::string&)> changed_;
    ReorderTable* table_;QLabel* empty_;
    void edit(int=-1);void duplicate(int);void menu(int,const QPoint&);void store(const Json&);
};
class CustomEditor:public QDialog {
public:
    CustomEditor(Json spec,const Json& metadata,const Json& catalog,QWidget* parent=nullptr);
    Json result()const{return spec_;}
private:
    Json spec_;const Json& meta_;const Json& catalog_;DialogHistory* history_=nullptr;QLineEdit* name_;ChoiceButtons* format_;QComboBox *x_=nullptr,*csv_scope_=nullptr;QPlainTextEdit* text_=nullptr;
    QLineEdit *left_,*right_,*x_label_=nullptr;ReorderTable* rows_=nullptr;QWidget* contents_;QLabel *warning_,*error_;Toggle *interval_,*legend_;QComboBox *start_event_,*end_event_;QLineEdit *start_time_,*end_time_;
    // Axis rows are x, left, right; each has a label, an optional min/max and the axis unit.
    NumericEntry* ranges_[3][2]{};QLabel *range_units_[3]{},*axis_names_[3]{};Json axis_ranges()const;
    std::vector<std::pair<std::string,Toggle*>> csv_buttons_;bool left_auto_=true,right_auto_=true,x_auto_=true,updating_=false;
    void build();void rebuild_rows();void update_axes();void apply_csv_scope();void capture_draft();void save();void update_csv_count();QLabel* csv_count_=nullptr;
    Json history_state();void restore_history(const Json&);
    QList<QPair<QString,QString>> quantities(const std::string& scope,bool events=false)const;
    mutable QMap<QString,QList<QPair<QString,QString>>> quantity_choices_;
};
}
