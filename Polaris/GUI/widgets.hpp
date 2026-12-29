#pragma once
#include "Simulation/environment.hpp"
#include <QPlainTextEdit>
#include <QToolButton>
#include <QTableWidget>
#include <QComboBox>
#include <QDialog>
#include <QLineEdit>
#include <QLabel>
#include <QButtonGroup>
#include <QTimer>
#include <QElapsedTimer>
#include <QPointer>
#include <QFrame>
#include <QProgressBar>
#include <QMenu>
#include <functional>
class QVBoxLayout;
namespace polaris::desktop {
class WidgetUpdateGuard final {
    QPointer<QWidget> widget_;bool enabled_;
public:
    explicit WidgetUpdateGuard(QWidget* widget):widget_(widget),enabled_(widget&&widget->updatesEnabled()){if(enabled_)widget->setUpdatesEnabled(false);}
    ~WidgetUpdateGuard(){if(widget_&&enabled_)widget_->setUpdatesEnabled(true);}
    WidgetUpdateGuard(const WidgetUpdateGuard&)=delete;WidgetUpdateGuard& operator=(const WidgetUpdateGuard&)=delete;
};
void settle_layouts(QWidget* changed);// The final places now, from a widget whose size changed outward, so that no picture shows it squeezed into the old height.
QString translated(const Json& catalog,const std::string& key);
QString numeric_text(const Json& value);
int automatic_input_decimals(const Json& settings);
QString automatic_input_number(double value,int decimals);
QString coordinate_number(double degrees);// Latitude and longitude: six decimals.
// -1: no history command, 0: Ctrl+Z, 1: Ctrl+Y.
int history_command(const QKeyEvent&);
int ui_pixels(const QWidget*,int);
struct UiMetrics {static constexpr int control_height=30,button_width=100,reference_width=80,toggle_width=52,toggle_height=28,action_size=30,row_height=52;};
int ui_control_height(const QWidget*);
int ui_numeric_width(const QWidget*);
void ui_controls(QWidget*);
void ui_spacing(QWidget*);
QString ui_style(const QString&,const QWidget*);
// With `checked`, a check box `option` under the message, starting from and returning into *checked.
bool ui_confirm(QWidget*,const Json&,const QString&,const QString&,const QString& accept={},const QString& reject={},const QString& option={},bool* checked=nullptr);
class ElidedLabel:public QLabel {
public:explicit ElidedLabel(QWidget*,const QString& tooltip={});void setText(const QString&);void clear(){setText({});}
protected:void resizeEvent(QResizeEvent*)override;void changeEvent(QEvent*)override;
private:QString full_text_,tooltip_;void refresh();
};
// Plain text wrapped to at most max_lines lines. The last line ends with "..." when the text does not fit, and the tooltip then holds the
// whole text. The layout follows the label's width, so the cut moves when the window is resized.
class StatusLabel:public QLabel {
public:explicit StatusLabel(QWidget*,int max_lines=2);void setText(const QString&);QString text()const{return full_text_;}
protected:void resizeEvent(QResizeEvent*)override;void changeEvent(QEvent*)override;
private:QString full_text_;int max_lines_;void refresh();
};
class Toggle:public QToolButton {public:explicit Toggle(QWidget* parent=nullptr,bool compact=false);QSize sizeHint()const override{return {ui_pixels(this,UiMetrics::toggle_width),ui_pixels(this,UiMetrics::toggle_height)};}protected:void paintEvent(QPaintEvent*)override;};
QWidget* output_file_groups(QWidget*,const app::StateSchema&,const Json& metadata,const Json& catalog,const QStringList& modes,
    const std::function<void(const std::string&,Toggle*)>&,
    const std::function<void(::QVBoxLayout*,const std::string&,const std::string&)>&);
class ChoiceButtons:public QWidget {
public:
    ChoiceButtons(QWidget* parent,const QList<QPair<QString,QString>>& choices);
    QString value()const;
    void setValue(const QString&);// None is chosen for a value that is not one of the choices.
    void setChoiceToolTip(const QString&,const QString&);
    void setChoiceEnabled(const QString&,bool);
    std::function<void(const QString&)> changed;
private:
    QButtonGroup* group_;QStringList values_;
};
class ReferenceButton:public QToolButton {
public:
    explicit ReferenceButton(QWidget*,const QList<QPair<QString,QString>>&,bool compact=false);
    QSize sizeHint()const override;
    QString value()const;void setValue(const QString&);
    void setChoiceToolTip(const QString&,const QString&);
      void setInkCentered(bool);
    std::function<void(const QString&)> changed;
  protected:void paintEvent(QPaintEvent*)override;
  private:QList<QPair<QString,QString>> choices_;QMap<QString,QString> tooltips_;int index_=0;bool compact_=false,ink_centered_=false;
};
class DateTimeInput:public QWidget {
public:explicit DateTimeInput(QWidget*);QString value()const;void setError(const QString&);void setValue(const QString&);std::function<void(const QString&)> changed;
protected:bool eventFilter(QObject*,QEvent*)override;
private:std::array<QLineEdit*,5> parts_;QString committed_;void commit();void open_calendar();
};
class WorkflowButton:public QToolButton {
public:
    WorkflowButton(QWidget*,const QString&,const QList<QPair<QString,QString>>&);
    void open(bool pinned=false);void close();bool isOpen()const;
    std::function<void(const QString&)> selected;
protected:bool eventFilter(QObject*,QEvent*)override;void enterEvent(QEnterEvent*)override;void leaveEvent(QEvent*)override;void mousePressEvent(QMouseEvent*)override;
private:QFrame* popup_;QTimer close_timer_;bool pinned_=false;static QPointer<WorkflowButton> active_;void scheduleClose();bool containsPointer()const;
};
// Rows move by dragging the first column (☰): the dragged row takes the slot under the pointer and the other rows step
// aside at once, without a transition (as the side panels fold). On release `reordered(from,to)` (take at from, insert
// at to) runs at once.
class ReorderTable:public QTableWidget {
public:
    explicit ReorderTable(QWidget* parent):ReorderTable(0,0,parent){}
    ReorderTable(int rows,int columns,QWidget* parent);
    std::function<void(int from,int to)> reordered;int reorderRow()const{return from_;}
    int fixed_rows=0;// That many first rows keep their place.
    // An outline: groups, their members indented below them, and rows of their own; the columns are grip, switch, text and menu. A group
    // moves as a whole. Between two members the dropped row joins their group; at the end of a group the horizontal position decides.
    struct Node {int group=-1;bool container=false,closed=false,off=false;};
    std::vector<Node> outline;std::function<void(int from,int group,int after)> regrouped;// Into `group` (-1: none) behind the row `after` (-1: first, the group itself: its first, -2: its last).
    int indent(int row)const;int lead(int row)const;int tail(int row)const;int groupUnderRow()const{return into_;}void placeCells(){updateEditorGeometries();}
    int editingRow()const{return editing_;}void setEditingRow(int row){editing_=row;viewport()->update();}
protected:void mousePressEvent(QMouseEvent*)override;void mouseMoveEvent(QMouseEvent*)override;void mouseReleaseEvent(QMouseEvent*)override;void mouseDoubleClickEvent(QMouseEvent*)override;void keyPressEvent(QKeyEvent*)override;bool event(QEvent*)override;bool viewportEvent(QEvent*)override;void paintEvent(QPaintEvent*)override;void initViewItemOption(QStyleOptionViewItem*)const override;void updateEditorGeometries()override;
    using QTableWidget::edit;bool edit(const QModelIndex&,EditTrigger,QEvent*)override;
private:
    struct Row {int top=0,height=0;double offset=0,start=0,goal=0;QElapsedTimer moved;};
    std::vector<Row> rows_;// Where each row is drawn while one is moved; empty otherwise.
    int from_=-1,to_=-1,editing_=-1,gap_=0,into_=-1,target_=-1;std::vector<int> rest_;bool dropping_=false;QPoint press_;QTimer frame_,rename_;QElapsedTimer scrolled_;
    void showCells(bool);void lift();void drag(const QPoint&);void dragNode(const QPoint&);void slideTo(Row&,double);bool grip(const QPoint&)const;QRect cellRect(int row,int column)const;void drop();void animate();void finish();void release();void cancelReorder();
};
struct EditingRowGuard{QPointer<ReorderTable> table;explicit EditingRowGuard(ReorderTable* value,int row):table(value){if(table)table->setEditingRow(row);}~EditingRowGuard(){if(table)table->setEditingRow(-1);}};
void ui_cards(QTableWidget*);
QWidget* centered_cell(QWidget* control,Qt::Alignment alignment=Qt::AlignCenter);
QToolButton* more_button(QWidget*,const Json& catalog);
QToolButton* remove_button(QWidget*,const Json& catalog);// ×
void no_default_buttons(QWidget* window);// Enter in a field presses none of its buttons.
void move_row(Json& rows,int from,int to);
QMenu* popup_menu(QWidget* parent);// Deleted when it closes.
// Runs once the menu has closed and its event has returned: a dialog opened inside the event would outlive the menu.
QAction* menu_action(QMenu* menu,const QString& text,QObject* context,std::function<void()> run);
void popup_below(QMenu*,const QWidget* button);
void edit_menu(QMenu&,QWidget* field,const Json& catalog,bool can_undo,bool can_redo,const std::function<void(bool redo)>& history);// Undo, redo, cut, copy, paste, delete, select all.
void full_value_tooltip(QLineEdit*);
// Duplicate names follow Windows: "name (1)", "name (2)", ... with the first free number; a trailing " (n)" of the source is replaced.
QString numbered_copy_name(QString base,const std::function<bool(const QString&)>& taken);
// Blue frame for an input written by a design result (Window::design_apply).
void set_design_mark(QWidget*,bool);
void input_label_tooltips(QLabel*,QWidget*);
class NumericEntry:public QLineEdit {
  public:NumericEntry(QWidget*,const Json& specification,const Json& catalog);void setValue(const Json&);void setSpecification(const Json&);void setContextError(const QString&);void setApplied(bool);bool refreshValidity(bool force=false);void commit();std::function<QString(double)> extra_validation;std::function<Json(const QString&)> value_transform;bool preserve_precision=false;
protected:void focusOutEvent(QFocusEvent*)override;void keyPressEvent(QKeyEvent*)override;void changeEvent(QEvent*)override;
private:app::StateSchema schema_;Json specification_;const Json& catalog_;QString context_error_;bool editing_=false,applied_=false;void validity(const QString&);void updateFrame();
};
class DialogHistory:public QObject {
public:
    DialogHistory(QDialog*,const Json& catalog,std::function<Json()> read,std::function<void(const Json&)> restore);
    ~DialogHistory()override;void watch();void record();void checkpoint();void replay(bool redo);
protected:bool eventFilter(QObject*,QEvent*)override;
private:
    QDialog* dialog_;const Json& catalog_;std::function<Json()> read_;std::function<void(const Json&)> restore_;app::HistoryJournal journal_;
    QTimer timer_;QPointer<QWidget> pending_text_;bool replaying_=false;
    bool belongs(QWidget*)const;void context_menu(QWidget*,const QPoint&);
};
class StableProgressBar:public QProgressBar {public:using QProgressBar::QProgressBar;protected:void paintEvent(QPaintEvent*)override;};
QComboBox* searchable(QWidget*,const QList<QPair<QString,QString>>& choices,const QString& current,const QMap<QString,QString>& tooltips={});
// The ordinary dropdown of a form: a scrolling list, empty while `current` is not one of the choices. width 0: as the layout gives;
// search: typing narrows the list.
QComboBox* dropdown(QWidget*,const QList<QPair<QString,QString>>& choices,const QString& current,int width=0,bool search=true);
void choice_tooltips(QWidget*,const Json& field,const Json& catalog);
// A "…" at the right end of each choice of a dropdown, opening a menu that `menu` fills for that row.
// A row whose item data at choice_no_more_role is true has none.
void choice_more(QComboBox*,std::function<void(int row,QMenu& menu)> menu);
constexpr int choice_no_more_role=Qt::UserRole+20;
// Keep the selected value and inline completion; browse categories in a separate popup.
void choice_categories(QComboBox*,const QMap<QString,QStringList>&,const QString& searchPlaceholder);
QMap<QString,QStringList> quantity_categories(const Json&,const Json&);
// The menus (page, body, section) and the name of an input: a row of custom_input_fields().
struct InputName {QStringList path;QString label;};
InputName input_name(const Json& item,const Json& catalog);
QList<QPair<QString,QString>> quantity_choices(const Json&,const Json&,const std::string& scope,bool events=false);
void quantity_tooltips(QComboBox*,const Json&,const Json&);
}
