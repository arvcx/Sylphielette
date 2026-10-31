#pragma once

// The World page: a top level tab showing the selected bot's world.
//
// The map is live: a left click on a tile walks the selected bot there through
// Bot::walkPath, so the page shows a world and the bot's place in it, and moving
// the bot means clicking where it should go. Everything else the bot can do that
// changes the world -- punch, place, drop, warp -- stays on the bot detail panel
// where the consequences are visible next to the controls. Hovering a tile is
// read-only and drives the inspector.
//
// Layout: a toolbar of real values, the map, and a right hand inspector for the
// tile under the cursor. Every number shown comes from the world or the item
// database; there is nothing here that is not a real observation.

#include <cstdint>
#include <string>

#include "UI/PanelContext.hpp"
#include "UI/UIWidgets.hpp"

namespace sylphie::bot {
class Bot;
}

namespace sylphie::ui {

class WorldPage {
public:
    void draw(PanelContext& context);

private:
    void drawToolbar(PanelContext& context, sylphie::bot::Bot& bot);
    void drawInspector(sylphie::bot::Bot& bot);
    void drawAssetStatus(PanelContext& context);

    WorldCanvasState state_{};
    bool showGrid_ = true;
    bool showDrops_ = true;
    bool showPlayers_ = true;
    bool showWalkable_ = false;
    /// User toggle for world-only block rendering. Forced on when no asset root
    /// is usable, so a machine with no Growtopia files still gets a readable
    /// map instead of a wall of id blocks.
    bool blocksOnly_ = false;
    /// The outcome of the last click-to-walk request, drawn in the toolbar. It
    /// is reported one frame late on purpose: the click is handled after the
    /// toolbar has been laid out for that frame.
    std::string walkStatus_;
    StatusKind walkStatusKind_ = StatusKind::Neutral;
    /// Warp target, seeded once per bot. Warping is offered here because this is
    /// the page that shows the world; the destination is still the user's.
    std::string warpWorld_;
    uint32_t warpBotId_ = 0;
    /// The tile inspector can be collapsed so the map gets the full width on a
    /// small window. The View menu carries the toggle.
    bool showInspector_ = true;
};

} // namespace sylphie::ui
