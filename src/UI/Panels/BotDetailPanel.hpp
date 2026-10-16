#pragma once

// Bot detail: overview, world, inventory, players, packets, console, tasks.

#include "UI/PanelContext.hpp"
#include "UI/UIWidgets.hpp"

namespace sylphie::ui {

class BotDetailPanel {
public:
    void draw(PanelContext& context);

private:
    void drawOverview(sylphie::bot::Bot& bot);
    void drawWorld(sylphie::bot::Bot& bot, PanelContext& context);
    void drawInventory(sylphie::bot::Bot& bot);
    void drawPlayers(sylphie::bot::Bot& bot);
    void drawTasks(sylphie::bot::Bot& bot);
    void drawLogs(sylphie::bot::Bot& bot);

    int tab_ = 0;
    std::string playerFilter_;
    int32_t selectedSlot_ = 0;
    std::string logFilter_;
    int logSeverity_ = 0;
    bool logAutoScroll_ = true;
    /// The quick-say field. Kept so a half-typed message survives a frame.
    std::string sayText_;
    /// The last say outcome, shown next to the field.
    std::string sayStatus_;
    StatusKind sayStatusKind_ = StatusKind::Neutral;
};

} // namespace sylphie::ui
