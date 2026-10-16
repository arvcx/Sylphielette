#include "UI/Panels/WorldPage.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

#include <imgui.h>

#include "Bot/BotActions.hpp"
#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"
#include "UI/UIIcons.hpp"

namespace sylphie::ui {

namespace {

/// Width of the inspector column, and the share of the page it may take when
/// the window is narrow. Both are read well at the minimum window size.
constexpr float kInspectorWidth = 320.0f;
constexpr float kInspectorMaxFraction = 0.42f;
constexpr float kMinInspectorWidth = 220.0f;

/// A short tag describing the sprite situation, so the toolbar never implies
/// the world is fully rendered when it is not.
const char* atlasStateLabel(const AtlasTextures& atlas) {
    if (!atlas.assetRootUsable()) {
        return "no install";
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
        return StatusKind::Error;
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

WorldPage::Camera& WorldPage::cameraFor(uint32_t botId) {
    return cameras_[botId];
}

void WorldPage::draw(PanelContext& context) {
    core::AppContext& app = *context.app;

    // One lookup, one bot: the selection is the same one the Bots page uses, so
    // switching bots there switches worlds here immediately.
    sylphie::bot::Bot* bot = nullptr;
    if (app.bots != nullptr && context.selectedBotId != 0) {
        bot = app.bots->find(context.selectedBotId);
    }

    if (beginPanelPage("world_page")) {
        // Ordered empty states, most fundamental first. Each names its real
        // reason rather than showing an empty frame.
        if (bot == nullptr) {
            if (app.bots == nullptr || app.bots->count() == 0) {
                emptyState("no bots", "create a bot on the Bots page to inspect its world");
            } else {
                emptyState("no bot selected",
                           "select a bot on the Bots page and its world appears here");
            }
            drawAssetStatus(context);
        } else {
            drawToolbar(context, *bot);

            if (!bot->hasWorld()) {
                emptyState("the bot is not in a world",
                           std::string(bot->name()) + " has not received a world; join one from the "
                                                     "Bots page");
                drawAssetStatus(context);
            } else {
                const float available = ImGui::GetContentRegionAvail().x;
                const float inspectorWidth =
                    std::clamp(available * kInspectorMaxFraction, kMinInspectorWidth, kInspectorWidth);
                const float mapWidth = std::max(120.0f, available - inspectorWidth - 8.0f);

                ImGui::BeginChild("##world_map", ImVec2(mapWidth, 0.0f), ImGuiChildFlags_None);
                Camera& camera = cameraFor(context.selectedBotId);
                state_.zoomFactor = camera.zoomFactor;
                state_.showGrid = showGrid_;
                state_.showDrops = showDrops_;
                state_.showPlayers = showPlayers_;
                state_.showWalkable = showWalkable_;
                // Block mode is the user's choice, forced on when there is no
                // usable asset root: with no atlases every tile would be a
                // placeholder block anyway, and the category-coloured block is
                // the more readable of the two.
                const bool noAssets =
                    context.atlas == nullptr || !context.atlas->assetRootUsable();
                state_.blocksOnly = blocksOnly_ || noAssets;

                if (context.atlas != nullptr) {
                    const size_t budget = static_cast<size_t>(std::max<int64_t>(
                        1, app.config.getInt("assets.atlas_load_budget", 2)));
                    WorldCanvas canvas;
                    canvas.draw(*bot, state_, *context.atlas, budget);
                } else {
                    emptyState("no sprite cache", "the renderer did not start, so nothing can be drawn");
                }

                // The canvas mutates the zoom every frame (wheel); writing it
                // back per bot is what makes the view stick across bots.
                camera.zoomFactor = state_.zoomFactor;
                ImGui::EndChild();

                // A direction pad key moves the bot one tile. Held repeats reuse
                // the same path as a tap; the bot's own pacer keeps the rate.
                if ((state_.stepDx != 0 || state_.stepDy != 0) && bot->hasWorld()) {
                    const game::Player* local = bot->localPlayer();
                    if (local == nullptr) {
                        walkStatus_ = "the bot has no local player yet";
                        walkStatusKind_ = StatusKind::Warning;
                    } else {
                        const int32_t nx = local->x + state_.stepDx;
                        const int32_t ny = local->y + state_.stepDy;
                        if (!bot->world().canTraverse(local->x, local->y, nx, ny)) {
                            walkStatus_ = "blocked";
                            walkStatusKind_ = StatusKind::Warning;
                        } else {
                            const core::Status moved = bot->moveTo(nx, ny);
                            if (moved.isOk()) {
                                walkStatus_ = "step " + std::to_string(nx) + ", " +
                                              std::to_string(ny);
                                walkStatusKind_ = StatusKind::Running;
                            } else if (bot::pacedOut(moved)) {
                                walkStatus_ = "movement is paced";
                                walkStatusKind_ = StatusKind::Neutral;
                            } else {
                                walkStatus_ = moved.error().message();
                                walkStatusKind_ = StatusKind::Error;
                            }
                        }
                    }
                }

                // A left click on a walkable tile walks the bot there. The path
                // uses the directional (4-way) search, which obeys the game's
                // one-way and platform rules, and is recomputed per step.
                if (state_.clickedX >= 0 && bot->hasWorld()) {
                    const int32_t cx = state_.clickedX;
                    const int32_t cy = state_.clickedY;
                    if (!bot->world().isWalkable(cx, cy)) {
                        walkStatus_ = "there is a block on that tile";
                        walkStatusKind_ = StatusKind::Warning;
                    } else {
                        const core::Status walked = bot->walkPath(cx, cy);
                        if (walked.isOk()) {
                            walkStatus_ = "walking to " + std::to_string(cx) + ", " +
                                          std::to_string(cy);
                            walkStatusKind_ = StatusKind::Running;
                        } else if (bot::pacedOut(walked)) {
                            walkStatus_ = "movement is paced; the walk will continue";
                            walkStatusKind_ = StatusKind::Neutral;
                        } else {
                            walkStatus_ = walked.error().message();
                            walkStatusKind_ = StatusKind::Error;
                        }
                    }
                }

                ImGui::SameLine();
                if (ImGui::BeginChild("##world_inspector", ImVec2(inspectorWidth, 0.0f),
                                      ImGuiChildFlags_Borders)) {
                    drawInspector(*bot);
                }
                ImGui::EndChild();
            }
        }
    }
    endPanelPage();
}

void WorldPage::drawWarpControl(sylphie::bot::Bot& bot) {
    const std::vector<std::string> suggestions = bot.warpSuggestions();
    const std::string current = bot.world().name();

    // The field defaults to the current world, so the control always shows
    // something meaningful instead of an empty box. An empty field is not
    // "the current world" though, so it is written back rather than left to a
    // sentinel — that way the warp button's disabled reason is about the bot,
    // not about the user having to notice a blank input first.
    if (warpTarget_.empty()) {
        warpTarget_ = current.empty() ? bot.config().world : current;
    }

    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(icon::Exchange);
    setTooltip("Warp this bot to another world");

    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.0f);
    if (textField("warp_target", warpTarget_, "WORLD", 0, 120.0f)) {
        warpStatus_.clear();
    }
    setTooltip("World to join. Upper case; the server has no such world otherwise.");

    // The suggestions as a dropdown beside the field. A combo on its own could
    // not reach a world the bot has never visited, and the field on its own
    // would make the user type names they can see on screen.
    ImGui::SameLine();
    ImGui::SetNextItemWidth(96.0f);
    if (suggestions.empty()) {
        ImGui::BeginDisabled();
        ImGui::SmallButton("known");
        ImGui::EndDisabled();
        setTooltip("No world has been visited yet.");
    } else if (ImGui::BeginCombo("##warp_suggestions", "known")) {
        for (const std::string& name : suggestions) {
            // The current world is in the list on purpose: it is the thing a
            // user most often wants to go back to after a detour.
            const bool here = name == current;
            if (ImGui::Selectable(name.c_str(), warpTarget_ == name)) {
                warpTarget_ = name;
                warpStatus_.clear();
            }
            if (here) {
                setTooltip("The world this bot is in now");
            }
        }
        ImGui::EndCombo();
    }
    setTooltip("Worlds this bot has been to, plus a few common ones");

    // One refusal reason, computed once, so the tooltip and the enabled state
    // can never disagree — a disabled button that says nothing is the exact
    // thing PRD G-9 is about. canWarp sends nothing and takes no pacing slot,
    // so asking here does not warp the bot or throttle it.
    const core::Status ready = bot.canWarp(warpTarget_);
    std::string reason;
    if (!ready.isOk()) {
        if (bot::pacedOut(ready)) {
            const std::string_view wait = ready.error().contextValue("retry_after_ms");
            reason = "warping is paced: retry in " +
                     (wait.empty() ? std::string("a moment") : std::string(wait)) + "ms";
        } else {
            reason = ready.error().message();
        }
    }

    ImGui::SameLine();
    ImGui::BeginDisabled(!reason.empty());
    if (ImGui::Button("Warp")) {
        const core::Status status = bot.warp(warpTarget_, true);
        if (status.isOk()) {
            warpStatus_ = "warping to " + warpTarget_;
            warpStatusKind_ = StatusKind::Running;
        } else if (bot::pacedOut(status)) {
            const std::string_view wait = status.error().contextValue("retry_after_ms");
            warpStatus_ = "paced: retry in " +
                          (wait.empty() ? std::string("a moment") : std::string(wait)) + "ms";
            warpStatusKind_ = StatusKind::Neutral;
        } else {
            warpStatus_ = status.error().message();
            warpStatusKind_ = StatusKind::Error;
        }
    }
    ImGui::EndDisabled();
    if (!reason.empty()) {
        setTooltip(reason);
    } else {
        setTooltip("Join another world. Running automation is cancelled.");
    }

    if (!warpStatus_.empty()) {
        ImGui::SameLine();
        coloredText(warpStatus_, warpStatusKind_);
    }
}

void WorldPage::drawToolbar(PanelContext& context, sylphie::bot::Bot& bot) {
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

        // The warp control sits on the left, right after the values it replaces.
        // It is drawn before the right-hand toggles so those can still be pinned
        // to the far edge.
        drawWarpControl(bot);

        // Right hand side: the view toggles and a fit-reset. Sized to their own
        // content rather than actionButton's fixed seventh of the row, which
        // would leave most of the bar empty at this button count.
        const float right = ImGui::GetContentRegionMax().x;
        const char* labels[] = {"Grid", "Players", "Drops", "Walk", "Blocks"};
        bool* toggles[] = {&showGrid_, &showPlayers_, &showDrops_, &showWalkable_, &blocksOnly_};
        const char* hints[] = {
            "Overlay the tile grid",
            "Draw players and the local character",
            "Draw dropped items",
            "Highlight every tile the bot can walk on, using the real collision type",
            "World-only block view: draw each tile as a category-coloured block, no sprite "
            "atlas or cosmetics. Players become coloured markers. Turns on automatically "
            "when no game assets are found"};
        const size_t count = sizeof(toggles) / sizeof(toggles[0]);
        const ImGuiStyle& style = ImGui::GetStyle();
        float width = 0.0f;
        for (size_t i = 0; i < count; ++i) {
            width += ImGui::CalcTextSize(labels[i]).x + style.FramePadding.x * 2.0f +
                     style.ItemSpacing.x;
        }
        width += ImGui::CalcTextSize("Fit").x + style.FramePadding.x * 2.0f;

        if (width < right - ImGui::GetCursorPosX()) {
            ImGui::SameLine(right - width);
            for (size_t i = 0; i < count; ++i) {
                ImGui::Checkbox(labels[i], toggles[i]);
                if (i + 1 < count) {
                    ImGui::SameLine();
                }
                setTooltip(hints[i]);
            }
            ImGui::SameLine();
            if (ImGui::Button("Fit")) {
                // The whole world fits by default, so "fit" resets the wheel
                // zoom and recentres after a pan.
                state_.zoomFactor = 1.0f;
                state_.panX = 0.0f;
                state_.panY = 0.0f;
            }
            setTooltip("Show the whole world at the fit scale and recentre");
        }
    }
    endToolbarRow();

    // Diagnostics, only when there is something true to report.
    if (context.atlas != nullptr) {
        const AtlasTextures& atlas = *context.atlas;
        if (!atlas.assetRootUsable()) {
            coloredText(std::string("no Growtopia install found; tiles are drawn as blocks "
                                    "carrying their real item id. Set the install directory in "
                                    "Settings > Game assets."),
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

void WorldPage::drawInspector(sylphie::bot::Bot& bot) {
    const game::World& world = bot.world().world();
    const game::ItemDatabase* items = world.items();

    // The hovered tile while the pointer is over the map, otherwise the one
    // that was clicked. Both are real coordinates; neither is ever invented.
    int32_t x = state_.hoverX;
    int32_t y = state_.hoverY;
    bool hovered = world.inBounds(x, y);

    if (!walkStatus_.empty()) {
        coloredText(walkStatus_, walkStatusKind_);
        ImGui::Separator();
    }

    if (!hovered) {
        x = state_.selectedX;
        y = state_.selectedY;
    }

    if (!world.inBounds(x, y)) {
        emptyState("no tile", "move the pointer over the map to inspect a tile");
        return;
    }

    const game::Tile* tile = world.tile(x, y);
    if (tile == nullptr) {
        mutedText("that tile is outside the world");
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
        coloredText("no items.dat under " + assets.root +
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
            mutedText("searched: " + first);
        }
    }
}

} // namespace sylphie::ui
