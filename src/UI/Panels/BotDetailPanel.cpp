#include "UI/Panels/BotDetailPanel.hpp"

#include "Game/World/WorldScan.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Components/WorldCanvas.hpp"
#include "UI/Panels/BotStatusText.hpp"
#include "UI/PanelSettings.hpp"
#include "UI/UIAsync.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UINotify.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"
#include "UI/UIFonts.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <random>
#include <sstream>
#include <vector>

#include <imgui.h>
#include <imgui_internal.h>

#include "Bot/Automation/AutomationManager.hpp"
#include "Bot/Automation/AutoGeigerTask.hpp"
#include "Bot/Automation/DirtFarmTask.hpp"
#include "Bot/Automation/Presets.hpp"
#include "Bot/BotActions.hpp"
#include "Bot/BotProxyStatus.hpp"
#include "Bot/FleetState.hpp"
#include "Bot/BotManager.hpp"
#include "Bot/BotState.hpp"
#include "Bot/Farming/FarmingEngine.hpp"
#include "Bot/Pathfinding/Pathfinder.hpp"
#include "Core/Application.hpp"
#include "Core/Json.hpp"
#include "Core/Logger.hpp"
#include "Game/Text/ColorCodes.hpp"
#include "Game/World/WeatherType.hpp"
#include "Protocol/GameUpdatePacket.hpp"

namespace zephyr::ui {

namespace {

constexpr const char* kSubsystem = "ui.botdetail";
constexpr int kRotationTabIndex = 6;
constexpr int kLogsTabIndex = 7;
constexpr int kConsoleTabIndex = 8;
constexpr int kTrafficTabIndex = 9;

/// HH:MM:SS for a log line. Local time, because a user reading a log is
/// comparing it against their own clock, not the server's.
std::string formatLogClock(std::chrono::system_clock::time_point time) {
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm parts{};
#if defined(_WIN32)
    localtime_s(&parts, &seconds);
#else
    localtime_r(&seconds, &parts);
#endif
    char buffer[16] = {};
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &parts);
    return buffer;
}

/// One chat line per entry in the text area. Blank lines are dropped: the server
/// carries no empty message, and keeping one would burn a turn in the rotation.
/// Lines are capped at `Bot::say`'s own 200-byte ceiling so a pasted paragraph
/// cannot become a send that is refused every time it comes around.
std::vector<std::string> splitChatLines(const std::string& text) {
    constexpr size_t kMaxLine = 200;
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= text.size()) {
        const size_t end = text.find('\n', start);
        std::string line =
            text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        // A CRLF paste leaves a '\r' that would otherwise be sent as part of the
        // message.
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
            line.pop_back();
        }
        if (line.size() > kMaxLine) {
            line.resize(kMaxLine);
        }
        if (!line.empty()) {
            lines.push_back(std::move(line));
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return lines;
}

/// The panel's navigation idiom: a row of equal-width toggle buttons, taller
/// than a normal button so it reads as a band rather than as a second toolbar,
/// with the active one carrying the accent. Returns the index that was clicked,
/// or -1.
///
/// `glyphs` may be null, or hold a null entry, for a row that is label only; the
/// sub-tab row uses that, which is what keeps it reading as subordinate to the
/// main row rather than as a second one of equal weight.
int drawTabRow(const char* id, const char* const* glyphs, const char* const* labels, int count,
               int active, float height) {
    if (count <= 0) {
        return -1;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float spacing = style.ItemSpacing.x;
    // The panel is allowed to be as narrow as the documented 720x480 minimum, and
    // seven tabs on one line there leaves every button too narrow to draw its own
    // label: the row then runs past the right edge and the last tabs are not
    // clickable at all. Wrap into as many rows as the width needs, at a floor based on
    // the widest label.
    float minTabWidth = 0.0f;
    for (int i = 0; i < count; ++i) {
        const char* label = glyphs != nullptr && glyphs[i] != nullptr
                                ? icon::label(glyphs[i], labels[i]) : labels[i];
        minTabWidth = std::max(minTabWidth,
                              ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f);
    }
    const float avail = ImGui::GetContentRegionAvail().x;
    const float singleRow =
        (avail - spacing * static_cast<float>(count - 1)) / static_cast<float>(count);
    int perRow = count;
    if (singleRow < minTabWidth) {
        perRow = std::clamp(static_cast<int>((avail + spacing) / (minTabWidth + spacing)), 1, count);
        const int rowCount = (count + perRow - 1) / perRow;
        perRow = (count + rowCount - 1) / rowCount;
    }
    const int rows = (count + perRow - 1) / perRow;
    const float width =
        (avail - spacing * static_cast<float>(perRow - 1)) / static_cast<float>(perRow);

    // BeginChild always pushes a window, so the EndChild below is unconditional.
    // The BeginTable rule is the opposite one and does not apply here.
    ImGui::BeginChild(id, ImVec2(0.0f, rows * height + (rows - 1) * style.ItemSpacing.y),
                      ImGuiChildFlags_None);

    int clicked = -1;
    for (int i = 0; i < count; ++i) {
        if (i % perRow == 0 && i + perRow > count) {
            const int remaining = count - i;
            const float used = remaining * width + (remaining - 1) * spacing;
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (avail - used) * 0.5f));
        } else if (i % perRow != 0) {
            ImGui::SameLine();
        }
        const char* text = glyphs != nullptr && glyphs[i] != nullptr
            ? icon::label(glyphs[i], labels[i]) : labels[i];
        if (navigationTab(text, ImVec2(width, height), active == i)) clicked = i;
    }
    ImGui::EndChild();
    return clicked;
}

} // namespace

void BotDetailPanel::focusLogs(int logTab) {
    tab_ = kLogsTabIndex;
    logTab_ = std::clamp(logTab, 0, 3);
}

void BotDetailPanel::draw(PanelContext& context, bool embedded) {
    core::AppContext& app = *context.app;
    zephyr::bot::Bot* bot = app.bots != nullptr ? app.bots->find(context.selectedBotId) : nullptr;

    if (!embedded) beginPanelPage("botdetail");
    if (bot == nullptr) {
        emptyState("No bot selected", "Pick a bot on the left to see its world, "
                                      "its log and its controls.");
        if (!embedded) endPanelPage();
        return;
    }

    // A header band: the bot's name and a live status chip, so the detail page
    // always answers "whose page is this" at a glance instead of only naming it
    // in a tab far down.
    {
        const bot::BotSnapshot headerSnap = bot->snapshot();
        const Palette p = palette();
        if (ImGui::BeginChild("##botdetail_header", ImVec2(0.0f, toolbarRowHeight()), ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar)) {
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + toolbarRowHeight()),
                              ImGui::ColorConvertFloat4ToU32(
                                  ImVec4(p.surfaceRaised.x, p.surfaceRaised.y, p.surfaceRaised.z,
                                         0.55f)),
                              std::min(activeTheme().rounding, space(1)));
            const bool online = bot::isOnline(headerSnap.state);
            const float leaveWidth = ImGui::CalcTextSize(icon::SignOut).x + space(2) +
                                     ImGui::CalcTextSize("Leave world").x +
                                     ImGui::GetStyle().FramePadding.x * 2.0f;
            const float actionsX = pos.x + width - leaveWidth;
            const uint32_t ping = online ? headerSnap.pingMs : 0;
            const std::string pingLabel = ping > 0 ? std::to_string(ping) + " ms" : std::string();
            const char* stateLabel = bot::toString(headerSnap.state);
            const float reserved = ImGui::CalcTextSize(pingLabel.c_str()).x +
                                   ImGui::CalcTextSize(stateLabel).x + space(7);
            const std::string displayName = ellipsize(
                botDisplayName(headerSnap), std::max(48.0f, actionsX - pos.x - reserved));
            icon::text(icon::Bots, displayName.c_str());
            if (!pingLabel.empty()) {
                ImGui::SameLine(0.0f, space(2));
                const ImVec4 pingColour = ping <= 120 ? p.textMuted
                                            : ping <= 250 ? p.warning : p.error;
                ImGui::TextColored(ImVec4(pingColour.x, pingColour.y, pingColour.z, 1.0f),
                                   "%s", pingLabel.c_str());
            }
            ImGui::SameLine();
            // The state chip, coloured by state, is the one number a user
            // watches on this page.
            badge(stateLabel, botStateKind(headerSnap.state));

            // Why it is not up, when there is a reason. A bare "error" on the one
            // line this page always shows is the least useful thing it could say,
            // and the hold is the fact the user opened the page for.
            const std::string hold = loginHoldLabel(headerSnap);
            if (!hold.empty()) {
                ImGui::SameLine();
                const float holdAvail =
                    actionsX - ImGui::GetCursorScreenPos().x - space(1);
                badge(ellipsize(hold, std::max(60.0f, holdAvail)),
                      loginHoldKind(headerSnap));
                setTooltip(headerSnap.loginHoldReason.empty() ? hold : headerSnap.loginHoldReason);
            }

            ImGui::SetCursorScreenPos(ImVec2(actionsX, pos.y));
            if (actionButton(icon::SignOut, "Leave world", bot->hasWorld(),
                             "Leave the current world and stay connected")) {
                static_cast<void>(bot->leaveWorld());
            }
            const bool actionsHovered = ImGui::IsItemHovered();

            // Hovering the band answers "how long has it been online": the chip
            // says what it is doing, not since when, and the duration is the
            // next question a watcher asks. Skipped over the buttons, whose
            // own tooltips own that hover.
            if (online && !actionsHovered && ImGui::IsWindowHovered()) {
                ImGui::BeginTooltip();
                ImGui::TextUnformatted(
                    ("online for " + formatClock(headerSnap.uptimeMs)).c_str());
                ImGui::EndTooltip();
            }
        }
        // Unconditional: BeginChild always pushes a window and returns false
        // when the child is clipped or collapsed, so an EndChild inside the `if`
        // is skipped exactly when the window stack most needs balancing.
        ImGui::EndChild();
    }

    const char* tabLabels[] = {"Main", "Session", "World", "Inventory",
                               "Players", "Automation", "Rotation", "Logs", "Console", "Traffic"};
    const int clickedTab = drawTabRow("##botdetailtabs", nullptr, tabLabels, IM_ARRAYSIZE(tabLabels), tab_,
                                      ImGui::GetFrameHeight());
    if (clickedTab >= 0) tab_ = clickedTab;

    // Keep wire capture alive while its view is up, and only then. It is a
    // formatted line per frame, so the lease is re-armed here every frame and
    // lapses by itself the moment this page, this tab or this bot stops drawing.
    // Nothing has to remember to turn it off.
    if (tab_ == kTrafficTabIndex && packetCaptureBotId_ == bot->id()) {
        bot->armPacketCapture(std::chrono::milliseconds(1500));
    }

    // Content
    // Overview and Session both contain stacked cards. At the documented
    // minimum height the Session proxy editor sits below the fold; without a
    // scrollbar a bot assigned to a dead proxy cannot be edited
    // from the UI at all.
    const ImGuiWindowFlags contentFlags =
        (tab_ == 0 || tab_ == 1) ? ImGuiWindowFlags_AlwaysVerticalScrollbar
                                 : ImGuiWindowFlags_None;
    if (ImGui::BeginChild("##botdetail_content", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                          contentFlags)) {
        switch (tab_) {
            case 0: drawOverview(*bot, context); break;
            case 1: drawSession(*bot, context); break;
            case 2: drawWorld(*bot, context); break;
            case 3: drawInventory(*bot); break;
            case 4: drawPlayers(*bot); break;
            case 5: drawAutomation(*bot, context); break;
            case kRotationTabIndex: drawRotation(*bot, context); break;
            case kLogsTabIndex: drawLogs(*bot, context); break;
            case kConsoleTabIndex: drawLogs(*bot, context); break;
            case kTrafficTabIndex: drawLogs(*bot, context); break;
        }
    }
    ImGui::EndChild();

    if (!embedded) endPanelPage();
}

void BotDetailPanel::drawWorld(zephyr::bot::Bot& bot, PanelContext& context) {
    static const char* const tabs[] = {"Worldview", "Controls"};
    const int picked = drawTabRow("##world_tabs", nullptr, tabs, IM_ARRAYSIZE(tabs), worldTab_,
                                  ImGui::GetFrameHeight());
    if (picked >= 0) {
        worldTab_ = picked;
        ImGui::SetWindowFocus();
    }

    if (!bot.hasWorld()) {
        if (bot.state() == bot::BotState::Connected || bot.state() == bot::BotState::EnteringWorld) {
            worldSelectMenu(bot, worldMenuName_, worldMenuStatus_);
        } else {
            emptyState("Not in a world");
        }
        controlsWrench_.drawWrenchDialog(context, &bot);
        return;
    }
    if (context.atlas == nullptr) {
        emptyState("Sprite cache unavailable");
        return;
    }
    if (worldTab_ == 1) {
        drawWorldControls(bot, context);
        return;
    }
    const game::World& world = bot.world().world();
    // The weather the world blob names. It is what decides the sky the canvas
    // paints behind the tiles, so it is stated rather than implied, and an id
    // above the client's enum still prints as "weather 91".
    const uint16_t weather =
        world.currentWeather() != 0 ? world.currentWeather() : world.baseWeather();
    {
        static std::string worldFilter_;
        static int worldChip_ = 1;
        searchInput("##world_filter", worldFilter_, "Filter");
        ImGui::SameLine();
        static const char* kChips[] = {"Top", "My", "Recent"};
        for (int i = 0; i < 3; ++i) {
            const bool active = worldChip_ == i;
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImVec4(palette().accent.x, palette().accent.y,
                                             palette().accent.z, 0.9f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                      ImVec4(palette().accent.x, palette().accent.y,
                                             palette().accent.z, 0.9f));
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.05f, 0.05f, 0.06f, 1.0f));
            }
            if (ImGui::SmallButton(kChips[i])) worldChip_ = i;
            if (active) ImGui::PopStyleColor(3);
            ImGui::SameLine();
        }
        (void)weather;
    }
    if (ImGui::BeginChild("##botdetail_worldinfo", ImVec2(0.0f, 24.0f), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar)) {
        icon::text(icon::World, world.name().c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%dx%d", world.width(), world.height());
    }
    ImGui::EndChild();

    // Leave the current world and stay connected: same verb as the header band,
    // placed here so the Worldview subtab can do it without switching tabs.
    if (actionButton(icon::SignOut, "Leave world", true,
                     "Leave the current world and stay connected")) {
        const auto left = bot.leaveWorld();
        if (!left.isOk()) {
            coloredText(left.error().toString(), StatusKind::Warning, true);
        }
    }

    if (context.app != nullptr) {
        ImGui::SameLine();
        if (ImGui::Checkbox("Simplified world rendering", &context.performanceMode)) {
            persistBool(*context.app, "appearance.performance_mode", context.performanceMode);
        }
    }

    WorldCanvas canvas;
    // View only, fitted to the whole world: this page answers "what does the bot
    // see", and a world view that can move the bot would let a stray click play
    // the game from a page whose other controls are all engineering. Moving the
    // bot lives on the World page, where the click is the point. The state is
    // declared every frame rather than inherited, so the two pages cannot leave
    // each other's intent behind.
    context.worldCanvas.allowClick = false;
    // No drag-pan either: this picture is a fit, and the pan it would produce is
    // reset below anyway. The World page owns both gestures.
    context.worldCanvas.allowPan = false;
    // This picture is a fit, not a viewer: the wheel must not zoom it, and the
    // shared canvas state is reset so a zoom from the main World page cannot
    // leak in. Same rule as allowClick -- each page declares its own intent.
    context.worldCanvas.allowZoom = false;
    // Width-fit is the World page's; this picture keeps both-axis fit so the
    // whole world is visible top to bottom.
    context.worldCanvas.fillWidth = false;
    context.worldCanvas.zoomFactor = 1.0f;
    // No floor on the tile size, so the world shrinks until every row fits its
    // box: the whole world is visible top to bottom at any window size, instead
    // of a readable-scale world running past the bottom of a small window.
    context.worldCanvas.minTilePixels = 0.0f;
    context.worldCanvas.panX = 0.0f;
    context.worldCanvas.panY = 0.0f;
    // This picture is the game's own view of the world -- black backdrop, the
    // world's weather, no grid or readout -- and it is not the user's to change
    // here. Pinned, not toggled, for the same reason as allowClick.
    context.worldCanvas.gameLook = true;
    context.worldCanvas.showGrid = false;
    context.worldCanvas.dropScale = 0.52f;
    canvas.draw(bot, context.worldCanvas, *context.atlas, 2, context.performanceMode);
}

void BotDetailPanel::drawWorldControls(zephyr::bot::Bot& bot, PanelContext& context) {
    auto& hotbar = worldHotbars_[bot.id()];
    const bool botChanged = worldControlBotId_ != bot.id();
    if (botChanged) {
        breakHeldSince_ = -1.0;
        worldControlBotId_ = bot.id();
        worldControlStatus_.clear();
    }

    auto& view = controlsCanvas_;
    view.allowZoom = true;
    view.followPlayer = true;
    view.minTilePixels = 32.0f;
    view.minZoomTilePixels = 20.0f;
    view.gameLook = true;
    view.showMissingIds = false;
    view.dropScale = 0.52f;
    const auto& world = bot.world().world();
    ImGui::TextUnformatted(world.name().c_str());
    ImGui::SameLine();
    if (ImGui::SmallButton("-##world_zoom")) view.zoomFactor /= kZoomStep;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Zoom out");
    ImGui::SameLine();
    if (ImGui::SmallButton("+##world_zoom")) view.zoomFactor *= kZoomStep;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Zoom in");
    ImGui::SameLine();
    if (breakHeldSince_ >= 0.0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
        ImGui::GetTime() - breakHeldSince_ > 4.0) {
        coloredText("Holding break may lead to a ban.", StatusKind::Warning, true);
    } else if (worldControlStatus_.empty()) {
        ImGui::TextDisabled("A / D to move, W to jump");
    } else {
        textEllipsizedCurrent(worldControlStatus_);
    }

    constexpr ImGuiPopupFlags anyPopup = ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel;
    const bool keyboard = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) &&
                          !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen(nullptr, anyPopup);
    constexpr ImGuiKey slotKeys[] = {ImGuiKey_1, ImGuiKey_2, ImGuiKey_3, ImGuiKey_4};
    if (keyboard) {
        for (int i = 0; i < IM_ARRAYSIZE(slotKeys); ++i) {
            if (ImGui::IsKeyPressed(slotKeys[i], false)) hotbar.activeSlot = i;
        }
    }
    view.showPlayerWrenches = hotbar.activeSlot == 1;

    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float width = ImGui::GetContentRegionAvail().x;
    const float buttonSize = std::clamp((width - 6.0f * gap) / 7.0f, 22.0f, 54.0f);
    const float canvasHeight = std::max(1.0f, ImGui::GetContentRegionAvail().y - buttonSize -
                                               ImGui::GetStyle().ItemSpacing.y);
    view.clickedX = -1;
    view.clickedWrenchNetId = 0;
    view.holdingTile = false;
    if (ImGui::BeginChild("##controls_map", ImVec2(0.0f, canvasHeight), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        WorldCanvas canvas;
        canvas.draw(bot, view, *context.atlas, 2, context.performanceMode);
    }
    ImGui::EndChild();

    const ImVec2 square(buttonSize, buttonSize);
    const ImVec2 rowStart = ImGui::GetCursorPos();
    const auto direction = [&](const char* id, ImGuiDir arrow, const char* hint, ImGuiKey key) {
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, buttonSize * 0.5f);
        ImGui::ArrowButtonEx(id, arrow, square);
        ImGui::PopStyleVar();
        const bool held = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", hint);
        return held || (keyboard && ImGui::IsKeyDown(key));
    };
    const bool left = direction("##world_left", ImGuiDir_Left, "Left (A)", ImGuiKey_A);
    ImGui::SameLine();
    const bool right = direction("##world_right", ImGuiDir_Right, "Right (D)", ImGuiKey_D);
    ImGui::SameLine();

    const float hotbarWidth = 4.0f * buttonSize + 3.0f * gap;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), rowStart.x + (width - hotbarWidth) * 0.5f));
    const auto* catalogue = bot.items();
    for (int slot = 0; slot < 4; ++slot) {
        ImGui::PushID(slot);
        const bool blockSlot = slot >= 2;
        constexpr uint16_t kWrenchSprite = 32;
        constexpr uint16_t kFistSprite = protocol::actionId::kFistItemId;
        const uint16_t itemId = blockSlot ? hotbar.blocks[slot - 2]
                                         : (slot == 0 ? kFistSprite : kWrenchSprite);
        const uint32_t count = blockSlot && itemId != 0 ? bot.inventory().countOf(itemId) : 0;
        const auto* item = catalogue != nullptr && itemId != 0 ? catalogue->find(itemId) : nullptr;
        const char* tool = slot == 0 ? "Fist" : "Wrench";
        const std::string label = !blockSlot ? tool : (item != nullptr ? item->name : "Choose block");
        const bool active = hotbar.activeSlot == slot;
        ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(24, 47, 59, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(39, 72, 88, 255));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(52, 88, 103, 255));
        if (ImGui::Button("##slot", square)) {
            hotbar.activeSlot = slot;
            if (blockSlot && count == 0) ImGui::OpenPopup("##slot_blocks");
        }
        ImGui::PopStyleColor(3);
        const bool hovered = ImGui::IsItemHovered();
        if (blockSlot) ImGui::OpenPopupOnItemClick("##slot_blocks");
        auto* draw = ImGui::GetWindowDrawList();
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        draw->AddRect(min, max, active ? IM_COL32(255, 209, 77, 255) : IM_COL32(105, 153, 177, 255),
                      5.0f, active ? 2.0f : 1.0f);
        const bool matchesTool = blockSlot || (item != nullptr && item->actionType ==
                                 (slot == 0 ? game::itemType::kFist : game::itemType::kWrench));
        auto state = AtlasTextures::EntryState::Missing;
        const bool emptyBlockSlot = blockSlot && count == 0;
        const AtlasRef sprite = item != nullptr && matchesTool && !emptyBlockSlot
                                    ? context.atlas->acquireSprite(*item, state) : AtlasRef{};
        if (sprite.ready()) {
            const float inset = buttonSize * 0.20f;
            const auto& platform = ImGui::GetPlatformIO();
            if (platform.DrawCallback_SetSamplerNearest) {
                draw->AddCallback(platform.DrawCallback_SetSamplerNearest);
            }
            draw->AddImage(sprite.texture, ImVec2(min.x + inset, min.y + inset),
                           ImVec2(max.x - inset, max.y - inset));
            if (platform.DrawCallback_SetSamplerLinear) {
                draw->AddCallback(platform.DrawCallback_SetSamplerLinear);
            }
        } else {
            const std::string fallback = blockSlot ? (emptyBlockSlot ? "+" : std::to_string(itemId))
                                                   : (slot == 0 ? "Fist" : icon::Wrench);
            const ImVec2 size = ImGui::CalcTextSize(fallback.c_str());
            draw->PushClipRect(min, max, true);
            draw->AddText(ImVec2(min.x + (buttonSize - size.x) * 0.5f,
                                 min.y + (buttonSize - size.y) * 0.5f),
                          IM_COL32_WHITE, fallback.c_str());
            draw->PopClipRect();
        }
        const char number[] = {static_cast<char>('1' + slot), '\0'};
        draw->AddText(ImVec2(min.x + 4.0f, min.y + 2.0f), IM_COL32(205, 226, 237, 255), number);
        if (blockSlot && count > 0) {
            const std::string amount = std::to_string(count);
            const ImVec2 size = ImGui::CalcTextSize(amount.c_str());
            draw->AddText(ImVec2(max.x - size.x - 4.0f, max.y - size.y - 2.0f),
                          IM_COL32_WHITE, amount.c_str());
        }
        if (hovered) {
            if (emptyBlockSlot) {
                ImGui::SetTooltip("Choose a block from the backpack");
            } else {
                ImGui::SetTooltip(blockSlot ? "%s\nRight-click to change block" : "%s", label.c_str());
            }
        }
        if (blockSlot && ImGui::BeginPopup("##slot_blocks")) {
            if (itemId != 0 && ImGui::Selectable("Clear slot")) hotbar.blocks[slot - 2] = 0;
            bool hasBlocks = false;
            if (catalogue != nullptr) {
                for (const auto& entry : bot.inventory().entries()) {
                    const auto* definition = catalogue->find(entry.id);
                    if (definition == nullptr || entry.count == 0) continue;
                    const auto type = definition->actionType;
                    if (type != game::itemType::kForegroundBlock &&
                        type != game::itemType::kBackgroundBlock &&
                        type != game::itemType::kDoor && type != game::itemType::kLock) continue;
                    hasBlocks = true;
                    const std::string choice = definition->name + "  x" + std::to_string(entry.count);
                    ImGui::PushID(entry.id);
                    if (ImGui::Selectable(choice.c_str(), entry.id == itemId)) {
                        hotbar.blocks[slot - 2] = entry.id;
                        hotbar.activeSlot = slot;
                    }
                    ImGui::PopID();
                }
            }
            if (!hasBlocks) ImGui::TextDisabled("No blocks in backpack");
            ImGui::EndPopup();
        }
        ImGui::PopID();
        ImGui::SameLine();
    }
    direction("##world_up", ImGuiDir_Up, "Jump (W)", ImGuiKey_W);
    const bool jump = ImGui::IsItemActivated() || (keyboard && ImGui::IsKeyPressed(ImGuiKey_W, false));

    const auto report = [&](const core::Status& status) {
        if (!zephyr::bot::pacedOut(status)) {
            worldControlStatus_ = status.isOk() ? "" : std::string(status.error().message());
        }
    };
    if (hotbar.activeSlot != 0 || !view.holdingTile) {
        breakHeldSince_ = -1.0;
    }
    if (view.clickedWrenchNetId > 0) {
        report(controlsWrench_.requestPlayerWrench(bot, view.clickedWrenchNetId));
    } else if (hotbar.activeSlot == 0 && (view.clickedX >= 0 || view.holdingTile)) {
        const int x = view.clickedX >= 0 ? view.clickedX : view.hoverX;
        const int y = view.clickedX >= 0 ? view.clickedY : view.hoverY;
        bool occupied = false;
        {
            const auto guard = world.readGuard();
            if (const auto* tile = world.tile(x, y)) {
                occupied = tile->foreground != 0 || tile->background != 0;
            }
        }
        if (occupied) {
            const auto status = bot.punch(x, y, false);
            report(status);
            if (status.isOk() && breakHeldSince_ < 0.0) {
                breakHeldSince_ = ImGui::GetTime();
            }
        }
    } else if (view.clickedX >= 0) {
        if (hotbar.activeSlot == 1) {
            report(controlsWrench_.requestWrench(bot, view.clickedX, view.clickedY, false));
        } else {
            const uint16_t itemId = hotbar.blocks[hotbar.activeSlot - 2];
            if (itemId == 0 || !bot.inventory().has(itemId)) {
                worldControlStatus_ = "Choose a block from the backpack";
            } else {
                report(bot.place(view.clickedX, view.clickedY, itemId, false));
            }
        }
    }
    const bool popup = ImGui::IsPopupOpen(nullptr, anyPopup);
    const int dx = popup ? 0 : static_cast<int>(right) - static_cast<int>(left);
    const double now = ImGui::GetTime();
    if (bot.walking()) {
        manualVerticalSpeed_ = 0.0f;
        manualJumpPending_ = false;
        manualMoveAt_ = now;
        if (dx != 0 || (!popup && jump)) {
            bot.stopWalk();
        } else {
            controlsWrench_.drawWrenchDialog(context, &bot);
            return;
        }
    }
    const int32_t netId = bot.localPlayerNetId();
    if (manualWorld_ != world.name() || manualNetId_ != netId ||
        now - manualMoveAt_ > 0.25 || botChanged) {
        manualWorld_ = world.name();
        manualNetId_ = netId;
        manualVerticalSpeed_ = 0.0f;
        manualJumpPending_ = false;
        manualMoveAt_ = now;
    }
    manualJumpPending_ |= !popup && jump;
    constexpr double kStepSeconds = 1.0 / 30.0;
    if (now - manualMoveAt_ >= kStepSeconds) {
        const float dt = static_cast<float>(std::min(now - manualMoveAt_, 0.05));
        manualMoveAt_ = now;
        if (const auto* player = bot.localPlayer()) {
            constexpr float kTile = 32.0f;
            constexpr float kEdge = 0.25f;
            // Standing packets use tile Y + 2. Test collisions at the feet.
            constexpr float kFeetOffset = game::kPlayerFeetOffsetPixels - kEdge;
            constexpr float kWalkSpeed = 150.0f;
            const float reportedGravity = bot.characterGravity();
            const float reportedJump = bot.characterJumpSpeed();
            const float gravity = std::isfinite(reportedGravity) && reportedGravity > 0.0f
                                      ? reportedGravity : 250.0f;
            const float jumpSpeed = std::isfinite(reportedJump) && reportedJump > 0.0f
                                      ? std::min(reportedJump, 600.0f) : 200.0f;
            const float oldX = player->worldX;
            const float oldY = player->worldY + kFeetOffset;
            int x = player->x;
            const int y = static_cast<int>(std::floor(oldY / kTile));
            const int facing = dx != 0 ? (dx < 0 ? 1 : 0) : player->direction;
            float nextX = oldX + static_cast<float>(dx) * kWalkSpeed * dt;
            float nextY = oldY;
            bool grounded = false;
            {
                const auto guard = world.readGuard();
                const int targetX = static_cast<int>(std::floor(nextX / kTile));
                if (targetX != x && !world.canTraverse(x, y, targetX, y)) {
                    nextX = dx > 0 ? (x + 1) * kTile - kEdge : x * kTile;
                } else {
                    x = targetX;
                }
                const float floorY = (y + 1) * kTile - kEdge;
                const bool support = !world.canTraverse(x, y, x, y + 1);
                grounded = support && oldY >= floorY - 0.05f && manualVerticalSpeed_ >= 0.0f;
                if (grounded && manualJumpPending_) {
                    manualVerticalSpeed_ = -jumpSpeed;
                    grounded = false;
                }
                if (!grounded) {
                    const float previousSpeed = manualVerticalSpeed_;
                    manualVerticalSpeed_ = std::min(previousSpeed + gravity * dt, 450.0f);
                    nextY += (previousSpeed + manualVerticalSpeed_) * 0.5f * dt;
                    if (nextY < kFeetOffset) {
                        nextY = kFeetOffset;
                        manualVerticalSpeed_ = 0.0f;
                    }
                    const int targetY = static_cast<int>(std::floor(nextY / kTile));
                    const int vertical = (targetY > y) - (targetY < y);
                    for (int row = y; row != targetY; row += vertical) {
                        if (!world.canTraverse(x, row, x, row + vertical)) {
                            grounded = vertical > 0;
                            nextY = grounded ? (row + 1) * kTile - kEdge : row * kTile;
                            manualVerticalSpeed_ = 0.0f;
                            break;
                        }
                    }
                }
            }
            if (nextX != oldX || nextY != oldY) {
                const auto state = !grounded ? game::PlayerState::Jumping
                                            : dx != 0 ? game::PlayerState::Walking : game::PlayerState::Idle;
                const auto status = bot.moveManual(nextX, nextY - kFeetOffset, facing, state);
                if (!status.isOk()) {
                    manualVerticalSpeed_ = 0.0f;
                    report(status);
                }
            }
        }
        manualJumpPending_ = false;
    }
    controlsWrench_.drawWrenchDialog(context, &bot);
}

void BotDetailPanel::drawOverview(zephyr::bot::Bot& bot, PanelContext& context) {
    const zephyr::bot::BotSnapshot snapshot = bot.snapshot();
    // The sanctioned door, not Bot's own start/stop: BotManager routes through
    // the login gate and its own bookkeeping.
    zephyr::bot::BotManager* bots =
        context.app != nullptr && context.app->bots != nullptr ? context.app->bots.get() : nullptr;
    const bool online = zephyr::bot::isOnline(snapshot.state);
    // One report slot for every control on this tab. A paced-out action is not a
    // failure -- it sent nothing and lost nothing -- so it says "waiting".
    auto reportAction = [&](const core::Status& status, const char* okText) {
        if (status.isOk()) {
            actionStatus_ = okText != nullptr ? okText : std::string();
            actionStatusKind_ = StatusKind::Success;
        } else if (zephyr::bot::pacedOut(status)) {
            actionStatus_ = "Queued behind the pacer";
            actionStatusKind_ = StatusKind::Neutral;
        } else {
            actionStatus_ = status.error().message();
            actionStatusKind_ = StatusKind::Warning;
        }
    };
    // Walk to / Join / Say used to sit in a top toolbar competing with the
    // cards. They now live with what they act on: Walk to and Say in
    // Movement, Join in Bot Information. The popups below are unchanged.
    static char walkX[32] = "0";
    static char walkY[32] = "0";
    static char joinText[32] = "FARM";

    const bool walkPopupOpen = ImGui::BeginPopup("walk_to");
    if (walkPopupOpen) {
        ImGui::SetNextItemWidth(80.0f);
        ImGui::InputText("##x", walkX, sizeof(walkX));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80.0f);
        ImGui::InputText("##y", walkY, sizeof(walkY));
        ImGui::SameLine();
        if (ImGui::Button("Go")) {
            const core::Status status =
                bot.walkTo(std::atoi(walkX), std::atoi(walkY));
            if (!status.isOk()) {
                coloredText(status.error().toString(), StatusKind::Warning);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    const bool joinPopupOpen = ImGui::BeginPopup("join");
    if (joinPopupOpen) {
        ImGui::SetNextItemWidth(160.0f);
        ImGui::InputText("##join", joinText, sizeof(joinText));
        ImGui::SameLine();
        if (ImGui::Button("Join")) {
            const core::Status status = bot.joinWorld(joinText);
            if (!status.isOk()) {
                coloredText(status.error().toString(), StatusKind::Warning);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float available = ImGui::GetContentRegionAvail().x;
    constexpr float kMinCardWidth = 280.0f;
    const bool twoColumns = available >= kMinCardWidth * 2.0f + spacing;
    const float cardWidth = twoColumns ? (available - spacing) * 0.5f : 0.0f;
    if (twoColumns) {
        ImGui::BeginGroup();
    }

    // -- Bot Information -----------------------------------------------------
    //
    // Only facts that exist. There is deliberately no Level, account age,
    // hours-played or global online-count row: none of them is in a packet
    // Zephyr decodes (no `level` pipe, no accountAge, no population count), and
    // a fabricated number on a bot's page is worse than an absent one.
    if (beginCard("overview_info", icon::label(icon::Info, "Bot Information"), cardWidth)) {
        if (actionButton(online ? icon::Stop : icon::Run, online ? "Disconnect" : "Connect",
                         bots != nullptr && !botIsBusy(snapshot.state),
                         online ? "Close this session" : "Connect this bot",
                         0, 0.0f, ButtonVariant::Primary)) {
            if (online) {
                static_cast<void>(bot.stop(bot::DisconnectReason::UserRequest));
            } else {
                startBotAsync(*context.app, bot.id());
            }
        }

        propertyRow("status", zephyr::bot::toString(snapshot.state));
        propertyRow("activity", zephyr::bot::toString(snapshot.activity));
        propertyRow("user", snapshot.hiddenBySignalJammer
                                 ? "HIDDEN"
                                 : (snapshot.username.empty() ? "unknown" : snapshot.username));
        propertyRow("world",
                    snapshot.worldName.empty()
                        ? "not in a world"
                        : snapshot.worldName + " (" + std::to_string(snapshot.x) + ", " +
                              std::to_string(snapshot.y) + ")");
        propertyRow("players here", std::to_string(snapshot.playersInWorld));
        propertyRow("ping", snapshot.pingMs == 0 ? "not measured"
                                                 : std::to_string(snapshot.pingMs) + " ms");
        propertyRow("online for", formatDuration(snapshot.uptimeMs));
        // Absent until the server has said: "zero coins" and "not told yet" are
        // different facts and only one of them is worth printing.
        if (bot.hasBalance()) {
            propertyRow("balance", std::to_string(bot.coins()) + " coins, " +
                                       std::to_string(bot.gems()) + " gems");
        }
        propertyRow("logon",
                    bot.config().ltokenKey.empty() ? "GrowID and password" : "saved token");

        ImGui::Separator();

        if (!bot.hasWorld() && (snapshot.state == bot::BotState::Connected ||
                                snapshot.state == bot::BotState::EnteringWorld)) {
            worldSelectMenu(bot, worldMenuName_, worldMenuStatus_);
        } else {
            textField("overview_world_name", warpWorld_, "World name", 0, -1.0f);
            ImGui::BeginDisabled(!online || warpWorld_.empty() || bots == nullptr);
            if (ImGui::Button("Join world", ImVec2(-1.0f, 0.0f)) && bots != nullptr) {
                reportAction(bots->warp(bot.id(), warpWorld_, true), "Warp requested");
            }
            ImGui::EndDisabled();
        }

    }
    endCard();
    const auto drawMovement = [&] {
        // -- Movement ------------------------------------------------------------
        //
        // One tile per press through Bot::moveTo, which rides the walk pacer.
        if (beginCard("overview_movement", icon::label(icon::Switch, "Movement"), cardWidth)) {
            // Respawn rides the title line, right aligned: it is not one of the nine
            // directions, it is the thing you press when the bot is stuck, and that
            // is where the reference puts it. The offset is in window coordinates,
            // because SameLine()'s offset form is relative to the window rather than
            // to the previous item.
            const char* kRespawn = "Respawn";
            const float respawnWidth =
                ImGui::CalcTextSize(kRespawn).x + ImGui::GetStyle().FramePadding.x * 2.0f;
            ImGui::SameLine(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - respawnWidth);
            ImGui::BeginDisabled(!online);
            if (ImGui::Button(kRespawn)) {
                reportAction(bot.respawn(), "Respawn requested");
            }
            ImGui::EndDisabled();

            const ImVec2 kKey(40.0f, 28.0f);
            // Centred: a pad pinned to the left edge of a half-width card reads as a
            // control that failed to lay out rather than as a d-pad.
            const float padWidth = 3.0f * kKey.x + 2.0f * spacing;
            const float padIndent =
                std::max(0.0f, (ImGui::GetContentRegionAvail().x - padWidth) * 0.5f);
            ImGui::Indent(padIndent);
            if (ImGui::BeginTable("##dpad", 3, ImGuiTableFlags_SizingFixedFit)) {
                for (int col = 0; col < 3; ++col) {
                    const std::string columnName = "##dpadcol" + std::to_string(col);
                    ImGui::TableSetupColumn(columnName.c_str(), ImGuiTableColumnFlags_WidthFixed,
                                            kKey.x + 2.0f);
                }
                for (int row = 0; row < 3; ++row) {
                    ImGui::TableNextRow();
                    for (int col = 0; col < 3; ++col) {
                        ImGui::TableSetColumnIndex(col);
                        if ((row == 0 || row == 2) && col != 1) {
                            ImGui::Dummy(kKey);
                            continue;
                        }
                        const std::string id = "##pad" + std::to_string(row * 3 + col);
                        const bool leave = row == 1 && col == 1;
                        if (leave) ImGui::BeginDisabled(!bot.hasWorld());
                        const bool pressed = ImGui::Button(leave ? (std::string(icon::SignOut) + id).c_str()
                                                                 : id.c_str(), kKey);
                        if (leave) setTooltip("Leave world");
                        if (leave) ImGui::EndDisabled();
                        if (!leave) {
                            const ImVec2 min = ImGui::GetItemRectMin();
                            const ImVec2 max = ImGui::GetItemRectMax();
                            const ImVec2 center((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
                            const ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
                            const float dx = static_cast<float>(col - 1);
                            const float dy = static_cast<float>(row - 1);
                            const ImVec2 tip(center.x + dx * 8, center.y + dy * 8);
                            const ImVec2 baseA(center.x - dy * 7, center.y + dx * 7);
                            const ImVec2 baseB(center.x + dy * 7, center.y - dx * 7);
                            const ImVec2 tail(center.x - dx * 7, center.y - dy * 7);
                            ImGui::GetWindowDrawList()->AddLine(center, tail, color, 3.0f);
                            ImGui::GetWindowDrawList()->AddTriangleFilled(tip, baseA, baseB, color);
                        }
                        if (pressed && leave) {
                            reportAction(bot.leaveWorld(), "Left world");
                        } else if (pressed) {
                            reportAction(bot.moveTo(snapshot.x + (col - 1), snapshot.y + (row - 1)),
                                         nullptr);
                        }
                    }
                }
                ImGui::EndTable();
            }
            ImGui::Unindent(padIndent);
            if (actionButton(icon::Switch, "Walk to", true, nullptr)) {
                ImGui::OpenPopup("walk_to");
            }
            ImGui::SameLine();
            drawSay("quick_say", bot);
            ImGui::Separator();
            if (chatOwnerBotId_ != bot.id()) {
                chatOwnerBotId_ = bot.id();
                chatOwnerText_ = bot.config().chatOwner;
                chatOwnerStatus_.clear();
                chatOwnerStatusKind_ = StatusKind::Neutral;
            }
            if (textField("overview_chat_owner", chatOwnerText_, "Owner GrowID",
                          ImGuiInputTextFlags_EnterReturnsTrue, -1.0f)) {
                if (bots == nullptr) {
                    chatOwnerStatus_ = "Cannot save: the bot manager is unavailable";
                    chatOwnerStatusKind_ = StatusKind::Warning;
                } else {
                    zephyr::bot::BotConfig config = bot.config();
                    config.chatOwner = chatOwnerText_;
                    bot.updateConfig(config);
                    static_cast<void>(bots->save());
                    chatOwnerStatus_.clear();
                    chatOwnerStatusKind_ = StatusKind::Neutral;
                }
            }
            if (!chatOwnerStatus_.empty()) {
                coloredText(chatOwnerStatus_, chatOwnerStatusKind_);
            }
        }
        endCard();
    };
    if (!twoColumns) {
        drawMovement();
    }

    // -- Preferences ---------------------------------------------------------
    //
    // Only what is truly a preference. "Auto accept", "auto disconnect on mod",
    // an anti-ban mode and the like have no backing feature in this app; a
    // switch that does nothing is the worst kind of dummy data.
    if (beginCard("overview_prefs", icon::label(icon::Settings, "Preferences"), cardWidth)) {
        zephyr::bot::BotConfig config = bot.configSnapshot();
        bool changed = false;
        const float rowLeft = ImGui::GetCursorPosX();
        const float rowWidth = ImGui::GetContentRegionAvail().x;
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Auto Reconnect");
        ImGui::SameLine();
        const float switchWidth = 34.0f;
        const ImGuiStyle& style = ImGui::GetStyle();
        const float gearWidth = ImGui::CalcTextSize(icon::Settings).x + style.FramePadding.x * 2.0f;
        const float gearX = rowLeft + rowWidth - gearWidth - switchWidth - style.ItemSpacing.x;
        const auto remaining = bots != nullptr && config.autoReconnect
            ? bots->reconnectSecondsRemaining(bot.id()) : std::nullopt;
        const std::string delayLabel = !remaining && config.autoReconnectRandomDelay
            ? "15–25s" : std::to_string(remaining.value_or(config.autoReconnectDelaySeconds)) + "s";
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),
            gearX - style.ItemSpacing.x - ImGui::CalcTextSize(delayLabel.c_str()).x));
        ImGui::TextUnformatted(delayLabel.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton(icon::label(icon::Settings, "##auto_reconnect_gear"))) {
            ImGui::OpenPopup("##reconnect_delay");
        }
        setTooltip("Set the delay before reconnecting this bot");
        ImGui::SameLine();
        changed |= toggleSwitch("pref_auto_reconnect", "", config.autoReconnect, switchWidth);
        if (ImGui::BeginPopup("##reconnect_delay")) {
            ImGui::TextUnformatted("Reconnect delay");
            int mode = config.autoReconnectRandomDelay ? 1 : 0;
            const char* modes[] = {"Fixed", "Random 15–25 s"};
            ImGui::SetNextItemWidth(190.0f);
            if (ImGui::Combo("Mode##reconnect_delay_mode", &mode, modes, IM_ARRAYSIZE(modes))) {
                config.autoReconnectRandomDelay = mode == 1;
                changed = true;
            }
            ImGui::BeginDisabled(config.autoReconnectRandomDelay);
            int seconds = static_cast<int>(config.autoReconnectDelaySeconds);
            ImGui::SetNextItemWidth(190.0f);
            if (ImGui::InputInt("Seconds##reconnect_delay_seconds", &seconds, 1, 10)) {
                config.autoReconnectDelaySeconds = static_cast<uint32_t>(std::clamp(seconds, 5, 300));
                changed = true;
            }
            ImGui::EndDisabled();
            ImGui::EndPopup();
        }
        changed |= toggleSwitch("pref_start_paused", "Start Paused", config.startPaused);
        // Moderator safety. The switch is Lucifer's "Auto Disconnect On Mod";
        // the gear beside it sets HOW the reaction escalates: 0 = leave the
        // world only (the old leave-on-mod behaviour), N >= 1 = disconnect the
        // whole session after N moderator encounters during this session.
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(config.autoDisconnectModThreshold > 0
                                   ? "Auto Disconnect on Mod" : "Leave on Moderator");
        ImGui::SameLine();
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(),
            rowLeft + rowWidth - gearWidth - switchWidth - ImGui::GetStyle().ItemSpacing.x));
        if (ImGui::SmallButton(icon::label(icon::Settings, "##moderator_gear"))) {
            ImGui::OpenPopup("##mod_disconnect_threshold");
        }
        setTooltip("0 = leave the world only; N >= 1 = disconnect after N moderator "
                   "encounters during this session.");
        ImGui::SameLine();
        changed |= toggleSwitch("pref_leave_on_mod", "", config.autoLeaveOnMod, switchWidth);
        if (ImGui::BeginPopup("##mod_disconnect_threshold")) {
            ImGui::TextUnformatted("Mod reaction");
            int threshold = static_cast<int>(config.autoDisconnectModThreshold);
            ImGui::SetNextItemWidth(190.0f);
            if (ImGui::InputInt("Disconnect at##mod_disconnect_threshold", &threshold, 1, 1)) {
                config.autoDisconnectModThreshold =
                    static_cast<uint32_t>(std::clamp(threshold, 0, 64));
                changed = true;
            }
            ImGui::EndPopup();
        }
        setTooltip("Leave the world on a moderator encounter. With a threshold >= 1, "
                   "the Nth encounter this session disconnects the bot.");
        changed |= toggleSwitch("pref_auto_tutorial", "Auto Tutorial", config.autoTutorial);
        setTooltip("A fresh account (a Google sign-in with no Growtopia account behind it) is "
                   "put in its own tutorial world and cannot join any other world until the "
                   "questline is done. With this on, the bot plays it: lock the world, dig, "
                   "plant, splice, the Seed Diary, and set your first world lock as home. It "
                   "only runs while the server flags the session as a tutorial, so an account "
                   "that already finished one is never touched.");
        changed |= toggleSwitch("pref_auto_accept_lock", "Auto-accept lock access",
                                config.autoAcceptLockAccess);
        setTooltip("Automatically accept incoming lock access invitations in the current world.");
        changed |= toggleSwitch("pref_auto_enter_portal", "Auto-enter portals",
                                config.autoEnterPortal);
        setTooltip("Enter a portal or door when the bot stands on it. Skips the main exit.");
        if (changed && bots != nullptr) {
            // One door for a config change, then persist: updateConfig writes the
            // durable copy the next save() serializes, and clears a permanent
            // login stop so a corrected setting can actually be tried.
            bot.updateConfig(config);
            static_cast<void>(bots->save());
        }
        mutedText(config.ltokenKey.empty()
                      ? "logon: GrowID and password, so every start does the web handshake"
                      : "logon: saved token, so the password step is skipped", true);
    }
    endCard();
    if (twoColumns) {
        ImGui::EndGroup();
        ImGui::SameLine();
        ImGui::BeginGroup();
        drawMovement();
    }

    // -- AutoCollect Settings ------------------------------------------------
    //
    // Same source as the Farm tab card: BotConfig::autoFarm + collectRangeTiles.
    // Edits here write the same config the farm/collect tasks read, so the two
    // cards can never diverge. Range is capped 1..5 (Bot::setCollectRangeTiles).
    if (beginCard("overview_collect", icon::label(icon::Layers, "AutoCollect Settings"), cardWidth)) {
        if (collectBotId_ != bot.id()) {
            collectBotId_ = bot.id();
            collectBlacklistText_.clear();
            for (const uint16_t id : bot.config().autoFarm.itemBlacklist) {
                if (!collectBlacklistText_.empty()) collectBlacklistText_ += ", ";
                collectBlacklistText_ += std::to_string(id);
            }
            collectStatus_.clear();
            collectStatusKind_ = StatusKind::Neutral;
        }

        zephyr::bot::BotConfig::AutoFarmSettings settings = bot.config().autoFarm;
        bool settingsChanged = false;
        settingsChanged |= toggleSwitch("overview_autocollect", "AutoCollect", settings.autoCollect);
        settingsChanged |= toggleSwitch("overview_ignore_gems", "Ignore Gems", settings.ignoreGems);
        settingsChanged |= toggleSwitch("overview_ignore_essences", "Ignore Essences",
                                        settings.ignoreEssences);
        int range = bot.collectRangeTiles();
        ImGui::SetNextItemWidth(120.0f);
        if (ImGui::InputInt("Range (tiles)", &range, 1, 1,
                            ImGuiInputTextFlags_CharsDecimal)) {
            const int clamped = std::clamp(range, 1, bot::BotConfig::kMaxCollectRangeTiles);
            if (clamped != bot.collectRangeTiles()) {
                bot.setCollectRangeTiles(clamped);
                if (context.app != nullptr && context.app->bots != nullptr) {
                    static_cast<void>(context.app->bots->save());
                }
            }
        }
        setTooltip("Same range as Automation > Farm.");
        if (textField("overview_collect_blacklist", collectBlacklistText_, "Ignored item IDs, e.g. 2, 3")) {
            std::vector<uint16_t> blacklist;
            std::stringstream input(collectBlacklistText_);
            std::string token;
            bool valid = true;
            while (std::getline(input, token, ',')) {
                const size_t first = token.find_first_not_of(" \t\r\n");
                const size_t last = token.find_last_not_of(" \t\r\n");
                const std::string trimmed = first == std::string::npos
                                                ? std::string()
                                                : token.substr(first, last - first + 1);
                int id = 0;
                const auto parsed = std::from_chars(trimmed.data(), trimmed.data() + trimmed.size(), id);
                if (trimmed.empty() || parsed.ec != std::errc{} ||
                    parsed.ptr != trimmed.data() + trimmed.size() || id <= 0 || id > 65535) {
                    valid = false;
                    break;
                }
                blacklist.push_back(static_cast<uint16_t>(id));
            }
            if (valid) {
                settings.itemBlacklist = std::move(blacklist);
                settingsChanged = true;
            }
        }
        setTooltip("Comma-separated item IDs to leave on the ground.");
        if (settingsChanged) {
            bot.setAutoFarmSettings(settings);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }

        ImGui::BeginDisabled(bot.automation() == nullptr);
        if (ImGui::Button("Collect", ImVec2(-1.0f, 0.0f))) {
            // Built through the preset library so this button and the AutoFarm
            // composite read "the user's settings" from one function.
            const auto built = zephyr::bot::PresetLibrary::build("auto-collect", bot);
            if (built.hasError()) {
                collectStatus_ = built.error().toString();
                collectStatusKind_ = StatusKind::Error;
            } else {
                const core::Status queued = bot.automation()->enqueue(built.value().front());
                if (queued.isOk()) {
                    collectStatus_ = "Queued";
                    collectStatusKind_ = StatusKind::Success;
                } else {
                    collectStatus_ = queued.error().toString();
                    collectStatusKind_ = StatusKind::Error;
                }
            }
        }
        ImGui::EndDisabled();
        setTooltip("Walks to and picks up every eligible drop, one request per tile tick, until "
                   "the bag is full or nothing is left.");
        if (!collectStatus_.empty()) {
            coloredText(collectStatus_, collectStatusKind_);
        }
    }
    endCard();

    if (twoColumns) {
        ImGui::EndGroup();
    }
    if (beginCard("pacing", icon::label(icon::Clock, "Action pacing"))) {
        // int copies, not int& onto the uint32_t fields: an int& bound to a
        // uint32_t through a cast is a strict-aliasing violation, and ImGui
        // writes a signed int into it.
        const zephyr::bot::ActionPacer::Settings current = bot.pacer().settings();
        int walkMs = static_cast<int>(current.walkMs);
        int tileMs = static_cast<int>(current.tileMs);
        int chatMs = static_cast<int>(current.chatMs);
        int inventoryMs = static_cast<int>(current.inventoryMs);
        int warpMs = static_cast<int>(current.warpMs);
        int jitterMs = static_cast<int>(current.jitterMs);
        bool changed = false;
        bool committed = false;
        // One label column for the whole card, so every track starts at the same
        // x regardless of which label is longest.
        const float labelWidth = ImGui::CalcTextSize("Drop / wear").x;

        bool ended = false;
        changed |= delaySlider("walk_ms", "Walk", walkMs, 0, 3000, labelWidth, &ended);
        committed |= ended;
        setTooltip("Wait between walk steps.");
        changed |= delaySlider("tile_ms", "Tile", tileMs, 0, 2000, labelWidth, &ended);
        committed |= ended;
        setTooltip("Wait between tile verbs: punch, place, collect, a fishing cast or reel.");
        changed |= delaySlider("chat_ms", "Chat", chatMs, 0, 5000, labelWidth, &ended);
        committed |= ended;
        setTooltip("Wait between chat lines.");
        changed |= delaySlider("inventory_ms", "Drop / wear", inventoryMs, 0, 2000, labelWidth, &ended);
        committed |= ended;
        setTooltip("Wait between bag verbs: drop, trash and wear.");
        // A wider range than the others because the default is three seconds
        // and the useful upper end is a deliberate "rarely" rather than a
        // cosmetic number. Dropping to walk's 3s ceiling would make the default
        // unreachable.
        changed |= delaySlider("warp_ms", "Warp", warpMs, 0, 30000, labelWidth, &ended);
        committed |= ended;
        setTooltip("Wait between world loads. The slowest clock on purpose: a burst of "
                   "join_request is a burst of world loads on the server.");

        ImGui::Separator();

        // Dynamic delay is exactly the jitter: "off" is a flat delay, "on" is a
        // random extra in [0, jitter]. A switch rather than a second concept, and
        // not a new feature -- the pacer has done this since F-34. The slider is
        // disabled while the switch is off, because a jitter value nothing reads
        // is the dummy control this card's neighbour exists to avoid.
        bool dynamicDelay = current.jitterMs > 0;
        if (toggleSwitch("pacing_jitter", "Dynamic delay (jitter)", dynamicDelay)) {
            if (dynamicDelay && jitterMs == 0) {
                jitterMs = 250;
            }
            if (!dynamicDelay) {
                jitterMs = 0;
            }
            changed = true;
            // A switch is a complete edit, unlike a slider drag: persist at once.
            committed = true;
        }
        setTooltip("Add a random extra delay to every action. This is what stops twenty "
                   "bots from acting in lockstep, which is a traffic pattern the server can "
                   "attribute.");
        ImGui::BeginDisabled(!dynamicDelay);
        changed |= delaySlider("jitter_ms", "Jitter", jitterMs, 0, 2000, labelWidth, &ended);
        committed |= ended;
        setTooltip("Every delay gets a random extra between 0 and this value.");
        ImGui::EndDisabled();

        if (changed) {
            zephyr::bot::ActionPacer::Settings pacing = current;
            pacing.walkMs = static_cast<uint32_t>(walkMs);
            pacing.tileMs = static_cast<uint32_t>(tileMs);
            pacing.chatMs = static_cast<uint32_t>(chatMs);
            pacing.inventoryMs = static_cast<uint32_t>(inventoryMs);
            pacing.warpMs = static_cast<uint32_t>(warpMs);
            pacing.jitterMs = static_cast<uint32_t>(jitterMs);
            // One door: this also updates config_.pacing, which is what a save()
            // serializes. Editing the pacer alone left the durable copy at the
            // startup numbers, so walk ms reverted on the next launch.
            bot.setPacing(pacing);
        }
        if (committed && context.app != nullptr && context.app->bots != nullptr) {
            // A drag changes the value on every frame; save only when an edit
            // actually ended, or dragging one slider rewrites bots.json
            // dozens of times.
            static_cast<void>(context.app->bots->save());
        }

        ImGui::Separator();
        // One line, not three property rows: these three are the pacer's health
        // and are read together, and a row each turns a summary into a table.
        mutedText("Allowed " + std::to_string(bot.pacer().allowed()) + " · refused " +
                  std::to_string(bot.pacer().refused()) + " · last delay " +
                  formatDelay(static_cast<uint64_t>(bot.pacer().lastDelayMs())));
    }
    endCard();

    if (!actionStatus_.empty()) {
        coloredText(actionStatus_, actionStatusKind_);
    }

    if (!snapshot.lastError.empty()) {
        coloredText(snapshot.lastError, StatusKind::Error);
    }
}

void BotDetailPanel::drawSession(zephyr::bot::Bot& bot, PanelContext& context) {
    const zephyr::bot::BotSnapshot snapshot = bot.snapshot();
    const zephyr::bot::ConnectionStats stats = bot.connection().stats();

    // Two cards per row when the panel is wide enough, the same rule the
    // Overview and Farm tabs follow. Session state and traffic are read together,
    // and so are the proxy form and the path it produces; one column of five
    // cards was a page to scroll rather than a page to scan.
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float available = ImGui::GetContentRegionAvail().x;
    constexpr float kMinCardWidth = 280.0f;
    const bool twoColumns = available >= kMinCardWidth * 2.0f + spacing;
    const float cardWidth = twoColumns ? (available - spacing) * 0.5f : 0.0f;
    const auto nextColumn = [&] {
        if (twoColumns) {
            ImGui::SameLine();
        }
    };
    // Compact rows for this tab only: propertyRow gaps come from
    // ItemSpacing.y, so one scoped push tightens every card without touching
    // the shared theme or any other tab.
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(spacing, space(1)));

    // -- Session -------------------------------------------------------------
    //
    // What is wrong leads. A bot that will not come up is the reason this page
    // is open, and the reason used to sit at the bottom of a column behind a
    // row of zeroes and a bare "error" token.
    if (beginCard("session_state", icon::label(icon::Info, "Session"), cardWidth)) {
        // State and activity as chips, not rows: they are the two words a
        // reader scans for, and `state: created` buries them in a table.
        badge(zephyr::bot::toString(snapshot.state), botStateKind(snapshot.state));
        ImGui::SameLine();
        mutedText(zephyr::bot::toString(snapshot.activity));
        const std::string hold = loginHoldLabel(snapshot);
        if (!hold.empty()) {
            badge(hold, loginHoldKind(snapshot));
            if (!snapshot.loginHoldReason.empty() && snapshot.loginHoldReason != hold) {
                ImGui::SameLine();
                textEllipsizedCurrent(snapshot.loginHoldReason);
            }
        }
        if (!snapshot.lastError.empty()) {
            coloredText(snapshot.lastError, StatusKind::Error, true);
        }

        ImGui::Separator();
        // Rows that exist only when there is an answer. "0x0", ", " and ":0" are
        // the absence of one, and a page that prints them is a page a user has to
        // learn to read past.
        if (snapshot.worldName.empty()) {
            propertyRow("world", "not in a world");
        } else {
            propertyRow("world", snapshot.worldName + " (" +
                                     std::to_string(snapshot.worldWidth) + "x" +
                                     std::to_string(snapshot.worldHeight) + ")");
            propertyRow("position", std::to_string(snapshot.x) + ", " + std::to_string(snapshot.y));
            propertyRow("players here", std::to_string(snapshot.playersInWorld));
        }
        propertyRow("uptime", formatDuration(snapshot.uptimeMs));
        propertyRow("server", stats.serverHost.empty()
                                  ? "not connected"
                                  : stats.serverHost + ':' + std::to_string(stats.serverPort));
        // The sign-in the bot would use. A token is what the Google pane or
        // `addBot` leaves behind; without one the bot does the GrowID password
        // handshake. Read from the config because that is where the fact lives:
        // the snapshot carries the session, not the credential.
        propertyRow("sign-in",
                    bot.config().ltokenKey.empty() ? "GrowID and password" : "saved token");
        propertyRow("script", snapshot.scriptName.empty() ? "none" : snapshot.scriptName);
        ImGui::BeginDisabled(!bot.connection().connected());
        if (ImGui::Button("Copy LToken")) {
            const auto record = bot.connection().authenticatedLtoken();
            if (record.empty()) {
                notify("This session has no complete LToken and device identity.", StatusKind::Warning);
            } else {
                ImGui::SetClipboardText(record.c_str());
                notify("LToken copied", StatusKind::Success);
            }
        }
        ImGui::EndDisabled();
        setTooltip("Copy the authenticated session as token|rid|mac|wk");
    }
    endCard();
    nextColumn();

    // -- Traffic -------------------------------------------------------------
    if (beginCard("session_traffic", icon::label(icon::Chart, "Traffic"), cardWidth)) {
        propertyRow("ping", snapshot.pingMs == 0 ? "not measured"
                                                 : std::to_string(snapshot.pingMs) + " ms");
        // Direction on one line per unit: two rows each ("sent" / "received")
        // made four rows of numbers where two read as a pair.
        propertyRow("packets", formatCount(snapshot.packetsSent) + " sent · " +
                                   formatCount(snapshot.packetsReceived) + " received");
        propertyRow("bytes", formatBytes(stats.bytesSent) + " sent · " +
                                 formatBytes(stats.bytesReceived) + " received");
        // No "actions" row: it counted the queue that no longer exists, so it
        // would read "0 ok, 0 failed" for a bot that has been farming for hours.
        propertyRow("reconnects", std::to_string(stats.reconnects));
    }
    endCard();

    // -- Proxy form ----------------------------------------------------------
    //
    // The only control on this tab -- everything else is a readout -- and it
    // keeps its own card: "where does this bot leave from" and "where should it"
    // are different questions and only the second one has a form.
    if (beginCard("session_proxy_edit", icon::label(icon::Shield, "Proxy"), cardWidth)) {
        if (context.app == nullptr || context.app->bots == nullptr) {
            mutedText("The bot manager is not running");
        } else {
            if (proxySyncedFor_ != bot.id()) {
                // Seeded from the config once per bot, not every frame: a
                // per-frame seed would overwrite whatever is being typed. The
                // config is the right source rather than the snapshot, because
                // the config is what the *next* connect will use.
                const zephyr::bot::BotConfig config = bot.config();
                proxyUse_ = config.hasProxy() && !config.proxyFromPool;
                proxyHost_ = config.proxyHost;
                proxyPort_ =
                    config.proxyPort == 0 ? std::string() : std::to_string(config.proxyPort);
                proxyUser_ = config.proxyUser;
                proxyPass_ = config.proxyPassword;
                proxyStatus_.clear();
                proxyStatusKind_ = StatusKind::Neutral;
                proxySyncedFor_ = bot.id();
                LUM_DEBUG(kSubsystem, "bot %u: proxy editor seeded: use=%d host=%s port=%u", bot.id(),
                          proxyUse_ ? 1 : 0, config.proxyHost.c_str(),
                          static_cast<unsigned>(config.proxyPort));
            }

            // Draft autosave: every committed edit persists the config at once
            // (no reconnect -- the socket address is fixed until it does, and
            // Apply below stays the explicit "move the live session" act).
            // The password goes to SecureStorage under the same key
            // BotManager::setProxy uses, or save() would leave it in memory
            // only (bots.json never carries proxy_password).
            const auto saveProxyDraft = [&] {
                uint16_t port = 0;
                if (proxyUse_ && !proxyHost_.empty()) {
                    const char* first = proxyPort_.data();
                    const char* last = first + proxyPort_.size();
                    const std::from_chars_result parsed = std::from_chars(first, last, port);
                    if (parsed.ec != std::errc() || parsed.ptr != last || port == 0) {
                        return; // invalid port: config untouched, Apply reports it
                    }
                }
                zephyr::bot::BotConfig config = bot.config();
                config.proxyFromPool = false;
                config.proxyHost = proxyUse_ ? proxyHost_ : std::string();
                config.proxyPort = proxyUse_ ? port : 0;
                config.proxyUser = proxyUse_ ? proxyUser_ : std::string();
                config.proxyPassword = proxyUse_ ? proxyPass_ : std::string();
                if (!config.proxyHost.empty() && !config.proxyPassword.empty()) {
                    const std::string key =
                        "proxy." + (config.credentialKey.empty() ? config.name
                                                                  : config.credentialKey);
                    static_cast<void>(context.app->secrets.store(key, config.proxyPassword));
                }
                bot.updateConfig(config);
                static_cast<void>(context.app->bots->save());
                proxyStatus_ = proxyUse_ ? ("Saved: through " + proxyHost_ + " when it starts")
                                         : "Saved: automatic routing";
                proxyStatusKind_ = StatusKind::Success;
            };

            if (toggleSwitch("bd_proxy_use", "Use a custom proxy", proxyUse_)) {
                saveProxyDraft();
            }

            // Pick from verified proxies: only all-green entries (probed,
            // TCP+UDP, GT answered, not down). Selecting fills the form below
            // and saves it at once. Manual typing still works.
            {
                std::vector<zephyr::bot::ProxyEntry> verified;
                for (const zephyr::bot::ProxyEntry& entry :
                     context.app->bots->proxyPool().entries()) {
                    if (entry.probed && entry.tcpOk && entry.udpCapable &&
                        entry.gtReachableNow && !entry.isDown()) {
                        verified.push_back(entry);
                    }
                }
                const auto entryLabel = [](const zephyr::bot::ProxyEntry& entry) {
                    std::string label = entry.host + ":" + std::to_string(entry.port);
                    if (!entry.user.empty()) {
                        label += " " + entry.user;
                    }
                    return label + " (" + std::to_string(entry.latencyMs) + " ms)";
                };
                std::string currentLabel = "Pick a proxy...";
                if (!proxyUse_) {
                    currentLabel = "Automatic";
                } else {
                    for (const zephyr::bot::ProxyEntry& entry : verified) {
                        if (entry.host == proxyHost_ &&
                            std::to_string(entry.port) == proxyPort_ &&
                            entry.user == proxyUser_) {
                            currentLabel = entryLabel(entry);
                            break;
                        }
                    }
                }
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
                if (ImGui::BeginCombo("##bd_proxy_pick", currentLabel.c_str())) {
                    if (ImGui::Selectable("Automatic", !proxyUse_)) {
                        proxyUse_ = false;
                        saveProxyDraft();
                    }
                    for (const zephyr::bot::ProxyEntry& entry : verified) {
                        ImGui::PushID(
                            (entry.host + ":" + std::to_string(entry.port) + ":" + entry.user)
                                .c_str());
                        const bool selected = proxyUse_ && entry.host == proxyHost_ &&
                                              std::to_string(entry.port) == proxyPort_ &&
                                              entry.user == proxyUser_;
                        if (ImGui::Selectable(entryLabel(entry).c_str(), selected)) {
                            proxyUse_ = true;
                            proxyHost_ = entry.host;
                            proxyPort_ = std::to_string(entry.port);
                            proxyUser_ = entry.user;
                            proxyPass_.clear();
                            if (!entry.credentialKey.empty()) {
                                const auto stored =
                                    context.app->secrets.load(entry.credentialKey);
                                if (stored.hasValue()) {
                                    proxyPass_ = stored.value();
                                }
                            }
                            saveProxyDraft();
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndCombo();
                }
            }

            if (proxyUse_) {
                // Host and port share a row -- the port needs four digits,
                // nothing more -- and the two credentials share the next.
                // Each field commits on blur and the draft save runs once per
                // frame that ended an edit (the pacing card's shape).
                bool proxyEdited = false;
                const float portWidth = 84.0f;
                const float hostWidth = std::max(
                    120.0f, ImGui::GetContentRegionAvail().x - portWidth - spacing);
                textField("bd_proxy_host", proxyHost_, "SOCKS5 host", 0, hostWidth);
                proxyEdited |= ImGui::IsItemDeactivatedAfterEdit();
                ImGui::SameLine();
                textField("bd_proxy_port", proxyPort_, "Port", 0, portWidth);
                proxyEdited |= ImGui::IsItemDeactivatedAfterEdit();
                const float halfWidth =
                    std::max(120.0f, (ImGui::GetContentRegionAvail().x - spacing) * 0.5f);
                textField("bd_proxy_user", proxyUser_, "User (optional)", 0, halfWidth);
                proxyEdited |= ImGui::IsItemDeactivatedAfterEdit();
                ImGui::SameLine();
                passwordField("bd_proxy_pass", proxyPass_, "Password (optional)", halfWidth);
                proxyEdited |= ImGui::IsItemDeactivatedAfterEdit();
                if (proxyEdited) {
                    saveProxyDraft();
                }
            }

            const bool online = zephyr::bot::isOnline(snapshot.state);
            ImGui::Separator();
            // Edits above already saved; this button only pushes a live bot
            // onto the new address (the socket fixes it when it opens).
            if (actionButton(online ? icon::Refresh : icon::Save,
                             online ? "Reconnect with proxy" : "Apply proxy now", true,
                             online ? "Edits save automatically. Re-connect to move the live "
                                      "session: the address is fixed when the socket opens."
                                    : "Edits save automatically. This only matters if a field "
                                      "is still being typed in.")) {
                applyProxyEdit(bot, context);
            }
            // What the *live session* is doing, read from the connection rather
            // than the form above: the fields seed the next connect, this line
            // answers "am I proxied right now". The log says the same thing on
            // every connect ("connecting direct: no proxy" or "routed through
            // ... via the local relay").
            if (online) {
                if (snapshot.socks5) {
                    badge(snapshot.activeProxy.empty()
                              ? std::string("live: proxied")
                              : "live: proxied via " + snapshot.activeProxy,
                          StatusKind::Running);
                } else {
                    badge("live: direct", StatusKind::Neutral);
                }
            }
            if (!proxyStatus_.empty()) {
                coloredText(proxyStatus_, proxyStatusKind_, true);
            }
        }
    }
    endCard();
    nextColumn();

    // -- Connection path -----------------------------------------------------
    //
    // Where this bot's traffic actually leaves from, resolved once from the live
    // session and the proxy pool rather than read back out of the config: the two
    // are separate facts, and a bot whose proxy is dead is a fault to show, never
    // a bot that is quietly "direct".
    if (beginCard("session_proxy", icon::label(icon::Proxy, "Connection path"), cardWidth)) {
        if (context.app == nullptr || context.app->bots == nullptr) {
            mutedText("The bot manager is not running");
        } else {
            const zephyr::bot::BotProxyStatus link =
                zephyr::bot::resolveProxyStatus(snapshot, context.app->bots->proxyPool());
            using zephyr::bot::ProxyLinkState;
            std::string label;
            StatusKind kind = StatusKind::Neutral;
            switch (link.state) {
            case ProxyLinkState::Proxied:
                label = "proxied";
                kind = StatusKind::Running;
                break;
            case ProxyLinkState::Direct:
                label = "direct";
                kind = StatusKind::Neutral;
                break;
            case ProxyLinkState::ProxyDown:
                label = "proxy down";
                kind = StatusKind::Error;
                break;
            case ProxyLinkState::NotConnected:
                label = "not connected";
                kind = StatusKind::Idle;
                break;
            }
            badge(label, kind);
            if (!link.host.empty()) {
                ImGui::SameLine();
                textEllipsizedCurrent(link.host);
            }
            propertyRow("GT proxy", snapshot.proxy.empty() ? "Direct" : snapshot.proxy);
            const std::string discovery = bot.connection().discoveryRoute();
            propertyRow("Discovery HTTP", discovery.empty() ? "Pending" : discovery);
            if (link.state == ProxyLinkState::ProxyDown && !link.detail.empty()) {
                coloredText(link.detail, StatusKind::Error, true);
            }
        }
    }
    endCard();
    ImGui::PopStyleVar();
    drawAutomationStats(bot);
}

void BotDetailPanel::applyProxyEdit(zephyr::bot::Bot& bot, PanelContext& context) {
    if (context.app == nullptr || context.app->bots == nullptr) {
        return;
    }
    const bool online = zephyr::bot::isOnline(bot.state());
    // The port travels as text and is parsed by BotManager, so "70000" is refused
    // there instead of being truncated into a valid-looking 4464 here. One rule,
    // one place, shared with any other caller.
    const core::Status status =
        proxyUse_
            ? context.app->bots->setProxy(bot.id(), proxyHost_, proxyPort_, proxyUser_, proxyPass_)
            : context.app->bots->setProxy(bot.id(), std::string(), std::string(), std::string(),
                                          std::string());
    if (!status.isOk()) {
        proxyStatus_ = status.error().toString();
        proxyStatusKind_ = StatusKind::Error;
        LUM_WARN(kSubsystem, "bot %u: proxy change refused: %s", bot.id(), proxyStatus_.c_str());
        return;
    }
    proxyStatusKind_ = StatusKind::Success;
    if (!proxyUse_) {
        proxyStatus_ = online ? "Reconnected with automatic routing" : "Saved: automatic routing";
    } else {
        proxyStatus_ = online ? "Reconnected through " + proxyHost_
                              : "Saved: through " + proxyHost_ + " when it starts";
    }
    LUM_INFO(kSubsystem, "bot %u: %s", bot.id(), proxyStatus_.c_str());
}

void BotDetailPanel::drawInventory(zephyr::bot::Bot& bot) {
    drawInventoryItemAction(bot);
    const zephyr::game::Inventory& inventory = bot.inventory();
    // One row per distinct item id, which is the only shape the wire supports:
    // the server sends a run of (id, amount) pairs with no slot numbers at all
    // (Mori keeps the same `HashMap<u16, InventoryItem>`). The old grid numbered
    // 200 slots and drew the slot index for every empty one, which is where the
    // wall of stray digits came from -- there is no "slot 137" in the protocol.
    std::vector<zephyr::game::Inventory::Entry> items = inventory.entries();
    std::erase_if(items, [](const auto& item) { return item.id == game::kGemItemId; });

    ImGui::Text("%zu item stack%s, %zu of %zu slots used", items.size(),
                items.size() == 1 ? "" : "s", inventory.usedSlots(),
                zephyr::game::kTotalSlots);
    ImGui::Separator();

    if (items.empty()) {
        // Three different facts used to read as one: not connected, the bag
        // never arrived, and the server said the bag is empty. The middle one is
        // the one a user actually hits, and the server sends the bag exactly
        // once per login (right after enter_game), so "wait for a world join"
        // was wrong on both counts. `inventoryReceived()` is the server's own
        // answer to "was I ever told".
        const zephyr::bot::BotSnapshot snapshot = bot.snapshot();
        if (!zephyr::bot::isOnline(snapshot.state)) {
            emptyState("Bot is not connected");
        } else if (!bot.inventoryReceived()) {
            emptyState("Bag not received yet");
            // The on-demand form of the retail client's item-data refresh: it
            // belongs here, after the session exists, not in the login (a live
            // 2026-10-31 login that sent it lost the world-select menu).
            if (beginToolbarRow("inventory_request")) {
                if (actionButton(icon::Refresh, "Request bag", true,
                                 "Ask the server to resend the item data; it responds with the "
                                 "item database and the bag")) {
                    const core::Status status = bot.refreshItemData();
                    inventoryStatus_ = status.isOk() ? "asked the server for the bag"
                                                     : status.error().toString();
                    inventoryStatusKind_ =
                        status.isOk() ? StatusKind::Success : StatusKind::Warning;
                }
            }
            endToolbarRow();
        } else {
            emptyState("Bag is empty");
        }
        if (!snapshot.lastError.empty()) {
            coloredText(snapshot.lastError, StatusKind::Warning, true);
        }
        if (!inventoryStatus_.empty()) {
            coloredText(inventoryStatus_, inventoryStatusKind_);
        }
        return;
    }

    DataTable table("##inventory",
                    {{"ID", 70.0f, false, true, true, false},
                     {"Item", 0.0f, true, true, false, false},
                     {"Count", 70.0f, false, true, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_SizingFixedFit);
    // The header click happened last frame; sorting before begin() is what makes
    // this frame's rows come out in the order the user asked for. The header was
    // a dead affordance until 2026-10-31n: it drew the arrows and nothing read
    // sortedColumn().
    if (const int sortColumn = table.sortedColumn(); sortColumn >= 0) {
        const bool ascending = table.ascending();
        std::stable_sort(items.begin(), items.end(),
                         [&](const zephyr::game::Inventory::Entry& a,
                             const zephyr::game::Inventory::Entry& b) {
                             if (sortColumn == 0) {
                                 return ascending ? a.id < b.id : a.id > b.id;
                             }
                             if (sortColumn == 2) {
                                 return ascending ? a.count < b.count : a.count > b.count;
                             }
                             const std::string aName = bot.items() != nullptr
                                                           ? bot.items()->nameOf(a.id)
                                                           : std::string();
                             const std::string bName = bot.items() != nullptr
                                                           ? bot.items()->nameOf(b.id)
                                                           : std::string();
                             const int compared = _stricmp(aName.c_str(), bName.c_str());
                             return ascending ? compared < 0 : compared > 0;
                         });
    }
    if (table.begin()) {
        for (const zephyr::game::Inventory::Entry& entry : items) {
            ImGui::PushID(static_cast<int>(entry.id));
            if (table.nextRow()) {
                table.textCell(0, std::to_string(entry.id), StatusKind::Idle);

                const float nameWidth = table.nextColumn(1);
                // The id resolves to a name through the same items.dat the world
                // renderer uses; an id the catalogue does not know says so rather
                // than drawing whatever bytes happen to be in the string.
                const std::string full = bot.items() != nullptr ? bot.items()->nameOf(entry.id)
                                                                : std::string();
                const std::string shown =
                    ellipsize(full.empty() ? ("unknown item #" + std::to_string(entry.id)) : full,
                              nameWidth);
                if (ImGui::Selectable(shown.c_str(), entry.id == selectedItemId_,
                                      ImGuiSelectableFlags_None, ImVec2(nameWidth, 0.0f))) {
                    selectedItemId_ = entry.id;
                    inventoryStatus_.clear();
                }
                if (ImGui::IsItemHovered() && !full.empty()) {
                    setTooltip(full);
                }
                table.numberCell(2, std::to_string(entry.count));
            }
            ImGui::PopID();
        }
    }
    table.end();

    ImGui::Separator();
    // Find the selected id in the current list. A stack the server removed since
    // it was clicked is gone from the list, so this reports that rather than a
    // stale count.
    const auto selected = std::find_if(
        items.begin(), items.end(),
        [&](const zephyr::game::Inventory::Entry& e) { return e.id == selectedItemId_; });
    if (selected == items.end()) {
        // Buttons stay visible (disabled) so the row is discoverable; no
        // verb is called without a selection.
        const float spacing = ImGui::GetStyle().ItemSpacing.x;
        const float actionWidth = std::max(
            70.0f, (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f);
        if (beginToolbarRow("inventory_actions")) {
            ImGui::BeginDisabled(true);
            actionButton(icon::User, "Wear", false, "Select an item above to wear it", 0, actionWidth);
            ImGui::SameLine();
            actionButton(icon::SignOut, "Drop", false, "Select an item above to drop it",
                         0, actionWidth, ButtonVariant::Quiet);
            ImGui::SameLine();
            actionButton(icon::Delete, "Trash", false, "Select an item above to trash it",
                         0, actionWidth, ButtonVariant::Destructive);
            ImGui::EndDisabled();
        }
        endToolbarRow();
        mutedText("Select an item above to act on it");
        return;
    }
    const std::string name = bot.items() != nullptr ? bot.items()->nameOf(selected->id)
                                                    : std::string();
    propertyRow("item", (name.empty() ? "unknown item #" + std::to_string(selected->id) : name) +
                            " (#" + std::to_string(selected->id) + ')');
    propertyRow("count", std::to_string(selected->count));

    // Wear / Drop / Trash. All three go through the bot's own verbs, so each is
    // paced on the inventory clock and reports the wire's answer rather than a
    // local guess. Wear is offered only for clothing; the server owns the slot
    // and the item's own clothing type only decides which local equipment slot
    // mirrors it.
    const zephyr::game::ItemDefinition* definition =
        bot.items() != nullptr ? bot.items()->find(selected->id) : nullptr;
    const bool wearable = definition != nullptr &&
                          (definition->actionType == zephyr::game::itemType::kClothing ||
                           definition->category == zephyr::game::ItemCategory::Clothing);
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float actionWidth = std::max(
        70.0f, (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f);
    bool openItemAction = false;
    const bool canDrop = bot.state() == zephyr::bot::BotState::InWorld &&
                         bot.hasWorld() && bot.localPlayer() != nullptr;
    const bool canTrash = bot.state() == zephyr::bot::BotState::InWorld ||
                          bot.state() == zephyr::bot::BotState::Connected;
    if (beginToolbarRow("inventory_actions")) {
        ImGui::BeginDisabled(!wearable);
        if (actionButton(icon::User, "Wear", wearable,
                         wearable ? "Equip this item"
                                  : "This item has no wearable slot",
                         0, actionWidth)) {
            const size_t slot = definition != nullptr
                                    ? std::min<size_t>(definition->clothingType,
                                                       zephyr::game::kEquipmentSlots - 1)
                                    : 0;
            const core::Status status = bot.wear(selected->id, slot);
            inventoryStatus_ = status.isOk() ? "wearing " + name : status.error().toString();
            inventoryStatusKind_ = status.isOk() ? StatusKind::Success : StatusKind::Warning;
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (actionButton(icon::SignOut, "Drop", canDrop,
                         canDrop ? "Choose how many to drop" : "Join a world to drop items",
                         0, actionWidth, ButtonVariant::Quiet)) {
            inventoryItemAction_ = InventoryItemAction{
                bot.id(), selected->id, static_cast<int>(selected->count), false};
            openItemAction = true;
        }
        ImGui::SameLine();
        if (actionButton(icon::Delete, "Trash", canTrash,
                         canTrash ? "Choose how many to delete permanently" : "Connect the bot first",
                         0, actionWidth, ButtonVariant::Destructive)) {
            inventoryItemAction_ = InventoryItemAction{bot.id(), selected->id, 1, true};
            openItemAction = true;
        }
    }
    endToolbarRow();
    if (openItemAction) {
        inventoryStatus_.clear();
        ImGui::OpenPopup("Item quantity##inventory_item_action");
    }
    if (!inventoryStatus_.empty()) {
        coloredText(inventoryStatus_, inventoryStatusKind_);
    }
}

void BotDetailPanel::drawInventoryItemAction(zephyr::bot::Bot& bot) {
    if (!ImGui::BeginPopupModal("Item quantity##inventory_item_action", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        return;
    }
    if (!inventoryItemAction_ || inventoryItemAction_->botId != bot.id()) {
        inventoryItemAction_.reset();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    auto& action = *inventoryItemAction_;
    const uint32_t available = bot.inventory().countOf(action.itemId);
    const std::string name = bot.items() != nullptr ? bot.items()->nameOf(action.itemId) : "";
    const std::string label = name.empty() ? "Item #" + std::to_string(action.itemId) : name;
    sectionLabel(action.trash ? "Trash items" : "Drop items", {}, SectionLevel::Card);
    propertyRow(label, std::to_string(available) + " in bag");
    if (action.trash) mutedText("Trashed items are permanently deleted.");
    ImGui::SetNextItemWidth(space(40));
    ImGui::InputInt("Amount", &action.amount, 1, 10, ImGuiInputTextFlags_CharsDecimal);
    const bool valid = action.amount > 0 && static_cast<uint32_t>(action.amount) <= available;
    if (ImGui::Button("Cancel")) {
        inventoryItemAction_.reset();
        ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    ImGui::SameLine();
    if (actionButton(action.trash ? icon::Delete : icon::SignOut,
                     action.trash ? "Trash" : "Drop", valid, "Enter an amount from the bag",
                     0, 0.0f, action.trash ? ButtonVariant::Destructive : ButtonVariant::Primary)) {
        const auto count = static_cast<uint32_t>(action.amount);
        const core::Status status = action.trash ? bot.trash(action.itemId, count)
                                                 : bot.drop(action.itemId, count);
        if (status.isOk()) {
            inventoryStatus_ = (action.trash ? "Trash requested for " : "Drop requested for ") +
                               std::to_string(count) + " × " + label;
            inventoryStatusKind_ = StatusKind::Neutral;
            inventoryItemAction_.reset();
            ImGui::CloseCurrentPopup();
        } else {
            inventoryStatus_ = status.error().toString();
            inventoryStatusKind_ = StatusKind::Warning;
        }
    }
    if (!inventoryStatus_.empty() && inventoryStatusKind_ == StatusKind::Warning) {
        coloredText(inventoryStatus_, inventoryStatusKind_, true);
    }
    ImGui::EndPopup();
}

void BotDetailPanel::drawPlayers(zephyr::bot::Bot& bot) {
    searchInput("players_filter", playerFilter_, "Filter by name");
    ImGui::Separator();

    std::vector<const zephyr::game::Player*> players;
    for (const zephyr::game::Player* player : bot.players().snapshot()) {
        if (!playerFilter_.empty() && game::colorStripped(player->name).find(playerFilter_) == std::string::npos) {
            continue;
        }
        players.push_back(player);
    }
    if (players.empty()) {
        if (bot.players().snapshot().empty()) {
            emptyState("Nobody here");
        } else {
            emptyState("No player matches the filter");
        }
        return;
    }

    DataTable table("##players",
                    {{"ID", 60.0f, false, true, true, false},
                     {"Name", 0.0f, true, true, false, false},
                     {"X", 50.0f, false, true, true, false},
                     {"Y", 50.0f, false, true, true, false},
                     {"State", 100.0f, false, true, false, false},
                     {"Local", 60.0f, false, true, false, false}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_SizingFixedFit);
    if (const int sortColumn = table.sortedColumn(); sortColumn >= 0) {
        const bool ascending = table.ascending();
        std::stable_sort(players.begin(), players.end(),
                         [&](const zephyr::game::Player* a,
                             const zephyr::game::Player* b) {
                             switch (sortColumn) {
                             case 0: return ascending ? a->netId < b->netId : a->netId > b->netId;
                             case 1: {
                                 const int compared = _stricmp(game::colorStripped(a->name).c_str(),
                                                               game::colorStripped(b->name).c_str());
                                 return ascending ? compared < 0 : compared > 0;
                             }
                             case 2: return ascending ? a->x < b->x : a->x > b->x;
                             case 3: return ascending ? a->y < b->y : a->y > b->y;
                             case 4: {
                                 const int compared = _stricmp(
                                     zephyr::game::toString(a->state),
                                     zephyr::game::toString(b->state));
                                 return ascending ? compared < 0 : compared > 0;
                             }
                             default:
                                 return ascending ? !a->isLocal && b->isLocal
                                                  : a->isLocal && !b->isLocal;
                             }
                         });
    }
    if (table.begin()) {
        for (const zephyr::game::Player* player : players) {
            ImGui::PushID(player->netId);
            if (table.nextRow()) {
                table.textCell(0, std::to_string(player->netId), StatusKind::Idle);
                const float width = table.nextColumn(1);
                growtopiaText(player->name, ImGui::GetColorU32(ImGuiCol_Text), width);
                table.numberCell(2, std::to_string(player->x));
                table.numberCell(3, std::to_string(player->y));
                table.textCell(4, zephyr::game::toString(player->state),
                               player->isLocal ? StatusKind::Success : StatusKind::Neutral);
                if (player->isLocal) {
                    static_cast<void>(table.nextColumn(5));
                    badge("local", StatusKind::Running);
                } else {
                    table.emptyCell(5, "-");
                }
            }
            ImGui::PopID();
        }
    }
    table.end();
}

void BotDetailPanel::drawAutomation(zephyr::bot::Bot& bot, PanelContext& context) {
    if (bot.automation() == nullptr) {
        mutedText("Automation is not available");
        return;
    }

    static const char* kAutoLabels[] = {"Farm", "Dirt Farm", "Spam", "Fish", "Plant",
                                       "Malady", "Factory", "Geiger", "Plant & Harvest"};
    const auto drawMalady = [&bot, &context] {
        if (beginCard("active_malady", "")) {
            const std::string active = bot.activeMalady();
            propertyRow("Active", active.empty() ? "No malady reported" : active);
            auto config = bot.configSnapshot();
            auto& settings = config.malady;
            auto* automation = bot.automation();
            const bool running = automation->hasTaskNamed("auto-malady");
            ImGui::BeginDisabled(running);
            bool changed = ImGui::Combo("Target", &settings.target, zephyr::bot::kMaladyTargets,
                                        IM_ARRAYSIZE(zephyr::bot::kMaladyTargets));
            changed |= textField("malady_world", settings.world, "Preset world");
            if (settings.target <= 2) {
                changed |= ImGui::InputInt("Target X", &settings.x);
                changed |= ImGui::InputInt("Target Y", &settings.y);
            }
            if (settings.target == 0) {
                changed |= ImGui::InputInt("Return X", &settings.otherX);
                changed |= ImGui::InputInt("Return Y", &settings.otherY);
            } else if (settings.target == 3) {
                changed |= textField("malady_chat", settings.chat, "Chat message");
            }
            ImGui::EndDisabled();
            if (changed) {
                bot.updateConfig(config);
                if (context.app != nullptr && context.app->bots != nullptr) {
                    static_cast<void>(context.app->bots->save());
                }
            }
            const bool supported = settings.target >= 0 &&
                                   settings.target < zephyr::bot::kAvailableMaladyTargets;
            if (!supported) mutedText("This activity is not available yet.");
            bool enable = running;
            ImGui::BeginDisabled(!running && (!supported || !automation->idle() ||
                                               !zephyr::bot::isOnline(bot.state())));
            if (toggleSwitch("enable_auto_malady", "Enable Auto Malady", enable)) {
                if (enable) {
                    static_cast<void>(automation->enqueue(std::make_shared<zephyr::bot::MaladyTask>(settings), 1));
                } else {
                    static_cast<void>(automation->cancelTaskNamed("auto-malady"));
                }
            }
            ImGui::EndDisabled();
        }
        endCard();
    };
    const auto drawSelected = [&] {
        switch (automationTab_) {
        case 1: drawDirtFarm(bot, context); break;
        case 2: drawChatSpam(bot, context); break;
        case 3: drawAutoFishing(bot, context); break;
        case 4: drawAutoPlant(bot); break;
        case 5: drawMalady(); break;
        case 6: drawFactory(bot, context); break;
        case 7: drawAutoGeiger(bot, context); break;
        case 8: drawPlantHarvest(bot, context); break;
        default: drawFarm(bot, context); break;
        }
    };
    const auto drawCentered = [&] {
        const float available = ImGui::GetContentRegionAvail().x;
        const float width = std::min(available, 30.0f * ImGui::GetFontSize());
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (available - width) * 0.5f);
        if (ImGui::BeginChild("##auto_controls", ImVec2(width, 0.0f))) {
            drawSelected();
            const auto history = bot.automation()->history();
            if (!history.empty() && ImGui::CollapsingHeader("History")) {
                for (const auto& line : history) {
                    mutedText(line, true);
                }
            }
        }
        ImGui::EndChild();
    };
    const float availW = ImGui::GetContentRegionAvail().x;
    const bool side = availW >= 560.0f;
    const float listW = side ? 128.0f : 0.0f;
    if (side) {
        if (ImGui::BeginChild("##auto_list", ImVec2(listW, 0.0f), ImGuiChildFlags_Borders)) {
            for (int i = 0; i < IM_ARRAYSIZE(kAutoLabels); ++i) {
                if (navigationTab(kAutoLabels[i], ImVec2(-1, ImGui::GetFrameHeight()),
                                  automationTab_ == i)) {
                    automationTab_ = i;
                }
            }
        }
        ImGui::EndChild();
        ImGui::SameLine();
        if (ImGui::BeginChild("##auto_detail", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
            drawCentered();
        }
        ImGui::EndChild();
        return;
    }
    const int picked =
        drawTabRow("##botdetail_autotabs", nullptr, kAutoLabels, IM_ARRAYSIZE(kAutoLabels), automationTab_, 30.0f);
    if (picked >= 0) automationTab_ = picked;
    drawCentered();
}

void BotDetailPanel::drawAutoGeiger(zephyr::bot::Bot& bot, PanelContext& context) {
    const bool visible = beginCard("auto_geiger", "AutoGeiger");
    if (visible) {
        auto settings = bot.configSnapshot().autoGeiger;
        auto& tasks = *bot.automation();
        const bool active = tasks.hasTaskNamed(zephyr::bot::AutoGeigerTask::kName);

        if (const auto signal = bot.lastGeigerSignal()) {
            propertyRow("Last signal", std::string(zephyr::bot::toString(signal->area)) + " (" +
                        std::to_string(signal->x) + ", " + std::to_string(signal->y) + ")");
        } else {
            propertyRow("Last signal", "No reading in this world");
        }
        ImGui::BeginDisabled(active);
        const auto fieldLabel = [](const char* label) {
            const float fieldX = ImGui::GetCursorPosX() + space(30);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(label);
            ImGui::SameLine(fieldX);
        };
        const auto field = [&](const char* label, std::string& value, const char* placeholder) {
            fieldLabel(label);
            return textField(label, value, placeholder, 0, ImGui::GetContentRegionAvail().x);
        };
        bool edited = field("Hunt world", settings.huntWorld, "Clear world");
        edited |= field("Pickup world", settings.pickupWorld, "Optional");
        edited |= field("Loot world", settings.lootWorld, "Optional");
        edited |= field("Loot item IDs", settings.lootItemIds, "Comma-separated");
        fieldLabel("Recharge");
        ImGui::SetNextItemWidth(-1.0f);
        edited |= ImGui::SliderInt("##geiger_recharge", &settings.rechargeMinutes, 1, 60, "%d min");
        ImGui::EndDisabled();
        if (edited) bot.setAutoGeigerSettings(settings);

        const auto valid = zephyr::bot::AutoGeigerTask::validate(settings);
        const bool ready = zephyr::bot::isOnline(bot.state()) && !bot.configSnapshot().startPaused;
        const bool available = tasks.idle() ||
                               (tasks.stats().queued == 1 && tasks.hasTaskNamed("auto-collect"));
        const std::string hint = active ? "Stop the search or recharge cycle"
            : !valid.isOk() ? valid.error().toString()
            : !ready ? "Connect and resume the bot first"
            : !available ? "Stop other automation first"
            : "Save settings and start searching in a clear world";
        if (actionButton(active ? icon::Stop : icon::Run,
                         active ? "Stop AutoGeiger" : "Start AutoGeiger",
                         active || (ready && available && valid.isOk()), hint.c_str(), 1, 0.0f,
                         ButtonVariant::Primary)) {
            core::Status result = core::Status::ok();
            if (active) {
                result = tasks.cancelTaskNamed(zephyr::bot::AutoGeigerTask::kName);
            } else {
                if (context.app != nullptr && context.app->bots != nullptr) {
                    result = context.app->bots->save();
                }
                if (result.isOk()) {
                    result = tasks.enqueue(std::make_shared<zephyr::bot::AutoGeigerTask>(settings), 1);
                }
            }
            if (!result.isOk()) notify(result.error().toString(), StatusKind::Error);
        }
        mutedText("Use a clear hunt world. Without a loot world, rewards stay in the bag.", true);
        if (active) {
            propertyRow("Status", tasks.currentTaskName() == zephyr::bot::AutoGeigerTask::kName
                                      ? "Active" : "Queued");
        }
        if (const auto& fleet = bot.fleet()) {
            const auto totals = fleet->geigerTotals();
            propertyRow("Fleet finds this run", std::to_string(totals.finds));
            if (!totals.items.empty() && ImGui::TreeNode("Fleet loot")) {
                std::vector<std::pair<uint16_t, uint64_t>> sorted(totals.items.begin(), totals.items.end());
                std::ranges::sort(sorted);
                for (const auto& [id, count] : sorted) {
                    const std::string name = bot.items() != nullptr ? bot.items()->nameOf(id) : "";
                    propertyRow(name.empty() ? "Item #" + std::to_string(id) : name, std::to_string(count));
                }
                ImGui::TreePop();
            }
        }
    }
    endCard();
}

void BotDetailPanel::drawFactory(zephyr::bot::Bot& bot, PanelContext& context) {
    if (beginCard("factory_setup", "")) {
        auto config = bot.configSnapshot();
        auto& plan = config.factory;
        auto* automation = bot.automation();
        const bool running = automation->hasTaskNamed("factory");
        bool changed = false;
        ImGui::BeginDisabled(running);
        changed |= textField("factory_world", plan.world, "Farm world");
        changed |= textField("factory_storage", plan.storage, "Storage world");
        const auto input = [&](const char* label, int32_t& value) {
            if (ImGui::InputInt(label, &value)) {
                value = std::clamp(value, 0, 65535);
                changed = true;
            }
        };
        int32_t seed = plan.seed;
        input("Seed ID", seed);
        plan.seed = static_cast<uint16_t>(seed);
        input("Row left X", plan.left);
        input("Row right X", plan.right);
        input("Dirt floor Y", plan.floorY);
        const auto* crop = bot.items() != nullptr && plan.seed != 0 ? bot.items()->find(plan.seed - 1) : nullptr;
        if (crop != nullptr && crop->name == "Wheat") {
            input("Grinder X", plan.grinderX);
            input("Grinder Y", plan.grinderY);
        } else {
            input("PnB X", plan.breakX);
            input("PnB Y", plan.breakY);
        }
        input("Drop X", plan.dropX);
        input("Drop Y", plan.dropY);
        int32_t threshold = static_cast<int32_t>(plan.threshold);
        if (ImGui::SliderInt("Store at", &threshold, 180, 200, "%d seeds")) {
            plan.threshold = static_cast<uint32_t>(threshold);
            changed = true;
        }
        ImGui::EndDisabled();
        if (changed) {
            bot.updateConfig(config);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }
        if (running) {
            if (ImGui::Button("Stop factory")) {
                static_cast<void>(automation->cancelTaskNamed("factory"));
            }
        } else {
            ImGui::BeginDisabled(!zephyr::bot::isOnline(bot.state()) || !automation->idle());
            if (ImGui::Button("Start factory")) {
                static_cast<void>(automation->enqueue(std::make_shared<zephyr::bot::FactoryTask>(plan), 1));
            }
            ImGui::EndDisabled();
        }
    }
    endCard();
}

void BotDetailPanel::drawRotation(zephyr::bot::Bot& bot, PanelContext& context) {
    if (rotationBotId_ != bot.id()) {
        const auto saved = bot.configSnapshot();
        rotationBotId_ = bot.id();
        rotationFarms_.clear();
        for (const std::string& world : saved.rotationWorlds) {
            if (!rotationFarms_.empty()) rotationFarms_ += '\n';
            rotationFarms_ += world;
        }
        rotationHome_ = saved.rotationHomeWorld;
        rotationStorage_ = saved.rotationSeedStorageWorld;
        rotationBlockId_ = saved.rotationBlockId;
        rotationSeedId_ = saved.rotationSeedId;
        rotationFarmSeconds_ = static_cast<int>(saved.rotationFarmSeconds);
        rotationHomeSeconds_ = static_cast<int>(saved.rotationHomeSeconds);
        rotationSeedDropAmount_ = static_cast<int>(saved.rotationSeedDropAmount);
        rotationSeedThreshold_ = static_cast<int>(saved.rotationSeedStorageThreshold);
        rotationRestSeconds_ = static_cast<int>(saved.rotationRestSeconds);
        rotationGemLimit_ = static_cast<int>(saved.rotationGemLimit);
        rotationStatus_.clear();
    }
    static const char* const labels[] = {"Bot", "Farm", "Storage"};
    const int picked = drawTabRow("##rotation_tabs", nullptr, labels, IM_ARRAYSIZE(labels),
                                  rotationTab_, ImGui::GetFrameHeight());
    if (picked >= 0) rotationTab_ = picked;

    auto config = bot.configSnapshot();
    auto* automation = bot.automation();
    const bool enabled = automation->hasTaskNamed("farm rotation");
    bool edited = false;
    const auto save = [&] {
        config.rotationWorlds.clear();
        std::istringstream worlds(rotationFarms_);
        std::string line;
        while (std::getline(worlds, line)) {
            const size_t first = line.find_first_not_of(" \t\r");
            if (first == std::string::npos) continue;
            std::string name = line.substr(first, line.find_last_not_of(" \t\r") - first + 1);
            if (std::find(config.rotationWorlds.begin(), config.rotationWorlds.end(), name) ==
                config.rotationWorlds.end()) {
                config.rotationWorlds.push_back(std::move(name));
            }
        }
        config.rotationHomeWorld = rotationHome_;
        config.rotationSeedStorageWorld = rotationStorage_;
        config.rotationBlockId = static_cast<uint16_t>(std::clamp(rotationBlockId_, 0, 65535));
        config.rotationSeedId = static_cast<uint16_t>(std::clamp(rotationSeedId_, 0, 65535));
        config.rotationFarmSeconds = static_cast<uint32_t>(std::clamp(rotationFarmSeconds_, 30, 3600));
        config.rotationHomeSeconds = static_cast<uint32_t>(std::clamp(rotationHomeSeconds_, 10, 3600));
        config.rotationSeedDropAmount = static_cast<uint32_t>(std::clamp(rotationSeedDropAmount_, 1, 200));
        config.rotationSeedStorageThreshold = static_cast<uint32_t>(rotationSeedThreshold_);
        config.rotationRestSeconds = static_cast<uint32_t>(rotationRestSeconds_);
        config.rotationGemLimit = static_cast<uint32_t>(rotationGemLimit_);
        bot.updateConfig(config);
        if (context.app != nullptr && context.app->bots != nullptr) {
            return context.app->bots->save();
        }
        return core::Status::ok();
    };

    const auto editNumber = [&](const char* label, int& value, int min, int max) {
        ImGui::TextUnformatted(label);
        ImGui::PushID(label);
        ImGui::SetNextItemWidth(-1.0f);
        const bool changed = ImGui::InputInt("##value", &value);
        if (ImGui::IsItemDeactivatedAfterEdit() || (changed && !ImGui::IsItemActive())) {
            value = std::clamp(value, min, max);
            edited = true;
        }
        ImGui::PopID();
    };

    if (rotationTab_ == 0) {
        const float width = ImGui::GetContentRegionAvail().x;
        const bool side = width >= 520.0f;
        const float column = side ? (width - ImGui::GetStyle().ItemSpacing.x) * 0.5f : 0.0f;
        if (beginCard("rotation_options", "Options", column)) {
            bool toggle = enabled;
            const bool online = zephyr::bot::isOnline(bot.state());
            const bool busy = !automation->idle();
            ImGui::BeginDisabled(!enabled && (!online || busy));
            if (toggleSwitch("enable_rotation", "Enable rotation", toggle)) {
                if (!toggle) {
                    static_cast<void>(automation->cancelTaskNamed("farm rotation"));
                    rotationStatus_.clear();
                } else {
                    core::Status result = save();
                    auto plan = zephyr::bot::rotationPlanFromConfig(config);
                    const auto* seed = bot.items() != nullptr ? bot.items()->find(plan.seedId) : nullptr;
                    if (result.isOk() && (plan.farms.empty() || seed == nullptr || !seed->isSeedItem())) {
                        result = core::Error(core::ErrorCode::INVALID_ARGUMENT,
                                             "Add a farm world and a valid seed ID in Farm");
                    }
                    if (result.isOk()) {
                        result = automation->enqueue(
                            std::make_shared<zephyr::bot::FarmRotationTask>(std::move(plan)), 1);
                    }
                    rotationStatus_ = result.isOk() ? "" : std::string(result.error().message());
                    rotationStatusKind_ = StatusKind::Error;
                }
            }
            ImGui::EndDisabled();
            if (!enabled && !online) mutedText("Connect the bot to start rotation.");
            if (!enabled && online && busy) mutedText("Stop the active task to start rotation.");
            edited |= toggleSwitch("rotation_collect", "Collect farm drops", config.autoFarm.autoCollect);
            edited |= toggleSwitch("rotation_ignore_plant", "Ignore plant", config.rotationIgnorePlant);
            edited |= toggleSwitch("rotation_enable_pnb", "PnB in Home", config.rotationPnbInHome);
        }
        endCard();

        if (side) ImGui::SameLine();
        if (beginCard("rotation_information", "Information", column)) {
            propertyRow("Level", std::to_string(bot.level()));
            propertyRow("Gems", std::to_string(bot.gems()) + (config.rotationGemLimit > 0
                ? " / " + std::to_string(config.rotationGemLimit) : ""));
            const std::string status = !enabled ? "Stopped"
                : automation->currentTaskName() == "farm rotation"
                    ? zephyr::bot::toString(automation->currentTaskState()) : "Queued";
            propertyRow("Rotation status", status);
            propertyRow("Current world", bot.hasWorld() ? bot.world().name() : "EXIT");
        }
        endCard();
        if (beginCard("rotation_settings", "Settings")) {
            const auto* items = bot.items();
            const auto* seed = items != nullptr ? items->find(config.rotationSeedId) : nullptr;
            propertyRow("Seed", seed != nullptr && seed->isSeedItem() ? seed->name : "Choose in Farm");
            propertyRow("Farm worlds", std::to_string(config.rotationWorlds.size()));
            propertyRow("Home PnB", !config.rotationPnbInHome || config.rotationHomeWorld.empty() || config.rotationBlockId == 0
                                        ? "Off" : config.rotationHomeWorld);
            propertyRow("Seed storage", config.rotationSeedStorageWorld.empty()
                                            ? "Off" : config.rotationSeedStorageWorld);
            editNumber("Stop at gem balance (0 = off)", rotationGemLimit_, 0, 1000000000);
            editNumber("Rest between farms, seconds (0 = off)", rotationRestSeconds_, 0, 3600);
            if (enabled) mutedText("Plan changes apply the next time rotation starts.");
        }
        endCard();
    } else if (rotationTab_ == 1) {
        if (beginCard("rotation_farm_worlds", "Farm worlds")) {
            mutedText("Enter one world per line, in rotation order.");
            ImGui::PushID("rotation_farms");
            textArea("##worlds", rotationFarms_, ImVec2(-1.0f, space(26)));
            edited |= ImGui::IsItemDeactivatedAfterEdit();
            ImGui::PopID();
            editNumber("Seed ID", rotationSeedId_, 0, 65535);
            editNumber("Seconds per farm world", rotationFarmSeconds_, 30, 3600);
        }
        endCard();
        if (beginCard("rotation_home_pnb", "PnB in Home")) {
            ImGui::TextUnformatted("Home world");
            textField("rotation_home", rotationHome_, "Optional", 0, -1.0f);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
            editNumber("Block ID", rotationBlockId_, 0, 65535);
            editNumber("PnB duration (seconds)", rotationHomeSeconds_, 10, 3600);
        }
        endCard();
    } else {
        if (beginCard("rotation_seed_storage", "Seed storage")) {
            ImGui::TextUnformatted("Storage world");
            textField("rotation_storage", rotationStorage_, "Optional", 0, -1.0f);
            edited |= ImGui::IsItemDeactivatedAfterEdit();
            editNumber("Seeds to keep", rotationSeedDropAmount_, 1, 200);
            editNumber("Visit storage at seed count (0 = whenever there is excess)",
                       rotationSeedThreshold_, 0, 200);
        }
        endCard();
    }

    if (edited) {
        const core::Status result = save();
        rotationStatus_ = result.isOk() ? "" : result.error().toString();
        rotationStatusKind_ = StatusKind::Error;
    }
    if (!rotationStatus_.empty()) coloredText(rotationStatus_, rotationStatusKind_, true);
}

void BotDetailPanel::drawDirtFarm(zephyr::bot::Bot& bot, PanelContext& context) {
    if (beginCard("dirt_farm", "")) {
        auto& worldOptions = dirtFarmWorldOptions_[bot.id()];
        auto* automation = bot.automation();
        const bool running = automation != nullptr && automation->hasTaskNamed("dirt-farm");
        sectionHeader("World setup");
        ImGui::BeginDisabled(running);
        bool autoPutSl = false;
        bool autoPutJammer = false;
        ImGui::BeginDisabled();
        ImGui::Checkbox("Auto Put SL", &autoPutSl);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::Checkbox("No Numbers", &worldOptions.noNumbers);
        ImGui::BeginDisabled();
        ImGui::Checkbox("Auto Put Jammer", &autoPutJammer);
        ImGui::EndDisabled();
        constexpr int minLength = 5;
        constexpr int maxLength = 20;
        ImGui::SetNextItemWidth(ImGui::GetFrameHeight() * 3.5f);
        ImGui::InputInt("World name length", &worldOptions.length, 1, 1,
                        ImGuiInputTextFlags_CharsDecimal);
        if (!ImGui::IsItemActive()) {
            worldOptions.length = std::clamp(worldOptions.length, minLength, maxLength);
        }
        ImGui::EndDisabled();
        const bool validLength = worldOptions.length >= minLength && worldOptions.length <= maxLength;
        if (actionButton(icon::World, "Join Random World",
                         validLength && automation != nullptr && automation->idle() &&
                             zephyr::bot::isOnline(bot.state()),
                         "Generate a world name with 5–20 characters and request one join.",
                         0, ImGui::GetContentRegionAvail().x)) {
            constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
            const size_t poolSize = worldOptions.noNumbers ? 26 : alphabet.size();
            thread_local std::mt19937 generator(std::random_device{}());
            std::uniform_int_distribution<size_t> pick(0, poolSize - 1);
            std::string name(static_cast<size_t>(worldOptions.length), ' ');
            for (char& character : name) {
                character = alphabet[pick(generator)];
            }
            const auto status = bot.warp(name, false);
            dirtFarmStatus_ = status.isOk() ? "Joining " + name : status.error().toString();
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::Spacing();
        sectionHeader("Storage and notifications");
        auto& webhook = dirtFarmWebhookUrls_[bot.id()];
        ImGui::BeginDisabled(running);
        textField("dirt_farm_storage", worldOptions.storageWorld, "Storage World (optional)",
                  0, -1.0f);
        setTooltip("Saved for this session. Automatic storage is not available yet.");
        ImGui::SetNextItemWidth(-1.0f);
        ImGui::InputTextWithHint("##dirt_farm_webhook", "Webhook URL (optional)",
                                 webhook.data(), webhook.size(), ImGuiInputTextFlags_Password);
        ImGui::EndDisabled();
        ImGui::Spacing();
        const bool ready = bot.hasWorld() && bot.localPlayer() != nullptr &&
                           automation != nullptr && automation->idle() && !bot.config().startPaused;
        if (actionButton(running ? icon::Stop : icon::Run,
                         running ? "Stop Dirt Farm" : "Start Dirt Farm", running || ready,
                         running ? "Stop after the current action."
                                 : "Start on the White Door row.",
                         0, ImGui::GetContentRegionAvail().x,
                         running ? ButtonVariant::Destructive : ButtonVariant::Primary)) {
            if (running) {
                const auto status = automation->cancelTaskNamed("dirt-farm");
                dirtFarmStatus_ = status.isOk() ? "Stopped" : status.error().toString();
            } else {
                zephyr::bot::DirtFarmTask::Completion completion;
                if (webhook.front() != '\0') {
                    const std::string url = webhook.data();
                    const auto parsed = net::parseUrl(url);
                    if (context.app == nullptr || !parsed.hasValue() || !parsed.value().secure) {
                        dirtFarmStatus_ = "Enter an HTTPS webhook URL or leave the field empty.";
                        endCard();
                        return;
                    }
                    completion = [tasks = &context.app->tasks, url](zephyr::bot::Bot& finishedBot) {
                        const std::string message = "Dirt Farm complete in " + finishedBot.world().name();
                        const std::string body = core::JsonValue::object({
                            {"content", message},
                            {"allowed_mentions", core::JsonValue::object({{"parse", core::JsonValue::array()}})}
                        }).dump(-1);
                        const auto queued = tasks->submit([url, body] {
                            net::HttpClient http;
                            net::HttpRequest request;
                            request.method = net::HttpRequest::Method::Post;
                            request.url = url;
                            request.body = body;
                            request.contentType = "application/json";
                            request.timeoutMs = 5000;
                            request.followRedirects = false;
                            const auto response = http.perform(request);
                            if (!response.hasValue() || !response.value().ok()) {
                                LUM_WARN(kSubsystem, "Dirt Farm webhook delivery failed");
                            }
                        }, core::TaskPriority::Low);
                        if (!queued.isOk()) finishedBot.logGame("Dirt Farm webhook could not be queued");
                    };
                }
                const auto task = std::make_shared<zephyr::bot::DirtFarmTask>(std::move(completion), true);
                const auto status = automation->enqueue(task, 1);
                dirtFarmStatus_ = status.isOk() ? std::string{} : status.error().toString();
            }
        }
        if (!dirtFarmStatus_.empty()) mutedText(dirtFarmStatus_, true);
        if (bot.config().startPaused) mutedText("Resume the bot to start Dirt Farm.");
        if (automation != nullptr) {
            const auto history = automation->history();
            if (!history.empty() && history.back().find("dirt-farm") != std::string::npos) {
                mutedText(history.back(), true);
            }
        }
    }
    endCard();

}

void BotDetailPanel::drawFarm(zephyr::bot::Bot& bot, PanelContext& context) {
    drawReachGrids(bot, context, 0.0f);
}

void BotDetailPanel::drawAutomationStats(zephyr::bot::Bot& bot) {
    if (!ImGui::CollapsingHeader("Automation stats and fleet")) {
        return;
    }
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float available = ImGui::GetContentRegionAvail().x;
    constexpr float kMinCardWidth = 280.0f;
    const bool twoColumns = available >= kMinCardWidth * 2.0f + spacing;
    const float cardWidth =
        twoColumns ? (available - spacing) * 0.5f : 0.0f;
    const auto nextColumn = [&] {
        if (twoColumns) {
            ImGui::SameLine();
        }
    };
    // -- Automation status, and the fleet modules ---------------------------
    const zephyr::bot::AutomationStats stats = bot.automation()->stats();
    const bool haveFleet = bot.fleet() != nullptr;
    const float statsWidth = (twoColumns && haveFleet) ? cardWidth : 0.0f;
    if (beginCard("automation_stats", icon::label(icon::Chart, "Automation"), statsWidth)) {
        propertyRow("queued", std::to_string(stats.queued));
        propertyRow("completed", std::to_string(stats.completed));
        propertyRow("failed", std::to_string(stats.failed));
        propertyRow("cancelled", std::to_string(stats.cancelled));
        propertyRow("current", bot.automation()->currentTaskName());
        propertyRow("state", zephyr::bot::toString(bot.automation()->currentTaskState()));
        ImGui::Separator();
        // The blunt instrument, and the only control that stops something this
        // card did not start (a preset, a script). It lives here so the card
        // answers "what is running, and how do I stop it" as one thing.
        if (actionButton(icon::Stop, "Cancel all", true,
                         "Stop every queued and running automation task on this bot.")) {
            static_cast<void>(bot.automation()->cancelAll());
        }
    }
    endCard();

    // Fleet-aware native automation (the shared-registry modules). Toggling one
    // here sets it for this bot only, through the fleet's AutomationConfig, and
    // the bot picks it up on its next tick with no rebuild.
    if (haveFleet) {
        nextColumn();
        if (beginCard("fleet_automation", icon::label(icon::UserGroup, "Fleet automation"),
                      twoColumns ? cardWidth : 0.0f)) {
            zephyr::bot::AutomationConfig config = bot.fleet()->config();
            const std::vector<std::string> modules = bot.fleetModuleNames();
            if (modules.empty()) {
                mutedText("No fleet modules are attached");
            }
            for (const std::string& moduleName : modules) {
                bool on = config.isEnabledFor(moduleName, bot.id());
                if (ImGui::Checkbox(moduleName.c_str(), &on)) {
                    if (on) {
                        config.setEnabled(moduleName, true);
                        // Scope the enable to this bot only if a scope already
                        // exists; otherwise it stays fleet-wide, which is the
                        // useful default for a single-bot setup.
                    } else {
                        // Disabling through the bot page must not stop the module
                        // for the whole fleet, so scope it off for this bot only.
                        std::vector<uint32_t> scope;
                        for (const zephyr::bot::FleetBotView& peer : bot.fleet()->snapshot()) {
                            if (peer.id != bot.id() && config.isEnabledFor(moduleName, peer.id)) {
                                scope.push_back(peer.id);
                            }
                        }
                        config.setEnabled(moduleName, true);
                        config.setScope(moduleName, std::move(scope));
                    }
                    bot.fleet()->setConfig(std::move(config));
                }
            }
            const std::vector<zephyr::bot::FleetBotView> peers = bot.fleet()->snapshot();
            propertyRow("fleet size", std::to_string(peers.size()));
        }
        endCard();
    }
}

void BotDetailPanel::drawChatSpam(zephyr::bot::Bot& bot, PanelContext& context) {
    // Chat spammer (owner request 2026-10-19). Values persist per bot; *running*
    // is session state, so nothing is sent until Start is pressed — the same rule
    // as `bots.auto_start`. Its own sub-tab since 2026-10-30: it used to be the
    // last card of the Farm tab, under the farm switches and the pacing sliders,
    // with nothing to do with either.
    if (beginCard("chat_spam", "")) {
        // Seeded once per bot: rewriting the field every frame would fight the
        // user's cursor, the same reason the proxy fields are seeded once.
        if (chatSpamBotId_ != bot.id()) {
            chatSpamBotId_ = bot.id();
            chatSpamTask_.reset();
            chatSpamStatus_.clear();
            const zephyr::bot::BotConfig::ChatSpamSettings& stored = bot.config().chatSpam;
            chatSpamIntervalMs_ = static_cast<int>(stored.intervalMs);
            chatSpamRandomInterval_ = stored.randomInterval;
            chatSpamMessages_.clear();
            for (const std::string& line : stored.messages) {
                if (!chatSpamMessages_.empty()) {
                    chatSpamMessages_.push_back('\n');
                }
                chatSpamMessages_ += line;
            }
        }

        bool changed = false;
        bool committed = false;
        bool ended = false;
        changed |= delaySlider("spam_interval", "Repeat every", chatSpamIntervalMs_, 500, 60000, 0.0f, &ended);
        committed |= ended;
        setTooltip("The floor between two lines. The bot's own chat pacing still applies on "
                   "top, so the real interval is the longer of the two.");
        if (toggleSwitch("spam_random_interval", "Random interval (+0–50%)",
                         chatSpamRandomInterval_)) {
            changed = true;
            committed = true;
        }
        changed |= textArea("##spam_messages", chatSpamMessages_,
                            ImVec2(ImGui::GetContentRegionAvail().x, 72.0f));
        committed |= ImGui::IsItemDeactivatedAfterEdit();

        // Chat is game text, so a backtick plus one of the game's palette
        // characters is a colour (`` `1 `` red, `` `2 `` green, ...) and a
        // doubled backtick ends it. The field above necessarily holds
        // the markup; this box paints it through the same renderer the Logs view
        // uses, so a colour is visible before a bot says it in-world.
        const std::vector<std::string> previewLines = splitChatLines(chatSpamMessages_);
        if (!previewLines.empty()) {
            const Palette previewPalette = palette();
            ImGui::PushStyleColor(ImGuiCol_ChildBg,
                                  ImVec4(previewPalette.surfaceOverlay.x, previewPalette.surfaceOverlay.y,
                                         previewPalette.surfaceOverlay.z, 1.0f));
            const float previewRows = std::min(static_cast<float>(previewLines.size()), 6.0f);
            if (ImGui::BeginChild(
                    "##spam_preview",
                    ImVec2(0.0f, previewRows * ImGui::GetTextLineHeightWithSpacing() +
                                     ImGui::GetStyle().WindowPadding.y * 2.0f),
                    ImGuiChildFlags_Borders)) {
                for (const std::string& line : previewLines) {
                    growtopiaText(line, ImGui::GetColorU32(ImGuiCol_Text));
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
        }
        if (changed) {
            zephyr::bot::BotConfig::ChatSpamSettings settings = bot.config().chatSpam;
            settings.intervalMs = static_cast<uint32_t>(std::max(chatSpamIntervalMs_, 500));
            settings.randomInterval = chatSpamRandomInterval_;
            settings.messages = splitChatLines(chatSpamMessages_);
            // One door: this writes config_.chatSpam, which is what save()
            // serializes, so an edit cannot be lost by a later save.
            bot.setChatSpam(settings);
        }
        if (committed && context.app != nullptr && context.app->bots != nullptr) {
            // Save on the end of an edit, not per frame: a drag would otherwise
            // rewrite bots.json dozens of times.
            static_cast<void>(context.app->bots->save());
        }

        const bool haveTask = chatSpamTask_ != nullptr && !chatSpamTask_->stopRequested();
        const bool active = haveTask && bot.automation()->currentTaskName() == chatSpamTask_->name();
        if (beginToolbarRow("spam_actions")) {
            ImGui::BeginDisabled(haveTask);
            if (actionButton(icon::Run, "Start", !haveTask, "Queue the spammer.")) {
                const std::vector<std::string> lines = splitChatLines(chatSpamMessages_);
                if (lines.empty()) {
                    chatSpamStatus_ = "Type at least one line first";
                    chatSpamStatusKind_ = StatusKind::Warning;
                } else if (!bot.hasWorld()) {
                    // Chat has nowhere to go without a world, and the task's
                    // start() refuses it. Say so here rather than queueing a
                    // task that will fail on its first tick.
                    chatSpamStatus_ = "The bot needs to be in a world";
                    chatSpamStatusKind_ = StatusKind::Warning;
                } else {
                    auto task = std::make_shared<zephyr::bot::ChatSpamTask>(
                        lines, static_cast<uint32_t>(std::max(chatSpamIntervalMs_, 500)),
                        chatSpamRandomInterval_);
                    const core::Status queued = bot.automation()->enqueue(task);
                    if (queued.isOk()) {
                        chatSpamTask_ = std::move(task);
                        chatSpamBotId_ = bot.id();
                        chatSpamStatus_ = "Queued";
                        chatSpamStatusKind_ = StatusKind::Success;
                    } else {
                        chatSpamStatus_ = queued.error().toString();
                        chatSpamStatusKind_ = StatusKind::Error;
                    }
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::BeginDisabled(!haveTask);
            if (actionButton(icon::Stop, "Stop", haveTask,
                             "Stop the spammer only; a farm running beside it keeps running.")) {
                // Cancel this task only. `cancelAll()` would also stop whatever
                // the user is farming beside it.
                chatSpamTask_->requestStop();
                chatSpamTask_.reset();
                chatSpamStatus_ = "Stopping";
                chatSpamStatusKind_ = StatusKind::Idle;
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (active) {
                coloredText("running", StatusKind::Running);
            } else if (haveTask) {
                mutedText("queued");
            } else {
                mutedText("stopped");
            }
        }
        endToolbarRow();
        if (!chatSpamStatus_.empty()) {
            coloredText(chatSpamStatus_, chatSpamStatusKind_);
        }
        if (haveTask) {
            propertyRow("sent", std::to_string(chatSpamTask_->sentCount()));
        }
    }
    endCard();
}

void BotDetailPanel::drawPlantHarvest(zephyr::bot::Bot& bot, PanelContext& context) {
    if (beginCard("plant_harvest", "")) {
        auto config = bot.configSnapshot();
        auto& plan = config.plantHarvest;
        auto& automation = *bot.automation();
        const bool running = automation.hasTaskNamed(zephyr::bot::PlantHarvestTask::kName);
        ImGui::BeginDisabled(running);
        mutedText("Use WORLD or WORLD|DOORID. Storage supplies seeds. Deposit receives harvested items.", true);
        const auto worldField = [](const char* label, std::string& value) {
            ImGui::TextUnformatted(label);
            return textField(label, value, "WORLD|DOORID", 0, ImGui::GetContentRegionAvail().x);
        };
        bool edited = worldField("Farm world", plan.farm);
        edited |= worldField("Storage world", plan.storage);
        edited |= worldField("Deposit world", plan.deposit);
        int seed = plan.seed;
        if (ImGui::InputInt("Seed ID", &seed)) {
            plan.seed = static_cast<uint16_t>(std::clamp(seed, 0, 65535));
            edited = true;
        }
        ImGui::EndDisabled();
        const auto* items = bot.items();
        const auto* seedItem = items != nullptr ? items->find(plan.seed) : nullptr;
        if (seedItem != nullptr && seedItem->isSeedItem() && plan.seed > 1) {
            propertyRow("Deposit item", items->nameOf(static_cast<uint16_t>(plan.seed - 1)));
        }
        if (edited) {
            bot.updateConfig(config);
            if (context.app != nullptr && context.app->bots != nullptr) {
                const auto saved = context.app->bots->save();
                if (!saved.isOk()) bot.log(core::LogLevel::Warn, "Plant & Harvest: %s", saved.error().toString().c_str());
            }
        }

        if (running) {
            if (ImGui::Button("Stop##plant_harvest")) {
                static_cast<void>(automation.cancelTaskNamed(zephyr::bot::PlantHarvestTask::kName));
            }
        } else {
            zephyr::bot::PlantHarvestTask task(plan);
            const auto valid = task.validate(bot);
            const bool online = zephyr::bot::isOnline(bot.state());
            ImGui::BeginDisabled(!online || !automation.idle() || !valid.isOk());
            if (ImGui::Button("Start##plant_harvest")) {
                const auto queued = automation.enqueue(std::make_shared<zephyr::bot::PlantHarvestTask>(plan), 1);
                if (!queued.isOk()) bot.log(core::LogLevel::Warn, "Plant & Harvest: %s", queued.error().toString().c_str());
            }
            ImGui::EndDisabled();
            if (!valid.isOk()) mutedText(std::string(valid.error().message()), true);
            else if (!online) mutedText("Connect the bot to start.");
            else if (!automation.idle()) mutedText("Stop the active task before starting.");
        }
    }
    endCard();
}

void BotDetailPanel::drawAutoPlant(zephyr::bot::Bot& bot) {
    // Seeds only, and only seeds the bot is actually carrying. Auto-plant puts a
    // seed in the ground and the engine refuses anything else, so a picker that
    // offered blocks would be a button that cannot work -- and the tab used to
    // hardcode item 16 (Grass, a foreground block) with no picker at all.
    //
    // The whole thing is one card, not a section header followed by a loose
    // table: the other three sub-tabs are cards, and a control that floats on
    // the page background reads as belonging to the one above it.
    if (beginCard("autoplant", "")) {
        const zephyr::game::ItemDatabase* catalogue = bot.items();
        std::vector<zephyr::game::Inventory::Entry> seeds;
        if (catalogue != nullptr) {
            for (const zephyr::game::Inventory::Entry& entry : bot.inventory().entries()) {
                const zephyr::game::ItemDefinition* definition = catalogue->find(entry.id);
                if (definition != nullptr && definition->isSeedItem()) {
                    seeds.push_back(entry);
                }
            }
        }

        if (catalogue == nullptr) {
            emptyState("Item catalogue unavailable");
        } else if (seeds.empty()) {
            emptyState("No seeds in the bag");
        } else {
            DataTable table("##plant_seeds",
                            {{"Seed", 0.0f, true, true, false, false},
                             {"Count", 70.0f, false, true, false, true}},
                            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_SizingFixedFit);
            if (table.begin()) {
                for (const zephyr::game::Inventory::Entry& entry : seeds) {
                    ImGui::PushID(static_cast<int>(entry.id));
                    if (table.nextRow()) {
                        const float nameWidth = table.nextColumn(0);
                        const std::string name = catalogue->nameOf(entry.id);
                        const std::string shown = ellipsize(
                            name.empty() ? ("unknown seed #" + std::to_string(entry.id)) : name,
                            nameWidth);
                        if (ImGui::Selectable(shown.c_str(), entry.id == plantSeedId_,
                                              ImGuiSelectableFlags_None, ImVec2(nameWidth, 0.0f))) {
                            plantSeedId_ = entry.id;
                        }
                        if (ImGui::IsItemHovered() && !name.empty()) {
                            setTooltip(name);
                        }
                        table.numberCell(1, std::to_string(entry.count));
                    }
                    ImGui::PopID();
                }
            }
            table.end();

            // The bag is live and the selection is an id: a seed that was dropped
            // or planted away since it was clicked is no longer plantable, so say
            // so rather than queue a task that ends on its first tick.
            const auto chosen = std::find_if(
                seeds.begin(), seeds.end(),
                [&](const zephyr::game::Inventory::Entry& e) { return e.id == plantSeedId_; });
            if (chosen == seeds.end()) {
                mutedText("Select a seed");
            } else {
                if (beginToolbarRow("plant_actions")) {
                    if (actionButton(
                            icon::Run, "Plant", true,
                            "Harvest what is ready and put this seed back on every empty tile")) {
                        const core::Status status = bot.automation()->enqueue(
                            std::make_shared<zephyr::bot::ReplantTask>(chosen->id, 1, 110));
                        if (status.isOk()) {
                            plantStatus_ = "Planting " + catalogue->nameOf(chosen->id);
                            plantStatusKind_ = StatusKind::Success;
                        } else {
                            plantStatus_ = status.error().toString();
                            plantStatusKind_ = StatusKind::Warning;
                        }
                    }
                }
                endToolbarRow();
                if (!plantStatus_.empty()) {
                    coloredText(plantStatus_, plantStatusKind_);
                }
                // The task uses radius 1: a 3x3 square around the bot.
            }
        }
    }
    endCard();
}

void BotDetailPanel::drawAutoFishing(zephyr::bot::Bot& bot, PanelContext& context) {
    // The bait is any item in the bag, not a whitelist: the client sends the
    // clicked item as the tile action's `value` and the server decides what is a
    // bait, so an id list here could only refuse a real bait the catalogue does
    // not label as one (gtools auto_fish reads the id out of the client's own
    // click for exactly this reason). The tile is the user's, because only they
    // know where the water is.
    const zephyr::game::ItemDatabase* catalogue = bot.items();
    zephyr::bot::BotConfig::AutoFishSettings settings = bot.config().autoFish;
    bool changed = false;

    if (beginCard("autofish", "")) {

        const std::vector<zephyr::game::Inventory::Entry> bait = bot.inventory().entries();
        if (bait.empty()) {
            emptyState("No items in the bag");
        } else {
            DataTable table("##fish_bait",
                            {{"Bait", 0.0f, true, true, false, false},
                             {"Count", 70.0f, false, true, false, true}},
                            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY);
            if (table.begin(ImVec2(0.0f, 150.0f))) {
                for (const zephyr::game::Inventory::Entry& entry : bait) {
                    ImGui::PushID(static_cast<int>(entry.id));
                    if (table.nextRow()) {
                        const float nameWidth = table.nextColumn(0);
                        const std::string name =
                            catalogue != nullptr ? catalogue->nameOf(entry.id) : std::string();
                        const std::string shown = ellipsize(
                            name.empty() ? ("unknown item #" + std::to_string(entry.id)) : name,
                            nameWidth);
                        if (ImGui::Selectable(shown.c_str(), entry.id == settings.baitItem,
                                              ImGuiSelectableFlags_None, ImVec2(nameWidth, 0.0f))) {
                            settings.baitItem = entry.id;
                            changed = true;
                        }
                        if (ImGui::IsItemHovered() && !name.empty()) {
                            setTooltip(name);
                        }
                        table.numberCell(1, std::to_string(entry.count));
                    }
                    ImGui::PopID();
                }
            }
            table.end();
        }

        int tileX = static_cast<int>(settings.tileX);
        int tileY = static_cast<int>(settings.tileY);
        // Same label-column shape as the pacing sliders, so the two cards read
        // as one panel rather than two people's work.
        const Palette paletteNow = palette();
        const ImVec4 dim(paletteNow.textDim.x, paletteNow.textDim.y, paletteNow.textDim.z,
                         1.0f);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, dim);
        ImGui::TextUnformatted("Water tile");
        ImGui::PopStyleColor();
        ImGui::SameLine(ImGui::CalcTextSize("Water tile").x + ImGui::GetStyle().ItemSpacing.x);
        ImGui::SetNextItemWidth(96.0f);
        if (ImGui::InputInt("##fish_x", &tileX)) {
            settings.tileX = tileX < 0 ? -1 : tileX;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("X");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(96.0f);
        if (ImGui::InputInt("##fish_y", &tileY)) {
            settings.tileY = tileY < 0 ? -1 : tileY;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("Y");
        if (ImGui::IsItemHovered()) {
            setTooltip("The tile to throw at. -1 means not chosen, and nothing runs until both are.");
        }

        if (changed) {
            bot.setAutoFishSettings(settings);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }

        const bool running =
            bot.automation() != nullptr && bot.automation()->hasTaskNamed("auto-fish");
        ImGui::BeginDisabled(!settings.configured());
        if (beginToolbarRow("fish_actions")) {
            if (actionButton(running ? icon::Stop : icon::Run, running ? "Stop" : "Start", true,
                             running ? "Stop the fishing task."
                                     : "Cast at the chosen water tile until stopped.")) {
                if (running) {
                    const core::Status stopped = bot.automation()->cancelTaskNamed("auto-fish");
                    fishStatus_ = stopped.isOk() ? "Stopped" : stopped.error().toString();
                    fishStatusKind_ = stopped.isOk() ? StatusKind::Idle : StatusKind::Error;
                } else {
                    const auto built = zephyr::bot::PresetLibrary::build("auto-fish", bot);
                    if (built.hasError()) {
                        fishStatus_ = built.error().toString();
                        fishStatusKind_ = StatusKind::Warning;
                    } else {
                        core::Status queued = core::Status::ok();
                        for (const zephyr::bot::TaskPtr& task : built.value()) {
                            queued = bot.automation()->enqueue(task);
                            if (!queued.isOk()) {
                                break;
                            }
                        }
                        fishStatus_ = queued.isOk() ? "fishing" : queued.error().toString();
                        fishStatusKind_ = queued.isOk() ? StatusKind::Success : StatusKind::Warning;
                    }
                }
            }
            if (!settings.configured()) {
                ImGui::SameLine();
                mutedText("Select bait and water tile");
            }
        }
        endToolbarRow();
        ImGui::EndDisabled();
        if (!fishStatus_.empty()) {
            coloredText(fishStatus_, fishStatusKind_);
        }
    }
    endCard();
}

void BotDetailPanel::drawReachGrids(zephyr::bot::Bot& bot, PanelContext& context,
                                    float cardWidth) {
    // Select tile offsets around the bot for placement and punching. The grid is
    // 5x5, so the bot can be told to farm two tiles away in any direction --
    // the reach the game's own build range allows.
    constexpr int kGrid = zephyr::bot::BotConfig::kPlaceBreakGrid;
    // The cell follows the spacing scale, so the grid grows with DPI instead of
    // staying a 28px cluster in a 150%-scaled card.
    const float kCell = std::max(26.0f, space(5));

    const uint32_t mask = bot.placeBreakMask();
    std::vector<GridCell> cells;
    cells.reserve(static_cast<size_t>(kGrid) * static_cast<size_t>(kGrid));
    for (int row = 0; row < kGrid; ++row) {
        for (int column = 0; column < kGrid; ++column) {
            GridCell cell;
            // value is the cell's flat index, and reachGrid() writes it back on
            // click; the click handler below toggles that cell's bit.
            cell.value = row * kGrid + column;
            // The middle is the bot's own tile; it is the anchor the other
            // twenty-four are read from, and nothing can be built there.
            // Disabled rather than selectable-and-refused, so a lay user cannot
            // pick a tile that silently does nothing.
            cell.anchor = row == kGrid / 2 && column == kGrid / 2;
            cell.enabled = !cell.anchor;
            cell.lit = !cell.anchor && (mask & (1u << cell.value)) != 0;
            cell.tooltip = "Tap to build here";
            cells.push_back(std::move(cell));
        }
    }

    if (beginCard("reach", "", cardWidth)) {
        // Two numbered steps, because the whole feature is "where" and "what";
        // everything else on this card is feedback for those two answers.
        mutedText("Tiles", true);
        // The grid is centred in the card: a 5x5 block that starts at the left
        // edge of a wide card reads as if it belonged to something else.
        const float gap = std::max(1.0f, ImGui::GetStyle().ItemSpacing.x * 0.25f);
        const float gridWidth = kCell * kGrid + gap * (kGrid - 1);
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - gridWidth) * 0.5f);
        int clicked = -1;
        if (reachGrid("place_break_pos", cells, kGrid, clicked, kCell)) {
            bot.togglePlaceBreakCell(clicked % kGrid, clicked / kGrid);
        }
        uint32_t shown = bot.placeBreakMask();
        if ((shown & zephyr::bot::BotConfig::kPlaceBreakCentreBit) != 0) {
            // Older cards let the centre be picked; the bot's own tile can never
            // take a block, so drop the bit instead of failing on it every pass.
            shown &= ~zephyr::bot::BotConfig::kPlaceBreakCentreBit;
            bot.setPlaceBreakMask(shown);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }
        // The count belongs to the grid, so it sits under the grid: at the far
        // right of a wide card it read as a caption for the whole card.
        int count = 0;
        for (int i = 0; i < kGrid * kGrid; ++i) {
            if (cells[static_cast<size_t>(i)].anchor) {
                continue; // the bot's own tile is never part of the selection
            }
            count += (shown & (1u << i)) != 0 ? 1 : 0;
        }
        const std::string countText =
            count == 0 ? "no tiles picked"
                       : countLabel(static_cast<uint64_t>(count), "tile picked", "tiles picked");
        const float textWidth = ImGui::CalcTextSize(countText.c_str()).x;
        ImGui::SetCursorPosX((ImGui::GetContentRegionAvail().x - textWidth) * 0.5f);
        mutedText(countText);

        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        mutedText("Block", true);
        const game::ItemDatabase* catalogue = bot.items();
        if (pnbItemBotId_ != bot.id()) {
            // Seeded once per bot, like the chat spammer: reseeding every frame
            // would overwrite the selection while the user changes it.
            pnbItemBotId_ = bot.id();
            const uint16_t saved = bot.placeBreakItem();
            pnbItemText_ = saved == 0 ? std::string() : std::to_string(saved);
        }
        // Parse the stored id once; the combo, the status line and Start all
        // read the same answer.
        uint32_t typedValue = 0;
        bool numeric = !pnbItemText_.empty();
        for (const char c : pnbItemText_) {
            if (c < '0' || c > '9' || typedValue > 65535) {
                numeric = false;
                break;
            }
            typedValue = typedValue * 10 + static_cast<uint32_t>(c - '0');
        }
        const uint16_t typedId = numeric && typedValue <= 0xFFFF
                                     ? static_cast<uint16_t>(typedValue)
                                     : uint16_t{0};
        const game::ItemDefinition* typedDefinition =
            (catalogue != nullptr && typedId != 0) ? catalogue->find(typedId) : nullptr;
        const bool isBlock = typedDefinition != nullptr &&
                             typedDefinition->actionType == game::itemType::kForegroundBlock;
        const uint32_t bagCount = typedId != 0 ? bot.inventory().countOf(typedId) : 0;
        const std::string typedName =
            typedDefinition != nullptr && !typedDefinition->name.empty()
                ? typedDefinition->name
                : "item #" + std::to_string(typedId);

        // The blocks the bot actually carries: the only ones it can place, so
        // the list itself enforces a rule a new user cannot know.
        std::vector<zephyr::game::Inventory::Entry> blocks;
        if (catalogue != nullptr) {
            for (const zephyr::game::Inventory::Entry& entry : bot.inventory().entries()) {
                const game::ItemDefinition* definition = catalogue->find(entry.id);
                if (definition != nullptr &&
                    definition->actionType == game::itemType::kForegroundBlock) {
                    blocks.push_back(entry);
                }
            }
        }
        const auto blockLabel = [&](const zephyr::game::Inventory::Entry& entry) {
            const std::string name = catalogue->nameOf(entry.id);
            return (name.empty() ? "item #" + std::to_string(entry.id) : name) + " (#" +
                   std::to_string(entry.id) + ")  x" + std::to_string(entry.count);
        };

        std::string chosenLabel = "Choose a block";
        for (const zephyr::game::Inventory::Entry& entry : blocks) {
            if (entry.id == typedId) {
                chosenLabel = blockLabel(entry);
            }
        }
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        const bool listOpen = ImGui::BeginCombo("##pnb_block", chosenLabel.c_str());
        if (listOpen) {
            for (const zephyr::game::Inventory::Entry& entry : blocks) {
                ImGui::PushID(static_cast<int>(entry.id));
                if (ImGui::Selectable(blockLabel(entry).c_str(), entry.id == typedId)) {
                    pnbItemText_ = std::to_string(entry.id);
                    bot.setPlaceBreakItem(entry.id);
                    if (context.app != nullptr && context.app->bots != nullptr) {
                        static_cast<void>(context.app->bots->save());
                    }
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        setTooltip("Only blocks the bot is carrying can be placed");
        if (blocks.empty()) {
            coloredText("The bag has no blocks right now. Pick some up first.",
                        StatusKind::Warning, true);
        } else if (typedId == 0) {
            mutedText("Pick one of the blocks above.");
        } else if (!isBlock) {
            coloredText(typedName + " (#" + std::to_string(typedId) +
                            ") is not a block the bot can place",
                        StatusKind::Warning, true);
        } else if (bagCount == 0) {
            coloredText(typedName + " is not in the bag any more", StatusKind::Warning, true);
        } else {
            coloredText("Will place " + typedName + " (#" + std::to_string(typedId) + ") - " +
                            std::to_string(bagCount) + " in the bag",
                        StatusKind::Success, true);
        }

        // The typed id is still there, folded away. A script user or someone
        // copying an id from the Database page keeps the old control without it
        // being the first thing a new user has to understand.
        if (ImGui::TreeNode("Advanced: use an item ID")) {
            static_cast<void>(textField("pnb_item_id", pnbItemText_, "Item id, e.g. 2",
                                        ImGuiInputTextFlags_CharsDecimal, 130.0f));
            const bool itemEdited = ImGui::IsItemDeactivatedAfterEdit();
            setTooltip("The foreground block ID to place. It has to be in the bot's bag.");
            if (itemEdited) {
                bot.setPlaceBreakItem(typedId);
                if (context.app != nullptr && context.app->bots != nullptr) {
                    static_cast<void>(context.app->bots->save());
                }
            }
            if (typedId != 0 && !numeric) {
                mutedText("That is not an item ID");
            } else if (typedId != 0 && typedDefinition == nullptr) {
                mutedText("items.dat does not know item " + std::to_string(typedId));
            }
            ImGui::TreePop();
        }

        // Keep the runtime value in sync during the drag and save on release.
        // The shared Tile pacer still applies to every action.
        {
            bool ended = false;
            const auto [savedPunch, savedPlace] = bot.placeBreakDelays();
            int punchMs = static_cast<int>(savedPunch);
            int placeMs = static_cast<int>(savedPlace);
            bool changed = delaySlider("pnb_punch_delay", "Break delay", punchMs, 10, 60000, 0.0f, &ended);
            bool committed = ended;
            setTooltip("Minimum wait after a punch. Main → Action pacing → Tile also applies.");
            changed |= delaySlider("pnb_place_delay", "Place delay", placeMs, 10, 60000, 0.0f, &ended);
            committed |= ended;
            setTooltip("Minimum wait after placing a block. Main → Action pacing → Tile also applies.");
            if (changed) {
                bot.setPlaceBreakDelays(static_cast<uint32_t>(punchMs), static_cast<uint32_t>(placeMs));
            }
            if (committed && context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }

        // Start/Stop. The task itself re-validates everything (the id, the bag,
        // a mask, a world); this only decides what the card can offer. The bag
        // check belongs here too: the typed id can outlive the blocks (they
        // were placed, dropped or traded), and a Start that cannot place
        // anything should say so instead of queueing a task that completes.
        const bool running =
            bot.automation() != nullptr && bot.automation()->hasTaskNamed("place-break");
        const bool configured = isBlock && bagCount > 0 && count > 0;
        if (beginToolbarRow("pnb_actions")) {
            ImGui::BeginDisabled(!running && !configured);
            if (actionButton(running ? icon::Stop : icon::Run, running ? "Stop" : "Start", true,
                             running ? "Stop the place-and-break loop."
                                     : "Place the typed block on the selected tiles and punch "
                                       "it back, until the bag has none left.")) {
                pnbWasRunning_ = false;
                if (running) {
                    const core::Status stopped = bot.automation()->cancelTaskNamed("place-break");
                    pnbStatus_ = stopped.isOk() ? "Stopped" : stopped.error().toString();
                    pnbStatusKind_ = stopped.isOk() ? StatusKind::Idle : StatusKind::Error;
                } else if (!bot.hasWorld()) {
                    pnbStatus_ = "The bot needs to be in a world";
                    pnbStatusKind_ = StatusKind::Warning;
                } else {
                    // One task at a time: the last press wins. Starting the
                    // place-and-break stops a running farm instead of queueing
                    // this task behind it forever (the queue runs the front
                    // task, and a farm never finishes on its own).
                    if (bot.automation()->hasTaskNamed("auto-farm")) {
                        static_cast<void>(bot.automation()->cancelTaskNamed("auto-farm"));
                    }
                    if (bot.automation()->hasTaskNamed("auto-collect")) {
                        static_cast<void>(bot.automation()->cancelTaskNamed("auto-collect"));
                        collectStatus_ = "Stopped: Farm took over";
                        collectStatusKind_ = StatusKind::Idle;
                    }
                    // Commit the typed id before building the task. It is
                    // normally written when the field loses focus, but a Start
                    // pressed in the same gesture must not run the *previous*
                    // id from bots.json.
                    bot.setPlaceBreakItem(typedId);
                    if (context.app != nullptr && context.app->bots != nullptr) {
                        static_cast<void>(context.app->bots->save());
                    }
                    const auto built = zephyr::bot::PresetLibrary::build("place-break", bot);
                    if (!bot.automation()->idle()) {
                        pnbStatus_ = "Stop the current automation before starting Farm";
                        pnbStatusKind_ = StatusKind::Warning;
                    } else if (built.hasError()) {
                        pnbStatus_ = built.error().toString();
                        pnbStatusKind_ = StatusKind::Warning;
                    } else {
                        bot.stopWalk();
                        const core::Status queued =
                            bot.automation()->enqueue(built.value().front());
                        pnbStatus_ = queued.isOk() ? "starting" : queued.error().toString();
                        pnbStatusKind_ =
                            queued.isOk() ? StatusKind::Success : StatusKind::Error;
                        if (queued.isOk()) {
                            pnbStartPending_ = true;
                            pnbStartAt_ = ImGui::GetTime();
                            pnbStartsAtPress_ = bot.automation()->stats().started;
                        }
                    }
                }
            }
            ImGui::EndDisabled();
            if (!running && !configured) {
                ImGui::SameLine();
                if (count == 0) {
                    mutedText("Pick at least one tile");
                } else if (blocks.empty()) {
                    mutedText("The bag has no blocks");
                } else if (!isBlock) {
                    mutedText("Pick a block first");
                } else if (bagCount == 0) {
                    mutedText("The bag has none of that block");
                }
            }
            if (running) {
                ImGui::SameLine();
                mutedText(std::to_string(bagCount) + " left in the bag");
            }
        }
        endToolbarRow();
        // A queued task the manager refused (no world, the bag changed, a local
        // refusal in start()) disappears without ever showing as running; say
        // so instead of leaving "starting" on the card.
        if (pnbStartPending_) {
            if (bot.automation()->stats().started > pnbStartsAtPress_) {
                pnbStartPending_ = false;
            } else if (ImGui::GetTime() - pnbStartAt_ >= 1.0) {
                pnbStartPending_ = false;
                if (!running) {
                    const auto history = bot.automation()->history();
                    pnbStatus_ = !history.empty() && history.back().starts_with("could not start place-break:")
                                     ? history.back()
                                     : "The loop did not start; check the bot's System log";
                    pnbStatusKind_ = StatusKind::Warning;
                }
            }
        }
        // The loop ended on its own (bag spent, or no tile would take a
        // placement) without the user pressing anything: say why rather than
        // leaving "started" on the card forever. Checked before the stored
        // status so a self-completion cannot print both lines at once.
        if (!running && pnbWasRunning_) {
            if (isBlock && typedId != 0 && bagCount == 0 && count > 0) {
                // The requested end state: the loop spent every block it was
                // given, which is the one completion worth naming.
                coloredText("The loop finished: the bag has no block #" +
                                std::to_string(typedId) + " left",
                            StatusKind::Success);
            } else {
                coloredText("The loop finished", StatusKind::Idle);
            }
            pnbStatus_.clear();
            pnbStatusKind_ = StatusKind::Neutral;
        } else if (!running && !pnbStatus_.empty()) {
            coloredText(pnbStatus_, pnbStatusKind_);
        }
        pnbWasRunning_ = running;
    }
    endCard();
}

void BotDetailPanel::drawLogs(zephyr::bot::Bot& bot, PanelContext& context) {
    const bool packetView = tab_ == kTrafficTabIndex;
    if (tab_ == kLogsTabIndex) {
        static const char* kLogLabels[] = {"All", "World", "Private", "System"};
        const int pickedLogTab = drawTabRow("##botdetail_logtabs", nullptr, kLogLabels, 4, logTab_, 34.0f);
        if (pickedLogTab >= 0) logTab_ = pickedLogTab;
    } else if (packetView) {
        bool capture = packetCaptureBotId_ == bot.id();
        if (ImGui::Checkbox("Capture packets", &capture)) {
            packetCaptureBotId_ = capture ? bot.id() : 0;
        }
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    const int view = packetView ? kTrafficTabIndex : tab_ == kConsoleTabIndex ? 1 : logTab_;
    const bool worldView = view == 1 || view == 2;
    // Read the revision before copying. A write during the copy can cause one
    // extra refresh next frame, but it can never hide a newly appended record.
    const uint64_t revision = bot.logRevision(packetView);
    if (cachedLogBotId_ != bot.id() || cachedLogTab_ != view ||
        cachedLogRevision_ != revision) {
        cachedLogBotId_ = bot.id();
        cachedLogTab_ = view;
        cachedLogRevision_ = revision;
        auto& records = cachedLogRecords_;
        records.clear();
        if (packetView) {
            records = bot.packetRecords();
        } else {
            if (view == 0 || worldView) {
                records = bot.gameLogRecords();
            }
            if (view == 0 || !worldView) {
                std::vector<zephyr::bot::BotLogRecord> system = bot.logRecords();
                records.insert(records.end(), system.begin(), system.end());
                if (view == 0) {
                    // Each ring is already in time order, so a stable sort keeps lines
                    // that share a timestamp in the order they actually happened.
                    std::stable_sort(records.begin(), records.end(),
                                     [](const zephyr::bot::BotLogRecord& a,
                                        const zephyr::bot::BotLogRecord& b) { return a.time < b.time; });
                }
            }
        }
    }
    const auto& records = cachedLogRecords_;

    // Which frames the wire view keeps. Its own row above the console rather than
    // in the toolbar, because these filter what is captured rather than what is
    // shown, and a reader who has not opened this view yet is the one who needs
    // to see them.
    if (packetView) {
        zephyr::bot::BotConfig config = bot.config();
        bool gatesChanged = false;
        gatesChanged |= ImGui::Checkbox("Variant List", &config.packetLog.variantList);
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Generic Text", &config.packetLog.genericText);
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Game Message", &config.packetLog.gameMessage);
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Update", &config.packetLog.updatePacket);
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Track", &config.packetLog.trackPacket);
        if (gatesChanged) {
            // One door for the config write, and a narrow one: a filter change must
            // not reconfigure a running session the way updateConfig does.
            bot.setPacketLog(config.packetLog);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }
    }

    if (beginToolbarRow("bot_logs_toolbar")) {
        if (ImGui::Button("Clear", ImVec2(70.0f, 0.0f))) {
            bot.clearLog();
            cachedLogRecords_.clear();
            cachedLogTab_ = -1;
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy", ImVec2(66.0f, 0.0f))) {
            // Copies exactly what the view shows: same severity and text filter,
            // so "the lines you can see" means one thing for the eye and the
            // clipboard. The full text is also in the global Console, which has
            // its own Copy and Export.
            std::string text;
            for (const zephyr::bot::BotLogRecord& record : records) {
                if (!packetView && logSeverity_ > 0 && static_cast<int>(record.level) != logSeverity_ - 1) {
                    continue;
                }
                // Matched against the text as drawn: the colour codes are not on
                // screen, so a phrase the user can read must find its line even
                // when a code sits inside it.
                if (!logFilter_.empty() &&
                    game::colorStripped(record.message).find(logFilter_) == std::string::npos) {
                    continue;
                }
                text += formatLogClock(record.time);
                text += ' ';
                text += '[';
                text += core::toString(record.level);
                text += "] ";
                // The view draws `` `x `` as a colour, so the clipboard gets the
                // words without the markup: "copies exactly what the view shows"
                // is the contract this button states.
                text += game::colorStripped(record.message);
                text += '\n';
            }
            ImGui::SetClipboardText(text.c_str());
        }
        setTooltip("Copy the filtered lines to the clipboard");
        ImGui::SameLine();
        static_cast<void>(toggleSwitch("bot_logs_autoscroll", "Auto scroll",
                                       logAutoScroll_,
                                       toggleSwitchWidth("Auto scroll")));
        setTooltip("Follow new lines. Scrolling up turns it off so the view does not jump "
                   "while you read.");
        ImGui::SameLine();
        searchInput("bot_logs_filter", logFilter_, "Search messages");
        // No severity combo on the wire view: every packet line is written at one
        // level, so the combo could only ever hide all of them or none.
        if (!packetView) {
            ImGui::SameLine();
            const char* kSeverities[] = {"All", "Trace", "Debug", "Info", "Warn", "Error", "Fatal"};
            ImGui::SetNextItemWidth(90.0f);
            ImGui::Combo("##bot_severity", &logSeverity_, kSeverities, 7);
        }
    }
    endToolbarRow();

    // The count is the *visible* count. It used to be the raw ring size, so a
    // filter that matched nothing still read "120 line(s)" next to an empty
    // console, which is the kind of number that makes a user distrust the view.
    size_t shown = 0;
    for (const zephyr::bot::BotLogRecord& record : records) {
        if (!packetView && logSeverity_ > 0 && static_cast<int>(record.level) != logSeverity_ - 1) {
            continue;
        }
        if (!logFilter_.empty() &&
            game::colorStripped(record.message).find(logFilter_) == std::string::npos) {
            continue;
        }
        ++shown;
    }
    const char* singular = packetView ? "frame captured"
                            : worldView ? "game message for this bot"
                            : view == 0 ? "line for this bot"
                                           : "record for this bot";
    const char* plural = packetView ? "frames captured"
                          : worldView ? "game messages for this bot"
                          : view == 0 ? "lines for this bot"
                                         : "records for this bot";
    mutedText(shown == records.size()
                  ? countLabel(shown, singular, plural)
                  : std::to_string(shown) + " of " + countLabel(records.size(), singular, plural));
    ImGui::Separator();

    const Palette p = palette();
    ImGui::PushStyleColor(ImGuiCol_ChildBg,
                          ImVec4(p.editorBg.x, p.editorBg.y, p.editorBg.z, 1.0f));
    if (ImGui::BeginChild("##botlog", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders)) {
        pushMono();
        const ImVec4 timeColor(p.editorGutter.x, p.editorGutter.y, p.editorGutter.z, 1.0f);
        for (const zephyr::bot::BotLogRecord& record : records) {
            if (!packetView && logSeverity_ > 0 && static_cast<int>(record.level) != logSeverity_ - 1) {
                continue;
            }
            // Matched against the text as drawn, for the same reason as the
            // Copy button above: the codes are not on screen.
            if (!logFilter_.empty() &&
                game::colorStripped(record.message).find(logFilter_) == std::string::npos) {
                continue;
            }

            StatusKind kind = StatusKind::Neutral;
            switch (record.level) {
            case core::LogLevel::Trace:
            case core::LogLevel::Debug:
                kind = StatusKind::Idle;
                break;
            case core::LogLevel::Info:
                kind = StatusKind::Neutral;
                break;
            case core::LogLevel::Warn:
                kind = StatusKind::Warning;
                break;
            case core::LogLevel::Error:
            case core::LogLevel::Fatal:
                kind = StatusKind::Error;
                break;
            default:
                break;
            }
            // Every wire line is written at one level, so the level says nothing
            // here. What a reader needs is which way the frame went, and the
            // marker at the front is the one place that fact lives.
            if (packetView && !record.message.empty()) {
                kind = record.message[0] == '>' ? StatusKind::Running : StatusKind::Neutral;
            }

            const std::string clock = formatLogClock(record.time);
            const std::string prefix = packetView
                                           ? std::string("[wire]")
                                           : std::string("[") + core::toString(record.level) + "]";
            ImGui::PushID(&record);
            ImGui::TextColored(timeColor, "%s", clock.c_str());
            ImGui::SameLine(72.0f);
            ImGui::TextColored(timeColor, "%s", prefix.c_str());
            ImGui::SameLine(140.0f);
            // The game's own colour codes in the game's own palette: a chat or
            // console line arrives as `` `4``-style markup, and drawing that as
            // text is how a banned notice ends up spelled with a backtick in it.
            growtopiaText(record.message, ImGui::GetColorU32(statusColor(kind)));
            ImGui::PopID();
        }
        popFont();
        if (logAutoScroll_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 40.0f) {
            ImGui::SetScrollHereY(1.0f);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (!packetView) drawSay("logs_say", bot);
}

void BotDetailPanel::drawSay(const char* id, zephyr::bot::Bot& bot) {
    ImGui::PushID(id);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float sendWidth = ImGui::CalcTextSize("Send").x + style.FramePadding.x * 2.0f;
    const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x - sendWidth - style.ItemSpacing.x);
    const bool enter = textField("message", sayText_, "Say...", ImGuiInputTextFlags_EnterReturnsTrue, width);
    ImGui::SameLine();
    const bool click = ImGui::Button("Send");
    if ((enter || click) && !sayText_.empty()) {
        const auto sent = bot.say(sayText_);
        sayStatus_ = sent.isOk() ? std::string{} : sent.error().message();
        if (sent.isOk()) sayText_.clear();
    }
    if (!sayStatus_.empty()) coloredText(sayStatus_, StatusKind::Warning);
    ImGui::PopID();
}

} // namespace zephyr::ui
