#pragma once
#include "GUI/widgets.hpp"
#include "Simulation/sil_codes.hpp"
#include <QStackedWidget>
#include <QLayout>
#include <QMap>
#include <QMenu>
#include <QSet>
#include <QTabWidget>
#include <QHBoxLayout>
class QPushButton;

namespace polaris::desktop {
QColor sil_color(const char* use);// "part", "signal", "output" or "bad".
QWidget* sil_with_unit(QWidget* parent,QWidget* input,const QString& unit);
QPushButton* sil_button(QWidget* parent,const QString& text,const QString& name,const std::function<void()>& clicked);

// What a used pin shows on the board picture: the part it belongs to and its role ("SDA"; empty for a single-pin part).
struct SilPinUse {QString part,role;QColor color;};
// The board lying on its side (USB on the left), one column per pin. Names of crowded parts are stacked like flags so that
// their lines never cross. There is always room for two lines of names; more levels make the picture higher.
class SilBoardView final:public QWidget {
public:
    explicit SilBoardView(QWidget*);
    void setBoard(const Json& board,const QMap<int,SilPinUse>& uses);
    void setChoices(const QSet<int>& numbers);// Pins that can be clicked now; empty: none.
    int pinAt(const QPointF&)const;// -1: none of them there.
protected:void paintEvent(QPaintEvent*)override;void changeEvent(QEvent*)override;void mouseMoveEvent(QMouseEvent*)override;void leaveEvent(QEvent*)override;
private:
    struct Pin {QString label;int number=-1;};
    struct Name {int first,last,level=0;double centre,left,width;SilPinUse use;};
    QList<Pin> pins_[2];// 0: upper edge (right side of the board), 1: lower edge (left side).
    QList<Name> names_[2];QMap<int,SilPinUse> uses_;QSet<int> choices_;int hovered_=-1;double scale_=1,pitch_=24;int levels_[2]={1,1};
    QRectF body()const;void hover(int number);
    QFont small()const;double column(int)const;const SilPinUse* use(const Pin&)const;void arrange();
};
// The board standing upright with the USB on top, between the two pin lists of the preset editor.
class SilBoardPicture final:public QWidget {
public:
    explicit SilBoardPicture(QWidget*);
    void setPins(const QStringList& left,const QStringList& right);
    std::function<double(int side,int row)> position;// Vertical centre of a pin in this widget.
protected:void paintEvent(QPaintEvent*)override;
private:QStringList pins_[2];
};
// Inputs side by side that go on in the next line where the width ends. A label stays with the input after it.
class FlowLayout final:public QLayout {
public:
    ~FlowLayout()override;void addGap(){gap_=true;}// More room before the next item.
    void addItem(QLayoutItem*)override;int count()const override{return int(items_.size());}QLayoutItem* itemAt(int)const override;QLayoutItem* takeAt(int)override;
    Qt::Orientations expandingDirections()const override{return Qt::Horizontal;}bool hasHeightForWidth()const override{return true;}int heightForWidth(int width)const override;
    QSize sizeHint()const override;QSize minimumSize()const override;void setGeometry(const QRect&)override;
private:
    struct Item {QLayoutItem* item;bool gap;};std::vector<Item> items_;bool gap_=false;
    struct Group {size_t first,last;int width,height,before;};std::vector<Group> groups()const;int place(const QRect&,bool move)const;
};
class SilCard final:public QFrame {
public:using QFrame::QFrame;int row=0;QToolButton* more=nullptr;void setBad(bool bad,const QString& tip={});
protected:void paintEvent(QPaintEvent*)override;
private:bool bad_=false;
};
// Tabs of equal width, each with its name and •••, between two arrows that move the row, and 新規 at the right end. Double-click or ••• renames; dragging reorders.
// Views of one item; the wheel does not change the chosen one.
class SilViews final:public QTabWidget {public:explicit SilViews(QWidget*);QWidget* pages()const{return findChild<QStackedWidget*>("qt_tabwidget_stackedwidget",Qt::FindDirectChildrenOnly);}};// pages: the parent of a page, so that it is not styled a second time when it is added.
class SilTabs final:public QTabWidget {
public:
    struct Item {QString id,name;bool on=false;QString error;};// error: shown in red, with this tooltip.
    SilTabs(QWidget*,const Json& catalog,int width,bool toggles,const char* add_key="#LOC_Button_New");
    void setItems(const QList<Item>&);
    QWidget* pane(const QString& id)const{return panes_.value(id);}// An empty widget with a layout per item.
    QString current()const;void select(const QString& id);
    void addButton(const QString& text,const QString& name,const std::function<void()>& clicked);// Left of 新規.
    std::function<void()> created;std::function<void(const QString& id,const QString& name)> renamed;
    std::function<void(const QString& id)> copied,removed,selected;std::function<void(const QStringList& ids)> moved;
    std::function<void(const QString& id,bool on)> toggled;
protected:void wheelEvent(QWheelEvent*)override;
private:
    const Json& catalog_;bool toggles_,loading_=false;QHBoxLayout* buttons_;QMap<QString,QWidget*> panes_;
    void rename(int);QMenu* menu(const QString& id);int index(const QString& id)const;
};
// A menu that stays open while its check marks are changed.
class SilCheckMenu final:public QMenu {public:using QMenu::QMenu;protected:void mouseReleaseEvent(QMouseEvent*)override;};
// A ••• button whose menu only deletes.
QToolButton* sil_delete_button(QWidget* parent,const Json& catalog,const std::function<void()>& remove);
// Items of a list by their "id".
Json* sil_item(Json& items,const QString& id);
void sil_erase(Json& items,const QString& id);
void sil_reorder(Json& items,const QStringList& ids);
std::string sil_new_id();
QString sil_new_name(const Json& items,const QString& base);// "base", or "base (n)" when the name is taken.
}
