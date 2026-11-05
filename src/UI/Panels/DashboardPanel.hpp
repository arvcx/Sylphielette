#pragma once

// Dashboard: the at-a-glance view of the whole application.

#include <vector>

#include "UI/PanelContext.hpp"

namespace zephyr::ui {

class DashboardPanel {
public:
    /// Compact stat tile row, used as the summary strip on the Bots page.
    void drawTiles(PanelContext& context);
};

} // namespace zephyr::ui
