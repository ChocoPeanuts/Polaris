#pragma once
#include "GUI/widgets.hpp"
#include "Simulation/custom_run.hpp"
namespace polaris::desktop {
class CustomRunEditor:public QDialog {
public:
    CustomRunEditor(const StateSchema&,const Json& baseline,Json job,const Json& catalog,QWidget* parent=nullptr);
    Json result()const{return job_;}
private:
    QList<QPair<QString,QString>> all_choices_;QMap<QString,QStringList> categories_;
    const StateSchema& schema_;Json baseline_,job_;const Json& catalog_;DialogHistory* history_=nullptr;
    QLineEdit* name_;QComboBox* mode_;ReorderTable* rows_;QLabel* error_;
    Json output_state_;Toggle* override_output_;QWidget *output_body_,*output_files_=nullptr;QVBoxLayout* output_layout_;QMap<QString,Toggle*> output_toggles_;
    void build_output();void refresh_output();
    Json history_state();void restore_history(const Json&);
    void rebuild();void add();void save();QList<QPair<QString,QString>> choices(const std::string& current={})const;
};
}
