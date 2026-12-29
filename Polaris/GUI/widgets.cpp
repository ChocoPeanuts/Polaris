#include "GUI/widgets.hpp"
#include <QCheckBox>
#include <QClipboard>
#include <QScreen>
#include <QScrollBar>
#include <QTextCursor>
#include <set>
#include <QListWidget>
#include <QWidgetAction>
#include <QStyleOptionMenuItem>
#include "Output/writer.hpp"
#include "Simulation/fin_sets.hpp"
#include <QPainter>
#include <QPainterPath>
#include <QStylePainter>
#include <QStyleOptionToolButton>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QLabel>
#include <QPushButton>
#include <QApplication>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QTimer>
#include <QElapsedTimer>
#include <QEasingCurve>
#include <cmath>
#include <QCursor>
#include <QToolTip>
#include <QTextLayout>
#include <QHelpEvent>
#include <QDynamicPropertyChangeEvent>
#include <QAbstractItemView>
#include <QKeyEvent>
#include <QDateTime>
#include <QGridLayout>
#include <QCalendarWidget>
#include <QIntValidator>
#include <QStyledItemDelegate>
#include <QMenu>
#include <QActionGroup>
#include <QInputMethodEvent>
#include <QFocusEvent>
#include <QContextMenuEvent>
#include <sstream>
#include <iomanip>
#include <locale>
#include <QAbstractSpinBox>
namespace polaris::desktop {
void StableProgressBar::paintEvent(QPaintEvent*){QPainter painter(this);auto area=rect().adjusted(0,0,-1,-1);painter.setPen(palette().color(QPalette::Mid));painter.setBrush(palette().color(QPalette::Base));painter.drawRect(area);auto fill=area.adjusted(1,1,-1,-1);double fraction=maximum()>minimum()?std::clamp(double(value()-minimum())/double(maximum()-minimum()),0.,1.):0.;fill.setWidth(int(std::round(fill.width()*fraction)));painter.fillRect(fill,palette().color(QPalette::Highlight));}
namespace {
// Switches in two columns; the labels wrap, so the pane never needs more width than it has.
class OutputChoices:public QWidget {
public:
    explicit OutputChoices(QWidget* parent):QWidget(parent),grid_(new QGridLayout(this)){grid_->setContentsMargins(8,0,8,0);grid_->setHorizontalSpacing(18);grid_->setVerticalSpacing(6);for(int i=0;i<columns;++i)grid_->setColumnStretch(i,1);setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);}
    void add(QWidget* cell){grid_->addWidget(cell,count_/columns,count_%columns);++count_;}
    QSize minimumSizeHint()const override{auto size=QWidget::minimumSizeHint();size.setWidth(0);return size;}
private:
    static constexpr int columns=2;QGridLayout* grid_;int count_=0;
};
}

QWidget* output_file_groups(QWidget* parent,const app::StateSchema& schema,const Json& metadata,const Json& catalog,const QStringList& modes,
    const std::function<void(const std::string&,Toggle*)>& setup,
    const std::function<void(QVBoxLayout*,const std::string&,const std::string&)>& extra){
    auto* pane=new QWidget(parent);pane->setObjectName("output.all_modes");auto* layout=new QVBoxLayout(pane);layout->setContentsMargins(4,24,4,36);layout->setSpacing(36);
    auto group=[&](QWidget* owner,const QString& title,int padding){auto* box=new QGroupBox(title,owner);auto* content=new QVBoxLayout(box);content->setContentsMargins(padding,padding+10,padding,padding);content->setSpacing(6);return box;};
    auto switches=[&](QWidget* owner,const Json& entries){auto* area=new OutputChoices(owner);for(const auto& entry:entries){auto key=entry[1].get<std::string>();auto* cell=new QWidget(area);auto* row=new QHBoxLayout(cell);row->setContentsMargins(0,0,0,0);row->setSpacing(6);auto* toggle=new Toggle(cell,true);toggle->setObjectName(QString::fromStdString(key));setup(key,toggle);row->addWidget(toggle);auto* label=new QLabel(translated(catalog,schema.field(key).at("label_key")),cell);label->setToolTip(translated(catalog,schema.field(key).value("tooltip_key",std::string{})));label->setWordWrap(true);label->setMinimumWidth(0);label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);row->addWidget(label,1);area->add(cell);}static_cast<QVBoxLayout*>(owner->layout())->addWidget(area);return area;};
    // Files of the vehicle and of the payload apart, below those of the whole flight.
    auto by_body=[&](QGroupBox* card,const Json& entries){
        const auto& shared=metadata.at("output").at("shared_files");Json parts[3]={Json::array(),Json::array(),Json::array()};
        for(const auto& entry:entries){const auto file=entry[0].get<std::string>();parts[file.find("payload_")!=std::string::npos?2:std::find(shared.begin(),shared.end(),file)!=shared.end()?0:1].push_back(entry);}
        if(parts[2].empty()){switches(card,entries);return;}
        for(int i:{0,1,2}){if(parts[i].empty())continue;if(i){auto* name=new QLabel(translated(catalog,i==1?"#LOC_Common_Vehicle_Label":"#LOC_Common_Payload_Label"),card);name->setProperty("muted",true);name->setContentsMargins(8,i==1&&parts[0].empty()?0:8,0,0);card->layout()->addWidget(name);}switches(card,parts[i]);}};
    auto* common=group(pane,translated(catalog,"#LOC_Common_Shared_Label"),12);layout->addWidget(common);auto* commonChoices=switches(common,metadata.at("output").at("common_groups"));auto* debug=new QWidget(commonChoices);auto* dr=new QHBoxLayout(debug);dr->setContentsMargins(8,0,8,4);auto* toggle=new Toggle(debug,true);toggle->setChecked(app::developer_version());toggle->setEnabled(false);toggle->setObjectName("output.debug");dr->addWidget(toggle);auto* dl=new QLabel(translated(catalog,"#LOC_Output_DebugLog_Label"),debug);dl->setToolTip(translated(catalog,"#LOC_Output_DebugLog_Tooltip"));dr->addWidget(dl);dr->addStretch();commonChoices->add(debug);
    for(const auto& value:modes){auto mode=value.toStdString();auto key=mode=="Single"?"#LOC_Common_Single_Label":mode=="Grid"?"#LOC_Common_Grid_Label":mode=="Custom"?"#LOC_Common_Custom_Label":"#LOC_Common_MonteCarlo_Label";auto* major=group(pane,translated(catalog,key),12);major->setObjectName("output.mode."+value);layout->addWidget(major);
        for(const auto& category:metadata.at("output").at("mode_groups").at(mode)){auto title=category[0].get<std::string>();if(title=="Input"){switches(major,category[1]);continue;}auto* card=group(major,translated(catalog,"#LOC_Output_Group_"+title+"_Title"),8);auto* content=static_cast<QVBoxLayout*>(major->layout());content->addWidget(card);by_body(card,category[1]);if(extra)extra(static_cast<QVBoxLayout*>(card->layout()),mode,title);
            if(mode=="Single"&&title=="Animation"){auto* custom=group(major,translated(catalog,"#LOC_Common_CustomOutput_Label"),8);content->addWidget(custom);if(extra)extra(static_cast<QVBoxLayout*>(custom->layout()),mode,"CustomOutput");}
        }
    }return pane;
}
void settle_layouts(QWidget* changed){
    for(auto* widget:changed->findChildren<QWidget*>())widget->ensurePolished();ui_controls(changed);// New inputs have their final font and height only now.
    auto pending=[](){QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);};pending();
    // A tab widget has no layout that would pass a new height on, so each widget on the way out is told.
    for(auto* widget=changed;widget&&!widget->isWindow();widget=widget->parentWidget()){if(auto* layout=widget->layout()){layout->invalidate();layout->activate();}widget->updateGeometry();}
    pending();
}
QString translated(const Json& catalog,const std::string& key){static const std::string count_unit="#LOC_Common_CountUnit";auto* entry=resource_member(catalog,key=="枚"?count_unit:key);return QString::fromUtf8((entry?entry->get_ref<const std::string&>():key).c_str());}
int ui_pixels(const QWidget* widget,int pixels){return qRound(pixels/std::max(.25,widget->devicePixelRatioF()));}
int ui_control_height(const QWidget* widget){return std::max(ui_pixels(widget,UiMetrics::control_height),QFontMetrics(QFont("Yu Gothic UI",10)).height()+ui_pixels(widget,8));}
int ui_numeric_width(const QWidget* widget){int characters=widget->property("numeric_characters").isValid()?std::clamp(widget->property("numeric_characters").toInt(),3,40):12;return QFontMetrics(QFont("Yu Gothic UI",10)).horizontalAdvance(QString(characters,'0'))+ui_pixels(widget,14);}
namespace {
// Qt elides with U+2026; Polaris shows three dots, reserving their extra width.
QString elide_dots(const QFontMetrics& metrics,const QString& text,int available){if(metrics.horizontalAdvance(text)<=available)return text;auto ellipsis=QString(QChar(0x2026));int extra=std::max(0,metrics.horizontalAdvance("...")-metrics.horizontalAdvance(ellipsis));auto shown=metrics.elidedText(text,Qt::ElideRight,std::max(0,available-extra));if(shown.endsWith(ellipsis)){shown.chop(1);shown+="...";}return shown;}
}
ElidedLabel::ElidedLabel(QWidget* parent,const QString& tooltip):QLabel(parent),tooltip_(tooltip){setTextFormat(Qt::PlainText);setWordWrap(false);setMinimumWidth(0);setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);refresh();}
void ElidedLabel::setText(const QString& text){auto tip=tooltip_.isEmpty()?text:tooltip_+(text.isEmpty()?QString{}:"\n"+text);if(full_text_==text&&toolTip()==tip)return;full_text_=text;setToolTip(tip);refresh();}
void ElidedLabel::refresh(){auto metrics=fontMetrics();setFixedHeight(metrics.height());QLabel::setText(elide_dots(metrics,full_text_,contentsRect().width()));}
StatusLabel::StatusLabel(QWidget* parent,int max_lines):QLabel(parent),max_lines_(std::max(1,max_lines)){setTextFormat(Qt::PlainText);setWordWrap(false);setMinimumWidth(0);setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);}
void StatusLabel::setText(const QString& text){full_text_=text;refresh();}
void StatusLabel::refresh(){
    // Break the text into lines the way a word-wrapped label would (explicit line breaks kept), then show the first max_lines lines
    // with the remainder of the last one joined and elided. The label itself does not wrap, so the shown lines are exactly these.
    QString text=full_text_;text.replace("\r\n","\n");const int width=std::max(1,contentsRect().width());
    QTextLayout layout(QString(text).replace('\n',QChar::LineSeparator),font());QTextOption option;option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);layout.setTextOption(option);
    QList<int> starts;layout.beginLayout();for(auto line=layout.createLine();line.isValid();line=layout.createLine()){line.setLineWidth(width);starts<<line.textStart();}layout.endLayout();
    auto trimmed=[](QString part){while(!part.isEmpty()&&(part.back()=='\n'||part.back().isSpace()))part.chop(1);return part;};
    QStringList shown;bool cut=starts.size()>max_lines_;
    for(int i=0;i<std::min<int>(starts.size(),max_lines_);++i){bool last=cut&&i==max_lines_-1;int end=last||i+1>=starts.size()?text.size():starts[i+1];auto part=trimmed(text.mid(starts[i],end-starts[i]));
        if(last)part=elide_dots(fontMetrics(),part.replace('\n'," / "),width);shown<<part;}
    QLabel::setText(shown.join('\n'));setToolTip(cut?full_text_:QString{});
}
static bool changes_font(const QEvent* event){return event->type()==QEvent::FontChange||event->type()==QEvent::StyleChange||event->type()==QEvent::DevicePixelRatioChange;}
void StatusLabel::resizeEvent(QResizeEvent* event){QLabel::resizeEvent(event);refresh();}
void StatusLabel::changeEvent(QEvent* event){QLabel::changeEvent(event);if(changes_font(event))refresh();}
void ElidedLabel::resizeEvent(QResizeEvent* event){QLabel::resizeEvent(event);refresh();}
void ElidedLabel::changeEvent(QEvent* event){QLabel::changeEvent(event);if(changes_font(event))refresh();}
namespace {
class InputInteractionFilter:public QObject {
public:using QObject::QObject;
protected:bool eventFilter(QObject* watched,QEvent* event)override{
    if(event->type()==QEvent::FocusIn)if(auto* entry=qobject_cast<QLineEdit*>(watched);entry&&!entry->isReadOnly())QTimer::singleShot(0,entry,[entry](){if(entry->hasFocus())entry->selectAll();});
    if(event->type()==QEvent::MouseButtonPress){
        auto* entry=qobject_cast<QLineEdit*>(QApplication::focusWidget());auto* target=qobject_cast<QWidget*>(watched);
        // Menus keep the originating editor's selection until an action is chosen.
        if(entry&&target&&target->window()->windowType()!=Qt::Popup){
            QWidget* field=entry;if(qobject_cast<QComboBox*>(entry->parentWidget())||qobject_cast<QAbstractSpinBox*>(entry->parentWidget()))field=entry->parentWidget();
            if(target!=field&&!field->isAncestorOf(target))entry->clearFocus();
        }
    }
    if(event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress){auto* key=static_cast<QKeyEvent*>(event);if(history_command(*key)<0&&(key->matches(QKeySequence::Undo)||key->matches(QKeySequence::Redo)||(key->key()==Qt::Key_Z&&key->modifiers()==(Qt::ControlModifier|Qt::ShiftModifier)))){event->accept();return true;}}
    return false;
}
};
class ControlSizeWatcher:public QObject {
public:explicit ControlSizeWatcher(QWidget* widget):QObject(widget){widget->installEventFilter(this);if(auto* entry=qobject_cast<QLineEdit*>(widget))connect(entry,&QLineEdit::returnPressed,entry,[entry](){QTimer::singleShot(0,entry,[entry](){entry->clearFocus();});});}
protected:bool eventFilter(QObject* watched,QEvent* event)override{
    if(event->type()==QEvent::ToolTip)if(auto* entry=dynamic_cast<NumericEntry*>(watched))entry->refreshValidity();
    if(event->type()==QEvent::Polish||event->type()==QEvent::Show||event->type()==QEvent::StyleChange||event->type()==QEvent::FontChange||event->type()==QEvent::DevicePixelRatioChange){auto* widget=static_cast<QWidget*>(watched);if(!widget->property("ui_size_pending").toBool()){widget->setProperty("ui_size_pending",true);QTimer::singleShot(0,widget,[widget](){widget->setProperty("ui_size_pending",false);ui_controls(widget);});}}return false;
}
};
}
void ui_controls(QWidget* root){
    if(!qApp->findChild<QObject*>("polaris.input.interactions",Qt::FindDirectChildrenOnly)){QApplication::setEffectEnabled(Qt::UI_AnimateTooltip,false);QApplication::setEffectEnabled(Qt::UI_FadeTooltip,false);auto* interactions=new InputInteractionFilter(qApp);interactions->setObjectName("polaris.input.interactions");qApp->installEventFilter(interactions);}
    auto controls=root->findChildren<QWidget*>();controls.prepend(root);
    for(auto* control:controls){
        bool calendar=false;for(auto* parent=control->parentWidget();parent;parent=parent->parentWidget())if(qobject_cast<QCalendarWidget*>(parent)){calendar=true;break;}if(calendar)continue;
        if((qobject_cast<QLineEdit*>(control)||qobject_cast<QComboBox*>(control)||qobject_cast<QPushButton*>(control)||qobject_cast<QToolButton*>(control)||dynamic_cast<ChoiceButtons*>(control)||dynamic_cast<DateTimeInput*>(control))&&!control->property("ui_size_watched").toBool()){control->setProperty("ui_size_watched",true);new ControlSizeWatcher(control);}
        if(dynamic_cast<ChoiceButtons*>(control)||dynamic_cast<DateTimeInput*>(control)){control->setFixedHeight(ui_control_height(control));continue;}
        if(auto* toggle=dynamic_cast<Toggle*>(control)){toggle->setFixedSize(toggle->sizeHint());continue;}
        if(auto* reference=dynamic_cast<ReferenceButton*>(control)){reference->setFixedSize(reference->sizeHint());continue;}
        if(auto* combo=qobject_cast<QComboBox*>(control)){combo->setFixedHeight(ui_control_height(control));continue;}
        if(auto* entry=qobject_cast<QLineEdit*>(control)){
            if(qobject_cast<QComboBox*>(entry->parentWidget())||qobject_cast<QAbstractSpinBox*>(entry->parentWidget()))continue;
            entry->setFixedHeight(ui_control_height(control));if(dynamic_cast<NumericEntry*>(entry)||entry->property("numeric_control").toBool())entry->setFixedWidth(ui_numeric_width(control));continue;
        }
        if(auto* button=qobject_cast<QPushButton*>(control)){
            if(button->property("workflow_item").toBool())continue;
            if(button->property("primary").toBool()||button->property("top_action").toBool()){button->setFixedHeight(std::max(ui_pixels(control,42),ui_control_height(control))+ui_pixels(control,button->property("extra_height").toInt()));continue;}
            button->setFixedHeight(ui_control_height(control)+ui_pixels(control,button->property("extra_height").toInt()));int width=std::max(ui_pixels(control,UiMetrics::button_width),button->sizeHint().width()+ui_pixels(control,4));
            if(button->minimumWidth()==button->maximumWidth())button->setFixedWidth(width);else button->setMinimumWidth(width);continue;
        }
        if(auto* button=qobject_cast<QToolButton*>(control)){
            if(button->property("more").toBool())button->setFixedSize(ui_pixels(control,UiMetrics::action_size),ui_control_height(control));
            else if(button->property("choice").toBool())button->setFixedHeight(ui_control_height(control));
        }
    }
}
QString ui_style(const QString& original,const QWidget* widget){QString result;int start=0;auto matches=QRegularExpression("(\\d+(?:\\.\\d+)?)px").globalMatch(original);while(matches.hasNext()){auto match=matches.next();result+=original.mid(start,match.capturedStart()-start)+QString::number(match.captured(1).toDouble()/widget->devicePixelRatioF(),'g',6)+"px";start=match.capturedEnd();}return result+original.mid(start);}
void ui_spacing(QWidget* widget){ui_controls(widget);for(auto* layout:widget->findChildren<QLayout*>()){auto* parent=layout->parentWidget();if(!parent)continue;if(!layout->property("ui_margins").isValid()){auto m=layout->contentsMargins();layout->setProperty("ui_margins",QVariantList{m.left(),m.top(),m.right(),m.bottom()});layout->setProperty("ui_spacing",layout->spacing());if(auto* grid=qobject_cast<QGridLayout*>(layout)){layout->setProperty("ui_horizontal",grid->horizontalSpacing());layout->setProperty("ui_vertical",grid->verticalSpacing());}}auto m=layout->property("ui_margins").toList();layout->setContentsMargins(ui_pixels(parent,m[0].toInt()),ui_pixels(parent,m[1].toInt()),ui_pixels(parent,m[2].toInt()),ui_pixels(parent,m[3].toInt()));int spacing=layout->property("ui_spacing").toInt();if(spacing>=0)layout->setSpacing(ui_pixels(parent,spacing));if(auto* grid=qobject_cast<QGridLayout*>(layout)){int h=layout->property("ui_horizontal").toInt(),v=layout->property("ui_vertical").toInt();if(h>=0)grid->setHorizontalSpacing(ui_pixels(parent,h));if(v>=0)grid->setVerticalSpacing(ui_pixels(parent,v));}for(int i=0;i<layout->count();++i)if(auto* spacer=layout->itemAt(i)->spacerItem()){auto key="ui_spacer_"+QByteArray::number(i);if(!layout->property(key.constData()).isValid())layout->setProperty(key.constData(),QVariantList{spacer->sizeHint().width(),spacer->sizeHint().height()});auto size=layout->property(key.constData()).toList();spacer->changeSize(ui_pixels(parent,size[0].toInt()),ui_pixels(parent,size[1].toInt()),spacer->sizePolicy().horizontalPolicy(),spacer->sizePolicy().verticalPolicy());}layout->invalidate();}if(auto* history=dynamic_cast<DialogHistory*>(widget->window()->findChild<QObject*>("dialog.history",Qt::FindDirectChildrenOnly)))history->watch();}
bool ui_confirm(QWidget* parent,const Json& catalog,const QString& title,const QString& message,const QString& accept,const QString& reject,const QString& option,bool* checked){QDialog dialog(parent);dialog.setWindowTitle(title);auto* layout=new QVBoxLayout(&dialog);layout->setContentsMargins(14,14,14,14);layout->setSpacing(14);auto* label=new QLabel(message,&dialog);label->setWordWrap(true);label->setMaximumWidth(ui_pixels(&dialog,440));layout->addWidget(label);
    QCheckBox* box=nullptr;if(checked){box=new QCheckBox(option,&dialog);box->setObjectName("confirm.option");box->setChecked(*checked);layout->addWidget(box);}auto* row=new QHBoxLayout;row->setSpacing(12);auto* ok=new QPushButton(accept.isEmpty()?translated(catalog,"#LOC_Button_OK"):accept,&dialog);auto* cancel=new QPushButton(reject.isEmpty()?translated(catalog,"#LOC_Button_Cancel"):reject,&dialog);ok->setDefault(true);row->addWidget(ok,1);row->addWidget(cancel,1);layout->addLayout(row);QObject::connect(ok,&QPushButton::clicked,&dialog,&QDialog::accept);QObject::connect(cancel,&QPushButton::clicked,&dialog,&QDialog::reject);ui_spacing(&dialog);const bool accepted=dialog.exec()==QDialog::Accepted;if(box)*checked=box->isChecked();return accepted;}
namespace {
class CardDelegate:public QStyledItemDelegate {
public:explicit CardDelegate(QTableWidget* table):QStyledItemDelegate(table),table_(table){}
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{
        const auto colors=qApp->palette();auto* reorder=dynamic_cast<ReorderTable*>(table_);bool selected=(reorder&&(reorder->reorderRow()==index.row()||reorder->editingRow()==index.row()))||(table_->selectionMode()!=QAbstractItemView::NoSelection&&table_->selectionModel()->isSelected(index));
        const int row=index.row(),indent=reorder?reorder->indent(row):0;const bool target=reorder&&reorder->groupUnderRow()==row;
        auto rect=QRect(1+indent,option.rect.y()+ui_pixels(table_,2),table_->viewport()->width()-3-indent,option.rect.height()-ui_pixels(table_,4));// One pixel inside: a line on the very edge is cut off at fractional display scales.
        painter->save();painter->setClipRect(option.rect);painter->setPen(selected||target?colors.color(QPalette::Highlight):option.palette.color(QPalette::Mid));painter->setBrush(selected?colors.color(QPalette::Highlight):option.palette.color(QPalette::Button));painter->drawRect(rect);painter->restore();
        auto text=option;text.state&=~(QStyle::State_Selected|QStyle::State_HasFocus);text.backgroundBrush=Qt::NoBrush;if(selected){text.palette.setColor(QPalette::Text,colors.color(QPalette::HighlightedText));text.palette.setColor(QPalette::WindowText,colors.color(QPalette::HighlightedText));}
        if(reorder&&!reorder->outline.empty()){if(reorder->outline[size_t(row)].off)text.state&=~QStyle::State_Enabled;if(index.column()==2)text.rect=textRect(option.rect,row);
            // The grip of a member lies below the second column.
            if(indent&&index.column()==0)return;if(indent&&index.column()==1){auto grip=text;grip.rect=QRect(indent,option.rect.y(),table_->columnWidth(0),option.rect.height());QStyledItemDelegate::paint(painter,grip,index.siblingAtColumn(0));return;}}
        QStyledItemDelegate::paint(painter,text,index);
    }
    void updateEditorGeometry(QWidget* editor,const QStyleOptionViewItem& option,const QModelIndex& index)const override{auto text=option;text.rect=textRect(option.rect,index.row());QStyledItemDelegate::updateEditorGeometry(editor,text,index);}
private:QTableWidget* table_;
    QRect textRect(QRect rect,int row)const{if(auto* reorder=dynamic_cast<ReorderTable*>(table_))rect.adjust(reorder->indent(row)+reorder->lead(row),0,-reorder->tail(row),0);return rect;}
};
class InputLabelTips:public QObject {
public:InputLabelTips(QLabel* label,QWidget* field):QObject(label),label_(label),base_(label->toolTip()){
    auto entries=field->findChildren<QLineEdit*>();if(auto* entry=qobject_cast<QLineEdit*>(field))entries.prepend(entry);for(auto* entry:entries){entries_.push_back(entry);entry->installEventFilter(this);connect(entry,&QLineEdit::textChanged,this,[this](){refresh();});}refresh();
}
protected:bool eventFilter(QObject* watched,QEvent* event)override{if(watched!=label_&&event->type()==QEvent::DynamicPropertyChange){auto name=static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName();if(name=="validation_tip"||name=="full_value_tip")refresh();}return false;}
private:QLabel* label_;QString base_;QList<QPointer<QLineEdit>> entries_;
    void refresh(){QStringList tips;if(!base_.isEmpty())tips<<base_;for(const auto& entry:entries_)if(entry){auto error=entry->property("validation_tip").toString();if(!error.isEmpty())tips<<error;if(entry->property("full_value_tip").toBool()&&!entry->text().isEmpty())tips<<entry->text();}tips.removeDuplicates();auto tip=tips.join('\n');if(label_->toolTip()!=tip)label_->setToolTip(tip);}
};
}
void ui_cards(QTableWidget* table){table->setItemDelegate(new CardDelegate(table));auto palette=table->palette();palette.setColor(QPalette::Base,palette.color(QPalette::Window));table->setPalette(palette);table->setStyleSheet("QTableWidget {border:none;background:transparent;}");QObject::connect(table->selectionModel(),&QItemSelectionModel::selectionChanged,table,[table](){table->viewport()->update();});}
void input_label_tooltips(QLabel* label,QWidget* field){new InputLabelTips(label,field);QWidget* control=field;if(control->focusPolicy()==Qt::NoFocus)for(auto* child:field->findChildren<QWidget*>())if(child->focusPolicy()!=Qt::NoFocus){control=child;break;}if(control->focusPolicy()!=Qt::NoFocus){label->setBuddy(control);if(control->accessibleName().isEmpty())control->setAccessibleName(label->text());}}
QWidget* centered_cell(QWidget* control,Qt::Alignment alignment){auto* cell=new QWidget(control->parentWidget());auto* layout=new QHBoxLayout(cell);layout->setContentsMargins(0,0,0,0);layout->addWidget(control,0,alignment);return cell;}
namespace {
// The "…" glyph sits on the text baseline, so it rendered below the row centre. Draw the three dots at the button centre instead.
class MoreButton:public QToolButton {
public:using QToolButton::QToolButton;
protected:void paintEvent(QPaintEvent*)override{QPainter p(this);p.setRenderHint(QPainter::Antialiasing);p.setPen(Qt::NoPen);p.setBrush(palette().color(isEnabled()?QPalette::Active:QPalette::Disabled,QPalette::ButtonText));
    const double r=ui_pixels(this,2)*(underMouse()?1.15:1.),gap=ui_pixels(this,6);const QPointF c=QRectF(rect()).center();for(int i=-1;i<=1;++i)p.drawEllipse(c+QPointF(i*gap,0),r,r);}
};
}
QToolButton* remove_button(QWidget* parent,const Json& catalog){auto* button=more_button(parent,catalog);button->setText("×");button->setToolTip(translated(catalog,"#LOC_Button_Delete"));button->setAccessibleName(button->toolTip());return button;}
void no_default_buttons(QWidget* window){for(auto* button:window->findChildren<QPushButton*>()){button->setAutoDefault(false);button->setDefault(false);}}
void move_row(Json& rows,int from,int to){auto value=std::move(rows[size_t(from)]);rows.erase(rows.begin()+from);rows.insert(rows.begin()+to,std::move(value));}
QMenu* popup_menu(QWidget* parent){auto* menu=new QMenu(parent);QObject::connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);return menu;}
QAction* menu_action(QMenu* menu,const QString& text,QObject* context,std::function<void()> run){return menu->addAction(text,context,std::move(run),Qt::QueuedConnection);}
void popup_below(QMenu* menu,const QWidget* button){menu->popup(button->mapToGlobal(QPoint(0,button->height())));}
QToolButton* more_button(QWidget* parent,const Json& catalog){auto* button=new MoreButton(parent);button->setAccessibleName(translated(catalog,"#LOC_Icon_More"));button->setProperty("more",true);button->setFixedSize(ui_pixels(button,UiMetrics::action_size),ui_control_height(button));button->setText(translated(catalog,"#LOC_Icon_More"));button->setFocusPolicy(Qt::NoFocus);button->setCursor(Qt::PointingHandCursor);ui_controls(button);return button;}
void set_design_mark(QWidget* widget,bool on){if(widget->property("design_applied").toBool()==on)return;widget->setProperty("design_applied",on);if(auto* entry=dynamic_cast<NumericEntry*>(widget)){entry->setApplied(on);return;}
    widget->setAttribute(Qt::WA_StyledBackground,true);widget->setStyleSheet(on?"[design_applied=\"true\"] {border:2px solid #2f7fd8;border-radius:3px;}":QString{});}
namespace {
// Hovering a path field shows its whole value (and any validation message), even when the text is cut off.
class FullValueTip:public QObject {
public:using QObject::QObject;
protected:bool eventFilter(QObject* watched,QEvent* event)override{if(event->type()!=QEvent::ToolTip)return false;auto* entry=static_cast<QLineEdit*>(watched);QStringList tips;auto error=entry->property("validation_tip").toString();if(!error.isEmpty())tips<<error;if(!entry->text().isEmpty())tips<<entry->text();if(tips.isEmpty()){QToolTip::hideText();event->ignore();return true;}QToolTip::showText(static_cast<QHelpEvent*>(event)->globalPos(),tips.join('\n'),entry);return true;}
};
}
void full_value_tooltip(QLineEdit* entry){entry->setProperty("full_value_tip",true);entry->setToolTip({});entry->installEventFilter(new FullValueTip(entry));}
QString numbered_copy_name(QString base,const std::function<bool(const QString&)>& taken){static const QRegularExpression numbered(" \\(\\d+\\)$");base.remove(numbered);for(int n=1;;++n){auto name=QString("%1 (%2)").arg(base).arg(n);if(!taken(name))return name;}}
namespace {
Json numeric_schema(Json spec){if(!spec.contains("type"))spec["type"]="float";if(!spec.contains("state_scope"))spec["state_scope"]=Json::array();return {{"format","polaris.settings-schema/1"},{"fields",{{"value",spec}}}};}
}
QString numeric_text(const Json& value){
    const auto raw=QString::fromStdString(value.is_string()?value.get<std::string>():value.dump());
    static const QRegularExpression number("^([+-]?(?:[0-9]+(?:\\.[0-9]*)?|\\.[0-9]+))([eE][+-]?[0-9]+)?$");auto match=number.match(raw.trimmed());if(!match.hasMatch())return raw;
    auto mantissa=match.captured(1);if(mantissa.contains('.')){while(mantissa.endsWith('0'))mantissa.chop(1);if(mantissa.endsWith('.'))mantissa.chop(1);}
    auto digits=mantissa;digits.remove('.');digits.remove('+');digits.remove('-');digits.remove('0');if(digits.isEmpty())return "0";
    return mantissa+match.captured(2); // Cosmetic only: never round through a double or mutate stored state.
}
int automatic_input_decimals(const Json& settings){
    if(!settings.is_object()||!settings.contains("auto_input_decimals"))return -1;
    const auto& value=settings.at("auto_input_decimals");if(!value.is_number_integer()||value<-1||value>15)return -1;return value.get<int>();
}
QString automatic_input_number(double value,int decimals){
    if(!std::isfinite(value)||decimals < -1||decimals>15)throw std::invalid_argument("Invalid automatic numeric value");
    return decimals<0?numeric_text(Json(value)):numeric_text(QString::number(value,'f',decimals).toStdString());
}
QString coordinate_number(double degrees){return automatic_input_number(degrees,6);}
NumericEntry::NumericEntry(QWidget* parent,const Json& spec,const Json& catalog):QLineEdit(parent),schema_(numeric_schema(spec)),specification_(spec),catalog_(catalog){
    if(spec.contains("blank"))setPlaceholderText(numeric_text(spec.at("blank")));
    connect(this,&QLineEdit::textEdited,this,[this](){editing_=true;validity({});});connect(this,&QLineEdit::editingFinished,this,[this](){commit();});
}
void NumericEntry::setValue(const Json& value){editing_=false;setText(numeric_text(value));refreshValidity();}
void NumericEntry::setSpecification(const Json& spec){if(specification_==spec)return;specification_=spec;schema_=app::StateSchema(numeric_schema(spec));refreshValidity();}
void NumericEntry::setContextError(const QString& message){if(context_error_==message)return;context_error_=message;refreshValidity();}
void NumericEntry::setApplied(bool applied){if(applied_==applied)return;applied_=applied;updateFrame();}
// An invalid value keeps the red frame; otherwise a design-applied value shows the blue frame.
void NumericEntry::updateFrame(){auto sheet=property("numeric_invalid").toBool()?QString("QLineEdit {border:1px solid #bb4040;}"):applied_?QString("QLineEdit {border:2px solid #2f7fd8;}"):QString{};if(styleSheet()!=sheet)setStyleSheet(sheet);}
void NumericEntry::validity(const QString& message){bool invalid=!message.isEmpty();if(property("numeric_invalid").toBool()!=invalid){setProperty("numeric_invalid",invalid);updateFrame();}if(property("validation_tip").toString()!=message)setProperty("validation_tip",message);if(toolTip()!=message)setToolTip(message);}
void NumericEntry::focusOutEvent(QFocusEvent* event){QLineEdit::focusOutEvent(event);refreshValidity(true);}
void NumericEntry::keyPressEvent(QKeyEvent* event){if(event->text()=="."&&!text().contains('e',Qt::CaseInsensitive)){int dot=text().indexOf('.'),first=selectionStart();if(dot>=0&&!(first>=0&&first<=dot&&dot<first+selectedText().size())){setCursorPosition(dot+1);return;}}QLineEdit::keyPressEvent(event);}
// Only an editable input is checked and framed; a disabled one is neither (re-checked when it becomes editable again).
void NumericEntry::changeEvent(QEvent* event){QLineEdit::changeEvent(event);if(event->type()==QEvent::EnabledChange)refreshValidity(true);}
bool NumericEntry::refreshValidity(bool force){
    if(!isEnabled()){validity({});return true;}
    if(hasFocus()&&editing_&&!force)return !property("numeric_invalid").toBool();auto raw=text().trimmed();QString message;
    try{auto value=schema_.numeric_value("value",value_transform?value_transform(raw):Json(raw.toStdString()));if(extra_validation)message=extra_validation(value);}
    catch(const std::exception& e){std::string why=e.what();const char* key=raw.isEmpty()?"#LOC_Input_EmptyNumber":why.rfind("Below minimum",0)==0?"#LOC_Input_BelowMinimum":why.rfind("Above maximum",0)==0?"#LOC_Input_AboveMaximum":"#LOC_Input_InvalidNumber";message=translated(catalog_,key);if(why.rfind("Below minimum",0)==0)message.replace("<<1>>",numeric_text(specification_.at("min")));else if(why.rfind("Above maximum",0)==0)message.replace("<<1>>",numeric_text(specification_.at("max")));}
    if(message.isEmpty())message=context_error_;validity(message);return message.isEmpty();
}
void NumericEntry::commit(){
    editing_=false;
    if(value_transform||preserve_precision){if(isModified())setText(numeric_text(text().trimmed().toStdString()));refreshValidity(true);return;}
    if(!isModified()){refreshValidity(true);return;} // Validate restored values without rounding them.
    setText(text().trimmed());if(text().isEmpty())setText(numeric_text(specification_.at("default")));if(text().isEmpty()){refreshValidity(true);return;}
    if(!refreshValidity(true))return;double value=schema_.numeric_value("value",text().trimmed().toStdString());std::ostringstream stream;stream.imbue(std::locale::classic());auto decimals=specification_.value("decimals",Json(nullptr));
    QString normalized;if(decimals.is_number_integer()){int precision=decimals.get<int>();if(precision<=0)value=std::nearbyint(value);stream<<std::fixed<<std::setprecision(std::max(0,precision))<<value;normalized=numeric_text(stream.str());}else normalized=numeric_text(value);
    try{double rounded=schema_.numeric_value("value",normalized.toStdString());if(extra_validation&&!extra_validation(rounded).isEmpty())normalized=numeric_text(text().toStdString());}catch(const std::exception&){normalized=numeric_text(text().toStdString());}
    setText(normalized);refreshValidity(true);
}
namespace {
app::StateSchema dialog_history_schema(){return app::StateSchema({{"format","polaris.settings-schema/1"},{"fields",{{"draft",{{"type","str"},{"state_scope",Json::array({"history"})}}}}}});}
}
int history_command(const QKeyEvent& key){if(key.modifiers()!=Qt::ControlModifier)return -1;if(key.key()==Qt::Key_Z)return 0;if(key.key()==Qt::Key_Y)return 1;return -1;}
DialogHistory::DialogHistory(QDialog* dialog,const Json& catalog,std::function<Json()> read,std::function<void(const Json&)> restore):QObject(dialog),dialog_(dialog),catalog_(catalog),read_(std::move(read)),restore_(std::move(restore)),journal_(dialog_history_schema(),100){
    setObjectName("dialog.history");journal_.reset({{"draft",read_()}});timer_.setSingleShot(true);connect(&timer_,&QTimer::timeout,this,[this](){checkpoint();});watch();qApp->installEventFilter(this);
}
DialogHistory::~DialogHistory(){qApp->removeEventFilter(this);}
bool DialogHistory::belongs(QWidget* widget)const{for(auto* parent=widget;parent;parent=parent->parentWidget())if(qobject_cast<QDialog*>(parent))return parent==dialog_;return false;}
void DialogHistory::watch(){
    for(auto* widget:dialog_->findChildren<QWidget*>()){
        if(!belongs(widget)||widget->property("history_ignore").toBool()||widget->property("dialog_history_bound").toBool())continue;
        if(auto* line=qobject_cast<QLineEdit*>(widget)){
            if(qobject_cast<QComboBox*>(line->parentWidget())||line->isReadOnly())continue;
            widget->setProperty("dialog_history_bound",true);connect(line,&QLineEdit::textEdited,this,[this,line](){if(replaying_)return;pending_text_=line;});connect(line,&QLineEdit::editingFinished,this,[this](){record();});
        }else if(auto* text=qobject_cast<QPlainTextEdit*>(widget)){
            if(text->isReadOnly())continue;widget->setProperty("dialog_history_bound",true);connect(text,&QPlainTextEdit::textChanged,this,[this,text](){if(replaying_)return;pending_text_=text;});
        }else if(auto* combo=qobject_cast<QComboBox*>(widget)){widget->setProperty("dialog_history_bound",true);connect(combo,&QComboBox::currentIndexChanged,this,[this](){record();});}
        else if(auto* button=qobject_cast<QAbstractButton*>(widget)){widget->setProperty("dialog_history_bound",true);connect(button,&QAbstractButton::clicked,this,[this](){record();});connect(button,&QAbstractButton::toggled,this,[this](){record();});}
    }
}
void DialogHistory::record(){if(!replaying_&&!timer_.isActive())timer_.start(0);}
void DialogHistory::checkpoint(){if(replaying_)return;timer_.stop();journal_.commit(Json::object(),{{"draft",read_()}});pending_text_.clear();}
void DialogHistory::replay(bool redo){
    if(replaying_||(QApplication::activeModalWidget()&&QApplication::activeModalWidget()!=dialog_))return;
    QMap<QString,QPair<int,int>> positions;for(auto* area:dialog_->findChildren<QAbstractScrollArea*>())if(belongs(area)&&!area->objectName().isEmpty())positions[area->objectName()]={area->horizontalScrollBar()->value(),area->verticalScrollBar()->value()};
    auto* focused=QApplication::focusWidget();QString focusName;int cursor=0;if(focused&&belongs(focused)){focusName=focused->objectName();if(auto* line=qobject_cast<QLineEdit*>(focused))cursor=line->cursorPosition();else if(auto* text=qobject_cast<QPlainTextEdit*>(focused))cursor=text->textCursor().position();replaying_=true;focused->clearFocus();replaying_=false;}
    checkpoint();auto entry=redo?journal_.redo():journal_.undo();if(!entry)return;
    replaying_=true;restore_((redo?entry->after:entry->before).at("draft"));watch();dialog_->layout()->activate();
    for(auto* area:dialog_->findChildren<QAbstractScrollArea*>())if(belongs(area)&&positions.contains(area->objectName())){auto value=positions.value(area->objectName());area->horizontalScrollBar()->setValue(value.first);area->verticalScrollBar()->setValue(value.second);}
    if(!focusName.isEmpty())for(auto* widget:dialog_->findChildren<QWidget*>(focusName))if(belongs(widget)&&widget->isVisible()&&widget->isEnabled()){
        if(auto* line=qobject_cast<QLineEdit*>(widget)){line->setFocus(Qt::OtherFocusReason);line->setCursorPosition(std::min(cursor,int(line->text().size())));break;}
        if(auto* text=qobject_cast<QPlainTextEdit*>(widget)){text->setFocus(Qt::OtherFocusReason);auto position=text->textCursor();position.setPosition(std::min(cursor,int(text->toPlainText().size())));text->setTextCursor(position);break;}
    }
    pending_text_.clear();replaying_=false;
}
void edit_menu(QMenu& menu,QWidget* field,const Json& catalog,bool can_undo,bool can_redo,const std::function<void(bool redo)>& history){
    QPointer<QLineEdit> line=qobject_cast<QLineEdit*>(field);QPointer<QPlainTextEdit> text=qobject_cast<QPlainTextEdit*>(field);
    auto action=[&](const char* key,QKeySequence::StandardKey shortcut,const std::function<void()>& invoke,bool enabled){
        auto keys=shortcut==QKeySequence::Delete?QString{}:"\t"+QKeySequence(shortcut).toString(QKeySequence::NativeText);menu.addAction(translated(catalog,key)+keys,invoke)->setEnabled(enabled);};
    const bool selection=line?line->hasSelectedText():text&&text->textCursor().hasSelection(),editable=line?!line->isReadOnly():text&&!text->isReadOnly();
    action("#LOC_Button_Undo",QKeySequence::Undo,[history](){history(false);},can_undo);action("#LOC_Button_Redo",QKeySequence::Redo,[history](){history(true);},can_redo);menu.addSeparator();
    action("#LOC_Button_Cut",QKeySequence::Cut,[line,text](){if(line)line->cut();else if(text)text->cut();},selection&&editable);
    action("#LOC_Button_Copy",QKeySequence::Copy,[line,text](){if(line)line->copy();else if(text)text->copy();},selection);
    action("#LOC_Button_Paste",QKeySequence::Paste,[line,text](){if(line)line->paste();else if(text)text->paste();},editable&&!QApplication::clipboard()->text().isEmpty());
    action("#LOC_Button_Delete",QKeySequence::Delete,[line,text](){if(line)line->del();else if(text)text->textCursor().removeSelectedText();},selection&&editable);menu.addSeparator();
    action("#LOC_Button_SelectAll",QKeySequence::SelectAll,[line,text](){if(line)line->selectAll();else if(text)text->selectAll();},line?!line->text().isEmpty():text&&!text->document()->isEmpty());
}
void DialogHistory::context_menu(QWidget* widget,const QPoint& point){
    replaying_=true;widget->clearFocus();replaying_=false;checkpoint();QMenu menu(dialog_);
    edit_menu(menu,widget,catalog_,journal_.can_undo(),journal_.can_redo(),[this](bool redo){replay(redo);});menu.exec(point);
}
bool DialogHistory::eventFilter(QObject* watched,QEvent* event){
    auto* widget=qobject_cast<QWidget*>(watched);if(!widget||!belongs(widget)||widget->property("history_ignore").toBool())return false;
    if(auto* line=qobject_cast<QLineEdit*>(widget))if(auto* combo=qobject_cast<QComboBox*>(line->parentWidget()))if(auto* popup=combo->findChild<QMenu*>("choice.popup");popup&&popup->isVisible())return false;
    if(event->type()==QEvent::ShortcutOverride||event->type()==QEvent::KeyPress){auto* key=static_cast<QKeyEvent*>(event);auto command=history_command(*key);bool redo=command==1,undo=command==0;
        if(undo||redo){event->accept();if(event->type()==QEvent::KeyPress)QTimer::singleShot(0,this,[this,redo](){replay(redo);});return true;}}
    if(event->type()==QEvent::MouseButtonPress&&(pending_text_||timer_.isActive())){auto* focus=QApplication::focusWidget();if(focus&&belongs(focus)&&widget!=focus&&!focus->isAncestorOf(widget)){replaying_=true;focus->clearFocus();replaying_=false;checkpoint();}}
    if(event->type()==QEvent::MouseButtonRelease)record();
    // Commit the previous field before the next field starts receiving text.
    if(event->type()==QEvent::FocusIn&&timer_.isActive())checkpoint();
    if(event->type()==QEvent::FocusOut&&(qobject_cast<QLineEdit*>(widget)||qobject_cast<QPlainTextEdit*>(widget)))record();
    if(event->type()==QEvent::ContextMenu){auto* text=qobject_cast<QPlainTextEdit*>(widget);if(!text)text=qobject_cast<QPlainTextEdit*>(widget->parentWidget());if(qobject_cast<QLineEdit*>(widget)||text){context_menu(text?static_cast<QWidget*>(text):widget,static_cast<QContextMenuEvent*>(event)->globalPos());return true;}}
    return false;
}
ChoiceButtons::ChoiceButtons(QWidget* parent,const QList<QPair<QString,QString>>& choices):QWidget(parent),group_(new QButtonGroup(this)){
    setFont(QFont("Yu Gothic UI",10));auto* row=new QHBoxLayout(this);row->setContentsMargins(0,0,0,0);row->setSpacing(0);
    int index=0;for(const auto& choice:choices){auto* button=new QToolButton(this);button->setText(choice.first);button->setCheckable(true);button->setProperty("choice",true);button->setMinimumHeight(ui_pixels(this,30));button->setMinimumWidth(button->fontMetrics().horizontalAdvance(QString(8,'0'))+ui_pixels(this,20));button->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Fixed);group_->addButton(button,index++);values_<<choice.second;row->addWidget(button);}
    group_->setExclusive(true);connect(group_,&QButtonGroup::idClicked,this,[this](int id){if(changed)changed(values_.at(id));});
    int width=ui_pixels(this,UiMetrics::button_width);for(auto* button:group_->buttons())width=std::max(width,button->fontMetrics().horizontalAdvance(button->text())+ui_pixels(this,16));for(auto* button:group_->buttons())button->setFixedWidth(width);row->setSpacing(6);ui_spacing(this);setFixedWidth(width*values_.size()+ui_pixels(this,6)*(values_.size()-1));
}
QString ChoiceButtons::value()const{int id=group_->checkedId();return id>=0?values_.at(id):QString{};}
void ChoiceButtons::setValue(const QString& value){int id=values_.indexOf(value);if(id>=0)group_->button(id)->setChecked(true);else if(auto* checked=group_->checkedButton()){group_->setExclusive(false);checked->setChecked(false);group_->setExclusive(true);}}
void ChoiceButtons::setChoiceToolTip(const QString& value,const QString& tip){int id=values_.indexOf(value);if(id>=0)group_->button(id)->setToolTip(tip);}
void ChoiceButtons::setChoiceEnabled(const QString& value,bool enabled){int id=values_.indexOf(value);if(id>=0)group_->button(id)->setEnabled(enabled);}
ReferenceButton::ReferenceButton(QWidget* parent,const QList<QPair<QString,QString>>& choices,bool compact):QToolButton(parent),choices_(choices),compact_(compact){setFont(QFont("Yu Gothic UI",9));setProperty("reference",true);setFixedSize(sizeHint());setCursor(Qt::PointingHandCursor);connect(this,&QToolButton::clicked,this,[this](){setValue(choices_[(index_+1)%choices_.size()].second);if(changed)changed(value());});setValue(choices_[0].second);}
QSize ReferenceButton::sizeHint()const{
    // The native hint includes the active stylesheet's padding, border and label margins.
    int longest=0;for(const auto& choice:choices_)longest=std::max(longest,fontMetrics().size(Qt::TextShowMnemonic,choice.first).width());
    int width=QToolButton::sizeHint().width()+longest-fontMetrics().size(Qt::TextShowMnemonic,text()).width()+ui_pixels(this,4);
    return {std::max(ui_pixels(this,compact_?60:UiMetrics::reference_width),width),ui_control_height(this)};
}
QString ReferenceButton::value()const{return choices_[index_].second;}
void ReferenceButton::setValue(const QString& value){for(int i=0;i<choices_.size();++i)if(choices_[i].second==value){index_=i;setText(choices_[i].first);setToolTip(tooltips_.value(value));break;}}
void ReferenceButton::setChoiceToolTip(const QString& value,const QString& tip){tooltips_[value]=tip;if(this->value()==value)setToolTip(tip);}
void ReferenceButton::setInkCentered(bool enabled){if(ink_centered_==enabled)return;ink_centered_=enabled;update();}
void ReferenceButton::paintEvent(QPaintEvent* event){
    if(!ink_centered_){QToolButton::paintEvent(event);return;}
    QStylePainter painter(this);QStyleOptionToolButton option;initStyleOption(&option);auto label=option.text;option.text.clear();
    painter.drawComplexControl(QStyle::CC_ToolButton,option);
    auto area=QRectF(style()->subControlRect(QStyle::CC_ToolButton,&option,QStyle::SC_ToolButton,this));
    if(option.state&QStyle::State_Sunken)area.translate(style()->pixelMetric(QStyle::PM_ButtonShiftHorizontal,&option,this),style()->pixelMetric(QStyle::PM_ButtonShiftVertical,&option,this));
    // Standalone units use the visible glyph height, rather than the font's full line box.
    QFontMetricsF metrics(option.font,this);QPainterPath glyphs;glyphs.addText(QPointF(0,0),option.font,label);auto ink=glyphs.boundingRect();
    auto group=!(option.state&QStyle::State_Enabled)?QPalette::Disabled:(option.state&QStyle::State_Active)?QPalette::Active:QPalette::Inactive;
    painter.setFont(option.font);painter.setPen(option.palette.color(group,QPalette::ButtonText));
    painter.drawText(QPointF(area.center().x()-metrics.horizontalAdvance(label)*.5,area.center().y()-ink.center().y()),label);
}
DateTimeInput::DateTimeInput(QWidget* parent):QWidget(parent){auto* row=new QHBoxLayout(this);row->setContentsMargins(0,0,0,0);row->setSpacing(0);const char* names[]={"year","month","day","hour","minute"};for(int i=0;i<5;++i){if(i>0){auto* separator=new QLabel(i==3?"  ":i==4?":":"/",this);separator->setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);row->addWidget(separator);}parts_[i]=new QLineEdit(this);parts_[i]->setObjectName(QString("datetime.")+names[i]);parts_[i]->setMaxLength(i==0?4:2);parts_[i]->setValidator(new QIntValidator(0,i==0?9999:99,parts_[i]));parts_[i]->setFixedWidth(parts_[i]->fontMetrics().horizontalAdvance(QString(i==0?5:3,'0'))+ui_pixels(this,8));parts_[i]->installEventFilter(this);row->addWidget(parts_[i]);connect(parts_[i],&QLineEdit::editingFinished,this,[this](){commit();});}row->addStretch();setSizePolicy(QSizePolicy::Fixed,QSizePolicy::Fixed);setValue(QDateTime::currentDateTime().toString("yyyy/MM/dd HH:mm"));}
QString DateTimeInput::value()const{return committed_;}
void DateTimeInput::setValue(const QString& text){auto value=QDateTime::fromString(text,"yyyy/MM/dd HH:mm");if(!value.isValid())return;committed_=text;int values[]={value.date().year(),value.date().month(),value.date().day(),value.time().hour(),value.time().minute()};for(int i=0;i<5;++i){QSignalBlocker block(parts_[i]);parts_[i]->setText(QString::number(values[i]).rightJustified(i==0?4:2,'0'));}}
void DateTimeInput::setError(const QString& message){const auto sheet=message.isEmpty()?QString{}:QString("QLineEdit {border:1px solid #bb4040;}");for(auto* part:parts_){if(part->styleSheet()!=sheet)part->setStyleSheet(sheet);part->setProperty("validation_tip",message);}}
void DateTimeInput::commit(){QDate date(parts_[0]->text().toInt(),parts_[1]->text().toInt(),parts_[2]->text().toInt());QTime time(parts_[3]->text().toInt(),parts_[4]->text().toInt());if(!date.isValid()||!time.isValid()){setValue(committed_);return;}auto value=QDateTime(date,time).toString("yyyy/MM/dd HH:mm");if(value!=committed_){committed_=value;if(changed)changed(value);}setValue(value);}
void DateTimeInput::open_calendar(){QDialog popup(this);popup.setWindowTitle(property("calendar_title").toString());auto* layout=new QVBoxLayout(&popup);auto* picker=new QCalendarWidget(&popup);picker->setSelectedDate(QDateTime::fromString(committed_,"yyyy/MM/dd HH:mm").date());layout->addWidget(picker);connect(picker,&QCalendarWidget::clicked,&popup,[this,&popup](const QDate& date){auto value=QDateTime::fromString(committed_,"yyyy/MM/dd HH:mm");value.setDate(date);setValue(value.toString("yyyy/MM/dd HH:mm"));if(changed)changed(committed_);popup.accept();});popup.exec();}
bool DateTimeInput::eventFilter(QObject* watched,QEvent* event){if(event->type()==QEvent::MouseButtonDblClick){open_calendar();return true;}if(event->type()==QEvent::KeyPress){auto* key=static_cast<QKeyEvent*>(event);if(key->key()==Qt::Key_Down&&key->modifiers()&Qt::AltModifier){open_calendar();return true;}}if(event->type()==QEvent::KeyRelease){auto* key=static_cast<QKeyEvent*>(event);if(!key->text().isEmpty()&&key->text().back().isDigit())for(int i=0;i<4;++i)if(watched==parts_[i]&&parts_[i]->text().size()==(i==0?4:2))parts_[i+1]->setFocus();}return QWidget::eventFilter(watched,event);}
QPointer<WorkflowButton> WorkflowButton::active_;
WorkflowButton::WorkflowButton(QWidget* parent,const QString& text,const QList<QPair<QString,QString>>& items):QToolButton(parent){
    setFont(QFont("Yu Gothic UI",10));setText(text);setProperty("navigation",true);setCursor(Qt::PointingHandCursor);popup_=new QFrame(this,Qt::Tool|Qt::FramelessWindowHint);popup_->setObjectName("workflow.popup");popup_->setFrameShape(QFrame::Box);popup_->setAttribute(Qt::WA_ShowWithoutActivating);auto* rows=new QVBoxLayout(popup_);rows->setContentsMargins(1,1,1,1);rows->setSpacing(0);
    for(const auto& item:items){auto* button=new QPushButton(item.first,popup_);button->setObjectName("workflow.item."+item.second);button->setProperty("workflow_item",true);button->setMinimumWidth(fontMetrics().horizontalAdvance(QString(18,'0'))+ui_pixels(this,28));button->setMinimumHeight(fontMetrics().height()+ui_pixels(this,14));rows->addWidget(button);connect(button,&QPushButton::clicked,this,[this,item](){close();if(selected)selected(item.second);});}
    close_timer_.setSingleShot(true);close_timer_.setInterval(220);connect(&close_timer_,&QTimer::timeout,this,[this](){if(!containsPointer())close();});ui_spacing(popup_);popup_->installEventFilter(this);
}
bool WorkflowButton::isOpen()const{return popup_->isVisible();}
bool WorkflowButton::containsPointer()const{auto pos=QCursor::pos();return QRect(mapToGlobal(QPoint()),size()).contains(pos)||(isOpen()&&popup_->geometry().contains(pos));}
void WorkflowButton::scheduleClose(){if(!close_timer_.isActive())close_timer_.start();}
void WorkflowButton::open(bool pin){if(active_&&active_!=this){if(active_->pinned_&&!pin)return;active_->close();}active_=this;close_timer_.stop();pinned_|=pin;if(isOpen())return;qApp->installEventFilter(this);popup_->adjustSize();auto pos=mapToGlobal(QPoint(0,height()));auto area=screen()->availableGeometry();pos.setX(std::clamp(pos.x(),area.left(),std::max(area.left(),area.right()-popup_->width()+1)));popup_->move(pos);popup_->show();popup_->raise();}
void WorkflowButton::close(){close_timer_.stop();qApp->removeEventFilter(this);popup_->hide();pinned_=false;if(active_==this)active_.clear();}
void WorkflowButton::enterEvent(QEnterEvent* event){open();QToolButton::enterEvent(event);}
void WorkflowButton::leaveEvent(QEvent* event){scheduleClose();QToolButton::leaveEvent(event);}
void WorkflowButton::mousePressEvent(QMouseEvent* event){if(event->button()==Qt::LeftButton){if(isOpen())close();else open(true);event->accept();return;}QToolButton::mousePressEvent(event);}
bool WorkflowButton::eventFilter(QObject* watched,QEvent* event){if(watched==popup_){if(event->type()==QEvent::Enter)close_timer_.stop();if(event->type()==QEvent::Leave)scheduleClose();}if(isOpen()){if(event->type()==QEvent::ApplicationDeactivate){close();return false;}if(event->type()==QEvent::KeyPress&&static_cast<QKeyEvent*>(event)->key()==Qt::Key_Escape){close();return true;}if(event->type()==QEvent::MouseButtonPress){auto pos=static_cast<QMouseEvent*>(event)->globalPosition().toPoint();if(!QRect(mapToGlobal(QPoint()),size()).contains(pos)&&!popup_->geometry().contains(pos))close();}if(event->type()==QEvent::WindowDeactivate&&watched==window()&&!popup_->isActiveWindow()&&!containsPointer())close();}return QToolButton::eventFilter(watched,event);}
Toggle::Toggle(QWidget* parent,bool compact):QToolButton(parent){setCheckable(true);setProperty("pill",true);setProperty("compact",compact);setFixedSize(sizeHint());setCursor(Qt::PointingHandCursor);}
void Toggle::paintEvent(QPaintEvent*){QPainter p(this);p.setRenderHint(QPainter::Antialiasing);auto colors=qApp->palette();bool light=colors.color(QPalette::Window).lightness()>160;auto mix=[](const QColor& a,const QColor& b,double f){return QColor(qRound(a.red()*(1-f)+b.red()*f),qRound(a.green()*(1-f)+b.green()*f),qRound(a.blue()*(1-f)+b.blue()*f));};auto panel=colors.color(QPalette::Button),border=colors.color(QPalette::Mid);QColor track=isChecked()?colors.color(QPalette::Highlight):mix(panel,border,.25),knob=Qt::white;if(!isEnabled()){track=light?QColor("#dce0e4"):QColor("#494c51");knob=light?QColor("#f0f1f2"):QColor("#91969b");}else if(isDown())track=track.darker(105);else if(underMouse())track=track.lighter(104);auto px=[this](double value){return value/devicePixelRatioF();};double h=height()-px(4),w=width()-px(4),r=h/2,d=h-px(4),cx=isChecked()?width()-px(2)-r:px(2)+r;auto outline=isEnabled()?border:mix(panel,border,.7);p.setPen(QPen(outline,px(1)));p.setBrush(track);p.drawRoundedRect(QRectF(px(2),px(2),w,h),r,r);p.setBrush(knob);p.drawEllipse(QRectF(cx-d/2,px(4),d,d));}
// A dragged row follows the pointer and the others slide aside, like the tabs of a movable tab bar. The table draws its
// rows shifted, with the cell widgets hidden: pictures of the rows would be up to a pixel off at fractional display scales.
// `reordered` rebuilds the list after the row has settled.
namespace {constexpr int slide_ms=250;double slide(double from,double to,qint64 elapsed,int duration){static const QEasingCurve curve(QEasingCurve::InOutQuad);return from+(to-from)*curve.valueForProgress(std::min(1.,double(elapsed)/std::max(1,duration)));}}
ReorderTable::ReorderTable(int rows,int columns,QWidget* parent):QTableWidget(rows,columns,parent){frame_.setTimerType(Qt::PreciseTimer);frame_.setInterval(10);connect(&frame_,&QTimer::timeout,this,[this](){animate();});rename_.setSingleShot(true);connect(&rename_,&QTimer::timeout,this,[this](){if(const auto index=currentIndex();index.isValid()&&selectionModel()->isSelected(index))edit(index);});auto changed=[this](){if(!rows_.empty())release();};connect(model(),&QAbstractItemModel::rowsAboutToBeRemoved,this,changed);connect(model(),&QAbstractItemModel::rowsInserted,this,changed);connect(model(),&QAbstractItemModel::dataChanged,this,changed);connect(model(),&QAbstractItemModel::modelReset,this,changed);}
void ReorderTable::showCells(bool shown){for(int r=0;r<rowCount();++r)for(int c=0;c<columnCount();++c)if(auto* widget=cellWidget(r,c))widget->setVisible(shown);}
int ReorderTable::indent(int row)const{if(outline.empty()||size_t(row)>=outline.size())return 0;const bool inside=row==from_&&!rows_.empty()?into_>=0||target_>=0:outline[size_t(row)].group>=0;return inside?ui_pixels(this,32):0;}
int ReorderTable::lead(int row)const{return !outline.empty()&&size_t(row)<outline.size()&&outline[size_t(row)].container?ui_pixels(this,30):0;}
int ReorderTable::tail(int row)const{return !outline.empty()&&size_t(row)<outline.size()&&outline[size_t(row)].container?ui_pixels(this,70):0;}
bool ReorderTable::grip(const QPoint& at)const{const int row=rowAt(at.y());if(row<fixed_rows)return false;const int x=at.x()-(row<0?0:indent(row));return x>=0&&columnAt(x)==0;}
QRect ReorderTable::cellRect(int row,int column)const{
    QRect cell(columnViewportPosition(column),0,columnWidth(column),rowHeight(row));if(outline.empty())return cell;
    if(column==1)cell=QRect(cell.x()+indent(row),0,cell.width()+lead(row),cell.height());else if(column==3)cell.setLeft(cell.x()-tail(row));return cell;
}
void ReorderTable::lift(){
    if(auto* focus=QApplication::focusWidget();focus&&viewport()->isAncestorOf(focus))focus->clearFocus();
    const int origin=rowViewportPosition(0);std::vector<Row> rows(static_cast<size_t>(rowCount()));for(int r=0;r<rowCount();++r){rows[size_t(r)].top=rowViewportPosition(r)-origin;rows[size_t(r)].height=rowHeight(r);}
    if(!outline.empty()){rest_.clear();gap_=0;target_=outline[size_t(from_)].group;for(int r=0;r<rowCount();++r){if(outline[size_t(r)].group==from_){rows[size_t(r)].height=0;continue;}if(r==from_){gap_=int(rest_.size());continue;}rest_.push_back(r);}}
    rows_=std::move(rows);to_=from_;showCells(false);frame_.start();
}
void ReorderTable::slideTo(Row& row,double goal){if(goal!=row.goal){row.start=row.offset;row.goal=goal;row.moved.start();}}
void ReorderTable::drag(const QPoint& at){
    if(!outline.empty()){dragNode(at);return;}
    auto& held=rows_[size_t(from_)];const int last=rows_.back().top+rows_.back().height-held.height;const int first=rows_[size_t(fixed_rows)].top;held.offset=std::clamp(double(held.top+at.y()-press_.y()),double(first),double(std::max(first,last)))-held.top;
    const double top=held.top+held.offset,bottom=top+held.height;to_=from_;
    for(int r=from_+1;r<int(rows_.size());++r)if(rows_[size_t(r)].height&&bottom>rows_[size_t(r)].top+rows_[size_t(r)].height/2.)to_=r;
    for(int r=from_-1;r>=fixed_rows;--r)if(rows_[size_t(r)].height&&top<rows_[size_t(r)].top+rows_[size_t(r)].height/2.)to_=r;
    for(int r=0;r<int(rows_.size());++r)if(r!=from_)slideTo(rows_[size_t(r)],r>from_&&r<=to_?-held.height:r<from_&&r>=to_?held.height:0);
    viewport()->update();
}
// All rows of an outline have the same height. `gap_` counts the other rows above the free place.
void ReorderTable::dragNode(const QPoint& at){
    auto& held=rows_[size_t(from_)];const double h=held.height;const int n=int(rest_.size());held.offset=std::clamp(double(held.top+at.y()-press_.y()),0.,n*h)-held.top;const double middle=held.top+held.offset+h/2;
    auto node=[&](int k)->const Node&{return outline[size_t(rest_[size_t(k)])];};into_=target_=-1;
    if(outline[size_t(from_)].container){// Past whole blocks: another group with the members shown, or a single row.
        auto down=[&](int k){int count=1;while(k+count<n&&node(k+count).group>=0)++count;return count;};auto up=[&](int k){int count=1;while(node(k-count).group>=0)++count;return count;};
        for(;;){if(gap_<n&&middle>(gap_+down(gap_)/2.+.5)*h)gap_+=down(gap_);else if(gap_>0&&middle<(gap_-up(gap_)/2.+.5)*h)gap_-=up(gap_);else break;}
    }else{
        // A group without a visible member takes the row in when it is held above its middle.
        auto lone=[&](int k){return node(k).container&&!(k+1<n&&node(k+1).group==rest_[size_t(k)]);};
        for(;;){if(gap_<n&&middle>(gap_+(lone(gap_)?1.8:1.))*h)++gap_;else if(gap_>0&&middle<(gap_-1+(lone(gap_-1)?.2:1.))*h)--gap_;else break;}
        if(gap_<n&&lone(gap_)&&middle>(gap_+1.2)*h)into_=rest_[size_t(gap_)];if(gap_>0&&lone(gap_-1)&&middle<(gap_-.2)*h)into_=rest_[size_t(gap_-1)];
        if(gap_>0){const auto& above=node(gap_-1);const int group=above.container&&!above.closed?rest_[size_t(gap_-1)]:above.group;if(group>=0)target_=gap_<n&&node(gap_).group==group?group:(outline[size_t(from_)].group>=0?ui_pixels(this,32):0)+at.x()-press_.x()>ui_pixels(this,16)?group:-1;}
    }
    for(int k=0;k<n;++k){auto& row=rows_[size_t(rest_[size_t(k)])];slideTo(row,(k>=gap_?k+1:k)*h-row.top);}
    viewport()->update();
}
void ReorderTable::drop(){
    auto& held=rows_[size_t(from_)];const auto& slot=rows_[size_t(to_)];dropping_=true;held.start=held.offset;held.goal=!outline.empty()?gap_*held.height-held.top:to_>from_?slot.top+slot.height-held.height-held.top:slot.top-held.top;held.moved.start();
}
void ReorderTable::animate(){
    if(rows_.empty()){frame_.stop();return;}bool moving=false;
    for(int r=0;r<int(rows_.size());++r){auto& row=rows_[size_t(r)];if((r==from_&&!dropping_)||row.offset==row.goal)continue;
        const int duration=r==from_?std::min(slide_ms,int(slide_ms*std::abs(row.goal-row.start)/std::max(1,row.height))):slide_ms;row.offset=row.moved.elapsed()>=duration?row.goal:slide(row.start,row.goal,row.moved.elapsed(),duration);moving|=row.offset!=row.goal;}
    if(dropping_){if(!moving){finish();return;}}
    else if(const int y=viewport()->mapFromGlobal(QCursor::pos()).y();(y<0||y>viewport()->height())&&(!scrolled_.isValid()||scrolled_.elapsed()>80)){// Scroll a long list while the pointer is beyond its edge.
        const int before=rowViewportPosition(0);verticalScrollBar()->triggerAction(y<0?QAbstractSlider::SliderSingleStepSub:QAbstractSlider::SliderSingleStepAdd);scrolled_.start();
        if(const int shift=rowViewportPosition(0)-before;shift){press_.ry()+=shift;showCells(false);drag(viewport()->mapFromGlobal(QCursor::pos()));}
    }
    viewport()->update();
}
// The rows keep their new places until the list is rebuilt, which may happen a moment later.
void ReorderTable::finish(){
    frame_.stop();dropping_=false;const int from=from_,to=to_;for(auto& row:rows_)row.offset=row.goal;viewport()->update();QPointer<ReorderTable> alive(this);const bool node=!outline.empty();if(node&&regrouped)regrouped(from,into_>=0?into_:target_,into_>=0?-2:gap_?rest_[size_t(gap_-1)]:-1);else if(from!=to&&reordered)reordered(from,to);if(alive&&!rows_.empty())QTimer::singleShot(node||from!=to?30:0,this,[this](){if(!rows_.empty()&&!frame_.isActive())release();});
}
void ReorderTable::release(){
    frame_.stop();rows_.clear();from_=to_=into_=target_=-1;dropping_=false;showCells(true);updateEditorGeometries();viewport()->update();
}
// Placing the cell widgets also shows them; while a row is moved they stay hidden.
void ReorderTable::updateEditorGeometries(){if(!rows_.empty())return;QTableWidget::updateEditorGeometries();if(outline.size()==size_t(rowCount()))for(int r=0;r<rowCount();++r)for(int c:{1,3})if(auto* widget=cellWidget(r,c))widget->setGeometry(cellRect(r,c).translated(0,rowViewportPosition(r)));}
// A click on the chosen row edits its text once it cannot become a double click any more. The timer of Qt runs on after one.
bool ReorderTable::edit(const QModelIndex& index,EditTrigger trigger,QEvent* event){
    if(trigger!=SelectedClicked)return QTableWidget::edit(index,trigger,event);
    if((editTriggers()&SelectedClicked)&&(index.flags()&Qt::ItemIsEditable))rename_.start(QApplication::doubleClickInterval());return false;
}
void ReorderTable::cancelReorder(){rename_.stop();if(dropping_){QPointer<ReorderTable> alive(this);finish();if(!alive)return;}if(from_>=0||!rows_.empty())release();}
// The card draws its own selection, inside its border.
void ReorderTable::initViewItemOption(QStyleOptionViewItem* option)const{QTableWidget::initViewItemOption(option);if(dynamic_cast<CardDelegate*>(itemDelegate()))option->palette.setColor(QPalette::Highlight,Qt::transparent);}
void ReorderTable::paintEvent(QPaintEvent* event){
    if(rows_.empty()){QTableWidget::paintEvent(event);return;}QPainter painter(viewport());const double ratio=viewport()->devicePixelRatioF();const int origin=rowViewportPosition(0);const bool cards=dynamic_cast<CardDelegate*>(itemDelegate());
    auto draw=[&](int r){
        const auto& row=rows_[size_t(r)];double y=origin+row.top+row.offset;if(row.height<=0||y>=viewport()->height()||y+row.height<=0)return;if(y!=std::floor(y))y=std::round(y*ratio)/ratio;painter.save();painter.translate(0,y);if(!cards)painter.fillRect(0,0,viewport()->width(),row.height,palette().color(QPalette::Base));
        for(int c=0;c<columnCount();++c){const int x=columnViewportPosition(c);auto index=model()->index(r,c);QStyleOptionViewItem option;initViewItemOption(&option);option.rect=QRect(x,0,columnWidth(c),row.height);itemDelegateForIndex(index)->paint(&painter,option,index);}
        for(int c=0;c<columnCount();++c)if(auto* widget=cellWidget(r,c))widget->render(&painter,cellRect(r,c).topLeft(),QRegion(),QWidget::DrawChildren);
        painter.restore();
    };
    for(int r=0;r<int(rows_.size());++r)if(r!=from_)draw(r);if(from_>=0)draw(from_);
}
void ReorderTable::mousePressEvent(QMouseEvent* event){
    if(!rows_.empty()){cancelReorder();event->accept();return;}cancelReorder();
    if(event->button()==Qt::LeftButton&&grip(event->position().toPoint())){from_=rowAt(int(event->position().y()));press_=event->position().toPoint();viewport()->update();}if(selectionMode()==NoSelection){event->accept();return;}QTableWidget::mousePressEvent(event);}
void ReorderTable::mouseMoveEvent(QMouseEvent* event){
    if(from_>=0){
        if(!dropping_){if(!(event->buttons()&Qt::LeftButton))cancelReorder();
            else{auto position=event->position().toPoint();if(rows_.empty()&&rowCount()>1&&(position-press_).manhattanLength()>=QApplication::startDragDistance())lift();if(!rows_.empty())drag(position);}}
        event->accept();return;}
    QTableWidget::mouseMoveEvent(event);}
void ReorderTable::mouseReleaseEvent(QMouseEvent* event){
    if(!rows_.empty()){if(event->button()==Qt::LeftButton&&!dropping_&&frame_.isActive())drop();event->accept();return;}
    cancelReorder();if(selectionMode()==NoSelection){event->accept();return;}QTableWidget::mouseReleaseEvent(event);}
void ReorderTable::mouseDoubleClickEvent(QMouseEvent* event){cancelReorder();if(selectionMode()==NoSelection&&event->button()==Qt::LeftButton){int row=rowAt(int(event->position().y())),column=columnAt(int(event->position().x()));if(row>=0&&column>=0)cellDoubleClicked(row,column);event->accept();return;}QTableWidget::mouseDoubleClickEvent(event);}
void ReorderTable::keyPressEvent(QKeyEvent* event){if(event->key()==Qt::Key_Escape&&from_>=0){cancelReorder();event->accept();return;}QTableWidget::keyPressEvent(event);}
bool ReorderTable::event(QEvent* event){if(event->type()==QEvent::WindowDeactivate||event->type()==QEvent::Hide||(event->type()==QEvent::EnabledChange&&!isEnabled()))cancelReorder();return QTableWidget::event(event);}
bool ReorderTable::viewportEvent(QEvent* event){if(event->type()==QEvent::Wheel&&!rows_.empty())return true;if(event->type()==QEvent::UngrabMouse&&!dropping_&&(rows_.empty()||frame_.isActive()))cancelReorder();return QTableWidget::viewportEvent(event);}
namespace {
int choice_more_width(const QWidget* widget){return ui_pixels(widget,30);}
// Opens the menu of a choice from its "…" instead of choosing it.
class ChoiceMoreFilter:public QObject {
public:ChoiceMoreFilter(QListWidget* list,std::function<void(int,const QPoint&)> open):QObject(list),list_(list),open_(std::move(open)){}
protected:bool eventFilter(QObject*,QEvent* event)override{
        if(event->type()!=QEvent::MouseButtonPress&&event->type()!=QEvent::MouseButtonRelease&&event->type()!=QEvent::MouseButtonDblClick)return false;auto* mouse=static_cast<QMouseEvent*>(event);const auto pos=mouse->position().toPoint();auto* item=list_->itemAt(pos);
        if(!item||item->data(choice_no_more_role).toBool()||pos.x()<list_->viewport()->width()-choice_more_width(list_))return false;if(event->type()==QEvent::MouseButtonRelease&&mouse->button()==Qt::LeftButton){const auto rect=list_->visualItemRect(item);open_(item->data(Qt::UserRole).toInt(),list_->viewport()->mapToGlobal(QPoint(rect.right()-choice_more_width(list_),rect.bottom())));}return true;}
private:QListWidget* list_;std::function<void(int,const QPoint&)> open_;
};
class ChoiceResultDelegate:public QStyledItemDelegate {
public:using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter,const QStyleOptionViewItem& option,const QModelIndex& index)const override{QStyleOptionMenuItem item;item.initFrom(option.widget);item.rect=option.rect;item.palette=option.palette;item.font=option.font;item.text=index.data().toString();item.menuItemType=QStyleOptionMenuItem::Normal;item.menuHasCheckableItems=true;item.checkType=QStyleOptionMenuItem::Exclusive;item.checked=index.data(Qt::CheckStateRole).toInt()==Qt::Checked;item.maxIconWidth=ui_pixels(option.widget,20);item.state=option.state;option.widget->style()->drawControl(QStyle::CE_MenuItem,&item,painter,option.widget);
        // The "…" of a list with a menu for each choice.
        if(option.widget&&option.widget->property("choice_more").toBool()&&!index.data(choice_no_more_role).toBool()){painter->save();painter->setRenderHint(QPainter::Antialiasing);painter->setPen(Qt::NoPen);painter->setBrush(option.palette.color(QPalette::Text));const QRectF area(option.rect.right()-choice_more_width(option.widget),option.rect.top(),choice_more_width(option.widget),option.rect.height());const double r=ui_pixels(option.widget,2),gap=ui_pixels(option.widget,6);for(int i=-1;i<=1;++i)painter->drawEllipse(area.center()+QPointF(i*gap,0),r,r);painter->restore();}}
    // The text needs the check mark column on its left and, on its right, the room the style keeps for shortcuts; with less it is cut short.
    QSize sizeHint(const QStyleOptionViewItem& option,const QModelIndex& index)const override{return {option.fontMetrics.horizontalAdvance(index.data().toString())+ui_pixels(option.widget,50)+option.fontMetrics.height()+(option.widget&&option.widget->property("choice_more").toBool()?choice_more_width(option.widget):0),std::max(option.fontMetrics.height()+8,ui_pixels(option.widget,26))};}
};
class SearchChoice:public QComboBox {
public:
    explicit SearchChoice(QWidget* parent):QComboBox(parent),popup_(new QMenu(this)){setFocusPolicy(Qt::StrongFocus);// Not by the wheel: it scrolls the page.
        
        // Keep the editable combo as the native IME focus object while menus are open.
        popup_->setObjectName("choice.popup");popup_->setFocusProxy(this);popup_->setToolTipsVisible(true);popup_->setAttribute(Qt::WA_InputMethodEnabled);
        connect(popup_,&QMenu::aboutToHide,this,[this](){QTimer::singleShot(0,this,[this](){if(active_==this&&!popup_->isVisible())hidePopup();});});
        connect(qApp,&QGuiApplication::applicationStateChanged,this,[this](Qt::ApplicationState state){if(state!=Qt::ApplicationActive)hidePopup();});
        rebuild_timer_.setSingleShot(true);connect(&rebuild_timer_,&QTimer::timeout,this,[this](){if(active_==this&&popup_->isVisible())populate();});
        leave_timer_.setSingleShot(true);leave_timer_.setInterval(220);connect(&leave_timer_,&QTimer::timeout,this,[this](){trimSubmenus();});
        connect(model(),&QAbstractItemModel::modelAboutToBeReset,this,[this](){hidePopup();});connect(model(),&QAbstractItemModel::rowsAboutToBeRemoved,this,[this](){hidePopup();});
        window()->installEventFilter(this);
    }
    ~SearchChoice()override{hidePopup();}
    QMap<QString,QStringList> categories;std::function<void(int,QMenu&)> more;
    // The open "…" menu, the row it belongs to, and when it last closed.
    QPointer<QMenu> more_menu_;int more_row_=-1;QElapsedTimer more_closed_;
    int rowIndex(int row)const{if(results_)for(int i=0;i<results_->count();++i)if(results_->item(i)->data(Qt::UserRole).toInt()==row)return i;return -1;}
    void bindEditor(){
        // Only an explicit menu choice commits a value. Qt's editable-combo
        // auto-match would replace an existing nested expression with its scaffold.
        disconnect(lineEdit(),&QLineEdit::editingFinished,this,nullptr);disconnect(lineEdit(),&QLineEdit::returnPressed,this,nullptr);
        lineEdit()->installEventFilter(this);connect(lineEdit(),&QLineEdit::textEdited,this,[this](const QString& text){query_=text;if(closing_||composing_)return;if(!popup_->isVisible())open(false);else rebuild_timer_.start(0);});connect(lineEdit(),&QLineEdit::editingFinished,this,[this](){if(!popup_->isVisible())restoreDisplay();});
    }
    void showPopup()override{
        if(popup_->isVisible()){hidePopup();return;}if(lineEdit())display_=lineEdit()->text();query_.clear();open(true);
    }
    void hidePopup()override{
        if(closing_)return;bool wasOpen=active_==this||popup_->isVisible();closing_=true;composing_=false;rebuild_timer_.stop();leave_timer_.stop();QPointer<SearchChoice> alive(this);if(active_==this){qApp->removeEventFilter(this);active_.clear();}for(auto* menu:popup_->findChildren<QMenu*>()){menu->hide();if(!alive)return;}popup_->hide();if(!alive)return;restoreDisplay();QComboBox::hidePopup();if(!alive)return;if(wasOpen){if(lineEdit())lineEdit()->clearFocus();clearFocus();}closing_=false;
    }
protected:
    void focusInEvent(QFocusEvent* event)override{if(lineEdit()&&!popup_->isVisible())display_=lineEdit()->text();QComboBox::focusInEvent(event);}
    void hideEvent(QHideEvent* event)override{hidePopup();QComboBox::hideEvent(event);}
    void changeEvent(QEvent* event)override{if(event->type()==QEvent::EnabledChange&&!isEnabled())hidePopup();QComboBox::changeEvent(event);}
    void wheelEvent(QWheelEvent* event)override{event->ignore();}
    bool eventFilter(QObject* watched,QEvent* event)override{
        // A forwarded event may be ignored and bubble back from the target.
        // Consume that return path instead of forwarding the same key forever.
        if(forwarding_&&(event->type()==QEvent::KeyPress||event->type()==QEvent::InputMethod||event->type()==QEvent::InputMethodQuery)){auto* widget=qobject_cast<QWidget*>(watched);return !forward_target_||(!widget||widget!=forward_target_&&!forward_target_->isAncestorOf(widget));}
        // While a "…" menu is open it holds the mouse: the row under the cursor is highlighted, and moving to another row closes the menu.
        if(event->type()==QEvent::MouseMove&&more_menu_&&more_menu_->isVisible()&&watched==more_menu_&&results_){const auto global=static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
            if(!more_menu_->geometry().contains(global)){const auto local=results_->viewport()->mapFromGlobal(global);if(results_->viewport()->rect().contains(local))if(auto* item=results_->itemAt(local);item&&item->data(Qt::UserRole).toInt()!=more_row_){more_row_=-1;more_menu_->close();results_->setCurrentItem(item);}}}
        if(event->type()==QEvent::ApplicationDeactivate||((event->type()==QEvent::Hide||event->type()==QEvent::Close)&&watched==window())){hidePopup();return false;}
        if(watched==lineEdit()&&event->type()==QEvent::FocusIn&&!popup_->isVisible())display_=lineEdit()->text();
        if(event->type()==QEvent::WindowDeactivate&&watched==window())QTimer::singleShot(0,this,[this](){auto* active=QApplication::activePopupWidget();bool own=active&&ownsPopup(active);if(!own&&!window()->isActiveWindow())hidePopup();});
        if(event->type()==QEvent::MouseButtonPress&&static_cast<QMouseEvent*>(event)->button()==Qt::LeftButton&&popup_->isVisible()&&QRect(mapToGlobal(QPoint()),size()).contains(static_cast<QMouseEvent*>(event)->globalPosition().toPoint())){popup_->setAttribute(Qt::WA_NoMouseReplay);hidePopup();return true;}
        if(watched==lineEdit()&&event->type()==QEvent::MouseButtonPress&&isEnabled())QTimer::singleShot(0,this,[this](){if(isEnabled()&&lineEdit()&&!popup_->isVisible())showPopup();});
        if(event->type()==QEvent::InputMethod&&lineEdit()){composing_=!static_cast<QInputMethodEvent*>(event)->preeditString().isEmpty();if(composing_){leave_timer_.stop();rebuild_timer_.stop();}else if(active_==this&&popup_->isVisible())rebuild_timer_.start(0);}if(active_!=this||!popup_->isVisible())return QComboBox::eventFilter(watched,event);
        if((event->type()==QEvent::MouseMove||event->type()==QEvent::Leave)&&!leave_timer_.isActive())leave_timer_.start();
        if(event->type()==QEvent::ToolTip)if(auto* menu=qobject_cast<QMenu*>(watched)){auto* action=menu->actionAt(static_cast<QHelpEvent*>(event)->pos());if(ownsPopup(menu)&&(!action||action->property("choice_tooltip").toString().isEmpty())){QToolTip::hideText();event->accept();return true;}}
        if(event->type()==QEvent::MouseButtonPress){auto global=static_cast<QMouseEvent*>(event)->globalPosition().toPoint();bool inside=QRect(mapToGlobal(QPoint()),size()).contains(global)||popup_->geometry().contains(global);for(auto* menu:popup_->findChildren<QMenu*>())inside|=menu->isVisible()&&menu->geometry().contains(global);if(!inside)hidePopup();}
        if(event->type()==QEvent::KeyPress){auto* key=static_cast<QKeyEvent*>(event);if(composing_&&lineEdit()){if(watched!=lineEdit()){return forwardKey(lineEdit(),*key);}return false;}if(key->key()==Qt::Key_Escape){if(auto* menu=qobject_cast<QMenu*>(watched);menu&&menu->objectName()=="choice.more"){menu->close();return true;}hidePopup();return true;}
            if(history_command(*key)>=0&&property("choice_document_history").toBool()){hidePopup();QKeyEvent copy(key->type(),key->key(),key->modifiers());QApplication::sendEvent(window(),&copy);return true;}
            if(key->key()==Qt::Key_Tab&&property("choice_tab_accept").toBool()&&results_){auto* item=results_->currentItem();if(item){commit(item->data(Qt::UserRole).toInt());return true;}}
            if(key->key()==Qt::Key_Tab||key->key()==Qt::Key_Backtab){hidePopup();return false;}
            if(results_){if(key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter){auto* item=results_->currentItem();if(!item&&results_->count()&&!query_.isEmpty())item=results_->item(0);if(item)commit(item->data(Qt::UserRole).toInt());return true;}if(key->key()==Qt::Key_Up||key->key()==Qt::Key_Down||key->key()==Qt::Key_Home||key->key()==Qt::Key_End||key->key()==Qt::Key_PageUp||key->key()==Qt::Key_PageDown){if(!results_->count())return true;if(watched!=results_){QKeyEvent copy(key->type(),key->key(),key->modifiers());return forward(results_,&copy);}return false;}}
            if(key->key()==Qt::Key_Return||key->key()==Qt::Key_Enter){auto* menu=qobject_cast<QMenu*>(watched);if(!menu){menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu||!ownsPopup(menu))menu=popup_;}auto* action=menu->activeAction();if(action&&action->isEnabled()){if(action->menu()){QKeyEvent open(QEvent::KeyPress,Qt::Key_Right,Qt::NoModifier);return forward(menu,&open);}else action->trigger();}else if(!query_.isEmpty()){for(auto* item:popup_->actions())if(item->isEnabled()&&!item->data().toString().isEmpty()){item->trigger();break;}}return true;}
            bool navigation=key->key()==Qt::Key_Up||key->key()==Qt::Key_Down||key->key()==Qt::Key_Right||key->key()==Qt::Key_Left;
            if((watched==lineEdit()||watched==this)&&navigation){auto* menu=qobject_cast<QMenu*>(QApplication::activePopupWidget());if(!menu||!ownsPopup(menu))menu=popup_;return forwardKey(menu,*key);}
            if(lineEdit()&&watched!=lineEdit()&&!navigation&&key->key()!=Qt::Key_Tab){return forwardKey(lineEdit(),*key);}
        }
        if(lineEdit()&&watched!=lineEdit()&&event->type()==QEvent::InputMethod){auto* input=static_cast<QInputMethodEvent*>(event);QInputMethodEvent copy(input->preeditString(),input->attributes());copy.setCommitString(input->commitString(),input->replacementStart(),input->replacementLength());return forward(lineEdit(),&copy);}
        if(lineEdit()&&watched!=lineEdit()&&event->type()==QEvent::InputMethodQuery){auto* query=static_cast<QInputMethodQueryEvent*>(event);QInputMethodQueryEvent copy(query->queries());forward(lineEdit(),&copy);for(unsigned bit=1;bit;bit<<=1){auto flag=static_cast<Qt::InputMethodQuery>(bit);if(!query->queries().testFlag(flag))continue;auto value=copy.value(flag);if(flag==Qt::ImCursorRectangle||flag==Qt::ImAnchorRectangle||flag==Qt::ImInputItemClipRectangle)if(auto* target=qobject_cast<QWidget*>(watched)){auto rect=value.toRectF();rect.translate(lineEdit()->mapToGlobal(QPoint())-target->mapToGlobal(QPoint()));value=rect;}query->setValue(flag,value);}return true;}
        return watched==lineEdit()?QComboBox::eventFilter(watched,event):false;
    }
private:
    QMenu* popup_;QPointer<QListWidget> results_;QActionGroup* group_=nullptr;QString query_,display_;bool closing_=false,forwarding_=false,composing_=false,above_=false;QPointer<QWidget> forward_target_;QTimer rebuild_timer_,leave_timer_;static QPointer<SearchChoice> active_;
    bool ownsPopup(const QObject* object)const{for(auto* owner=object;owner;owner=owner->parent())if(owner==popup_)return true;return false;}
    bool forwardKey(QWidget* target,const QKeyEvent& key){QKeyEvent copy(key.type(),key.key(),key.modifiers(),key.text(),key.isAutoRepeat(),key.count());return forward(target,&copy);}
    bool forward(QWidget* target,QEvent* event){if(!target)return true;QPointer<SearchChoice> alive(this);forwarding_=true;forward_target_=target;QApplication::sendEvent(target,event);if(alive){forwarding_=false;forward_target_.clear();}return true;}
    void trimSubmenus(){if(active_!=this||!popup_->isVisible()||composing_)return;
        // The menu of a "…" stays until it is used or closed.
        for(auto* menu:popup_->findChildren<QMenu*>("choice.more",Qt::FindDirectChildrenOnly))if(menu->isVisible())return;auto pos=QCursor::pos();QSet<QMenu*> keep;auto menus=popup_->findChildren<QMenu*>();menus.prepend(popup_);for(auto* menu:menus)if(menu->isVisible()&&menu->geometry().contains(pos)){for(auto* parent=menu;parent;parent=qobject_cast<QMenu*>(parent->parentWidget()))keep.insert(parent);auto* action=menu->actionAt(menu->mapFromGlobal(pos));if(action&&action->menu())keep.insert(action->menu());else if(!action)menu->setActiveAction(nullptr);}if(keep.empty()&&!QRect(mapToGlobal(QPoint()),size()).contains(pos)){hidePopup();return;}for(auto* menu:menus)if(!keep.contains(menu)){menu->setActiveAction(nullptr);if(menu!=popup_)menu->hide();}}
    void commit(int row){if(row<0||!(model()->flags(model()->index(row,modelColumn()))&Qt::ItemIsEnabled))return;QPointer<SearchChoice> alive(this);hidePopup();if(!alive)return;setCurrentIndex(row);if(!alive)return;Q_EMIT activated(row);if(!alive)return;if(lineEdit())lineEdit()->clearFocus();clearFocus();}
    void restoreDisplay(){if(isEditable()){QSignalBlocker blocked(lineEdit());lineEdit()->setText(currentIndex()>=0?itemText(currentIndex()):display_);}query_.clear();}
    void open(bool select){room();popup_->setAttribute(Qt::WA_NoMouseReplay,false);if(active_&&active_!=this)active_->hidePopup();active_=this;qApp->installEventFilter(this);populate();if(select&&lineEdit())lineEdit()->selectAll();auto anchor=popup_->pos();popup_->popup(anchor);popup_->move(anchor);}
    // A list opens upwards when it does not fit below and there is more room above; it stays on that side while it is filtered.
    void room(){const auto top=mapToGlobal(QPoint(0,0)).y();const auto available=screen()->availableGeometry();const int below=available.bottom()-top-height()+1;above_=count()*std::max(fontMetrics().height()+8,ui_pixels(this,26))>below&&top-available.top()>below;}
    void populate(){
            for(auto* child:popup_->findChildren<QMenu*>(QString{},Qt::FindDirectChildrenOnly)){popup_->removeAction(child->menuAction());child->hide();child->deleteLater();}popup_->clear();results_.clear();delete group_;group_=new QActionGroup(popup_);group_->setExclusive(true);
            auto words=query_.normalized(QString::NormalizationForm_KC).toCaseFolded().split(' ',Qt::SkipEmptyParts);QMap<QString,QMenu*> menus;
            if(!isEditable()||!words.empty()||categories.isEmpty()){results_=new QListWidget(popup_);results_->setObjectName("choice.results");results_->setFrameShape(QFrame::NoFrame);results_->setFocusPolicy(Qt::NoFocus);results_->setMouseTracking(true);connect(results_,&QListWidget::itemEntered,results_,[list=results_](QListWidgetItem* item){if(list)list->setCurrentItem(item);});results_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);results_->setItemDelegate(new ChoiceResultDelegate(results_));results_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);connect(results_,&QListWidget::itemClicked,this,[this](QListWidgetItem* item){commit(item->data(Qt::UserRole).toInt());});
                if(more){results_->setProperty("choice_more",true);results_->viewport()->installEventFilter(new ChoiceMoreFilter(results_,[this](int row,const QPoint& global){
                    // The menu opens over the list, which stays open; a chosen action runs once the list is closed (it may open a dialog).
                    // A child of the list's popup counts as inside it; the next populate() deletes it.
                    // The "…" pressed again closes its menu: the press that closed it comes back to the list.
                    if(row==more_row_&&more_closed_.isValid()&&more_closed_.elapsed()<400){more_row_=-1;return;}
                    // `more` fills a menu that is not shown; the one shown copies its actions.
                    auto* menu=new QMenu(popup_);menu->setObjectName("choice.more");auto* source=new QMenu(menu);more(row,*source);if(source->isEmpty()){menu->deleteLater();return;}
                    for(auto* action:source->actions()){if(action->isSeparator()){menu->addSeparator();continue;}auto* copy=menu->addAction(action->icon(),action->text());copy->setEnabled(action->isEnabled());
                        connect(copy,&QAction::triggered,this,[this,original=QPointer<QAction>(action)](){QTimer::singleShot(0,this,[this,original](){hidePopup();if(original)original->trigger();});});}
                    more_menu_=menu;more_row_=row;connect(menu,&QMenu::aboutToHide,this,[this](){more_closed_.restart();});if(auto* item=results_->item(rowIndex(row)))results_->setCurrentItem(item);
                    menu->popup(global);}));}}
            for(int row=0;row<count();++row){auto index=model()->index(row,modelColumn());if(!(model()->flags(index)&Qt::ItemIsEnabled))continue;auto code=itemData(row).toString();auto path=categories.value(code);auto haystack=(itemText(row)+" "+code+" "+path.join(' ')).normalized(QString::NormalizationForm_KC).toCaseFolded();bool match=true;for(const auto& word:words)match&=haystack.contains(word);if(!match)continue;
                if(results_){auto* item=new QListWidgetItem(itemText(row),results_);item->setData(Qt::UserRole,row);item->setData(choice_no_more_role,itemData(row,choice_no_more_role));item->setData(Qt::CheckStateRole,row==currentIndex()?Qt::Checked:Qt::Unchecked);item->setToolTip(itemData(row,Qt::ToolTipRole).toString());continue;}
                QMenu* menu=popup_;QString key;if(words.empty())for(const auto& category:path){key+=QChar(31)+category;if(!menus.contains(key)){auto* child=menu->addMenu(category);child->setObjectName("choice.category");child->setToolTipsVisible(true);child->setFocusProxy(this);child->setAttribute(Qt::WA_InputMethodEnabled,isEditable());menus[key]=child;}menu=menus[key];}
                auto title=itemText(row);if(words.empty())for(const auto& category:path)if(title.startsWith(category+" / "))title.remove(0,category.size()+3);// Named by its menus.
                auto* action=menu->addAction(title);action->setData(code);action->setProperty("choice_tooltip",itemData(row,Qt::ToolTipRole));action->setToolTip(itemData(row,Qt::ToolTipRole).toString());action->setCheckable(true);group_->addAction(action);action->setChecked(row==currentIndex());connect(action,&QAction::triggered,this,[this,row](){commit(row);});
            }
            auto position=mapToGlobal(QPoint(0,height()));auto available=screen()->availableGeometry();const int top=mapToGlobal(QPoint(0,0)).y();const bool above=above_&&results_;const int maximum=std::max(1,above?top-available.top():available.bottom()-position.y()+1);
            if(results_){
                const int rowHeight=results_->count()?results_->sizeHintForRow(0):ui_pixels(this,26),wanted=std::max(rowHeight,results_->count()*rowHeight+2),shown=std::min(wanted,std::max(1,maximum-4));results_->setFixedHeight(shown);
                results_->setFixedWidth(std::min(available.width()-4,std::max(width()-4,results_->sizeHintForColumn(0)+(shown<wanted?results_->verticalScrollBar()->sizeHint().width():0))));auto* action=new QWidgetAction(popup_);action->setDefaultWidget(results_);popup_->addAction(action);
                int selected=words.empty()&&isEditable()?-1:0;for(int i=0;i<results_->count();++i)if(results_->item(i)->data(Qt::UserRole).toInt()==currentIndex())selected=i;if(selected>=0&&results_->count()){results_->setCurrentRow(selected);results_->scrollToItem(results_->currentItem());}
            }
            bool compact=property("choice_compact_popup").toBool()&&!results_&&!categories.isEmpty();popup_->setMinimumWidth(compact?ui_pixels(this,200):width());popup_->setMaximumWidth(available.width());popup_->setMaximumHeight(maximum);popup_->adjustSize();if(above)position.setY(top-popup_->height());position.setX(std::clamp(position.x(),available.left(),std::max(available.left(),available.right()-popup_->width()+1)));popup_->move(position);
    }
};
QPointer<SearchChoice> SearchChoice::active_;
}
void choice_more(QComboBox* combo,std::function<void(int,QMenu&)> menu){if(auto* choice=dynamic_cast<SearchChoice*>(combo))choice->more=std::move(menu);}
void choice_categories(QComboBox* combo,const QMap<QString,QStringList>& categories,const QString& placeholder){if(auto* choice=dynamic_cast<SearchChoice*>(combo)){choice->categories=categories;if(choice->lineEdit())choice->lineEdit()->setPlaceholderText(placeholder);}}
void choice_tooltips(QWidget* widget,const Json& field,const Json& catalog){if(!field.contains("choice_tooltips"))return;for(auto it=field["choice_tooltips"].begin();it!=field["choice_tooltips"].end();++it){if(!it.value().is_string())continue;auto value=QString::fromStdString(it.key()),tip=translated(catalog,it.value());if(auto* choice=dynamic_cast<ChoiceButtons*>(widget))choice->setChoiceToolTip(value,tip);else if(auto* reference=dynamic_cast<ReferenceButton*>(widget))reference->setChoiceToolTip(value,tip);else if(auto* combo=qobject_cast<QComboBox*>(widget)){int row=combo->findData(value);if(row>=0)combo->setItemData(row,tip,Qt::ToolTipRole);}}}
InputName input_name(const Json& item,const Json& catalog){
    const auto& field=setting_field(settings_schema(),item.at("key").get<std::string>());InputName result;result.label=translated(catalog,item.contains("label_key")?item.at("label_key"):field.at("label_key"));
    if(item.contains("parent_label_key"))result.label=translated(catalog,item.at("parent_label_key"))+" / "+result.label;
    result.path<<translated(catalog,item.contains("category_key")?item.at("category_key"):resource_json("application_schema.json").at("pages").at(item.at("page").get<std::string>()).at("title_key"));
    for(const char* key:{"body_key","section_key"}){const auto part=translated(catalog,item.value(key,std::string{}));if(!part.isEmpty()&&part!=result.path.back())result.path<<part;}
    const auto unit=field.contains("variation_unit_key")?std::string{}:field.value("unit",std::string{});if(!unit.empty())result.label+=" ["+translated(catalog,unit)+"]";return result;
}
QMap<QString,QStringList> quantity_categories(const Json& meta,const Json& catalog){QMap<QString,QStringList> result;for(auto it=meta.at("column_groups").begin();it!=meta.at("column_groups").end();++it){auto group=it.value().get<std::string>();if(meta.at("template_ui").at("groups").contains(group))result[QString::fromStdString(it.key())]={translated(catalog,meta["template_ui"]["groups"][group])};}return result;}
QComboBox* searchable(QWidget* parent,const QList<QPair<QString,QString>>& items,const QString& current,const QMap<QString,QString>& tooltips){auto* combo=new SearchChoice(parent);combo->setFont(QFont("Yu Gothic UI",10));combo->setEditable(true);combo->setInsertPolicy(QComboBox::NoInsert);combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);combo->setMinimumContentsLength(8);for(const auto& item:items){combo->addItem(item.first,item.second);combo->setItemData(combo->count()-1,tooltips.value(item.second),Qt::ToolTipRole);}int i=combo->findData(current);if(i>=0)combo->setCurrentIndex(i);combo->setCompleter(nullptr);combo->bindEditor();return combo;}
QComboBox* dropdown(QWidget* parent,const QList<QPair<QString,QString>>& choices,const QString& current,int width,bool search){
    auto* combo=searchable(parent,choices,current);if(!search)combo->setEditable(false);if(combo->findData(current)<0){combo->setCurrentIndex(-1);if(search)combo->setEditText({});}
    if(width){combo->setMinimumContentsLength(1);combo->setFixedWidth(ui_pixels(parent,width));}return combo;
}
QList<QPair<QString,QString>> quantity_choices(const Json& meta,const Json& catalog,const std::string& scope,bool events){
    QMap<QString,QString> labels;for(auto it=meta.at("templates").begin();it!=meta.at("templates").end();++it){const auto& item=it.value();if(item.contains("column")&&item["column"].is_string()){auto column=QString::fromStdString(item["column"]);if(!labels.contains(column))labels[column]=translated(catalog,item.at("label_key"));}}
    QList<QPair<QString,QString>> entries;for(const auto& raw:meta.at("columns")){auto code=raw.get<std::string>();if(code=="Events"&&!events)continue;if(!scope.empty()){const auto& allowed=meta.at("scope_columns").at(scope);if(std::find(allowed.begin(),allowed.end(),code)==allowed.end())continue;}auto key=QString::fromStdString(code);auto label=code=="Events"?translated(catalog,"#LOC_Output_Custom_PointEvent"):labels.value(key,key)+" ["+output_unit(code)+"]";entries.push_back({label,key});}return entries;
}
void quantity_tooltips(QComboBox* combo,const Json& meta,const Json& catalog){
    QMap<QString,QString> tips;for(auto it=meta.at("templates").begin();it!=meta.at("templates").end();++it){const auto& item=it.value();auto key=item.value("tooltip_key",std::string{});if(!item.contains("tooltip_key")){key=item.at("label_key").get<std::string>();auto pos=key.rfind("_Label");if(pos!=std::string::npos)key.replace(pos,6,"_Tooltip");else key.clear();}QString tip;if(!key.empty()&&catalog.contains(key)&&catalog.at(key).is_string())tip=translated(catalog,key);tips[QString::fromStdString(it.key())]=tip;if(item.contains("column")&&item["column"].is_string())tips[QString::fromStdString(item["column"])]=tip;}
    for(int i=0;i<combo->count();++i)combo->setItemData(i,tips.value(combo->itemData(i).toString()),Qt::ToolTipRole);
}

}
