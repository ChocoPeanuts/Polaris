// The output presets of the window: the built-in choices, the dropdown of the registered ones, and the switches they set.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
namespace polaris::desktop {
namespace {
Json* preset(Json& presets,const QString& name){for(auto& item:presets)if(item.at("name")==name.toStdString())return &item;return nullptr;}
// The switches of a registered preset that this version has.
std::set<std::string> preset_on(const Json& item,const Json& files){std::set<std::string> result;for(const auto& key:item.at("on"))if(files.contains(key.get<std::string>()))result.insert(key.get<std::string>());return result;}
}
QWidget* Window::output_preset_choice(QWidget* parent,bool compact){
    auto* combo=dropdown(parent,{},{},compact?130:170,false);combo->setObjectName("out.preset.registered");combo->setPlaceholderText(translated(catalog_,"#LOC_Output_Preset_Label"));combo->setProperty("chosen",false);combo->setProperty("registers",!compact);output_choices_<<combo;
    connect(combo,&QComboBox::activated,this,[this,combo,compact](int row){
        QScopedValueRollback<bool> origin(history_.quick,compact);
        if(row==int(output_presets_.size())){refresh_output_presets();register_output_preset();return;}
        output_preset_name_=combo->itemText(row);if(auto* item=preset(output_presets_,output_preset_name_))set_output_switches(preset_on(*item,output_["output"]["file_map"]));});
    choice_more(combo,[this,combo](int row,QMenu& menu){
        const auto name=combo->itemText(row);auto confirmed=[this,name](const char* message){return ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,message).replace("<<1>>",name));};
        menu.addAction(translated(catalog_,"#LOC_FileMgr_BtnSaveOverwrite"),this,[this,name,confirmed](){if(!confirmed("#LOC_Output_Preset_Overwrite_Message"))return;const auto switches=output_switches(state_,output_);output_preset_name_=name;
            edit_output_presets([&](Json& presets){auto* item=preset(presets,name);if(!item)return;Json on=Json::array();for(const auto& key:(*item)["on"])if(!output_["output"]["file_map"].contains(key.get<std::string>()))on.push_back(key);// Of a later version.
                for(const auto& key:switches)on.push_back(key);(*item)["on"]=std::move(on);});});
        menu.addAction(translated(catalog_,"#LOC_Button_Rename"),this,[this,name](){register_output_preset(name);});
        menu.addAction(translated(catalog_,"#LOC_Button_Delete"),this,[this,name,confirmed](){if(confirmed("#LOC_Output_Preset_Delete_Message"))edit_output_presets([&](Json& presets){for(size_t i=0;i<presets.size();++i)if(presets[i].at("name")==name.toStdString()){presets.erase(i);return;}});});});
    return combo;
}
void Window::edit_output_presets(const std::function<void(Json&)>& edit){
    try{output_presets_=storage_.edit_output_presets(edit);}catch(const std::exception& error){QMessageBox::warning(this,translated(catalog_,"#LOC_Error_SaveFailed"),error_text(catalog_,error.what()));}
    refresh_output_presets();
}
void Window::register_output_preset(const QString& renamed){
    const auto title=translated(catalog_,renamed.isEmpty()?"#LOC_Output_Preset_Register":"#LOC_Button_Rename");auto name=renamed;
    auto folded=[](const QString& text){return text.normalized(QString::NormalizationForm_KC).toCaseFolded();};
    while(true){
        bool accepted=false;name=QInputDialog::getText(this,title,translated(catalog_,"#LOC_Common_Name_Label"),QLineEdit::Normal,name,&accepted).trimmed();if(!accepted||name.isEmpty()||name==renamed)return;
        bool used=false;for(const char* key:{"#LOC_Output_Choice_Minimum","#LOC_Output_Choice_Standard","#LOC_Output_Choice_Full"})used|=folded(translated(catalog_,key))==folded(name);
        for(const auto& item:output_presets_){const auto other=QString::fromStdString(item.at("name").get<std::string>());used|=other!=renamed&&folded(other)==folded(name);}
        if(!used)break;QMessageBox::warning(this,title,translated(catalog_,"#LOC_Output_Preset_NameUsed"));
    }
    if(!renamed.isEmpty()){if(output_preset_name_==renamed)output_preset_name_=name;edit_output_presets([&](Json& presets){if(auto* item=preset(presets,renamed))(*item)["name"]=name.toStdString();});return;}
    output_preset_name_=name;edit_output_presets([&](Json& presets){presets.push_back({{"name",name.toStdString()},{"on",output_switches(state_,output_)}});});
}
void Window::set_output_switches(const std::set<std::string>& switches,const std::string& target){
    auto before=state_;const auto built_in=output_preset(switches,output_);state_["out.preset"]=built_in.empty()?"Custom":built_in;
    if(built_in.empty())for(const auto& item:output_["output"]["file_map"].items())state_[item.key()]=switches.count(item.key())>0;
    history_.commit(before,state_,target);apply_state(&before);refresh_output_presets();request_cache_save();
}
// Shows the preset that has exactly the switches that are on, and none otherwise.
void Window::refresh_output_presets(){
    const auto& files=output_["output"]["file_map"];const auto switches=output_switches(state_,output_);const auto built_in=output_preset(switches,output_);
    for(auto* widget:fields_.values("out.preset"))if(auto* choice=dynamic_cast<ChoiceButtons*>(widget))choice->setValue(QString::fromStdString(built_in));
    for(const auto& item:files.items())for(auto* widget:fields_.values(QString::fromStdString(item.key())))if(auto* toggle=qobject_cast<QToolButton*>(widget)){QSignalBlocker block(toggle);toggle->setChecked(switches.count(item.key())>0);}
    int row=-1;if(built_in.empty())for(int i=0;i<int(output_presets_.size());++i)if(preset_on(output_presets_[size_t(i)],files)==switches&&(row<0||output_presets_[size_t(i)].at("name")==output_preset_name_.toStdString()))row=i;
    output_choices_.removeAll(nullptr);
    for(const auto& combo:output_choices_){
        QSignalBlocker block(combo);combo->clear();for(const auto& item:output_presets_)combo->addItem(QString::fromStdString(item.at("name").get<std::string>()));
        // The quick panel only chooses.
        if(combo->property("registers").toBool()){combo->addItem("+ "+translated(catalog_,"#LOC_Output_Preset_Register"));combo->setItemData(combo->count()-1,true,choice_no_more_role);}else combo->setEnabled(!output_presets_.empty());
        combo->setCurrentIndex(row);combo->setToolTip(combo->currentText());
        if(combo->property("chosen").toBool()!=(row>=0)){combo->setProperty("chosen",row>=0);combo->style()->unpolish(combo);combo->style()->polish(combo);}combo->update();
    }
}
}
