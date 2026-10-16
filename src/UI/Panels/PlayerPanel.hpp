#pragma once

// Player panel: every player seen by every bot.

#include "UI/PanelContext.hpp"

namespace sylphie::ui {

class PlayerPanel {
public:
    void draw(PanelContext& context);

private:
    std::string filter_;
    bool onlyLocal_ = false;
};

} // namespace sylphie::ui
