#include "UI/Panels/WorldPage.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"
#include "Game/World/WeatherType.hpp"
#include "UI/Render/EmbeddedAtlases.hpp"
#include "UI/UIIcons.hpp"

namespace zephyr::ui {

namespace {

/// Width of the inspector column, and the share of the page it may take when
/// the window is narrow. Both are read well at the minimum window size.
constexpr float kInspectorWidth = 320.0f;
constexpr float kInspectorMaxFraction = 0.42f;
constexpr float kMinInspectorWidth = 220.0f;

/// True when the renderer can draw real sprites: either the disk asset root
/// holds atlases, or the executable carries the embedded set. The two are not the
/// same question as "is there an install", which is why the page asks this one
/// before it decides a world is block-only.
bool spritesAvailable(const AtlasTextures& atlas) {
    return atlas.assetRootUsable() || embeddedAtlasCount() > 0;
}

/// A short tag describing the sprite situation, so the toolbar never implies
/// the world is fully rendered when it is not.
const char* atlasStateLabel(const AtlasTextures& atlas) {
    if (!atlas.assetRootUsable()) {
        return embeddedAtlasCount() > 0 ? "built-in" : "no install";
    }
    if (atlas.queuedCount() > 0) {
        return "loading";
    }
    if (atlas.failedCount() > 0) {
        return "partial";
    }
    return "ready";
}

StatusKind atlasStateKind(const AtlasTextures& atlas) {
    if (!atlas.assetRootUsable()) {
        // No install on disk is only a problem when there is no embedded set to
        // fall back to. The built-in fallback is informational, not a success.
        return embeddedAtlasCount() > 0 ? StatusKind::Neutral : StatusKind::Error;
    }
    if (atlas.queuedCount() > 0) {
        return StatusKind::Running;
    }
    if (atlas.failedCount() > 0) {
        return StatusKind::Warning;
    }
    return StatusKind::Success;
}

} // namespace

void WorldPage::draw(PanelContext& context) {
    core::AppContext& app = *context.app;

    // One lookup, one bot: the selection is the same one the Bots page uses, so
    // switching bots there switches worlds here immediately.
    zephyr::bot::Bot* bot = nullptr;
    if (app.bots != nullptr && context.selectedBotId != 0) {
        bot = app.bots->find(context.selectedBotId);
    }

    if (beginPanelPage("world_page")) {
        // Ordered empty states, most fundamental first. Each names its real
        // reason rather than showing an empty frame.
        if (bot == nullptr) {
            if (app.bots == nullptr || app.bots->count() == 0) {
                emptyState("No bots", "Add a bot on the Bots page to see its world here.");
            } else {
                emptyState("No bot selected", "Pick a bot to see the world it is standing in.");
            }
            drawAssetStatus(context);
        } else {
            drawToolbar(context, *bot);

            if (!bot->hasWorld()) {
                emptyState("Bot is not in a world", "Warp it into a world to see the map.");
                drawAssetStatus(context);
            } else {
                const float available = ImGui::GetContentRegionAvail().x;
                const float inspectorWidth =
                    std::clamp(available * kInspectorMaxFraction, kMinInspectorWidth, kInspectorWidth);
                const float mapWidth =
                    showInspector_
                        ? std::max(120.0f, available - inspectorWidth - 8.0f)
                        : available;

                ImGui::BeginChild("##world_map", ImVec2(mapWidth, 0.0f), ImGuiChildFlags_None);
                // Game look hides the engineering overlays; the canvas reads both
                // flags, but pinning showGrid off here means the same answer
                // whether the page or the canvas is asked.
                state_.gameLook = gameLook_;
                state_.showGrid = showGrid_ && !gameLook_;
                state_.showDrops = showDrops_;
                state_.showPlayers = showPlayers_;
                state_.showWalkable = showWalkable_;
                // Block mode is the user's choice, forced on only when there are
                // no sprites to draw at all -- neither on disk nor compiled in.
                // Forcing it on an empty cache was right before the atlases were
                // embedded; now it would hide the very sprites the exe carries.
                const bool noSprites =
                    context.atlas == nullptr || !spritesAvailable(*context.atlas);
                state_.flatBlocks = flatBlocks_ || noSprites;
                // This page owns the click: the canvas publishes a tile and the
                // handler below walks the bot there. Declared every frame because
                // the bot detail page draws the same canvas read-only.
                state_.allowClick = true;
                // Holding the left button and moving pans the map instead of
                // walking: a drag that ends elsewhere must never also send the
                // bot there. The canvas splits the two by distance.
                state_.allowPan = true;
                // This page also owns the zoom: the wheel zooms the map, and the
                // bot detail picture explicitly turns the same field off.
                state_.allowZoom = true;
                // The world fills the width edge to edge; the height scrolls.
                state_.fillWidth = true;
                // Tiles stay readable, so a world bigger than the map scrolls
                // under the wheel rather than shrinking past legibility.
                state_.minTilePixels = kMinTilePixels;

                if (context.atlas != nullptr) {
                    const size_t budget = static_cast<size_t>(std::max<int64_t>(
                        1, app.config.getInt("assets.atlas_load_budget", 2)));
                    WorldCanvas canvas;
                    canvas.draw(*bot, state_, *context.atlas, budget);
                } else {
                    emptyState("Sprite cache unavailable");
                }

                // The gestures are not discoverable from a bare map: a click, a
                // drag and the wheel do three different things, so they are said
                // once, in a pill over the canvas corner. Bottom-right: the
                // canvas readout owns bottom-left, so a pill there would sit
                // on top of it. Drawn in game look too -- that is the default,
                // and hiding the only hint there would hide it always.
                {
                    const ImVec2 winPos = ImGui::GetWindowPos();
                    const ImVec2 winSize = ImGui::GetWindowSize();
                    const char* legend = "click to walk  ·  drag to pan  ·  wheel zoom";
                    const ImVec2 text = ImGui::CalcTextSize(legend);
                    const ImVec2 pad(8.0f, 4.0f);
                    const ImVec2 pill(text.x + pad.x * 2.0f, text.y + pad.y * 2.0f);
                    const ImVec2 min(winPos.x + winSize.x - pill.x - 8.0f,
                                     winPos.y + winSize.y - pill.y - 8.0f);
                    const ImVec2 max(min.x + pill.x, min.y + pill.y);
                    const Palette p = palette();
                    ImGui::GetWindowDrawList()->AddRectFilled(
                        min, max,
                        ImGui::ColorConvertFloat4ToU32(
                            ImVec4(p.background[0], p.background[1], p.background[2], 0.72f)),
                        activeTheme().rounding);
                    ImGui::GetWindowDrawList()->AddText(
                        ImVec2(min.x + pad.x, min.y + pad.y),
                        ImGui::ColorConvertFloat4ToU32(
                            ImVec4(p.text[0], p.text[1], p.text[2], 1.0f)),
                        legend);
                }

                ImGui::EndChild();

                // A left click on a tile is a "walk there" request, and it is the
                // only way to move a bot from this page. It goes through
                // Bot::walkPath, which remembers the destination and walks one
                // step per tick, so one click covers the whole route instead of
                // one tile. Punch/place/drop stay on the bot detail panel: those
                // change the world, and nothing here may do that.
                if (state_.clickedX >= 0) {
                    state_.selectedX = state_.clickedX;
                    state_.selectedY = state_.clickedY;
                    const core::Status status = bot->walkPath(state_.clickedX, state_.clickedY);
                    if (status.isOk()) {
                        walkStatus_.clear();
                    } else if (bot::pacedOut(status)) {
                        // A refusal sends nothing and loses nothing; the next
                        // click retries. Reporting it as an error would be a lie.
                        walkStatus_ = "walk queued behind the pacer";
                        walkStatusKind_ = StatusKind::Neutral;
                    } else {
                        walkStatus_ = "cannot walk there: " + std::string(status.error().message());
                        walkStatusKind_ = StatusKind::Error;
                    }
                }

                if (showInspector_) {
                    ImGui::SameLine();
                    if (ImGui::BeginChild("##world_inspector", ImVec2(inspectorWidth, 0.0f),
                                          ImGuiChildFlags_Borders)) {
                        drawInspector(*bot);
                    }
                    ImGui::EndChild();
                }
            }
        }
    }
    endPanelPage();
}

void WorldPage::drawToolbar(PanelContext& context, zephyr::bot::Bot& bot) {
    const game::World& world = bot.world().world();

    if (beginToolbarRow("world_toolbar")) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(icon::label(icon::World, bot.world().name().c_str()));
        setTooltip(bot.world().name());

        ImGui::SameLine();
        mutedText(std::to_string(world.width()) + " x " + std::to_string(world.height()));
        setTooltip("world size in tiles");

        ImGui::SameLine();
        mutedText(std::to_string(bot.players().size()) + " players");
        setTooltip("players currently in this world");

        if (const game::Player* local = bot.localPlayer(); local != nullptr) {
            ImGui::SameLine();
            mutedText(std::string("bot ") + std::to_string(local->x) + ", " +
                      std::to_string(local->y));
            setTooltip("the local player's tile");
        }

        // Whether a click may break the block in the way. Off by default: the
        // bot would punch the wall in front of it, and a bot that keeps
        // punching a tile the server refuses to break is what the anti-cheat
        // reads as an attack -- it cost the owner an account.
        ImGui::SameLine(0.0f, 14.0f);
        bool dig = bot.digThroughBlocks();
        if (toggleSwitch("world_dig_through", "Dig through blocks", dig,
                         toggleSwitchWidth("Dig through blocks"))) {
            bot.setDigThroughBlocks(dig);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }
        setTooltip("Let a click break the block that is in the way. Off by default: "
                   "the bot punches the wall, and a bot that keeps punching a tile the "
                   "server ignores is what the anti-cheat reads as an attack.");

        // Warp belongs where the world is looked at. Its destination is still the
        // user's; the bot detail strip carries the same verb for a fixed page.
        if (warpBotId_ != bot.id()) {
            warpBotId_ = bot.id();
            warpWorld_ = bot.config().world;
        }
        ImGui::SameLine(0.0f, 14.0f);
        static_cast<void>(textField("world_warp_target", warpWorld_, "World to enter", 0, 150.0f));
        ImGui::SameLine();
        if (actionButton(icon::World, "Warp", !warpWorld_.empty(), "Enter this world", 0, 0.0f,
                         ButtonVariant::Primary)) {
            const core::Status status = bot.warp(warpWorld_, true);
            walkStatus_ = status.isOk() ? "warp requested to " + warpWorld_
                                        : status.error().toString();
            walkStatusKind_ = status.isOk() ? StatusKind::Success : StatusKind::Warning;
        }

        // One View menu instead of a row of checkboxes that vanished when the
        // window was too narrow: a hidden control is worse than a nested one.
        const ImGuiStyle& style = ImGui::GetStyle();
        const float right = ImGui::GetContentRegionMax().x;
        const std::string viewLabel = icon::label(icon::CaretDown, "View");
        const float menuWidth =
            ImGui::CalcTextSize(viewLabel.c_str()).x + style.FramePadding.x * 2.0f + 10.0f;
        ImGui::SameLine(std::max(ImGui::GetCursorPosX(), right - menuWidth));
        if (ImGui::Button(viewLabel.c_str(), ImVec2(menuWidth, 0.0f))) {
            ImGui::OpenPopup("##world_view_menu");
        }
        setTooltip("Map layers, the inspector and the fit reset");
        if (ImGui::BeginPopup("##world_view_menu")) {
            // First: it changes what the other entries mean. Grid has nothing to
            // draw while this is on, so it is disabled rather than silently
            // overridden by the page.
            ImGui::Checkbox("Game look", &gameLook_);
            setTooltip("Draw the map the way the game client does: black backdrop, the world's "
                       "weather behind the tiles, and no grid or coordinate readout");
            ImGui::BeginDisabled(gameLook_);
            ImGui::Checkbox("Grid", &showGrid_);
            if (gameLook_) {
                ImGui::SameLine();
                ImGui::TextDisabled("(hidden)");
            }
            ImGui::EndDisabled();
            ImGui::Checkbox("Players", &showPlayers_);
            ImGui::Checkbox("Drops", &showDrops_);
            ImGui::Checkbox("Walkable", &showWalkable_);
            ImGui::Checkbox("Flat blocks", &flatBlocks_);
            setTooltip("Draw each tile as a flat coloured square instead of rttex sprites -- no atlas decoding, lighter on low-spec and RDP");
            ImGui::Separator();
            ImGui::Checkbox("Tile inspector", &showInspector_);
            setTooltip("The right-hand panel that describes the tile under the pointer");
            ImGui::Separator();
            // The world blob names its weather, and that is what decides the sky
            // the game look paints -- or why it paints nothing. An id above the
            // client's own enum still prints, as "weather 91".
            {
                const uint16_t weather =
                    world.currentWeather() != 0 ? world.currentWeather() : world.baseWeather();
                ImGui::TextDisabled("weather  %s", game::weatherTypeName(weather).c_str());
                setTooltip("weather id " + std::to_string(weather) +
                           " from the world file (base " + std::to_string(world.baseWeather()) +
                           "); the backdrop is a tint, not the retail renderer's own art");
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Fit / recentre")) {
                state_.panX = 0.0f;
                state_.panY = 0.0f;
                state_.zoomFactor = 1.0f;
            }
            ImGui::EndPopup();
        }
    }
    endToolbarRow();

    // The outcome of the last click-to-walk, when there was one. A successful
    // request says nothing at all: the bot visibly moves, and a line per click
    // would be noise.
    if (!walkStatus_.empty()) {
        coloredText(walkStatus_, walkStatusKind_);
    }

    // Diagnostics, only when there is something true to report.
    if (context.atlas != nullptr) {
        const AtlasTextures& atlas = *context.atlas;
        if (!spritesAvailable(atlas)) {
            coloredText(std::string("no sprite atlases available; tiles are drawn as blocks "
                                    "carrying their real item id. Set the install directory in the "
                                    "Database page's Game assets section."),
                         StatusKind::Warning);
        } else {
            badge(atlasStateLabel(atlas), atlasStateKind(atlas));
            ImGui::SameLine();
            mutedText(std::to_string(atlas.residentCount()) + " atlases resident, " +
                      std::to_string(atlas.queuedCount()) + " queued");
            const std::vector<std::string> missing = atlas.failures();
            if (!missing.empty()) {
                ImGui::SameLine();
                coloredText(std::to_string(missing.size()) + " unreadable", StatusKind::Warning);
                if (ImGui::IsItemHovered()) {
                    setTooltip("missing: " + [&missing] {
                        std::string joined;
                        for (const std::string& name : missing) {
                            if (!joined.empty()) {
                                joined += ", ";
                            }
                            joined += name;
                        }
                        return joined;
                    }());
                }
            }
        }
    }
}

void WorldPage::drawInspector(zephyr::bot::Bot& bot) {
    const game::World& world = bot.world().world();
    const game::ItemDatabase* items = world.items();

    // The hovered tile while the pointer is over the map, otherwise the one
    // that was clicked. Both are real coordinates; neither is ever invented.
    int32_t x = state_.hoverX;
    int32_t y = state_.hoverY;
    bool hovered = world.inBounds(x, y);

    if (!hovered) {
        x = state_.selectedX;
        y = state_.selectedY;
    }

    if (!world.inBounds(x, y)) {
        emptyState("No tile selected");
        return;
    }

    const game::Tile* tile = world.tile(x, y);
    if (tile == nullptr) {
        mutedText("That tile is outside the world");
        return;
    }

    sectionHeader(std::string(hovered ? "Hovering " : "Tile ") + std::to_string(x) + ", " +
                   std::to_string(y));
    const auto itemRow = [&](const char* label, uint16_t id) {
        if (id == 0) {
            return;
        }
        const std::string name = items != nullptr ? items->nameOf(id) : std::string();
        propertyRow(label, "#" + std::to_string(id) + (name.empty() ? "" : "  " + name));
    };
    itemRow("background", tile->background);
    itemRow("foreground", tile->foreground);
    if (tile->hasExtra()) {
        propertyRow("object", std::string(tile->extraName()));
        if (tile->objectData != 0) {
            propertyRow("object data", std::to_string(tile->objectData));
        }
    }
    static const char* kHexDigits = "0123456789ABCDEF";
    std::string flagHex;
    for (int shift = 12; shift >= 0; shift -= 4) {
        flagHex.push_back(kHexDigits[(tile->flags >> shift) & 0xF]);
    }
    propertyRow("flags", "0x" + flagHex);
    if (tile->hasParent()) {
        propertyRow("parent tile", std::to_string(tile->parent));
    }
    if (tile->isFlippedX()) {
        propertyRow("mirrored", "yes");
    }
    propertyRow("walkable", bot.world().isWalkable(x, y) ? "yes" : "no");
    if (tile->isSign() && !tile->signText.empty()) {
        propertyRow("sign", tile->signText);
    }
    if (tile->isSeed()) {
        propertyRow("seed age", std::to_string(tile->seedAge));
    }

    const std::vector<int32_t> occupants = bot.players().playersAt(x, y);
    if (!occupants.empty()) {
        ImGui::Separator();
        sectionHeader("Players here");
        for (const int32_t netId : occupants) {
            const game::Player* player = bot.players().find(netId);
            if (player != nullptr) {
                ImGui::TextUnformatted(player->name.c_str());
                setTooltip(player->name);
                ImGui::SameLine();
                mutedText("#" + std::to_string(netId));
            }
        }
    }

    // Anything actually on the floor of this tile, from the dropped item list.
    const std::vector<game::DroppedItem> drops = world.droppedItems();
    bool anyDrop = false;
    for (const game::DroppedItem& drop : drops) {
        if (drop.tileX() == x && drop.tileY() == y) {
            if (!anyDrop) {
                ImGui::Separator();
                sectionHeader("Dropped here");
                anyDrop = true;
            }
            const std::string name = items != nullptr ? items->nameOf(drop.itemId) : std::string();
            propertyRow("#" + std::to_string(drop.itemId) + " x" + std::to_string(drop.count),
                        name);
        }
    }
}

void WorldPage::drawAssetStatus(PanelContext& context) {
    if (context.atlas == nullptr || context.app == nullptr) {
        return;
    }
    const game::AssetProbe& assets = context.app->assets;
    if (!assets.root.empty() && assets.itemsPath.empty()) {
        coloredText("No items.dat under " + assets.root +
                        "; item names and sprites are unavailable",
                    StatusKind::Warning);
    } else if (assets.root.empty()) {
        const std::vector<std::string> tried = game::candidateAssetRoots();
        std::string first;
        for (const std::string& path : tried) {
            if (!first.empty()) {
                first += ", ";
            }
            first += path;
        }
        if (!first.empty()) {
            mutedText("Searched: " + first);
        }
    }
}

} // namespace zephyr::ui
