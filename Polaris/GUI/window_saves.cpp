// Saved conditions, input files, and undo and redo.
#include "GUI/window_parts.hpp"
#include "GUI/messages.hpp"
#include "GUI/log.hpp"
#include <QTextBrowser>
#include <map>
namespace polaris::desktop {
void Window::refresh_saves(){
    WidgetUpdateGuard updates(saves_);QSignalBlocker block(saves_);auto selected=selected_save_;int scroll=saves_->verticalScrollBar()->value();
    QStringList ids;for(const auto& slot:store_.slots())ids<<QString::fromStdString(slot.at("id"));
    bool rebuild=saves_->property("slot_ids").toStringList()!=ids||saves_->rowCount()!=ids.size();
    if(rebuild){saves_->setRowCount(0);saves_->setRowCount(ids.size());saves_->setProperty("slot_ids",ids);}
    saves_->fixed_rows=store_.has_debug();int row=0,active=-1;for(const auto& slot:store_.slots()){
        const bool debug=slot.at("id")==StateStore::debug_id;auto name=debug?translated(catalog_,"#LOC_FileMgr_DebugSlot"):QString::fromStdString(slot.at("name"));if(rebuild){saves_->setItem(row,0,new QTableWidgetItem("≡"));saves_->setItem(row,1,new QTableWidgetItem(name));saves_->item(row,0)->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);if(debug)saves_->item(row,1)->setFlags(Qt::ItemIsSelectable|Qt::ItemIsEnabled);auto* more=more_button(saves_,catalog_);saves_->setCellWidget(row,2,centered_cell(more));connect(more,&QToolButton::clicked,this,[this,row,more](){save_menu_(row,more->mapToGlobal(QPoint(0,more->height())));});saves_->setRowHeight(row,ui_pixels(this,UiMetrics::row_height));}
        else if(saves_->item(row,1)->text()!=name)saves_->item(row,1)->setText(name);
        if(ids[row]==selected)active=row;++row;
    }
    if(active>=0){if(saves_->currentRow()!=active)saves_->setCurrentCell(active,1);store_.select(selected.toStdString());}else{selected_save_.clear();store_.select("");}
    update_save_action();filter_saves();saves_->verticalScrollBar()->setValue(scroll);
}
void Window::import_state(){auto path=QFileDialog::getOpenFileName(this,translated(catalog_,"#LOC_Button_Load"),{},"Polaris (*.json)");if(!path.isEmpty())load_state(path);}
void Window::load_state(const QString& path){try{auto input=schema_.extract(read_json(file_path(path)),file_path(path));if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_Dialog_LoadSave_Message")+"\n"+QFileInfo(path).fileName()))return;design_applied_.clear();newer_=Json::object();apply_values(schema_.complete(input,"settings",defaults()));show_unread(input);}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Error_LoadFailed"),error_text(catalog_,e.what()));}}
// The items of this version that the loaded data does not have, by page; those of the fin optimisation do not change a run.
void Window::show_unread(const Json& saved){
    auto keys=schema_.missing(saved,"settings");keys.erase(std::remove_if(keys.begin(),keys.end(),[](const std::string& key){return key.rfind("bw.",0)==0||key.rfind("payload.bw.",0)==0;}),keys.end());const auto read=schema_.readable(saved,"settings");for(bool payload:{false,true})if(fin_sets_unread(read,payload))keys.push_back(fin_list_key(payload));application_log("load",QString("%1 items at their initial values").arg(keys.size()));if(keys.empty())return;
    std::map<std::string,std::vector<std::string>> pages;for(const auto& key:keys)pages[schema_.field(key).value("page",std::string{})].push_back(key);QStringList lines;
    for(auto it=output_.at("pages").begin();it!=output_.at("pages").end();++it)if(auto found=pages.find(it.key());found!=pages.end())lines<<"<b>"+translated(catalog_,it.value().at("title_key")).toHtmlEscaped()+"</b><br>"+input_error_names(found->second).join(translated(catalog_,"#LOC_Common_ListSeparator")).toHtmlEscaped();
    QDialog dialog(this);dialog.setObjectName("unread.dialog");dialog.setWindowTitle(translated(catalog_,"#LOC_Dialog_Unread_Title"));dialog.resize(ui_pixels(this,520),ui_pixels(this,380));auto* layout=new QVBoxLayout(&dialog);layout->setContentsMargins(14,14,14,14);layout->setSpacing(10);
    auto* text=new QLabel(translated(catalog_,"#LOC_Dialog_Unread_Message"),&dialog);text->setWordWrap(true);layout->addWidget(text);
    auto* list=new QTextBrowser(&dialog);list->setObjectName("unread.list");list->setHtml(lines.join("<br><br>"));layout->addWidget(list,1);
    auto* row=new QHBoxLayout;row->addStretch();auto* ok=new QPushButton(translated(catalog_,"#LOC_Button_OK"),&dialog);connect(ok,&QPushButton::clicked,&dialog,&QDialog::accept);row->addWidget(ok);layout->addLayout(row);ui_spacing(&dialog);dialog.exec();
}
void Window::export_state(){auto path=QFileDialog::getSaveFileName(this,translated(catalog_,"#LOC_Button_Save"),{},"Polaris (*.json)");if(path.isEmpty())return;try{replace_json(file_path(path),schema_.payload(state_,application_version,"export"));}catch(const std::exception& e){QMessageBox::warning(this,translated(catalog_,"#LOC_Error_SaveFailed"),error_text(catalog_,e.what()));}}
void Window::filter_saves(){
    if(!saves_||!save_search_)return;
    auto normalize=[](const QString& text){return text.normalized(QString::NormalizationForm_KC).toCaseFolded();};
    auto words=normalize(save_search_->text()).split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);int matches=0;
    int current=saves_->currentRow();QSignalBlocker block(saves_);for(int row=0;row<saves_->rowCount();++row){auto* item=saves_->item(row,1);bool show=item&&(row>=saves_->fixed_rows||debug_mode());auto name=item?normalize(item->text()):QString{};for(const auto& word:words)show=show&&name.contains(word);saves_->setRowHidden(row,!show);if(show)++matches;if(auto* handle=saves_->item(row,0))handle->setText(words.isEmpty()&&row>=saves_->fixed_rows?"≡":QString{});}
    if(current>=0&&saves_->isRowHidden(current))clear_save_selection();
    save_empty_->setText(translated(catalog_,saves_->rowCount()>(debug_mode()?0:saves_->fixed_rows)?"#LOC_FileMgr_NoMatches":"#LOC_FileMgr_Empty"));save_empty_->setVisible(matches==0);
}
void Window::replay_history(bool redo){
    if(history_replaying_)return;++history_reveal_generation_;commit_focused_edit();auto value=redo?history_.redo():history_.undo();if(!value)return;
    QScopedValueRollback<bool> guard(history_replaying_,true);auto before=state_;state_.update(redo?value->after:value->before);
    for(auto it=value->after.begin();it!=value->after.end();++it)invalidate_design(QString::fromStdString(it.key()));
    apply_state(&before);request_cache_save();reveal_history(*value);
}
namespace {
void focus_field(QWidget* target){
    QWidget* focus=target;if(focus->focusPolicy()==Qt::NoFocus)for(auto* child:target->findChildren<QWidget*>())if(child->isVisible()&&child->isEnabled()&&child->focusPolicy()!=Qt::NoFocus){focus=child;break;}
    if(focus->isEnabled()&&focus->focusPolicy()!=Qt::NoFocus){focus->setFocus(Qt::OtherFocusReason);if(auto* line=qobject_cast<QLineEdit*>(focus))line->selectAll();}
    for(auto* parent=target->parentWidget();parent;parent=parent->parentWidget())if(auto* scroll=qobject_cast<QScrollArea*>(parent)){if(scroll->widget()->layout())scroll->widget()->layout()->activate();scroll->ensureWidgetVisible(target,ui_pixels(target,24),ui_pixels(target,24));}
}
}
// What was entered in the quick run panel is shown there, and the page stays.
void Window::reveal_quick(const HistoryEntry& entry){
    if(quick_body_->isHidden())toggle_panel(true);
    const auto key=QString::fromStdString(!entry.target.empty()?entry.target:entry.after.contains("out.preset")?std::string("out.preset"):entry.after.begin().key());
    QTimer::singleShot(0,this,[this,key,generation=++history_reveal_generation_](){
        if(generation!=history_reveal_generation_)return;
        for(auto* field:fields_.values(key))if(quick_panel_->isAncestorOf(field)&&field->isVisible()){focus_field(field);return;}
    });
}
void Window::reveal_history(const HistoryEntry& entry){
    if(entry.quick){reveal_quick(entry);return;}
    if(entry.after.size()!=1&&!(entry.after.size()==2&&(entry.after.contains(fin_off_key(false))||entry.after.contains(fin_off_key(true)))))return; // Bulk actions preserve the current page and scroll position.
    QString key=QString::fromStdString(entry.target);
    if(key.startsWith("sil.")||(key.isEmpty()&&QString::fromStdString(entry.after.begin().key()).startsWith("sil."))){if(auto* sil=changed_sil_page())show_sil(sil==sil_pages_[1]);return;}
    if(const auto list=entry.after.begin().key();list==fin_list_key(false)||list==fin_list_key(true)||list==fin_off_key(false)||list==fin_off_key(true)){// One changed field of one set, on or off, otherwise the switch of the set.
        const bool payload=list.rfind("payload.",0)==0,off=list==fin_off_key(payload);key=QString::fromStdString(list);Json one,other;one[fin_list_key(payload)]=entry.before.at(list);other[fin_list_key(payload)]=entry.after.at(list);const auto a=fin_sets(one,payload),b=fin_sets(other,payload);int count=0;std::string found;
        auto held=[](const Json& sets,const std::string& id)->const Json*{for(const auto& set:sets)if(set.at("id")==id)return &set;return nullptr;};
        for(const auto& id:fin_set_ids()){auto *old=held(*a,id),*now=held(*b,id);static const Json untouched=Json::object();if(off&&now&&!old)old=&untouched;if(off&&old&&!now)now=&untouched;if(!old!=!now){++count;found=fin_key(payload,id,"count");}
            if(old&&now)for(auto it=fin_schema().fields().begin();it!=fin_schema().fields().end();++it)if(fin_value(*old,it.key())!=fin_value(*now,it.key())){++count;found=fin_key(payload,id,it.key());}}
        if(count==1)key=QString::fromStdString(found);}
    if(key.isEmpty()||!setting_defined(schema_,key.toStdString()))for(auto it=entry.after.begin();it!=entry.after.end();++it){auto candidate=QString::fromStdString(it.key());if(schema_.has_field(candidate.toStdString())){key=candidate;break;}}
    auto pageName=setting_defined(schema_,key.toStdString())?QString::fromStdString(setting_field(schema_,key.toStdString()).value("page",std::string{})):QString{};if(key.endsWith("/angle_width"))pageName="uncertainty";if(!page_widgets_.contains(pageName))return;select_page(pageName);auto generation=++history_reveal_generation_;
    QTimer::singleShot(0,this,[this,key,pageName,generation](){
        if(generation!=history_reveal_generation_||pages_->currentWidget()!=page_widgets_.value(pageName))return;
        auto* page=page_widgets_.value(pageName);QWidget* target=nullptr;
        for(auto* field:fields_.values(key))if(page->isAncestorOf(field)){target=field;break;}
        if(const auto fin=fin_key(key.toStdString());!target&&fin)target=page->findChild<QWidget*>(QString::fromStdString(fin_key(fin->payload,fin->id,"on")));
        if(!target)return;
        for(auto* ancestor=target->parentWidget();ancestor;ancestor=ancestor->parentWidget())if(auto* sections=dynamic_cast<ComponentSections*>(ancestor))sections->reveal(target);
            else if(auto* tabs=qobject_cast<QTabWidget*>(ancestor))for(int i=0;i<tabs->count();++i)if(tabs->widget(i)->isAncestorOf(target))tabs->setCurrentIndex(i);
        // A restored option may hide its dependent inputs. Show its controller without changing any restored value.
        if(!target->isVisible())for(auto* parent=target->parentWidget();parent&&parent!=page&&!target->isVisible();parent=parent->parentWidget()){
        auto controller=parent->property("visible_by").toString();if(controller.isEmpty())controller=parent->property("history_controller").toString();if(!controller.isEmpty())for(auto* field:fields_.values(controller))if(field->isVisible()&&page->isAncestorOf(field)){target=field;break;}
        }
        if(!target->isVisible())return;
        focus_field(target);
    });
}
void Window::clear_save_selection(){saves_->clearSelection();saves_->setCurrentIndex(QModelIndex{});saves_->viewport()->update();selected_save_.clear();store_.select("");update_save_action();request_cache_save();}
void Window::update_save_action(){if(save_action_)save_action_->setText(translated(catalog_,selected_save_.isEmpty()?"#LOC_Button_New":"#LOC_FileMgr_BtnSaveOverwrite"));if(save_export_)save_export_->setEnabled(selected_save_!=StateStore::debug_id);}
void Window::save_slot(){if(!selected_save_.isEmpty()){if(!ui_confirm(this,catalog_,translated(catalog_,"#LOC_Dialog_Confirm_Title"),translated(catalog_,"#LOC_Dialog_OverwriteSave_Message")))return;store_.overwrite(selected_save_.toStdString(),state_,newer_);}else{bool ok;auto name=QInputDialog::getText(this,translated(catalog_,"#LOC_FileMgr_Title"),translated(catalog_,"#LOC_Common_Name_Label"),QLineEdit::Normal,translated(catalog_,"#LOC_FileMgr_DefaultSaveName"),&ok);if(!ok||name.trimmed().isEmpty())return;selected_save_=QString::fromStdString(store_.add(name.trimmed().toStdString(),state_,newer_));}refresh_saves();save_cache();}
}
