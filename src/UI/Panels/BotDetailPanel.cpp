#include "UI/Panels/BotDetailPanel.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Components/WorldCanvas.hpp"
#include "UI/Panels/BotStatusText.hpp"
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
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#include <imgui.h>

#include "Bot/Automation/AutomationManager.hpp"
#include "Bot/Automation/Presets.hpp"
#include "Bot/BotActions.hpp"
#include "Bot/BotProxyStatus.hpp"
#include "Bot/FleetState.hpp"
#include "Bot/BotManager.hpp"
#include "Bot/BotState.hpp"
#include "Bot/Farming/FarmingEngine.hpp"
#include "Bot/Pathfinding/Pathfinder.hpp"
#include "Core/Application.hpp"
#include "Core/Logger.hpp"
#include "Game/Text/ColorCodes.hpp"
#include "Game/World/WeatherType.hpp"

namespace zephyr::ui {

namespace {

constexpr const char* kSubsystem = "ui.botdetail";

/// HH:MM:SS for a log line. Local time, because a user reading a log is
/// comparing it against their own clock, not the server's.
[[clang::annotate("obf: strenc")]]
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
    tab_ = 6;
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
                                  ImVec4(p.surfaceRaised[0], p.surfaceRaised[1], p.surfaceRaised[2], 0.55f)),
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
                const float* pingColour = ping <= 120 ? p.textMuted
                                          : ping <= 250 ? p.warning : p.error;
                ImGui::TextColored(ImVec4(pingColour[0], pingColour[1], pingColour[2], 1.0f),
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
                               "Players", "Automation", "Logs"};
    constexpr int kLogsTabIndex = 6;
    const int clickedTab = drawTabRow("##botdetailtabs", nullptr, tabLabels, 7, tab_,
                                      ImGui::GetFrameHeight());
    if (clickedTab >= 0) tab_ = clickedTab;

    // Keep wire capture alive while its view is up, and only then. It is a
    // formatted line per frame, so the lease is re-armed here every frame and
    // lapses by itself the moment this page, this tab or this bot stops drawing.
    // Nothing has to remember to turn it off.
    if (tab_ == kLogsTabIndex) {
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
            case 6: drawLogs(*bot, context); break;
        }
    }
    ImGui::EndChild();

    if (!embedded) endPanelPage();
}

void BotDetailPanel::drawWorld(zephyr::bot::Bot& bot, PanelContext& context) {
    if (!bot.hasWorld()) {
        emptyState("Not in a world");
        return;
    }
    if (context.atlas == nullptr) {
        emptyState("Sprite cache unavailable");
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
                                      ImVec4(palette().accent[0], palette().accent[1],
                                             palette().accent[2], 0.9f));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                                      ImVec4(palette().accent[0], palette().accent[1],
                                             palette().accent[2], 0.9f));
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
    canvas.draw(bot, context.worldCanvas, *context.atlas);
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

    // Two cards per row from here down, one card per cell. A card width of 0
    // means "fill", so on a window too narrow for two usable cards the grid
    // stacks instead of squeezing them.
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

        textField("overview_world_name", warpWorld_, "World name", 0, -1.0f);
        setTooltip("The world Join world enters");
        ImGui::BeginDisabled(!online || warpWorld_.empty() || bots == nullptr);
        if (ImGui::Button("Join world", ImVec2(-1.0f, 0.0f)) && bots != nullptr) {
            reportAction(bots->warp(bot.id(), warpWorld_, true), "Warp requested");
        }
        setTooltip("Enter another world. Uses the warp pacer and cancels running "
                   "automation, which would otherwise farm coordinates from the world it "
                   "just left.");
        ImGui::EndDisabled();

    }
    endCard();
    nextColumn();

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
        const float sayW = std::max(80.0f, ImGui::GetContentRegionAvail().x);
        if (textField("quick_say", sayText_, "Say...",
                      ImGuiInputTextFlags_EnterReturnsTrue, sayW)) {
            if (sayText_.empty()) {
                sayStatus_.clear();
            } else {
                const core::Status status = bot.say(sayText_);
                if (status.isOk()) {
                    sayText_.clear();
                    sayStatus_.clear();
                } else if (zephyr::bot::pacedOut(status)) {
                    sayStatus_ = "Queued";
                    sayStatusKind_ = StatusKind::Neutral;
                } else {
                    sayStatus_ = status.error().message();
                    sayStatusKind_ = StatusKind::Warning;
                }
            }
        }
        if (!sayStatus_.empty()) {
            coloredText(sayStatus_, sayStatusKind_);
        }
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
    // No nextColumn() here: this card closes the first grid row, so the next one
    // has to start a new line. nextColumn() belongs after the *first* card of a
    // row, which is why there is one above the Movement card and one above the
    // AutoCollect card.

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
            ? "15â€“25s" : std::to_string(remaining.value_or(config.autoReconnectDelaySeconds)) + "s";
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
            const char* modes[] = {"Fixed", "Random 15â€“25 s"};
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
    nextColumn();

    // -- AutoCollect Settings ------------------------------------------------
    //
    // Same source as the Farm tab card: BotConfig::autoFarm + collectRangeTiles.
    // Edits here write the same config the farm/collect tasks read, so the two
    // cards can never diverge. Range is capped 1..5 (Bot::setCollectRangeTiles).
    if (beginCard("overview_collect", icon::label(icon::Layers, "AutoCollect Settings"), cardWidth)) {
        if (collectBotId_ != bot.id()) {
            collectBotId_ = bot.id();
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
        setTooltip("Picks up every drop in range, one request per tile tick, until the bag is "
                   "full or nothing is left.");
        if (!collectStatus_.empty()) {
            coloredText(collectStatus_, collectStatusKind_);
        }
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
    }
    endCard();
    nextColumn();

    // -- Traffic -------------------------------------------------------------
    if (beginCard("session_traffic", icon::label(icon::Chart, "Traffic"), cardWidth)) {
        propertyRow("ping", snapshot.pingMs == 0 ? "not measured"
                                                 : std::to_string(snapshot.pingMs) + " ms");
        // Direction on one line per unit: two rows each ("sent" / "received")
        // made four rows of numbers where two read as a pair.
        propertyRow("packets", formatCount(snapshot.packetsSent) + " sent Â· " +
                                   formatCount(snapshot.packetsReceived) + " received");
        propertyRow("bytes", formatBytes(stats.bytesSent) + " sent Â· " +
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
    const zephyr::game::Inventory& inventory = bot.inventory();
    // One row per distinct item id, which is the only shape the wire supports:
    // the server sends a run of (id, amount) pairs with no slot numbers at all
    // (Mori keeps the same `HashMap<u16, InventoryItem>`). The old grid numbered
    // 200 slots and drew the slot index for every empty one, which is where the
    // wall of stray digits came from -- there is no "slot 137" in the protocol.
    std::vector<zephyr::game::Inventory::Entry> items = inventory.entries();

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
        if (actionButton(icon::SignOut, "Drop", true,
                         "Drop the whole stack on the ground; asks first",
                         0, actionWidth, ButtonVariant::Quiet)) {
            confirmDrop_ = true;
        }
        ImGui::SameLine();
        if (actionButton(icon::Delete, "Trash", true,
                         "Destroy the whole stack; asks first",
                         0, actionWidth, ButtonVariant::Destructive)) {
            confirmTrash_ = true;
        }
    }
    endToolbarRow();
    const std::string stack = name + " x" + std::to_string(selected->count);
    // Drop amount: >1 asks how many via a popup; ==1 stays the whole-stack
    // confirm. Bot::drop(id, count) already carries the amount through to the
    // drop_item dialog answer.
    if (confirmDrop_ && selected->count > 1) {
        confirmDrop_ = false;
        dropCount_ = static_cast<int>(selected->count);
        ImGui::OpenPopup("inventory_drop_amount");
    }
    if (ImGui::BeginPopupModal("inventory_drop_amount", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings)) {
        sectionLabel("Drop how many?", {}, SectionLevel::Card);
        ImGui::TextUnformatted(stack.c_str());
        ImGui::SetNextItemWidth(160.0f);
        ImGui::InputInt("Amount", &dropCount_, 1, 10,
                        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CharsDecimal);
        dropCount_ = std::clamp(dropCount_, 1, static_cast<int>(selected->count));
        if (ImGui::Button("Cancel")) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Drop")) {
            const core::Status status = bot.drop(selected->id, static_cast<uint32_t>(dropCount_));
            inventoryStatus_ = status.isOk()
                                   ? ("dropping " + std::to_string(dropCount_) + " " + name)
                                   : status.error().toString();
            inventoryStatusKind_ = status.isOk() ? StatusKind::Success : StatusKind::Warning;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (confirmAction("inventory_drop", confirmDrop_, "Drop the whole stack?",
                      stack + " will leave the bag and fall on the ground.",
                      "Drop")) {
        const core::Status status = bot.drop(selected->id);
        inventoryStatus_ = status.isOk() ? "dropping " + name : status.error().toString();
        inventoryStatusKind_ = status.isOk() ? StatusKind::Success : StatusKind::Warning;
    }
    if (confirmAction("inventory_trash", confirmTrash_, "Destroy the whole stack?",
                      stack + " will be deleted permanently. This cannot be undone.",
                      "Trash")) {
        const core::Status status = bot.trash(selected->id);
        inventoryStatus_ = status.isOk() ? "trashing " + name : status.error().toString();
        inventoryStatusKind_ = status.isOk() ? StatusKind::Success : StatusKind::Warning;
    }
    if (!inventoryStatus_.empty()) {
        coloredText(inventoryStatus_, inventoryStatusKind_);
    }
}

void BotDetailPanel::drawPlayers(zephyr::bot::Bot& bot) {
    searchInput("players_filter", playerFilter_, "Filter by name");
    ImGui::Separator();

    std::vector<const zephyr::game::Player*> players;
    for (const zephyr::game::Player* player : bot.players().snapshot()) {
        if (!playerFilter_.empty() && player->name.find(playerFilter_) == std::string::npos) {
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
                                 const int compared = _stricmp(a->name.c_str(), b->name.c_str());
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
                table.textCell(1, player->name, StatusKind::Neutral);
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

    // Sub-tabs in the same toggle style as the row above, without glyphs:
    // the row above is the page's navigation and this one is a section of it, and
    // dropping the icons is what makes the difference read at a glance. The row
    // wraps, so a narrow panel puts them on two lines rather than cutting the
    // last one off.
    //
    // Auto Farm tab removed (owner request): farm + AutoCollect live on the
    // Farm tab below the grid card. One Farm tab, one place for the settings.
    static const char* kAutoLabels[] = {"Farm", "Spam", "Fish", "Plant", "Rotation", "Malady", "Factory"};
    const auto drawMalady = [&bot, &context] {
        if (beginCard("active_malady", "Malady")) {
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
            } else if (settings.target == 4) {
                mutedText("Uses the bait and water tile from Fish.");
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
            sectionHeader("History");
            for (const std::string& line : bot.automation()->history()) {
                mutedText(line);
            }
        }
        ImGui::EndChild();
        ImGui::SameLine();
        if (ImGui::BeginChild("##auto_detail", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
            switch (automationTab_) {
            case 6: drawFactory(bot, context); break;
            case 5: drawMalady(); break;
            case 4: drawRotation(bot, context); break;
            case 1: drawChatSpam(bot, context); break;
            case 2: drawAutoFishing(bot, context); break;
            case 3: drawAutoPlant(bot); break;
            default: drawFarm(bot, context); break;
            }
        }
        ImGui::EndChild();
        return;
    }
    const int picked =
        drawTabRow("##botdetail_autotabs", nullptr, kAutoLabels, IM_ARRAYSIZE(kAutoLabels), automationTab_, 30.0f);
    if (picked >= 0) automationTab_ = picked;
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    switch (automationTab_) {
    case 6: drawFactory(bot, context); break;
    case 5: drawMalady(); break;
    case 4: drawRotation(bot, context); break;
    case 1: drawChatSpam(bot, context); break;
    case 2: drawAutoFishing(bot, context); break;
    case 3: drawAutoPlant(bot); break;
    default: drawFarm(bot, context); break;
    }
    sectionHeader("History");
    for (const std::string& line : bot.automation()->history()) mutedText(line);
}

void BotDetailPanel::drawFactory(zephyr::bot::Bot& bot, PanelContext& context) {
    if (beginCard("factory_setup", "Factory")) {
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
        const auto& saved = bot.config();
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
        rotationStatus_.clear();
    }
    if (beginCard("farm_rotation", "Rotation")) {
        // No Save button: every field commits on blur (IsItemDeactivatedAfterEdit
        // fires per widget right after it was drawn) and the save below runs
        // once per card frame that ended an edit, never per keystroke.
        bool rotationEdited = false;
        textArea("##rotation_farms", rotationFarms_,
                 ImVec2(ImGui::GetContentRegionAvail().x, 72.0f));
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();
        textField("rotation_home", rotationHome_, "Home world (optional)");
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();
        textField("rotation_storage", rotationStorage_, "Seed storage world (optional)");
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SetNextItemWidth(130.0f);
        ImGui::InputInt("Seed ID", &rotationSeedId_);
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SetNextItemWidth(130.0f);
        ImGui::InputInt("Block ID for home PnB", &rotationBlockId_);
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SetNextItemWidth(130.0f);
        ImGui::InputInt("Farm seconds per world", &rotationFarmSeconds_);
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SetNextItemWidth(130.0f);
        ImGui::InputInt("Home PnB seconds", &rotationHomeSeconds_);
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();
        ImGui::SetNextItemWidth(130.0f);
        ImGui::InputInt("Store seeds at count", &rotationSeedDropAmount_);
        rotationEdited |= ImGui::IsItemDeactivatedAfterEdit();

        const auto save = [&] {
            zephyr::bot::BotConfig config = bot.config();
            config.rotationWorlds.clear();
            size_t start = 0;
            while (start < rotationFarms_.size()) {
                const size_t end = rotationFarms_.find('\n', start);
                const std::string line = rotationFarms_.substr(start,
                    end == std::string::npos ? std::string::npos : end - start);
                const size_t first = line.find_first_not_of(" \t\r");
                if (first != std::string::npos) {
                    const size_t last = line.find_last_not_of(" \t\r");
                    const std::string name = line.substr(first, last - first + 1);
                    if (std::find(config.rotationWorlds.begin(), config.rotationWorlds.end(), name) ==
                        config.rotationWorlds.end()) config.rotationWorlds.push_back(name);
                }
                if (end == std::string::npos) break;
                start = end + 1;
            }
            config.rotationHomeWorld = rotationHome_;
            config.rotationSeedStorageWorld = rotationStorage_;
            config.rotationBlockId = static_cast<uint16_t>(std::clamp(rotationBlockId_, 0, 65535));
            config.rotationSeedId = static_cast<uint16_t>(std::clamp(rotationSeedId_, 0, 65535));
            config.rotationFarmSeconds = static_cast<uint32_t>(std::clamp(rotationFarmSeconds_, 30, 3600));
            config.rotationHomeSeconds = static_cast<uint32_t>(std::clamp(rotationHomeSeconds_, 10, 3600));
            config.rotationSeedDropAmount = static_cast<uint32_t>(std::clamp(rotationSeedDropAmount_, 1, 200));
            bot.updateConfig(config);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
            return config;
        };
        if (rotationEdited) {
            save();
            rotationStatus_ = "Rotation saved (automatic)";
            rotationStatusKind_ = StatusKind::Success;
        }
        const bool running = bot.automation()->hasTaskNamed("farm rotation");
        if (running) {
            if (ImGui::Button("Stop rotation")) {
                static_cast<void>(bot.automation()->cancelTaskNamed("farm rotation"));
                rotationStatus_ = "Rotation stopped";
                rotationStatusKind_ = StatusKind::Neutral;
            }
        } else {
            ImGui::BeginDisabled(!zephyr::bot::isOnline(bot.state()));
            if (ImGui::Button("Start rotation")) {
                const auto config = save();
                zephyr::bot::RotationPlan plan = zephyr::bot::rotationPlanFromConfig(config);
                const auto* seed = bot.items() != nullptr ? bot.items()->find(plan.seedId) : nullptr;
                if (plan.farms.empty() || seed == nullptr || !seed->isSeedItem()) {
                    rotationStatus_ = "Add a farm world and a valid seed ID";
                    rotationStatusKind_ = StatusKind::Error;
                } else {
                    // Other automation holds tile positions in its current world.
                    bot.automation()->cancelAll();
                    const core::Status queued = bot.automation()->enqueue(
                        std::make_shared<zephyr::bot::FarmRotationTask>(std::move(plan)), 1);
                    rotationStatus_ = queued.isOk() ? "Rotation started" : queued.error().toString();
                    rotationStatusKind_ = queued.isOk() ? StatusKind::Success : StatusKind::Error;
                }
            }
            ImGui::EndDisabled();
        }
        if (!rotationStatus_.empty()) coloredText(rotationStatus_, rotationStatusKind_, true);
    }
    endCard();
}

void BotDetailPanel::drawFarm(zephyr::bot::Bot& bot, PanelContext& context) {
    // One tab, one task, one button (owner request): the grid card (place-and-
    // break) and the farm + AutoCollect card both live on the Farm tab. The
    // farm card's Enabled starts "auto-farm", the grid card's Start starts
    // "place-break"; last press wins (each cancels the other).
    drawReachGrids(bot, context, 0.0f);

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
    static_cast<void>(nextColumn);

    // -- Auto Farm + AutoCollect ---------------------------------------------
    {
    const bool running = bot.automation() != nullptr &&
                         bot.automation()->hasTaskNamed("auto-farm");
    const bool collectRunning = bot.automation() != nullptr &&
                                bot.automation()->hasTaskNamed("auto-collect");
    const zephyr::bot::BotConfig farmConfig = bot.config();
    if (beginCard("autofarm_settings", icon::label(icon::Wrench, "Auto Farm + AutoCollect"), 0.0f)) {
        bool settingsChanged = false;
        zephyr::bot::BotConfig::AutoFarmSettings settings = farmConfig.autoFarm;

        // `running` is derived from the task queue, not panel state, so the
        // switch writes its own copy and the difference between that and the
        // queue decides what to do: on->Start, off->Stop. Reading the queue
        // rather than a local flag is what makes a farm started from a preset or
        // a script show as Enabled here.
        bool enabled = running;
        if (toggleSwitch("autofarm_enabled", "Enabled", enabled) && bot.automation() != nullptr) {
            if (enabled) {
                if (!bot.hasWorld()) {
                    autoFarmStatus_ = "The bot needs to be in a world";
                    autoFarmStatusKind_ = StatusKind::Warning;
                } else {
                    // One task at a time: the last press wins. Starting the farm
                    // stops a running place-and-break instead of queueing this
                    // task behind it forever.
                    static_cast<void>(bot.automation()->cancelTaskNamed("place-break"));
                    const auto built = zephyr::bot::PresetLibrary::build("auto-farm", bot);
                    if (built.hasError()) {
                        autoFarmStatus_ = built.error().toString();
                        autoFarmStatusKind_ = StatusKind::Error;
                    } else {
                        const core::Status queued =
                            bot.automation()->enqueue(built.value().front());
                        autoFarmStatus_ = queued.isOk() ? "running" : queued.error().toString();
                        autoFarmStatusKind_ =
                            queued.isOk() ? StatusKind::Success : StatusKind::Error;
                    }
                }
            } else {
                const core::Status cancelled = bot.automation()->cancelTaskNamed("auto-farm");
                // "No automation task named auto-farm" is exactly the state the
                // switch asked for, so only a real refusal is worth printing.
                if (cancelled.isOk()) {
                    autoFarmStatus_ = "Stopped";
                    autoFarmStatusKind_ = StatusKind::Idle;
                } else {
                    autoFarmStatus_ = cancelled.error().toString();
                    autoFarmStatusKind_ = StatusKind::Error;
                }
            }
        }
        setTooltip("Run the farm on this bot. Turning this off cancels the running farm; "
                   "turning it on queues it.");
        // The four switches are one list: equal row height and one spacing token
        // between every pair, including Enabled, so the labels and the switches
        // form a grid. The radius ring (a detail of AutoCollect) used to sit
        // between two of them, which broke that rhythm; it now follows the list.
        const auto rowGap = [] { ImGui::Dummy(ImVec2(0.0f, space(1))); };
        rowGap();
        {
            bool collectOn = collectRunning;
            if (toggleSwitch("autofarm_autocollect", "AutoCollect", collectOn) &&
                bot.automation() != nullptr) {
                settings.autoCollect = collectOn;
                if (collectOn) {
                    if (!bot.hasWorld()) {
                        collectStatus_ = "The bot needs to be in a world";
                        collectStatusKind_ = StatusKind::Warning;
                    } else {
                        // Last press wins: starting collection stops a running
                        // place-and-break instead of queueing behind it.
                        static_cast<void>(bot.automation()->cancelTaskNamed("place-break"));
                        const auto built = zephyr::bot::PresetLibrary::build("auto-collect", bot);
                        if (built.hasError()) {
                            collectStatus_ = built.error().toString();
                            collectStatusKind_ = StatusKind::Error;
                        } else {
                            const core::Status queued =
                                bot.automation()->enqueue(built.value().front());
                            collectStatus_ = queued.isOk() ? "Collect running"
                                                           : queued.error().toString();
                            collectStatusKind_ =
                                queued.isOk() ? StatusKind::Success : StatusKind::Error;
                        }
                    }
                } else {
                    const core::Status cancelled =
                        bot.automation()->cancelTaskNamed("auto-collect");
                    if (cancelled.isOk()) {
                        collectStatus_ = "Collect stopped";
                        collectStatusKind_ = StatusKind::Idle;
                    } else {
                        collectStatus_ = cancelled.error().toString();
                        collectStatusKind_ = StatusKind::Error;
                    }
                }
                bot.setAutoFarmSettings(settings);
                if (context.app != nullptr && context.app->bots != nullptr) {
                    static_cast<void>(context.app->bots->save());
                }
            }
        }
        setTooltip("Pick up drops in range. Runs as its own task when the farm is off; "
                   "with the farm on, the farm's collector uses the same settings.");
        rowGap();
        settingsChanged |=
            toggleSwitch("autofarm_ignore_gems", "Ignore Gems", settings.ignoreGems);
        rowGap();
        settingsChanged |= toggleSwitch("autofarm_ignore_essences", "Ignore Essences",
                                        settings.ignoreEssences);
        rowGap();

        if (settings.autoCollect || collectRunning) {
            int range = bot.collectRangeTiles();
            ImGui::SetNextItemWidth(space(30));
            if (ImGui::SliderInt("Collect Range", &range, 1,
                                 bot::BotConfig::kMaxCollectRangeTiles)) {
                bot.setCollectRangeTiles(range);
            }
            if (ImGui::IsItemDeactivatedAfterEdit() &&
                context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }

        if (settingsChanged) {
            bot.setAutoFarmSettings(settings);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }

        if (!autoFarmStatus_.empty()) {
            coloredText(autoFarmStatus_, autoFarmStatusKind_);
        }
        if (!collectStatus_.empty()) {
            coloredText(collectStatus_, collectStatusKind_);
        }
    }
    endCard();
    } // Auto Farm + AutoCollect card

    // -- Auto Buy World Lock ---------------------------------------------------
    // ponytail: the "auto-buy-wl" preset is owned by the engine lane; until it
    // registers, PresetLibrary::build refuses and the card shows that refusal
    // instead of a fake running state. The config write below is the durable
    // half either way (auto_buy_wl* in bots.json).
    {
        if (autoBuyWlBotId_ != bot.id()) {
            autoBuyWlBotId_ = bot.id();
            const zephyr::bot::BotConfig savedConfig = bot.config();
            autoBuyWlGems_ = static_cast<int>(
                std::clamp<uint64_t>(savedConfig.autoBuyWlGems, 0, 100000));
            autoBuyWlVendingWorld_ = savedConfig.autoBuyWlVendingWorld;
            autoBuyWlDrop_ = savedConfig.autoBuyWlDrop;
            autoBuyWlStatus_.clear();
        }
        const bool wlRunning = bot.automation() != nullptr &&
                               bot.automation()->hasTaskNamed("auto-buy-wl");
        const bool wlConfigured = !autoBuyWlVendingWorld_.empty();
        const auto saveWl = [&](bool enabled) {
            zephyr::bot::BotConfig config = bot.config();
            config.autoBuyWl = enabled;
            config.autoBuyWlGems =
                static_cast<uint64_t>(std::clamp(autoBuyWlGems_, 0, 100000));
            config.autoBuyWlVendingWorld = autoBuyWlVendingWorld_;
            config.autoBuyWlDrop = autoBuyWlDrop_;
            bot.updateConfig(config);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        };

        if (beginCard("auto_buy_wl", icon::label(icon::Wrench, "Auto Buy World Lock"), 0.0f)) {
            // Running is derived from the task queue like the AutoCollect
            // switch: a task started from a preset or a script shows on.
            bool enabled = wlRunning;
            if (toggleSwitch("auto_buy_wl_enabled", "Auto Buy WL", enabled) &&
                bot.automation() != nullptr) {
                if (enabled) {
                    if (!wlConfigured) {
                        autoBuyWlStatus_ = "Set the vending world first";
                        autoBuyWlStatusKind_ = StatusKind::Warning;
                    } else {
                        saveWl(true);
                        // This card never cancels other tasks; it only
                        // enqueues or cancels "auto-buy-wl" itself.
                        const auto built =
                            zephyr::bot::PresetLibrary::build("auto-buy-wl", bot);
                        if (built.hasError()) {
                            autoBuyWlStatus_ = built.error().toString();
                            autoBuyWlStatusKind_ = StatusKind::Error;
                        } else {
                            const core::Status queued =
                                bot.automation()->enqueue(built.value().front());
                            autoBuyWlStatus_ =
                                queued.isOk() ? "Running" : queued.error().toString();
                            autoBuyWlStatusKind_ =
                                queued.isOk() ? StatusKind::Success : StatusKind::Error;
                        }
                    }
                } else {
                    const core::Status cancelled =
                        bot.automation()->cancelTaskNamed("auto-buy-wl");
                    if (cancelled.isOk()) {
                        autoBuyWlStatus_ = "Stopped";
                        autoBuyWlStatusKind_ = StatusKind::Idle;
                    } else {
                        // "No automation task named auto-buy-wl" is exactly the
                        // state the switch asked for, so only a real refusal
                        // is worth printing.
                        autoBuyWlStatus_ = cancelled.error().toString();
                        autoBuyWlStatusKind_ = StatusKind::Error;
                    }
                    saveWl(false);
                }
            }

            int gems = autoBuyWlGems_;
            ImGui::SetNextItemWidth(180.0f);
            if (ImGui::SliderInt("Gems threshold", &gems, 0, 100000, "%d")) {
                autoBuyWlGems_ = std::clamp(gems, 0, 100000);
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                saveWl(enabled);
            }

            static_cast<void>(textField("auto_buy_wl_vending", autoBuyWlVendingWorld_,
                                        "World to buy in"));
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                saveWl(enabled);
            }
            static_cast<void>(textField("auto_buy_wl_drop", autoBuyWlDrop_,
                                        "Drop target (optional)"));
            if (ImGui::IsItemDeactivatedAfterEdit()) saveWl(enabled);

            if (enabled && !wlConfigured) {
                coloredText("Set the vending world first", StatusKind::Warning, true);
            }
            if (!autoBuyWlStatus_.empty()) {
                coloredText(autoBuyWlStatus_, autoBuyWlStatusKind_);
            }
        }
        endCard();
    } // Auto Buy World Lock card

    // Pacing (PRD2 F-34). A user whose bot moves too fast needs to be able to
    // slow it down, and the effective numbers include the jitter they cannot see
    // otherwise. Full width: a labelled slider needs a real track, and half a
    // card leaves it a stub.
    // The secondary cards sit behind one disclosure: on the documented 720px
    // window the Farm tab is otherwise four screens of settings, and pacing/stat
    // controls are not what a user opens this tab to touch. Open by default when
    // there is room.
    const ImGuiTreeNodeFlags advancedFlags =
        ImGui::GetContentRegionAvail().x >= 760.0f ? ImGuiTreeNodeFlags_DefaultOpen
                                                   : ImGuiTreeNodeFlags_None;
    if (ImGui::CollapsingHeader("Pacing, automation stats and fleet", advancedFlags)) {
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

        changed |= delaySlider("walk_ms", "Walk", walkMs, 0, 3000, labelWidth);
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        setTooltip("Wait between walk steps.");
        changed |= delaySlider("tile_ms", "Tile", tileMs, 0, 2000, labelWidth);
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        setTooltip("Wait between tile verbs: punch, place, collect, a fishing cast or reel.");
        changed |= delaySlider("chat_ms", "Chat", chatMs, 0, 5000, labelWidth);
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        setTooltip("Wait between chat lines.");
        changed |= delaySlider("inventory_ms", "Drop / wear", inventoryMs, 0, 2000, labelWidth);
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        setTooltip("Wait between bag verbs: drop, trash and wear.");
        // A wider range than the others because the default is three seconds
        // and the useful upper end is a deliberate "rarely" rather than a
        // cosmetic number. Dropping to walk's 3s ceiling would make the default
        // unreachable.
        changed |= delaySlider("warp_ms", "Warp", warpMs, 0, 30000, labelWidth);
        committed |= ImGui::IsItemDeactivatedAfterEdit();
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
        changed |= delaySlider("jitter_ms", "Jitter", jitterMs, 0, 2000, labelWidth);
        committed |= ImGui::IsItemDeactivatedAfterEdit();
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
        mutedText("Allowed " + std::to_string(bot.pacer().allowed()) + " Â· refused " +
                  std::to_string(bot.pacer().refused()) + " Â· last delay " +
                  formatDelay(static_cast<uint64_t>(bot.pacer().lastDelayMs())));
    }
    endCard();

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

}

void BotDetailPanel::drawChatSpam(zephyr::bot::Bot& bot, PanelContext& context) {
    // Chat spammer (owner request 2026-10-19). Values persist per bot; *running*
    // is session state, so nothing is sent until Start is pressed â€” the same rule
    // as `bots.auto_start`. Its own sub-tab since 2026-10-30: it used to be the
    // last card of the Farm tab, under the farm switches and the pacing sliders,
    // with nothing to do with either.
    if (beginCard("chat_spam", icon::label(icon::Console, "Chat spammer"))) {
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
        changed |= delaySlider("spam_interval", "Repeat every", chatSpamIntervalMs_, 500, 60000);
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        setTooltip("The floor between two lines. The bot's own chat pacing still applies on "
                   "top, so the real interval is the longer of the two.");
        if (toggleSwitch("spam_random_interval", "Random interval (+0â€“50%)",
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
        const Palette previewPalette = palette();
        ImGui::PushStyleColor(ImGuiCol_ChildBg,
                              ImVec4(previewPalette.surfaceOverlay[0],
                                     previewPalette.surfaceOverlay[1],
                                     previewPalette.surfaceOverlay[2], 1.0f));
        const float previewRows = std::clamp(static_cast<float>(previewLines.size()), 1.0f, 6.0f);
        const bool previewOpen = ImGui::BeginChild(
            "##spam_preview",
            ImVec2(0.0f, previewRows * ImGui::GetTextLineHeightWithSpacing() +
                             ImGui::GetStyle().WindowPadding.y * 2.0f),
            ImGuiChildFlags_Borders);
        if (previewOpen) {
            if (previewLines.empty()) {
                mutedText("Nothing to preview yet");
            } else {
                for (const std::string& line : previewLines) {
                    growtopiaText(line, ImGui::GetColorU32(ImGuiCol_Text));
                }
            }
        }
        // Always call EndChild: BeginChild pushes a window whatever it returns.
        ImGui::EndChild();
        ImGui::PopStyleColor();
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

void BotDetailPanel::drawAutoPlant(zephyr::bot::Bot& bot) {
    // Seeds only, and only seeds the bot is actually carrying. Auto-plant puts a
    // seed in the ground and the engine refuses anything else, so a picker that
    // offered blocks would be a button that cannot work -- and the tab used to
    // hardcode item 16 (Grass, a foreground block) with no picker at all.
    //
    // The whole thing is one card, not a section header followed by a loose
    // table: the other three sub-tabs are cards, and a control that floats on
    // the page background reads as belonging to the one above it.
    if (beginCard("autoplant", icon::label(icon::Layers, "Auto plant"))) {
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
                mutedText("Select a seed above; nothing is planted until you do");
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

    if (beginCard("autofish", icon::label(icon::CircleDot, "Auto fishing"))) {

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
        const ImVec4 dim(paletteNow.textDim[0], paletteNow.textDim[1], paletteNow.textDim[2],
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
                mutedText("Pick a bait and a water tile first");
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

    if (beginCard("reach", icon::label(icon::World, "Farm"), cardWidth)) {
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

        // Pacing for the loop, one slider per kind. Each is a floor over the
        // Tile pacer; both save with the card (write on edit-release, like the
        // item id). Live edits apply to the next task build.
        {
            zephyr::bot::BotConfig config = bot.config();
            int punchMs = static_cast<int>(config.pnbPunchMs);
            int placeMs = static_cast<int>(config.pnbPlaceMs);
            if (delaySlider("pnb_punch_delay", "Break delay", punchMs, 10, 60000)) {
                config.pnbPunchMs = static_cast<uint32_t>(std::clamp(punchMs, 10, 60000));
            }
            setTooltip("Milliseconds between two punches while breaking a block.");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                bot.updateConfig(config);
                if (context.app != nullptr && context.app->bots != nullptr) {
                    static_cast<void>(context.app->bots->save());
                }
            }
            // config was already overwritten by the setter above; re-copy so a
            // second edit in the same frame builds on the first value.
            config = bot.config();
            if (delaySlider("pnb_place_delay", "Place delay", placeMs, 10, 60000)) {
                config.pnbPlaceMs = static_cast<uint32_t>(std::clamp(placeMs, 10, 60000));
            }
            setTooltip("Milliseconds between two placements.");
            if (ImGui::IsItemDeactivatedAfterEdit()) {
                bot.updateConfig(config);
                if (context.app != nullptr && context.app->bots != nullptr) {
                    static_cast<void>(context.app->bots->save());
                }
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
                        autoFarmStatus_ = "Stopped: place & break took over";
                        autoFarmStatusKind_ = StatusKind::Idle;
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
            if (running || bot.automation()->stats().started > pnbStartsAtPress_) {
                pnbStartPending_ = false;
            } else if (ImGui::GetTime() - pnbStartAt_ >= 1.0) {
                pnbStartPending_ = false;
                pnbStatus_ = "The loop did not start; the bot's System log has the reason";
                pnbStatusKind_ = StatusKind::Warning;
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
    // Four views of the three streams a bot produces:
    //   All     -- game and app merged in time order, which is how the game's own
    //              console reads: the client's lines and the server's interleaved.
    //   World   -- what the GAME said, plus the client's own console lines for the
    //              login and the world entry ("Getting Server Address...",
    //              "Logging on x...", "World X entered."): broadcasts, chat.
    //   System  -- what the APP did: login steps, proxy, scripts, connection.
    //   Packets -- the wire itself: every frame read or sent, with the arguments
    //              of a CallFunction decoded. Its own ring, never the shared log.
    // Same sub-tab toggle style as automation, for the same reason: it is a
    // section of the tab row above, not a page of its own.
    static const char* kLogLabels[] = {"All", "World", "Private", "System"};
    const int pickedLogTab = drawTabRow("##botdetail_logtabs", nullptr, kLogLabels, 4, logTab_, 34.0f);
    if (pickedLogTab >= 0) {
        logTab_ = pickedLogTab;
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    const bool worldView = logTab_ == 1 || logTab_ == 2;
    const bool packetView = logTab_ == 3;
    // Read the revision before copying. A write during the copy can cause one
    // extra refresh next frame, but it can never hide a newly appended record.
    const uint64_t revision = bot.logRevision(packetView);
    if (cachedLogBotId_ != bot.id() || cachedLogTab_ != logTab_ ||
        cachedLogRevision_ != revision) {
        cachedLogBotId_ = bot.id();
        cachedLogTab_ = logTab_;
        cachedLogRevision_ = revision;
        auto& records = cachedLogRecords_;
        records.clear();
        if (packetView) {
            records = bot.packetRecords();
        } else {
            if (logTab_ == 0 || worldView) {
                records = bot.gameLogRecords();
            }
            if (logTab_ == 0 || !worldView) {
                std::vector<zephyr::bot::BotLogRecord> system = bot.logRecords();
                records.insert(records.end(), system.begin(), system.end());
                if (logTab_ == 0) {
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
        gatesChanged |= ImGui::Checkbox("Show Incoming", &config.packetLog.variantList);
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Outgoing", &config.packetLog.genericText);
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
                if (logSeverity_ > 0 && static_cast<int>(record.level) != logSeverity_ - 1) {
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
        if (logSeverity_ > 0 && static_cast<int>(record.level) != logSeverity_ - 1) {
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
                            : logTab_ == 0 ? "line for this bot"
                                           : "record for this bot";
    const char* plural = packetView ? "frames captured"
                          : worldView ? "game messages for this bot"
                          : logTab_ == 0 ? "lines for this bot"
                                         : "records for this bot";
    mutedText(shown == records.size()
                  ? countLabel(shown, singular, plural)
                  : std::to_string(shown) + " of " + countLabel(records.size(), singular, plural));
    ImGui::Separator();

    const Palette p = palette();
    ImGui::PushStyleColor(ImGuiCol_ChildBg,
                          ImVec4(p.editorBg[0], p.editorBg[1], p.editorBg[2], 1.0f));
    if (ImGui::BeginChild("##botlog", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders)) {
        pushMono();
        const ImVec4 timeColor(p.editorGutter[0], p.editorGutter[1], p.editorGutter[2], 1.0f);
        for (const zephyr::bot::BotLogRecord& record : records) {
            if (logSeverity_ > 0 && static_cast<int>(record.level) != logSeverity_ - 1) {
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
    if (textField("logs_say", sayText_, "Say...",
                  ImGuiInputTextFlags_EnterReturnsTrue, -1.0f)) {
        if (!sayText_.empty()) {
            (void)bot.say(sayText_);
            sayText_.clear();
        }
    }
}

} // namespace zephyr::ui
