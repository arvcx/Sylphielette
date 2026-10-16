#pragma once

// Dashboard: the at-a-glance view of the whole application.

#include <vector>

#include "UI/PanelContext.hpp"

namespace sylphie::ui {

class DashboardPanel {
public:
    /// Compact stat tile row, used as the summary strip on the Bots page.
    void drawTiles(PanelContext& context);

    /// Full dashboard: tiles, traffic plot and the subsystem summary.
    void draw(PanelContext& context);
};

} // namespace sylphie::ui
