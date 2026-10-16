#pragma once

// Packet inspector: the capture table plus the detail pane.

#include "UI/PanelContext.hpp"

namespace sylphie::ui {

class PacketPanel {
public:
    void draw(PanelContext& context);

private:
    void drawTable(sylphie::proxy::PacketInterceptor& capture, PanelContext& context);
    void drawFilters(sylphie::proxy::PacketFilter& filter);

    std::string filterText_;
    int filterDirection_ = 0;
    int filterType_ = 0;
    bool autoScroll_ = true;
    bool paused_ = false;
    std::vector<uint64_t> visibleIds_;
};

} // namespace sylphie::ui
