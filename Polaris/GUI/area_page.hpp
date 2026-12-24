#pragma once
#include "GUI/map.hpp"
#include "GUI/sil_widgets.hpp"
namespace polaris::desktop {
// The zones in which a landing is allowed (area.zones): a map of all of them and one tab per zone. Every change is written to the
// settings state at once.
class AreaPage final:public QWidget {
public:
    AreaPage(const Json& catalog,QWidget* parent);
    void setState(const Json& state);
    std::function<void(const QString& zones)> changed;std::function<QString(double)> number;// number: a map coordinate as an input.
private:
    const Json& catalog_;Json zones_=Json::array();std::string text_;std::array<double,2> launch_{};bool shown_=false;CoordinateMap* map_;SilTabs* tabs_;
    void edit(const std::function<void(Json&)>& change);void draw();void fill(const Json& zone);void point(const QString& id,int index,double latitude,double longitude);
};
}
