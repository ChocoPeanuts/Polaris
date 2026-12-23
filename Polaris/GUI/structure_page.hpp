#pragma once
#include "GUI/widgets.hpp"
#include "Simulation/request.hpp"
#include "Simulation/fin_sets.hpp"
#include <array>
#include <optional>
class QHBoxLayout;
class QScrollArea;

namespace polaris::desktop {
class OutlineView;
// The upper part of the structure page: the CG, the CP and the stability margin of the chosen body, and the outline of the whole vehicle
// seen from the side (BODY: Z to the right, Y down, X towards the viewer). A click on a body chooses it.
class StructureOutline final:public QWidget {
public:
    StructureOutline(QWidget*,const app::StateSchema&,const Json& catalog);
    void setState(const Json& state,const std::array<std::optional<app::BodySummary>,2>& summaries);
    // The body shown; alone: only its own part is lit, not the payload it carries; separation: the direction of the separation is drawn.
    void choose(bool payload,bool alone,bool separation);
    std::function<void(bool payload)> chosen;
protected:void changeEvent(QEvent*)override;
private:
    const app::StateSchema& schema_;const Json& catalog_;OutlineView* view_;QScrollArea* scroll_;std::array<QLabel*,4> texts_;std::array<std::optional<app::BodySummary>,2> summaries_;bool payload_=false;
    void showValues();
};
// The coefficients an outer shape gives, as rows of text.
class ShapeCoefficients final:public QWidget {
public:ShapeCoefficients(QWidget*,const Json& catalog);void setValues(const std::optional<app::BodySummary>&);
private:std::vector<QLabel*> values_;
};
bool weak_fin_direction(const app::StateSchema&,const Json& state,bool payload);// Two-fin sets leave a direction in which the entered constant CNa of the body is negative.
}
