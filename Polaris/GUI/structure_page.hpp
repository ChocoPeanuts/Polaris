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
// Fins designed for a set and what they give: the drawing shows them in place of the present ones, which become a dashed outline.
struct FinOverlay {bool payload=false;std::string id;FinShape fin;double cg=NAN,cp=NAN,margin=NAN;}; // from the tail of the body [m]; [%]
// The upper part of the structure page: the CG, the CP and the stability margin of the chosen body, and the outline of the whole vehicle
// seen from the side (BODY: Z to the right, Y down, X towards the viewer). A click on a body chooses it.
class StructureOutline final:public QWidget {
public:
    StructureOutline(QWidget*,const app::StateSchema&,const Json& catalog);
    void setState(const Json& state,const std::array<std::optional<app::BodySummary>,2>& summaries,const std::optional<FinOverlay>& designed={});
    // The body shown; alone: only its own part is lit, not the payload it carries; separation: the direction of the separation is drawn.
    void choose(bool payload,bool alone,bool separation);
    std::function<void(bool payload)> chosen;
protected:void changeEvent(QEvent*)override;
private:
    const app::StateSchema& schema_;const Json& catalog_;OutlineView* view_;QScrollArea* scroll_;std::array<QLabel*,4> texts_;std::array<std::optional<app::BodySummary>,2> summaries_;std::optional<FinOverlay> designed_;bool payload_=false;
    void showValues();
};
// A coefficient the outer shape gives ("cd", "cna", "cp", "clp", "cmq", "cnr") as text with its unit; the magnitude of the damping coefficients.
bool weak_fin_direction(const app::StateSchema&,const Json& state,bool payload);// Two-fin sets leave a direction in which the entered constant CNa of the body is negative.
}
