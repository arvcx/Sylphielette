#pragma once

// Item panel: search, category filter, id filter and property filter.

#include "UI/PanelContext.hpp"

namespace sylphie::ui {

class ItemPanel {
public:
    void draw(PanelContext& context);

private:
    void drawAssets(PanelContext& context);

    std::string query_;
    int category_ = 0;
    int flag_ = 0;
    int selectedItem_ = 0;
};

} // namespace sylphie::ui
