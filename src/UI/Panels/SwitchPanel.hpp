#pragma once

// Switch page: pick which bot the rest of the UI is looking at, and drive that
// bot's connection state.
//
// Everything here goes through BotManager or the command registry, so the page
// owns no state of its own beyond the last status line it printed and the
// Proxied/Direct filter the user last picked.

#include <cstdint>

#include "UI/PanelContext.hpp"

namespace sylphie::ui {

class DataTable;
struct BotSnapshot;

class SwitchPanel {
public:
    void draw(PanelContext& context);

private:
    /// Which proxy-link states the table shows. A cheap filter, per the brief:
    /// it narrows the rows already in memory and adds no query of its own.
    enum class ProxyFilter : int {
        All = 0,
        Proxied,
        Direct,
    };

    std::string status_;
    int proxyFilter_ = 0;
};

} // namespace sylphie::ui
