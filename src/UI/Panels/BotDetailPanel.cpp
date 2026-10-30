#include "UI/Panels/BotDetailPanel.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Components/WorldCanvas.hpp"
#include "UI/Panels/BotStatusText.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"
#include "UI/UIFonts.hpp"

#include <algorithm>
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

namespace sylphie::ui {

namespace {

constexpr const char* kSubsystem = "ui.botdetail";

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
    // clickable at all. Wrap into as many rows as the width needs, at a floor of
    // kMinTabWidth per button.
    constexpr float kMinTabWidth = 104.0f;
    const float avail = ImGui::GetContentRegionAvail().x;
    const float singleRow =
        (avail - spacing * static_cast<float>(count - 1)) / static_cast<float>(count);
    int perRow = count;
    if (singleRow < kMinTabWidth) {
        perRow = std::clamp(static_cast<int>((avail + spacing) / (kMinTabWidth + spacing)), 1, count);
    }
    const int rows = (count + perRow - 1) / perRow;
    const float width =
        (avail - spacing * static_cast<float>(perRow - 1)) / static_cast<float>(perRow);

    // BeginChild always pushes a window, so the EndChild below is unconditional.
    // The BeginTable rule is the opposite one and does not apply here.
    ImGui::BeginChild(id, ImVec2(0.0f, static_cast<float>(rows) * (height + spacing)),
                      ImGuiChildFlags_None);

    const Palette p = palette();
    int clicked = -1;
    for (int i = 0; i < count; ++i) {
        if (i % perRow != 0) {
            ImGui::SameLine();
        }
        const bool isActive = active == i;
        if (isActive) {
            ImGui::PushStyleColor(ImGuiCol_Button,
                                  ImVec4(p.accent[0], p.accent[1], p.accent[2], 0.90f));
            ImGui::PushStyleColor(
                ImGuiCol_ButtonHovered,
                ImVec4(p.accentHover[0], p.accentHover[1], p.accentHover[2], 1.0f));
            ImGui::PushStyleColor(
                ImGuiCol_ButtonActive,
                ImVec4(p.accentActive[0], p.accentActive[1], p.accentActive[2], 1.0f));
            // The active tab fills with the accent, and the accent is light in this
            // theme, so the default (also light) button text sits on a light fill
            // and is unreadable. Push the window background as the text colour: it
            // is the same value the reach grid uses for a glyph on a filled cell,
            // so "on the accent" means the same thing in both places.
            ImGui::PushStyleColor(ImGuiCol_Text,
                                  ImVec4(p.background[0], p.background[1], p.background[2], 1.0f));
        }
        const char* text =
            glyphs != nullptr && glyphs[i] != nullptr ? icon::label(glyphs[i], labels[i])
                                                      : labels[i];
        if (ImGui::Button(text, ImVec2(width, height))) {
            clicked = i;
        }
        if (isActive) {
            ImGui::PopStyleColor(4);
        }
    }
    ImGui::EndChild();
    return clicked;
}

} // namespace

void BotDetailPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    sylphie::bot::Bot* bot = app.bots != nullptr ? app.bots->find(context.selectedBotId) : nullptr;

    beginPanelPage("botdetail");
    if (bot == nullptr) {
        emptyState("no bot selected", "pick a bot from the Bots page to open its details");
        endPanelPage();
        return;
    }

    // A header band: the bot's name and a live status chip, so the detail page
    // always answers "whose page is this" at a glance instead of only naming it
    // in a tab far down.
    {
        const bot::BotSnapshot headerSnap = bot->snapshot();
        const Palette p = palette();
        if (ImGui::BeginChild("##botdetail_header", ImVec2(0.0f, 46.0f), ImGuiChildFlags_None,
                              ImGuiWindowFlags_NoScrollbar)) {
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const float width = ImGui::GetContentRegionAvail().x;
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(pos, ImVec2(pos.x + width, pos.y + 42.0f),
                              ImGui::ColorConvertFloat4ToU32(
                                  ImVec4(p.surfaceRaised[0], p.surfaceRaised[1], p.surfaceRaised[2], 0.55f)),
                              activeTheme().rounding);
            icon::text(icon::Bots, bot->name().c_str());
            ImGui::SameLine();
            // The state chip, coloured by state, is the one number a user
            // watches on this page.
            badge(bot::toString(headerSnap.state), botStateKind(headerSnap.state));

            // Why it is not up, when there is a reason. A bare "error" on the one
            // line this page always shows is the least useful thing it could say,
            // and the hold is the fact the user opened the page for.
            const std::string hold = loginHoldLabel(headerSnap);
            if (!hold.empty()) {
                ImGui::SameLine();
                badge(ellipsize(hold, std::max(90.0f, ImGui::GetContentRegionAvail().x - 200.0f)),
                      loginHoldKind(headerSnap));
                setTooltip(headerSnap.loginHoldReason.empty() ? hold : headerSnap.loginHoldReason);
            }

            ImGui::SameLine();
            if (headerSnap.worldName.empty()) {
                mutedText("no world");
            } else {
                ImGui::TextDisabled("%s  (%d, %d)", headerSnap.worldName.c_str(), headerSnap.x,
                                    headerSnap.y);
            }
        }
        // Unconditional: BeginChild always pushes a window and returns false
        // when the child is clipped or collapsed, so an EndChild inside the `if`
        // is skipped exactly when the window stack most needs balancing.
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
    }

    const char* tabGlyphs[] = {icon::Chart,     icon::Clock,     icon::World, icon::Bots,
                               icon::UserGroup, icon::ListCheck, icon::Console};
    const char* tabLabels[] = {"Overview", "Session",    "World", "Inventory",
                               "Players",  "Automation", "Logs"};
    constexpr int tabCount = 7;
    constexpr int kLogsTabIndex = 6;

    const int clickedTab =
        drawTabRow("##botdetailtabs_bar", tabGlyphs, tabLabels, tabCount, tab_, 40.0f);
    if (clickedTab >= 0) {
        tab_ = clickedTab;
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    // Keep wire capture alive while its view is up, and only then. It is a
    // formatted line per frame, so the lease is re-armed here every frame and
    // lapses by itself the moment this page, this tab or this bot stops drawing.
    // Nothing has to remember to turn it off.
    if (tab_ == kLogsTabIndex) {
        bot->armPacketCapture(std::chrono::milliseconds(1500));
    }

    // Content
    if (ImGui::BeginChild("##botdetail_content", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None)) {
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

    endPanelPage();
}

void BotDetailPanel::drawWorld(sylphie::bot::Bot& bot, PanelContext& context) {
    if (!bot.hasWorld()) {
        emptyState("not in a world", std::string(bot.name()) + " has not received a world yet");
        return;
    }
    if (context.atlas == nullptr) {
        emptyState("no sprite cache", "the world view needs a running renderer");
        return;
    }
    const game::World& world = bot.world().world();
    if (ImGui::BeginChild("##botdetail_worldinfo", ImVec2(0.0f, 30.0f), ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar)) {
        icon::text(icon::World, world.name().c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%dx%d tiles", world.width(), world.height());
        ImGui::SameLine();
        ImGui::TextDisabled("|  %zu objects", world.droppedItems().size());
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
    // This picture is a fit, not a viewer: the wheel must not zoom it, and the
    // shared canvas state is reset so a zoom from the main World page cannot
    // leak in. Same rule as allowClick -- each page declares its own intent.
    context.worldCanvas.allowZoom = false;
    context.worldCanvas.zoomFactor = 1.0f;
    // No floor on the tile size, so the world shrinks until every row fits its
    // box: the whole world is visible top to bottom at any window size, instead
    // of a readable-scale world running past the bottom of a small window.
    context.worldCanvas.minTilePixels = 0.0f;
    context.worldCanvas.panX = 0.0f;
    context.worldCanvas.panY = 0.0f;
    canvas.draw(bot, context.worldCanvas, *context.atlas);
}


void BotDetailPanel::drawOverview(sylphie::bot::Bot& bot, PanelContext& context) {
    const sylphie::bot::BotSnapshot snapshot = bot.snapshot();
    // The sanctioned door, not Bot's own start/stop: BotManager routes through
    // the login gate, the proxy failover and its own bookkeeping.
    sylphie::bot::BotManager* bots =
        context.app != nullptr && context.app->bots != nullptr ? context.app->bots.get() : nullptr;
    const bool online = sylphie::bot::isOnline(snapshot.state);
    // One report slot for every control on this tab. A paced-out action is not a
    // failure -- it sent nothing and lost nothing -- so it says "waiting".
    auto reportAction = [&](const core::Status& status, const char* okText) {
        if (status.isOk()) {
            actionStatus_ = okText != nullptr ? okText : std::string();
            actionStatusKind_ = StatusKind::Success;
        } else if (sylphie::bot::pacedOut(status)) {
            actionStatus_ = "queued behind the pacer";
            actionStatusKind_ = StatusKind::Neutral;
        } else {
            actionStatus_ = status.error().message();
            actionStatusKind_ = StatusKind::Warning;
        }
    };
    if (beginToolbarRow("bot_detail_toolbar")) {
        if (ImGui::Button("Walk to", ImVec2(70.0f, 0.0f))) {
            ImGui::OpenPopup("walk_to");
        }
        ImGui::SameLine();
        if (ImGui::Button("Join", ImVec2(50.0f, 0.0f))) {
            ImGui::OpenPopup("join");
        }

        // Quick say: type and press Enter to send. A textbox rather than the old
        // popup, so a one-line message is one click away.
        ImGui::SameLine();
        ImGui::SetNextItemWidth(200.0f);
        if (textField("quick_say", sayText_, "Say...", ImGuiInputTextFlags_EnterReturnsTrue)) {
            if (sayText_.empty()) {
                sayStatus_.clear();
            } else {
                const core::Status status = bot.say(sayText_);
                if (status.isOk()) {
                    sayText_.clear();
                    sayStatus_.clear();
                } else if (sylphie::bot::pacedOut(status)) {
                    sayStatus_ = "paced";
                    sayStatusKind_ = StatusKind::Neutral;
                } else {
                    sayStatus_ = status.error().message();
                    sayStatusKind_ = StatusKind::Warning;
                }
            }
        }
        setTooltip("Press Enter to send this as a chat message");
        if (!sayStatus_.empty()) {
            ImGui::SameLine();
            coloredText(sayStatus_, sayStatusKind_);
        }
    }
    endToolbarRow();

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
    // Sylphie decodes (no `level` pipe, no accountAge, no population count), and
    // a fabricated number on a bot's page is worse than an absent one.
    if (beginCard("overview_info", icon::label(icon::Info, "Bot Information"), cardWidth)) {
        propertyRow("status", sylphie::bot::toString(snapshot.state));
        propertyRow("activity", sylphie::bot::toString(snapshot.activity));
        propertyRow("user", snapshot.username.empty() ? "unknown" : snapshot.username);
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

        // World Name, Leave, Warp as one live row. The target is a field rather
        // than a popup because a warp is a world *change*: asking for the name in
        // place is what keeps a stale one from sending the bot where nobody
        // asked, and it is where the reference puts it.
        constexpr float kVerbWidth = 96.0f;
        const float nameWidth = std::max(
            120.0f, ImGui::GetContentRegionAvail().x - (kVerbWidth * 2.0f) - (spacing * 2.0f));
        textField("overview_world_name", warpWorld_, "World Name", 0, nameWidth);
        setTooltip("The world Warp joins");
        ImGui::SameLine();
        ImGui::BeginDisabled(!online);
        if (ImGui::Button("Leave", ImVec2(kVerbWidth, 0.0f))) {
            reportAction(bot.leaveWorld(), nullptr);
        }
        setTooltip("Leaves the world and stays connected, waiting for a join_request.");
        ImGui::SameLine();
        if (ImGui::Button("Warp", ImVec2(kVerbWidth, 0.0f)) && bots != nullptr) {
            reportAction(bots->warp(bot.id(), warpWorld_, true), "warp requested");
        }
        setTooltip("Change world. Rides the slowest pacer clock, and cancels running "
                   "automation, which would otherwise farm coordinates from the world it "
                   "just left.");
        ImGui::EndDisabled();
        if (!warpWorld_.empty() && !bot.canWarp(warpWorld_).isOk()) {
            mutedText("not now: offline, already there, or the warp pacer is waiting");
        }

        // Connect and Disconnect. They go through BotManager so the login gate,
        // the proxy failover and the manager's bookkeeping still apply; a panel
        // calling Bot::start directly would be a second door with other rules.
        const float halfVerb = (ImGui::GetContentRegionAvail().x - spacing) * 0.5f;
        ImGui::BeginDisabled(online || bots == nullptr);
        if (ImGui::Button("Connect", ImVec2(halfVerb, 0.0f))) {
            reportAction(bots->start(bot.id()), nullptr);
        }
        ImGui::EndDisabled();
        setTooltip("The web login, then the game session. Serialised by the shared login "
                   "gate so a fleet does not log in all at once.");
        ImGui::SameLine();
        ImGui::BeginDisabled(!online || bots == nullptr);
        if (ImGui::Button("Disconnect", ImVec2(halfVerb, 0.0f))) {
            reportAction(bots->stop(bot.id()), nullptr);
        }
        ImGui::EndDisabled();
        setTooltip("Closes the session. The bot stays configured and can be started again.");
    }
    endCard();
    nextColumn();

    // -- Movement ------------------------------------------------------------
    //
    // One tile per press through Bot::moveTo, which rides the walk pacer. The
    // centre is Halt rather than a second step key: a pad that can only walk
    // would leave a user hunting for the stop.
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
            reportAction(bot.respawn(), "respawn requested");
        }
        ImGui::EndDisabled();
        setTooltip("action|respawn, the same verb the reference clients send");

        const ImVec2 kKey(40.0f, 28.0f);
        static const char* kPadLabels[3][3] = {{"", "^", ""}, {"<", "Halt", ">"}, {"", "v", ""}};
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
                                        42.0f);
            }
            for (int row = 0; row < 3; ++row) {
                ImGui::TableNextRow();
                for (int col = 0; col < 3; ++col) {
                    ImGui::TableSetColumnIndex(col);
                    if (kPadLabels[row][col][0] == '\0') {
                        ImGui::Dummy(kKey);
                        continue;
                    }
                    const std::string id = "##pad" + std::to_string(row * 3 + col);
                    if (!ImGui::Button((std::string(kPadLabels[row][col]) + id).c_str(), kKey)) {
                        continue;
                    }
                    if (row == 1 && col == 1) {
                        // Everything, not one task: this is the "stop what you
                        // were doing" key, and leaving half a farm running would
                        // be the opposite of what it says.
                        if (bot.automation() != nullptr) {
                            bot.automation()->cancelAll();
                        }
                        actionStatus_ = "automation cancelled";
                        actionStatusKind_ = StatusKind::Neutral;
                    } else {
                        reportAction(bot.moveTo(snapshot.x + (col - 1), snapshot.y + (row - 1)),
                                     nullptr);
                    }
                }
            }
            ImGui::EndTable();
        }
        ImGui::Unindent(padIndent);
        mutedText("one tile per press; a refusal here is the pacer, not a failure");
    }
    endCard();
    // No nextColumn() here: this card closes the first grid row, so the next one
    // has to start a new line. nextColumn() belongs after the *first* card of a
    // row, which is why there is one above the Movement card and one above the
    // AutoCollect card.

    // -- Preferences ---------------------------------------------------------
    //
    // Only what is truly a preference. "Auto accept", "auto disconnect on mod",
    // an anti-ban mode, a tutorial skipper and the like have no backing feature
    // in this app; a switch that does nothing is the worst kind of dummy data.
    if (beginCard("overview_prefs", icon::label(icon::Settings, "Preferences"), cardWidth)) {
        sylphie::bot::BotConfig config = bot.config();
        bool changed = false;
        changed |= toggleSwitch("pref_auto_reconnect", "Auto Reconnect", config.autoReconnect);
        setTooltip("Reconnect after a dropped session. The login gate paces the retries, so "
                   "this cannot become a login storm.");
        changed |= toggleSwitch("pref_start_paused", "Start Paused", config.startPaused);
        setTooltip("Loaded on launch but not logged in. This is the switch that keeps a debug "
                   "run from spending a login.");
        changed |= toggleSwitch("pref_leave_on_mod", "Leave on Moderator", config.autoLeaveOnMod);
        setTooltip("Leave the world as soon as a moderator or super-moderator spawns in it, "
                   "or a player spawns invisible. Off by default because leaving is visible "
                   "behaviour and a hidden player is not always a moderator.");
        if (changed && bots != nullptr) {
            // One door for a config change, then persist: updateConfig writes the
            // durable copy the next save() serializes, and clears a permanent
            // login stop so a corrected setting can actually be tried.
            bot.updateConfig(config);
            static_cast<void>(bots->save());
        }
        mutedText(config.ltokenKey.empty()
                      ? "logon: GrowID and password, so every start does the web handshake"
                      : "logon: saved token, so the password step is skipped");
    }
    endCard();
    nextColumn();

    // -- AutoCollect Settings ------------------------------------------------
    //
    // A quick action now, not a settings card: the filters and the range are
    // persisted per bot and are edited on the AutoFarm tab, where they apply to
    // the farm as well as to a one-off Collect. Two places editing the same
    // numbers is how they drift; this card shows them read-only and runs the
    // collect with exactly them.
    if (beginCard("overview_collect", icon::label(icon::Layers, "AutoCollect Settings"), cardWidth)) {
        if (collectBotId_ != bot.id()) {
            collectBotId_ = bot.id();
            collectStatus_.clear();
            collectStatusKind_ = StatusKind::Neutral;
        }

        const sylphie::bot::BotConfig::AutoFarmSettings& autoFarm = bot.config().autoFarm;
        propertyRow("range", std::to_string(bot.collectRangeTiles()) + " tile(s)");
        propertyRow("gems", autoFarm.ignoreGems ? "ignored" : "collected");
        propertyRow("essences", autoFarm.ignoreEssences ? "ignored" : "collected");
        mutedText("The filters and the range are on the AutoFarm tab.");

        ImGui::BeginDisabled(bot.automation() == nullptr);
        if (ImGui::Button("Collect", ImVec2(-1.0f, 0.0f))) {
            // Built through the preset library so this button and the AutoFarm
            // composite read "the user's settings" from one function.
            const auto built = sylphie::bot::PresetLibrary::build("auto-collect", bot);
            if (built.hasError()) {
                collectStatus_ = built.error().toString();
                collectStatusKind_ = StatusKind::Error;
            } else {
                const core::Status queued = bot.automation()->enqueue(built.value().front());
                if (queued.isOk()) {
                    collectStatus_ = "queued";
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

void BotDetailPanel::drawSession(sylphie::bot::Bot& bot, PanelContext& context) {
    const sylphie::bot::BotSnapshot snapshot = bot.snapshot();
    const sylphie::bot::ConnectionStats stats = bot.connection().stats();

    // The proxy editor, and first in the column on purpose. It is the only
    // control this tab has — everything below it is a readout — and the column
    // is taller than the window at the documented 720x480 minimum, so a control
    // at the bottom is a control the user has to go hunting for.
    //
    // Separated from the Connection path readout below rather than folded into
    // it, because "where does this bot leave from" and "where should it" are
    // different questions and only the second one has a form.
    if (beginCard("session_proxy_edit", "Proxy")) {
        if (context.app == nullptr || context.app->bots == nullptr) {
            mutedText("the bot manager is not running");
        } else {
            if (proxySyncedFor_ != bot.id()) {
                // Seeded from the config once per bot, not every frame: a
                // per-frame seed would overwrite whatever is being typed. The
                // config is the right source rather than the snapshot, because
                // the config is what the *next* connect will use.
                const sylphie::bot::BotConfig config = bot.config();
                proxyUse_ = !config.proxyHost.empty();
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

            ImGui::Checkbox("Use a SOCKS5 proxy", &proxyUse_);
            if (proxyUse_) {
                textField("bd_proxy_host", proxyHost_, "SOCKS5 host");
                textField("bd_proxy_port", proxyPort_, "Port");
                textField("bd_proxy_user", proxyUser_, "User (optional)");
                passwordField("bd_proxy_pass", proxyPass_, "Password (optional)");
            } else {
                // Stated rather than left blank, because "no proxy" is a real
                // setting here and not the absence of one.
                mutedText("the web login and the game traffic both leave from this machine");
            }

            const bool online = sylphie::bot::isOnline(snapshot.state);
            if (ImGui::Button(online ? "Apply and reconnect" : "Apply")) {
                applyProxyEdit(bot, context);
            }
            ImGui::SameLine();
            if (online) {
                mutedText("a live bot is re-connected: the address is fixed when its socket opens");
            } else {
                mutedText("takes effect the next time this bot starts");
            }
            if (!proxyStatus_.empty()) {
                coloredText(proxyStatus_, proxyStatusKind_);
            }
        }
    }
    endCard();

    // Two cards instead of eleven rows in one flat column. Session state and
    // traffic counters are what a user reads separately, and a wall of rows is
    // what makes a tab unscannable.
    if (beginCard("session_state", "Session")) {
        // What is wrong leads. A bot that will not come up is the reason this
        // page is open, and the reason sat at the bottom of a column behind a
        // row of zeroes and a bare "error" token.
        const std::string hold = loginHoldLabel(snapshot);
        if (!hold.empty()) {
            badge(hold, loginHoldKind(snapshot));
            if (!snapshot.loginHoldReason.empty() && snapshot.loginHoldReason != hold) {
                ImGui::SameLine();
                textEllipsizedCurrent(snapshot.loginHoldReason);
            }
        }
        // Printed, not "not reported": a bare 0 for a counter the session never
        // answered reads as a measurement.
        const std::string lastError = snapshot.lastError;
        if (!lastError.empty()) {
            coloredText(lastError, StatusKind::Error);
        }

        propertyRow("state", sylphie::bot::toString(snapshot.state));
        propertyRow("activity", sylphie::bot::toString(snapshot.activity));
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
        propertyRow("script", snapshot.scriptName.empty() ? "none" : snapshot.scriptName);
        // The sign-in the bot would use. A token is what the Google pane or
        // `addBot` leaves behind; without one the bot does the GrowID password
        // handshake. Read from the config because that is where the fact lives:
        // the snapshot carries the session, not the credential.
        propertyRow("sign-in",
                    bot.config().ltokenKey.empty() ? "GrowID and password" : "saved token");
    }
    endCard();

    if (beginCard("session_traffic", "Traffic")) {
        propertyRow("ping", snapshot.pingMs == 0 ? "not measured"
                                                 : std::to_string(snapshot.pingMs) + " ms");
        propertyRow("packets sent", std::to_string(snapshot.packetsSent));
        propertyRow("packets received", std::to_string(snapshot.packetsReceived));
        propertyRow("bytes sent", formatBytes(stats.bytesSent));
        propertyRow("bytes received", formatBytes(stats.bytesReceived));
        // No "actions" row: it counted the queue that no longer exists, so it
        // would read "0 ok, 0 failed" for a bot that has been farming for hours.
        propertyRow("reconnects", std::to_string(stats.reconnects));
    }
    endCard();

    // Where this bot's traffic actually leaves from, resolved once from the live
    // session and the proxy pool rather than read back out of the config: the two
    // are separate facts, and a bot whose proxy is dead is a fault to show, never
    // a bot that is quietly "direct".
    if (beginCard("session_proxy", "Connection path")) {
        if (context.app == nullptr || context.app->bots == nullptr) {
            mutedText("the bot manager is not running");
        } else {
            const sylphie::bot::BotProxyStatus link =
                sylphie::bot::resolveProxyStatus(snapshot, context.app->bots->proxyPool());
            using sylphie::bot::ProxyLinkState;
            std::string path;
            switch (link.state) {
            case ProxyLinkState::Proxied:
                path = "proxied via " + link.host;
                break;
            case ProxyLinkState::Direct:
                path = "direct, no proxy";
                break;
            case ProxyLinkState::ProxyDown:
                path = "proxy down (" + link.host + ")";
                break;
            case ProxyLinkState::NotConnected:
                path = link.host.empty() ? "not connected, direct when it starts"
                                         : "not connected, would use " + link.host;
                break;
            }
            propertyRow("path", path);
            if (link.state == ProxyLinkState::ProxyDown && !link.detail.empty()) {
                coloredText(link.detail, StatusKind::Error);
            }
            propertyRow("address", snapshot.proxy.empty() ? "none configured" : snapshot.proxy);
        }
    }
    endCard();
}

void BotDetailPanel::applyProxyEdit(sylphie::bot::Bot& bot, PanelContext& context) {
    if (context.app == nullptr || context.app->bots == nullptr) {
        return;
    }
    const bool online = sylphie::bot::isOnline(bot.state());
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
        proxyStatus_ = online ? "reconnected with no proxy" : "saved: direct, no proxy";
    } else {
        proxyStatus_ = online ? "reconnected through " + proxyHost_
                              : "saved: through " + proxyHost_ + " when it starts";
    }
    LUM_INFO(kSubsystem, "bot %u: %s", bot.id(), proxyStatus_.c_str());
}

void BotDetailPanel::drawInventory(sylphie::bot::Bot& bot) {
    const sylphie::game::Inventory& inventory = bot.inventory();
    // One row per distinct item id, which is the only shape the wire supports:
    // the server sends a run of (id, amount) pairs with no slot numbers at all
    // (Mori keeps the same `HashMap<u16, InventoryItem>`). The old grid numbered
    // 200 slots and drew the slot index for every empty one, which is where the
    // wall of stray digits came from -- there is no "slot 137" in the protocol.
    const std::vector<sylphie::game::Inventory::Entry> items = inventory.entries();

    ImGui::Text("%zu item stack%s, %zu of %zu slots used", items.size(),
                items.size() == 1 ? "" : "s", inventory.usedSlots(),
                sylphie::game::kTotalSlots);
    ImGui::Separator();

    if (items.empty()) {
        emptyState("the bag is empty", "nothing has arrived from the server yet");
        return;
    }

    DataTable table("##inventory",
                    {{"Id", 70.0f, false, true, true, false},
                     {"Item", 0.0f, true, true, false, false},
                     {"Count", 70.0f, false, true, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_SizingFixedFit);
    if (table.begin()) {
        for (const sylphie::game::Inventory::Entry& entry : items) {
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
        [&](const sylphie::game::Inventory::Entry& e) { return e.id == selectedItemId_; });
    if (selected == items.end()) {
        mutedText("select an item above");
        return;
    }
    const std::string name = bot.items() != nullptr ? bot.items()->nameOf(selected->id)
                                                    : std::string();
    propertyRow("item", (name.empty() ? "unknown item #" + std::to_string(selected->id) : name) +
                            " (#" + std::to_string(selected->id) + ')');
    propertyRow("count", std::to_string(selected->count));
    if (ImGui::Button("Drop")) {
        const core::Status status = bot.drop(selected->id);
        if (!status.isOk()) {
            coloredText(status.error().toString(), StatusKind::Warning);
        }
    }
}

void BotDetailPanel::drawPlayers(sylphie::bot::Bot& bot) {
    searchInput("players_filter", playerFilter_, "Filter by name");
    ImGui::Separator();

    const bool PlayersVisible = ImGui::BeginTable("##players", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg);
    if (PlayersVisible) {
        ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("X", ImGuiTableColumnFlags_WidthFixed, 50.0f);
        ImGui::TableSetupColumn("Y", ImGuiTableColumnFlags_WidthFixed, 50.0f);
        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("Local", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableHeadersRow();

        for (const sylphie::game::Player* player : bot.players().snapshot()) {
            if (!playerFilter_.empty() && player->name.find(playerFilter_) == std::string::npos) {
                continue;
            }
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Text("%d", player->netId);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(player->name.c_str());
            ImGui::TableNextColumn();
            ImGui::Text("%d", player->x);
            ImGui::TableNextColumn();
            ImGui::Text("%d", player->y);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(sylphie::game::toString(player->state));
            ImGui::TableNextColumn();
            if (player->isLocal) {
                badge("local", StatusKind::Running);
            }
        }
        // Only when BeginTable() returned true; see DataTable::begin().
        ImGui::EndTable();
    }
}

void BotDetailPanel::drawAutomation(sylphie::bot::Bot& bot, PanelContext& context) {
    if (bot.automation() == nullptr) {
        mutedText("automation is not available");
        return;
    }

    // Three sub-tabs in the same toggle style as the row above, without glyphs:
    // the row above is the page's navigation and this one is a section of it, and
    // dropping the icons is what makes the difference read at a glance. The row
    // wraps, so a narrow panel puts them on two lines rather than cutting the
    // last one off.
    //
    // There is no AutoCollect sub-tab: collecting is one switch and a radius on
    // the AutoFarm card, and its Collect button is also on the Overview card
    // ("AutoCollect Settings"), so a whole sub-tab for it was a third copy of the
    // same two controls.
    static const char* kAutoLabels[] = {"AutoFarm", "AutoPlant", "AutoFishing"};
    const int picked =
        drawTabRow("##botdetail_autotabs", nullptr, kAutoLabels, 3, automationTab_, 30.0f);
    if (picked >= 0) {
        automationTab_ = picked;
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    switch (automationTab_) {
    case 2:
        drawAutoFishing(bot, context);
        break;
    case 1:
        drawAutoPlant(bot);
        break;
    case 0:
    default:
        drawAutoFarming(bot, context);
        break;
    }

    // The place-and-break grid belongs to auto-farm and is shown only there. It
    // used to be drawn after the switch, on every sub-tab, which put a
    // place-and-break control under AutoFishing.
    if (automationTab_ == 0) {
        drawReachGrids(bot);
    }

    // sectionHeader draws its own rule, so a separator above it would double up.
    sectionHeader("History");
    for (const std::string& line : bot.automation()->history()) {
        mutedText(line);
    }
}

void BotDetailPanel::drawAutoFarming(sylphie::bot::Bot& bot, PanelContext& context) {
    // -- AutoFarm Settings ---------------------------------------------------
    //
    // The master switch is a real task toggle, not a UI gate: `Enabled` queues
    // the composite AutoFarmTask ("auto-farm", farm + optional collector) and
    // switching it off cancels it. Everything under it edits the bot's persisted
    // config, which that task re-reads every tick, so a filter flipped while the
    // farm runs takes effect without anything being re-queued -- and until
    // Enabled is on, every one of those controls is disabled, because a setting
    // for a farm that is not running is a setting nobody can observe.
    const bool running = bot.automation() != nullptr &&
                         bot.automation()->hasTaskNamed("auto-farm");
    const sylphie::bot::BotConfig farmConfig = bot.config();
    if (beginCard("autofarm_settings", "AutoFarm Settings")) {
        bool settingsChanged = false;
        sylphie::bot::BotConfig::AutoFarmSettings settings = farmConfig.autoFarm;

        // `running` is derived from the task queue, not panel state, so the
        // switch writes its own copy and the difference between that and the
        // queue decides what to do: on->Start, off->Stop. Reading the queue
        // rather than a local flag is what makes a farm started from a preset or
        // a script show as Enabled here.
        bool enabled = running;
        if (toggleSwitch("autofarm_enabled", "Enabled", enabled) && bot.automation() != nullptr) {
            if (enabled) {
                if (!bot.hasWorld()) {
                    autoFarmStatus_ = "the bot needs to be in a world";
                    autoFarmStatusKind_ = StatusKind::Warning;
                } else {
                    const auto built = sylphie::bot::PresetLibrary::build("auto-farm", bot);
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
                    autoFarmStatus_ = "stopped";
                    autoFarmStatusKind_ = StatusKind::Idle;
                } else {
                    autoFarmStatus_ = cancelled.error().toString();
                    autoFarmStatusKind_ = StatusKind::Error;
                }
            }
        }
        setTooltip("Run the farm on this bot. Turning this off cancels the running farm; "
                   "turning it on queues it.");

        ImGui::BeginDisabled(!running);
        settingsChanged |= toggleSwitch("autofarm_autocollect", "AutoCollect", settings.autoCollect);
        setTooltip("Pick up drops in range while the farm runs. Lives in the same task as the "
                   "farm because the automation queue runs one task at a time.");

        // The ring, only when AutoCollect is on: a range for a collector that
        // does not exist is the dummy control this whole card exists to avoid.
        // A 9x9 grid, 1..5, exactly Mori's (bot-detail.tsx:346-505): a cell is
        // lit when chebyshev(row,col) < radius, and a click sets
        // clamp(chebyshev+1, 1, 5).
        if (settings.autoCollect) {
            constexpr int kGrid = 9;
            constexpr float kCell = 22.0f;
            const int radius = bot.collectRangeTiles();
            std::vector<GridCell> cells;
            cells.reserve(kGrid * kGrid);
            for (int row = 0; row < kGrid; ++row) {
                for (int column = 0; column < kGrid; ++column) {
                    const int chebyshev = std::max(std::abs(row - 4), std::abs(column - 4));
                    GridCell cell;
                    cell.value = std::clamp(chebyshev + 1, 1, 5);
                    cell.lit = chebyshev < radius;
                    cell.anchor = chebyshev == 0;
                    cell.enabled = true;
                    cell.tooltip = cell.value == 1
                                       ? "the bot's own tile"
                                       : ("collect within " + std::to_string(cell.value) + " tiles");
                    cells.push_back(std::move(cell));
                }
            }
            mutedText("Collect radius: " + std::to_string(radius) + " tile(s)");
            int clicked = radius;
            if (reachGrid("autofarm_range", cells, kGrid, clicked, kCell)) {
                bot.setCollectRangeTiles(clicked);
                if (context.app != nullptr && context.app->bots != nullptr) {
                    static_cast<void>(context.app->bots->save());
                }
            }
        }

        settingsChanged |=
            toggleSwitch("autofarm_ignore_gems", "Ignore Gems", settings.ignoreGems);
        setTooltip("Leave gems (item 112) on the floor. Default is to collect them: a gem is "
                   "currency and takes no bag slot.");
        settingsChanged |= toggleSwitch("autofarm_ignore_essences", "Ignore Essences",
                                        settings.ignoreEssences);
        setTooltip("Leave essences (fire 5024, water 5026, earth 5028, wind 5030) on the "
                   "floor.");
        ImGui::EndDisabled();

        if (settingsChanged) {
            bot.setAutoFarmSettings(settings);
            if (context.app != nullptr && context.app->bots != nullptr) {
                static_cast<void>(context.app->bots->save());
            }
        }

        if (!autoFarmStatus_.empty()) {
            coloredText(autoFarmStatus_, autoFarmStatusKind_);
        }
        mutedText(running ? "The filters and the radius apply to what is running."
                          : "Turn Enabled on to run the farm; nothing is queued until then.");
        // The rule that reads as a bug when it is not stated: a full bag stops
        // collection, but a gem or an essence does not take a slot, so those two
        // keep coming in until they are ignored above.
        mutedText("A full bag stops collection; gems and essences are still picked up unless "
                  "ignored above.");
    }
    endCard();

    // Cancel sits below the Settings card for the case where the queue holds
    // something else as well; it is the blunt instrument the old Farm button's
    // row had.
    if (beginToolbarRow("farming_actions")) {
        if (ImGui::Button("Cancel all", ImVec2(90.0f, 0.0f))) {
            static_cast<void>(bot.automation()->cancelAll());
        }
        setTooltip("Stop every queued and running automation task on this bot.");
    }
    endToolbarRow();

    // Presets queue several tasks in one go, so they replace the individual
    // buttons rather than sitting beside them: "auto-farm" is farming *and*
    // collecting, and offering both that and a separate Collect button invites
    // queueing the same work twice.
    sectionHeader("Presets", "queue a whole automation instead of one task");
    if (beginToolbarRow("presets")) {
        const std::vector<std::string> presetNames = sylphie::bot::PresetLibrary::names();
        for (size_t i = 0; i < presetNames.size(); ++i) {
            if (i > 0) {
                ImGui::SameLine();
            }
            const std::string& name = presetNames[i];
            // The auto-farm preset *is* the Enabled switch above: queuing a
            // second composite while one runs would park it behind a farm that
            // never completes, so the button says so instead.
            const bool alreadyQueued =
                name == "auto-farm" && bot.automation()->hasTaskNamed("auto-farm");
            ImGui::BeginDisabled(alreadyQueued);
            if (ImGui::Button(name.c_str(), ImVec2(0.0f, 0.0f))) {
                const auto built = sylphie::bot::PresetLibrary::build(name, bot);
                if (built.hasError()) {
                    mutedText(built.error().toString());
                } else {
                    for (const sylphie::bot::TaskPtr& task : built.value()) {
                        const core::Status queued = bot.automation()->enqueue(task);
                        if (!queued.isOk()) {
                            mutedText(queued.error().toString());
                            break;
                        }
                    }
                }
            }
            ImGui::EndDisabled();
        }
    }
    endToolbarRow();

    // The auto-warp-loop world list. It belongs to the user: the preset used to
    // rotate through three names compiled into it ("FARM", "BLAZE", "PENJORY"),
    // which warps a bot into worlds nobody configured.
    if (beginCard("world_rotation", "World rotation")) {
        mutedText("Worlds the auto-warp-loop preset cycles through, one per row. "
                  "It needs at least two.");
        if (rotationBotId_ != bot.id()) {
            rotationBotId_ = bot.id();
            rotationWorlds_.clear();
            for (const std::string& name : bot.config().rotationWorlds) {
                if (!rotationWorlds_.empty()) {
                    rotationWorlds_.push_back('\n');
                }
                rotationWorlds_ += name;
            }
        }
        if (textArea("##rotation_worlds", rotationWorlds_, ImVec2(0.0f, 60.0f))) {
            // One door: this writes config_.rotationWorlds, which is what save()
            // serializes, so a later save cannot drop the edit.
            bot.setRotationWorlds(splitChatLines(rotationWorlds_));
        }
        if (ImGui::IsItemDeactivatedAfterEdit() && context.app != nullptr &&
            context.app->bots != nullptr) {
            static_cast<void>(context.app->bots->save());
        }
        propertyRow("worlds", std::to_string(bot.config().rotationWorlds.size()));
    }
    endCard();

    const sylphie::bot::AutomationStats stats = bot.automation()->stats();
    if (beginCard("automation_stats", "Automation")) {
        propertyRow("queued", std::to_string(stats.queued));
        propertyRow("completed", std::to_string(stats.completed));
        propertyRow("failed", std::to_string(stats.failed));
        propertyRow("cancelled", std::to_string(stats.cancelled));
        propertyRow("current", bot.automation()->currentTaskName());
        propertyRow("state", sylphie::bot::toString(bot.automation()->currentTaskState()));
    }
    endCard();

    // Fleet-aware native automation (the shared-registry modules). Toggling one
    // here sets it for this bot only, through the fleet's AutomationConfig, and
    // the bot picks it up on its next tick with no rebuild.
    if (bot.fleet() != nullptr) {
        if (beginCard("fleet_automation", "Fleet automation")) {
            mutedText("Runs natively against the shared fleet registry, so bots "
                      "coordinate instead of colliding.");
            sylphie::bot::AutomationConfig config = bot.fleet()->config();
            const std::vector<std::string> modules = bot.fleetModuleNames();
            if (modules.empty()) {
                mutedText("no fleet modules are attached");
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
                        for (const sylphie::bot::FleetBotView& peer : bot.fleet()->snapshot()) {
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
            const std::vector<sylphie::bot::FleetBotView> peers = bot.fleet()->snapshot();
            propertyRow("fleet size", std::to_string(peers.size()));
        }
        endCard();
    }

    // Pacing (PRD2 F-34). Shown because a user whose bot moves too fast needs
    // to be able to slow it down, and the effective numbers include the jitter
    // they cannot see otherwise.
    if (beginCard("pacing", "Action pacing")) {
        // int copies, not int& onto the uint32_t fields: an int& bound to a
        // uint32_t through a cast is a strict-aliasing violation, and ImGui
        // writes a signed int into it.
        const sylphie::bot::ActionPacer::Settings current = bot.pacer().settings();
        int walkMs = static_cast<int>(current.walkMs);
        int tileMs = static_cast<int>(current.tileMs);
        int chatMs = static_cast<int>(current.chatMs);
        int inventoryMs = static_cast<int>(current.inventoryMs);
        int warpMs = static_cast<int>(current.warpMs);
        int jitterMs = static_cast<int>(current.jitterMs);
        bool changed = false;
        bool committed = false;

        // Dynamic delay is exactly the jitter: "off" is a flat delay, "on" is a
        // random extra in [0, jitter]. A switch rather than a second concept, and
        // not a new feature -- the pacer has done this since F-34.
        bool dynamicDelay = bot.pacer().settings().jitterMs > 0;
        if (ImGui::Checkbox("Dynamic delay (jitter)", &dynamicDelay)) {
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

        changed |= ImGui::SliderInt("##walk_ms", &walkMs, 0, 3000, "walk %d ms");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        changed |= ImGui::SliderInt("##tile_ms", &tileMs, 0, 2000, "tile %d ms");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        changed |= ImGui::SliderInt("##chat_ms", &chatMs, 0, 5000, "chat %d ms");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        changed |= ImGui::SliderInt("##inventory_ms", &inventoryMs, 0, 2000, "drop / wear %d ms");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        // A wider range than the others because the default is three seconds
        // and the useful upper end is a deliberate "rarely" rather than a
        // cosmetic number. Dropping to walk's 3s ceiling would make the default
        // unreachable.
        changed |= ImGui::SliderInt("##warp_ms", &warpMs, 0, 30000, "warp %d ms");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        changed |= ImGui::SliderInt("##jitter_ms", &jitterMs, 0, 2000, "jitter 0-%d ms");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        if (changed) {
            sylphie::bot::ActionPacer::Settings pacing = current;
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
        propertyRow("allowed", std::to_string(bot.pacer().allowed()));
        propertyRow("refused", std::to_string(bot.pacer().refused()));
        propertyRow("last delay", std::to_string(bot.pacer().lastDelayMs()) + " ms");
        if (bot.pacer().refused() > 0) {
            mutedText("Refused actions are waiting, not failing.");
        }
    }
    endCard();

    // Chat spammer (owner request 2026-10-19). Values persist per bot; *running*
    // is session state, so nothing is sent until Start is pressed — the same rule
    // as `bots.auto_start`.
    if (beginCard("chat_spam", "Chat spammer")) {
        mutedText("Repeats these lines in chat, one per row. The per-bot chat "
                  "pacing still applies, so the interval is a floor.");
        // Seeded once per bot: rewriting the field every frame would fight the
        // user's cursor, the same reason the proxy fields are seeded once.
        if (chatSpamBotId_ != bot.id()) {
            chatSpamBotId_ = bot.id();
            chatSpamTask_.reset();
            chatSpamStatus_.clear();
            const sylphie::bot::BotConfig::ChatSpamSettings& stored = bot.config().chatSpam;
            chatSpamIntervalMs_ = static_cast<int>(stored.intervalMs);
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
        changed |= ImGui::SliderInt("##spam_interval", &chatSpamIntervalMs_, 500, 60000, "every %d ms");
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        changed |= textArea("##spam_messages", chatSpamMessages_, ImVec2(0.0f, 72.0f));
        committed |= ImGui::IsItemDeactivatedAfterEdit();
        if (changed) {
            sylphie::bot::BotConfig::ChatSpamSettings settings = bot.config().chatSpam;
            settings.intervalMs = static_cast<uint32_t>(std::max(chatSpamIntervalMs_, 500));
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
            if (ImGui::Button("Start", ImVec2(70.0f, 0.0f))) {
                const std::vector<std::string> lines = splitChatLines(chatSpamMessages_);
                if (lines.empty()) {
                    chatSpamStatus_ = "type at least one line first";
                    chatSpamStatusKind_ = StatusKind::Warning;
                } else if (!bot.hasWorld()) {
                    // Chat has nowhere to go without a world, and the task's
                    // start() refuses it. Say so here rather than queueing a
                    // task that will fail on its first tick.
                    chatSpamStatus_ = "the bot needs to be in a world";
                    chatSpamStatusKind_ = StatusKind::Warning;
                } else {
                    auto task = std::make_shared<sylphie::bot::ChatSpamTask>(
                        lines, static_cast<uint32_t>(std::max(chatSpamIntervalMs_, 500)));
                    const core::Status queued = bot.automation()->enqueue(task);
                    if (queued.isOk()) {
                        chatSpamTask_ = std::move(task);
                        chatSpamBotId_ = bot.id();
                        chatSpamStatus_ = "queued";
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
            if (ImGui::Button("Stop", ImVec2(70.0f, 0.0f))) {
                // Cancel this task only. `cancelAll()` would also stop whatever
                // the user is farming beside it.
                chatSpamTask_->requestStop();
                chatSpamTask_.reset();
                chatSpamStatus_ = "stopping";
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
        mutedText("A warp cancels running automation, so the spammer stops with it.");
    }
    endCard();
}

void BotDetailPanel::drawAutoPlant(sylphie::bot::Bot& bot) {
    // Seeds only, and only seeds the bot is actually carrying. Auto-plant puts a
    // seed in the ground and the engine refuses anything else, so a picker that
    // offered blocks would be a button that cannot work -- and the tab used to
    // hardcode item 16 (Grass, a foreground block) with no picker at all.
    sectionHeader("Seed", "auto plant only plants seeds");
    const sylphie::game::ItemDatabase* catalogue = bot.items();
    if (catalogue == nullptr) {
        emptyState("item catalogue unavailable", "seeds cannot be told apart without items.dat");
        return;
    }
    std::vector<sylphie::game::Inventory::Entry> seeds;
    for (const sylphie::game::Inventory::Entry& entry : bot.inventory().entries()) {
        const sylphie::game::ItemDefinition* definition = catalogue->find(entry.id);
        if (definition != nullptr && definition->isSeedItem()) {
            seeds.push_back(entry);
        }
    }
    if (seeds.empty()) {
        emptyState("no seeds in the bag",
                   "auto plant has nothing to put in the ground; buy or harvest some");
        return;
    }

    DataTable table("##plant_seeds",
                    {{"Seed", 0.0f, true, true, false, false},
                     {"Count", 70.0f, false, true, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_SizingFixedFit);
    if (table.begin()) {
        for (const sylphie::game::Inventory::Entry& entry : seeds) {
            ImGui::PushID(static_cast<int>(entry.id));
            if (table.nextRow()) {
                const float nameWidth = table.nextColumn(0);
                const std::string name = catalogue->nameOf(entry.id);
                const std::string shown =
                    ellipsize(name.empty() ? ("unknown seed #" + std::to_string(entry.id)) : name,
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

    // The bag is live and the selection is an id: a seed that was dropped or
    // planted away since it was clicked is no longer plantable, so say so rather
    // than queue a task that ends on its first tick.
    const auto chosen = std::find_if(
        seeds.begin(), seeds.end(),
        [&](const sylphie::game::Inventory::Entry& e) { return e.id == plantSeedId_; });
    if (chosen == seeds.end()) {
        mutedText("select a seed above; nothing is planted until you do");
        return;
    }

    if (beginToolbarRow("plant_actions")) {
        if (ImGui::Button("Plant", ImVec2(80.0f, 0.0f))) {
            const core::Status status = bot.automation()->enqueue(
                std::make_shared<sylphie::bot::ReplantTask>(chosen->id, 1, 110));
            if (status.isOk()) {
                plantStatus_ = "planting " + catalogue->nameOf(chosen->id);
                plantStatusKind_ = StatusKind::Success;
            } else {
                plantStatus_ = status.error().toString();
                plantStatusKind_ = StatusKind::Warning;
            }
        }
        setTooltip("Harvest what is ready and put this seed back on every empty tile");
    }
    endToolbarRow();
    if (!plantStatus_.empty()) {
        coloredText(plantStatus_, plantStatusKind_);
    }
    // A 3x3 square around the bot: the task's loop is `-radius..+radius`, so
    // radius 1 is nine tiles and radius 6 was a 13x13 sweep. The task clamps this
    // too; the caption says what actually runs.
    mutedText("Plants " + catalogue->nameOf(chosen->id) +
              " on every empty tile with a farmable background in the 3x3 square around the "
              "bot, and stops when the seeds run out.");
}

void BotDetailPanel::drawAutoFishing(sylphie::bot::Bot& bot, PanelContext& context) {
    // The bait is any item in the bag, not a whitelist: the client sends the
    // clicked item as the tile action's `value` and the server decides what is a
    // bait, so an id list here could only refuse a real bait the catalogue does
    // not label as one (gtools auto_fish reads the id out of the client's own
    // click for exactly this reason). The tile is the user's, because only they
    // know where the water is.
    const sylphie::game::ItemDatabase* catalogue = bot.items();
    sylphie::bot::BotConfig::AutoFishSettings settings = bot.config().autoFish;
    bool changed = false;

    if (beginCard("autofish", "Auto fishing")) {
        mutedText("Throw bait at a water tile; when a fish takes it, click the same tile again.");

        const std::vector<sylphie::game::Inventory::Entry> bait = bot.inventory().entries();
        if (bait.empty()) {
            emptyState("no items in the bag", "there is nothing to throw at the water yet");
        } else {
            DataTable table("##fish_bait",
                            {{"Bait", 0.0f, true, true, false, false},
                             {"Count", 70.0f, false, true, false, true}},
                            ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                                ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY);
            if (table.begin(ImVec2(0.0f, 150.0f))) {
                for (const sylphie::game::Inventory::Entry& entry : bait) {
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
        ImGui::SetNextItemWidth(90.0f);
        if (ImGui::InputInt("##fish_x", &tileX)) {
            settings.tileX = tileX < 0 ? -1 : tileX;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("X");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        if (ImGui::InputInt("##fish_y", &tileY)) {
            settings.tileY = tileY < 0 ? -1 : tileY;
            changed = true;
        }
        ImGui::SameLine();
        ImGui::TextUnformatted("Y  water tile");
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
        if (ImGui::Button(running ? "Stop" : "Start", ImVec2(90.0f, 0.0f))) {
            if (running) {
                const core::Status stopped = bot.automation()->cancelTaskNamed("auto-fish");
                fishStatus_ = stopped.isOk() ? "stopped" : stopped.error().toString();
                fishStatusKind_ = stopped.isOk() ? StatusKind::Idle : StatusKind::Error;
            } else {
                const auto built = sylphie::bot::PresetLibrary::build("auto-fish", bot);
                if (built.hasError()) {
                    fishStatus_ = built.error().toString();
                    fishStatusKind_ = StatusKind::Warning;
                } else {
                    core::Status queued = core::Status::ok();
                    for (const sylphie::bot::TaskPtr& task : built.value()) {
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
        ImGui::EndDisabled();
        if (!settings.configured()) {
            ImGui::SameLine();
            mutedText("pick a bait and a water tile first");
        }
        if (!fishStatus_.empty()) {
            coloredText(fishStatus_, fishStatusKind_);
        }
        mutedText("The cast and the reel are the same click, so both ride the tile pacer. A new "
                  "bait or tile applies the next time you press Start.");
    }
    endCard();
}

void BotDetailPanel::drawReachGrids(sylphie::bot::Bot& bot) {
    // One 3x3 grid: the nine tiles around the bot, any subset selected.
    //
    // This replaces the old pair of widgets -- a 9x9 grid that picked an
    // auto-collect *radius* and a 3x2 grid that picked a place-and-break
    // *reach*. A radius is not a position: "reach two tiles up" cannot name the
    // tile a place-and-break acts on. The collect radius is the ring on the
    // AutoFarm card now; this grid is the positions, and a click toggles one
    // cell, so a user can farm a shape rather than a single tile.
    constexpr int kGrid = 3;
    constexpr float kCell = 28.0f;

    const uint16_t mask = bot.placeBreakMask();
    std::vector<GridCell> cells;
    cells.reserve(static_cast<size_t>(kGrid) * static_cast<size_t>(kGrid));
    for (int row = 0; row < kGrid; ++row) {
        for (int column = 0; column < kGrid; ++column) {
            GridCell cell;
            // value is the cell's flat index, and reachGrid() writes it back on
            // click; the click handler below toggles that cell's bit.
            cell.value = row * kGrid + column;
            cell.enabled = true;
            cell.lit = (mask & (1u << cell.value)) != 0;
            // The middle is the bot's own tile; it is the anchor the other eight
            // are read from.
            cell.anchor = row == 1 && column == 1;
            cell.tooltip = (row == 1 && column == 1) ? "the bot's own tile"
                                                     : "place and break here";
            cells.push_back(std::move(cell));
        }
    }

    if (beginCard("reach", "Place and break position")) {
        mutedText("Toggle the tiles this bot places and breaks, in the 3x3 square around it.");
        int clicked = -1;
        if (reachGrid("place_break_pos", cells, kGrid, clicked, kCell)) {
            bot.togglePlaceBreakCell(clicked % kGrid, clicked / kGrid);
        }
        const uint16_t shown = bot.placeBreakMask();
        int count = 0;
        for (uint16_t bit = shown; bit != 0; bit >>= 1) {
            count += bit & 1u;
        }
        mutedText(count == 0 ? "No tiles selected."
                             : std::to_string(count) + (count == 1 ? " tile selected." : " tiles selected."));
    }
    endCard();
}

void BotDetailPanel::drawLogs(sylphie::bot::Bot& bot, PanelContext& context) {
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
    static const char* kLogLabels[] = {"All", "World", "System", "Packets"};
    const int pickedLogTab = drawTabRow("##botdetail_logtabs", nullptr, kLogLabels, 4, logTab_, 34.0f);
    if (pickedLogTab >= 0) {
        logTab_ = pickedLogTab;
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    const bool worldView = logTab_ == 1;
    const bool packetView = logTab_ == 3;
    std::vector<sylphie::bot::BotLogRecord> records;
    if (packetView) {
        records = bot.packetRecords();
    } else {
        if (logTab_ == 0 || worldView) {
            records = bot.gameLogRecords();
        }
        if (logTab_ == 0 || !worldView) {
            std::vector<sylphie::bot::BotLogRecord> system = bot.logRecords();
            records.insert(records.end(), system.begin(), system.end());
            if (logTab_ == 0) {
                // Each ring is already in time order, so a stable sort keeps lines
                // that share a timestamp in the order they actually happened.
                std::stable_sort(records.begin(), records.end(),
                                 [](const sylphie::bot::BotLogRecord& a,
                                    const sylphie::bot::BotLogRecord& b) { return a.time < b.time; });
            }
        }
    }

    // Which frames the wire view keeps. Its own row above the console rather than
    // in the toolbar, because these filter what is captured rather than what is
    // shown, and a reader who has not opened this view yet is the one who needs
    // to see them.
    if (packetView) {
        sylphie::bot::BotConfig config = bot.config();
        bool gatesChanged = false;
        gatesChanged |= ImGui::Checkbox("Show VariantList", &config.packetLog.variantList);
        setTooltip("A ServerHello, and the arguments of a CallFunction decoded one per "
                   "line. This is the half a packet view exists for.");
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Generic Text", &config.packetLog.genericText);
        setTooltip("netid 2, and 7 (ClientLogRequest): the NUL terminated pipe text the "
                   "client and the server exchange as verbs.");
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Game Message", &config.packetLog.gameMessage);
        setTooltip("netid 3: the same shape as generic text, on the channel the game uses "
                   "for things the player is meant to see.");
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Update Packet", &config.packetLog.updatePacket);
        setTooltip("netid 4: the 56 byte header. Tile actions, player moves, pings and "
                   "every CallFunction travel in this one.");
        ImGui::SameLine();
        gatesChanged |= ImGui::Checkbox("Show Track Packet", &config.packetLog.trackPacket);
        setTooltip("netid 6: music and sound cues. Loud in a busy world, so worth being "
                   "able to turn off on its own.");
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
        }
        ImGui::SameLine();
        if (ImGui::Button("Copy", ImVec2(66.0f, 0.0f))) {
            // Copies exactly what the view shows: same severity and text filter,
            // so "the lines you can see" means one thing for the eye and the
            // clipboard. The full text is also in the global Console, which has
            // its own Copy and Export.
            std::string text;
            for (const sylphie::bot::BotLogRecord& record : records) {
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
        ImGui::Checkbox("Auto scroll", &logAutoScroll_);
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

    mutedText(std::to_string(records.size()) +
              (packetView ? " frame(s) captured"
                          : worldView ? " game message(s) for this bot"
                                      : logTab_ == 0 ? " line(s) for this bot"
                                                     : " record(s) for this bot"));
    ImGui::Separator();

    const Palette p = palette();
    ImGui::PushStyleColor(ImGuiCol_ChildBg,
                          ImVec4(p.editorBg[0], p.editorBg[1], p.editorBg[2], 1.0f));
    if (ImGui::BeginChild("##botlog", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders)) {
        pushMono();
        const ImVec4 timeColor(p.editorGutter[0], p.editorGutter[1], p.editorGutter[2], 1.0f);
        for (const sylphie::bot::BotLogRecord& record : records) {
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
}

} // namespace sylphie::ui
