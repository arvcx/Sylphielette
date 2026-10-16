#pragma once

// The World page: a top level tab showing the selected bot's world.
//
// It replaces the old WorldPanel, which lived under List and kept its own
// by-name bot selection. That selection was never synced with selectedBotId, so
// the world did not follow the bot the user had chosen. This page follows
// selectedBotId only, which is the one selection everything else already uses.
//
// Layout: a toolbar of real values, the map, and a right hand inspector for the
// tile under the cursor. Every number shown comes from the world or the item
// database; there is nothing here that is not a real observation.

#include <cstdint>
#include <string>
#include <unordered_map>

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
    /// The zoom for one bot, kept per bot id so switching back does not lose
    /// the view. 1.0 is the fit-to-world scale; the map is otherwise stateless.
    struct Camera {
        float zoomFactor = 1.0f;
    };

    void drawToolbar(PanelContext& context, sylphie::bot::Bot& bot);
    /// The warp control: a world name, the suggestions the bot has been to, and
    /// the button. Drawn on the toolbar's left so it sits next to the world name
    /// it will replace.
    void drawWarpControl(sylphie::bot::Bot& bot);
    void drawInspector(sylphie::bot::Bot& bot);
    void drawAssetStatus(PanelContext& context);

    /// Camera for a bot, created on first sight.
    Camera& cameraFor(uint32_t botId);

    std::unordered_map<uint32_t, Camera> cameras_;
    WorldCanvasState state_{};
    bool showGrid_ = true;
    bool showDrops_ = true;
    bool showPlayers_ = true;
    bool showWalkable_ = false;
    /// User toggle for world-only block rendering. Forced on when no asset root
    /// is usable, so a machine with no Growtopia files still gets a readable
    /// map instead of a wall of id blocks.
    bool blocksOnly_ = false;
    /// The world the warp control will ask for. Empty means "follow the bot",
    /// so the field shows the current world rather than being blank.
    std::string warpTarget_;
    /// The last warp outcome, drawn next to the control until it is replaced.
    /// A paced-out warp is not a failure and is worded as a wait, because that
    /// is what it is: nothing was sent and the same request will succeed.
    std::string warpStatus_;
    StatusKind warpStatusKind_ = StatusKind::Neutral;
    /// The last click-to-walk outcome, shown in the inspector.
    std::string walkStatus_;
    StatusKind walkStatusKind_ = StatusKind::Neutral;
};

} // namespace sylphie::ui
