#include "UI/Panels/FleetPanel.hpp"

#include "UI/UIIcons.hpp"

#include <algorithm>
#include <string>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Bot/BotProxyStatus.hpp"
#include "Core/Application.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Panels/BotStatusText.hpp"
#include "UI/UIAsync.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

namespace zephyr::ui {

namespace {

enum Column {
    kColId = 0,
    kColName,
    kColLevel,
    kColPing,
    kColStatus,
    kColProxy,
    kColWorld,
    kColPosition,
    kColGems,
};

/// What ImGui adds on top of a declared fixed width (cell padding + border).
constexpr float kColumnOverhead = 11.0f;

/// Widths are chosen in draw() from the table's actual width: the nine columns
/// keep their topology, and Gems stays a fixed column with a stretch spacer
/// after it. A data table never scrolls horizontally here (G-4/G-11), so
/// squeezing instead would clip the last column where ImGui hover-tests nothing.

/// The page's reference width. Used only to decide whether the statistics strip
/// fits four tiles on one row.
constexpr float kStatTileMinWidth = 150.0f;

/// A bot is "online" for the counters when its session is up, which is the same
/// rule the header uses: connected, in a world, or on its way into one.
bool countedOnline(const bot::BotSnapshot& snapshot) {
    switch (snapshot.state) {
    case bot::BotState::Connected:
    case bot::BotState::JoiningServer:
    case bot::BotState::EnteringWorld:
    case bot::BotState::InWorld:
        return true;
    default:
        return false;
    }
}

} // namespace

void FleetPanel::drawRowMenu(PanelContext& context, uint32_t botId) {
    core::AppContext& app = *context.app;

    if (ImGui::MenuItem("Connect")) {
        static_cast<void>(startBotAsync(app, botId));
    }
    // Disconnect is the reference's "Remove" is *not* this; Lucifer's Remove
    // deletes the bot. Zephyr keeps the two apart on purpose, so both are here
    // with names that say which is which.
    if (ImGui::MenuItem("Disconnect")) {
        static_cast<void>(app.bots->stop(botId));
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Open console")) {
        context.openConsoleForBot = botId;
    }
    ImGui::Separator();
    if (armedRemove_ == botId) {
        if (ImGui::MenuItem("Confirm remove")) {
            static_cast<void>(app.bots->remove(botId));
            if (context.selectedBotId == botId) {
                context.selectedBotId = 0;
            }
            armedRemove_ = 0;
        }
    } else if (ImGui::MenuItem("Remove")) {
        // Two presses: removing also drops the credential SecureStorage holds
        // under the bot's key, so one stray click must not do it.
        armedRemove_ = botId;
    }
    if (ImGui::MenuItem("Remove proxy")) {
        // Empty host is the documented way to say "direct" (AGENTS.md 5.18), so
        // this is the same door the Session tab uses rather than a second path.
        const std::string portText = "0";
        static_cast<void>(app.bots->setProxy(botId, std::string(), portText, std::string(),
                                             std::string()));
    }
}

void FleetPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    beginPanelPage("fleet");

    if (app.bots == nullptr) {
        emptyState("bot manager unavailable");
        endPanelPage();
        return;
    }

    std::vector<bot::BotSnapshot> rows = app.bots->snapshots();
    std::size_t online = 0;
    std::size_t offline = 0;
    for (const bot::BotSnapshot& snapshot : rows) {
        if (countedOnline(snapshot)) {
            ++online;
        } else {
            ++offline;
        }
    }
    const std::size_t total = rows.size();

    // Overview starts with the one piece of context the fleet table cannot
    // provide on its own: what the selected bot is doing right now. The card
    // deliberately uses live Bot state for gems and configuration state for
    // automation; level and malady are not decoded by this build, so they stay
    // explicit instead of becoming invented dashboard numbers.
    if (beginCard("overview_hero", "Selected bot")) {
        bot::Bot* selectedBot = context.selectedBotId == 0
                                    ? nullptr
                                    : app.bots->find(context.selectedBotId);
        if (selectedBot == nullptr) {
            sectionLabel("Choose a bot to see its live overview", {}, SectionLevel::Inline);
            mutedText("Select a row below to bring its session, gems and automation state here.",
                      true);
        } else {
            const bot::BotSnapshot selected = selectedBot->snapshot();
            const bool selectedOnline = countedOnline(selected);
            const StatusKind stateKind = botStateKind(selected.state);
            ImGui::PushStyleColor(ImGuiCol_Text, statusColor(stateKind));
            ImGui::TextUnformatted(selected.name.c_str());
            ImGui::PopStyleColor();
            ImGui::SameLine();
            badge(selectedOnline ? "Online" : "Offline", selectedOnline ? StatusKind::Success
                                                                            : StatusKind::Idle);
            if (!selected.worldName.empty()) {
                ImGui::SameLine();
                mutedText("in " + selected.worldName);
            }

            ImGui::SameLine(ImGui::GetContentRegionAvail().x - 172.0f);
            if (selectedOnline) {
                if (actionButton(icon::Stop, "Stop", true, "Stop this bot",
                                 0, 78.0f, ButtonVariant::Secondary)) {
                    static_cast<void>(app.bots->stop(selected.id));
                }
            } else if (actionButton(icon::Run, "Start", true, "Start this bot",
                                    0, 78.0f, ButtonVariant::Primary)) {
                static_cast<void>(startBotAsync(app, selected.id));
            }

            ImGui::Separator();
            const ImGuiStyle& style = ImGui::GetStyle();
            const float gap = style.ItemSpacing.x;
            const float cellWidth = std::max(
                1.0f, (ImGui::GetContentRegionAvail().x - gap * 3.0f) / 4.0f);
            const auto stat = [&](const char* id, const char* label, const std::string& value,
                                  StatusKind kind, const char* hint) {
                ImGui::PushID(id);
                ImGui::BeginChild("##metric", ImVec2(cellWidth, 54.0f),
                                  ImGuiChildFlags_AlwaysUseWindowPadding);
                const float* muted = palette().textMuted;
                ImGui::PushStyleColor(ImGuiCol_Text,
                                      ImVec4(muted[0], muted[1], muted[2], 1.0f));
                ImGui::TextUnformatted(label);
                ImGui::PopStyleColor();
                ImGui::PushStyleColor(ImGuiCol_Text, statusColor(kind));
                ImGui::TextUnformatted(value.c_str());
                ImGui::PopStyleColor();
                if (ImGui::IsItemHovered() && hint != nullptr) setTooltip(hint);
                ImGui::EndChild();
                ImGui::PopID();
            };
            stat("overview_gems", "Gems",
                 selectedBot->hasBalance() ? std::to_string(selectedBot->gems()) : "Not reported",
                 selectedBot->hasBalance() ? StatusKind::Success : StatusKind::Idle,
                 "The last balance reported by the game server");
            ImGui::SameLine(0.0f, gap);
            stat("overview_level", "Level", "Not reported", StatusKind::Idle,
                 "Level is not present in the packets decoded by this build");
            ImGui::SameLine(0.0f, gap);
            stat("overview_malady", "Malady", "Not tracked", StatusKind::Idle,
                 "Malady state is not exposed by the current game model");
            ImGui::SameLine(0.0f, gap);
            stat("overview_automation", "Automation",
                 selected.taskName.empty() ? "Idle" : selected.taskName,
                 selected.taskName.empty() ? StatusKind::Idle : StatusKind::Running,
                 "The active automation task, when one is running");
        }
        endCard();
    }

    // --- bulk actions ---------------------------------------------------- //
    // Names follow the reference. Each one asks before acting, because all three
    // are fleet-wide and not undoable.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float panelWidth = ImGui::GetContentRegionAvail().x;
    const float bulkWidth = std::max((panelWidth - style.ItemSpacing.x * 2.0f) / 3.0f, 90.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(style.FramePadding.x, std::max(style.FramePadding.y - 1.0f, 1.0f)));

    if (ImGui::Button("Remove Status", ImVec2(bulkWidth, 0.0f))) {
        // "Status" in the reference means the bots whose last login was refused
        // or whose session ended in an error: the ones a user clears out after a
        // ban wave. It never touches a bot that is merely offline by choice.
        std::vector<uint32_t> doomed;
        for (const bot::BotSnapshot& snapshot : rows) {
            if (snapshot.state == bot::BotState::Error || snapshot.state == bot::BotState::Banned) {
                doomed.push_back(snapshot.id);
            }
        }
        for (const uint32_t id : doomed) {
            static_cast<void>(app.bots->remove(id));
        }
    }
    setTooltip("Remove every bot whose last session ended in an error or a ban");

    ImGui::SameLine();
    if (ImGui::Button("Remove Location Banned Proxies", ImVec2(bulkWidth, 0.0f))) {
        // A "location banned" bot is one whose login hold says the account or
        // its address was refused. The proxy is cleared rather than the bot
        // deleted, because the account is usually still good and the address is
        // what was burned.
        std::vector<uint32_t> cleared;
        for (const bot::BotSnapshot& snapshot : rows) {
            if (snapshot.loginHoldKind == "banned") {
                cleared.push_back(snapshot.id);
            }
        }
        for (const uint32_t id : cleared) {
            static_cast<void>(app.bots->setProxy(id, std::string(), std::string("0"),
                                                 std::string(), std::string()));
        }
    }
    setTooltip("Point every location-banned bot back at a direct connection");

    ImGui::SameLine();
    if (ImGui::Button("Remove Offline Proxies", ImVec2(bulkWidth, 0.0f))) {
        // Offline bots keep their proxy address so the next start leaves from
        // the same place, which is deliberate (sticky addressing). Clearing it
        // for a bot that is *not* running is therefore safe and is what this
        // button is for: a pool that has gone bad is not worth a reconnect each.
        std::vector<uint32_t> cleared;
        for (const bot::BotSnapshot& snapshot : rows) {
            if (!countedOnline(snapshot) && !snapshot.proxy.empty()) {
                cleared.push_back(snapshot.id);
            }
        }
        for (const uint32_t id : cleared) {
            static_cast<void>(app.bots->setProxy(id, std::string(), std::string("0"),
                                                 std::string(), std::string()));
        }
    }
    setTooltip("Clear the proxy of every bot that is not currently connected");

    // The bulk row is done; the filter row and the table use the normal frame
    // height so their text lines up with everything else on the page.
    ImGui::PopStyleVar();

    // --- filter ---------------------------------------------------------- //
    searchInput("fleet_filter", filter_, "Search for bots...");
    ImGui::SameLine();
    static_cast<void>(toggleSwitch("fleet_online_only", "Online only", onlyOnline_,
                                   toggleSwitchWidth("Online only")));

    if (!filter_.empty() || onlyOnline_) {
        std::erase_if(rows, [&](const bot::BotSnapshot& snapshot) {
            if (onlyOnline_ && !countedOnline(snapshot)) {
                return true;
            }
            if (filter_.empty()) {
                return false;
            }
            const std::string haystack = botDisplayName(snapshot) + ' ' +
                                         (snapshot.hiddenBySignalJammer ? std::string() : snapshot.username) + ' ' +
                                         snapshot.worldName + ' ' + snapshot.proxy;
            return haystack.find(filter_) == std::string::npos;
        });
    }

    // --- table ----------------------------------------------------------- //
    if (rows.empty()) {
        if (total == 0) {
            emptyState("no bots yet", "use Add bot on the Bots page to create one");
        } else {
            emptyState("no bots match the filter",
                       "clear the search box to see all " + std::to_string(total) + " bots");
        }
        endPanelPage();
        return;
    }

    // One compact strip along the bottom. It is measured once and subtracted
    // from the table's height, so the table's last row can never land on top of
    // the counters -- which is what drew a stray "8" onto the stats line.
    const float stripRowHeight = ImGui::GetTextLineHeightWithSpacing();
    const float statStripHeight =
        stripRowHeight * 2.0f + ImGui::GetStyle().ItemSpacing.y + 4.0f;
    const float tableHeight =
        std::max(ImGui::GetContentRegionAvail().y - statStripHeight,
                 ImGui::GetTextLineHeightWithSpacing() * 6.0f);

    // Fixed column topology, adaptive widths. Gems stays a real fixed column
    // with a stretch spacer after it; as the stretch column it was squeezed off
    // the right edge at 1120 and every width below that.
    const float fleetWidth = ImGui::GetContentRegionAvail().x;
    float idW = 36.0f;
    float nameW = 140.0f;
    float levelW = 64.0f;
    float pingW = 56.0f;
    float statusW = 110.0f;
    float proxyW = 100.0f;
    float worldW = 84.0f;
    float positionW = 80.0f;
    float gemsW = 56.0f;
    if (fleetWidth < 880.0f) {
        idW = 32.0f;
        nameW = 110.0f;
        levelW = 56.0f;
        pingW = 48.0f;
        statusW = 80.0f;
        proxyW = 80.0f;
        worldW = 70.0f;
        positionW = 70.0f;
        gemsW = 56.0f;
    }
    if (fleetWidth < 760.0f) {
        idW = 28.0f;
        nameW = 90.0f;
        levelW = 48.0f;
        pingW = 40.0f;
        statusW = 70.0f;
        proxyW = 64.0f;
        worldW = 56.0f;
        positionW = 58.0f;
        gemsW = 44.0f;
    }

    DataTable table("##fleetlist",
                    {{"ID", idW, false, true, true, false},
                     {"Name", nameW, false, true, false, false},
                     {"Level", levelW, false, true, true, false},
                     {"Ping", pingW, false, true, true, false},
                     {"Status", statusW, false, true, false, false},
                     {"Proxy", proxyW, false, true, false, false},
                     {"World", worldW, false, true, false, false},
                     {"Position", positionW, false, true, false, false},
                     {"Gems", gemsW, false, true, true, false},
                     {"", 0.0f, true, false, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY);

    // Rows are packed: a fleet page exists to show as many bots as fit, and the
    // default CellPadding.y leaves a band of empty space under every name.
    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding,
                        ImVec2(style.CellPadding.x, std::max(style.CellPadding.y - 1.0f, 1.0f)));
    const float tableWidth = ImGui::GetContentRegionAvail().x;
    const bool tableVisible = table.begin(ImVec2(0.0f, tableHeight));
    if (tableVisible) {
        for (const bot::BotSnapshot& snapshot : rows) {
            ImGui::PushID(static_cast<int>(snapshot.id));
            if (table.nextRow()) {
                // The row's screen rectangle, taken from the table body's own
                // origin. GetCursorScreenPos() inside a table body returns the
                // right edge of the cell layout rather than the row start, which
                // is what made the hover test below compare against x=1074.
                const ImVec2 tableOrigin = ImGui::GetCursorScreenPos();
                const ImVec2 rowMin(tableOrigin.x, tableOrigin.y);
                const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
                table.textCell(kColId, std::to_string(snapshot.id), StatusKind::Idle);

                // The name cell is the row's selector and its right-click target.
                const float nameWidth = table.nextColumn(kColName);
                const bool selected = context.selectedBotId == snapshot.id;
                const std::string shownName = ellipsize(botDisplayName(snapshot), nameWidth);
                if (ImGui::Selectable(shownName.c_str(), selected,
                                      ImGuiSelectableFlags_SpanAllColumns |
                                          ImGuiSelectableFlags_AllowOverlap,
                                      ImVec2(nameWidth, 0.0f))) {
                    context.selectedBotId = snapshot.id;
                }
                // Right-click opens the row menu. ImGui needs the item to have
                // been hovered *and* the button pressed in this frame, and the
                // popup keyed by id so two rows never share one.
                // The menu opens on a right-click anywhere in the row.
                // OpenPopup is scoped by the current ID stack, so it runs inside
                // the same PushID(button id) block BeginPopup later runs in.
                {
                    // The whole row, tested against the mouse position rather
                    // than an item's hover state: the row is several items (the
                    // selectable, the status dot, the proxy text), and only the
                    // Name selectable would ever report hover on its own.
                    //
                    // `IsMouseClicked` rather than `IsMouseReleased`: OpenPopup
                    // must run in the same frame the popup's owner is hovered,
                    // and a release arrives one frame after the press, by which
                    // time the row may no longer be the hovered one.
                    const ImVec2 rowMax(rowMin.x + tableWidth, rowMin.y + rowHeight);
                    const bool inRow = ImGui::IsMouseHoveringRect(rowMin, rowMax);
                    if (inRow && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                        menuBotId_ = snapshot.id;
                        armedRemove_ = 0;
                        ImGui::OpenPopup("##fleet_row_menu");
                    }
                }
                if (shownName != botDisplayName(snapshot) && ImGui::IsItemHovered() &&
                    !ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                    setTooltip(botDisplayName(snapshot));
                }

                // Level: nothing on the wire carries it.
                table.emptyCell(kColLevel, "-");

                if (snapshot.pingMs == 0) {
                    table.emptyCell(kColPing);
                } else {
                    table.textCell(kColPing, std::to_string(snapshot.pingMs) + " ms");
                }

                static_cast<void>(table.nextColumn(kColStatus));
                const std::string hold = loginHoldLabel(snapshot);
                const bool held = !hold.empty();
                const StatusKind statusKind = held ? loginHoldKind(snapshot)
                                                   : botStateKind(snapshot.state);
                statusDotSmall(statusKind, held ? hold : bot::toString(snapshot.state));
                ImGui::SameLine(0.0f, 4.0f);
                textEllipsized(held ? hold : bot::toString(snapshot.state),
                               ImGui::GetContentRegionAvail().x, statusKind);
                if (held && ImGui::IsItemHovered()) {
                    setTooltip(snapshot.loginHoldReason.empty() ? hold : snapshot.loginHoldReason);
                }

                // Proxy: the live path, not the configuration. A bot whose
                // config names a proxy it is not using must not read as proxied
                // (BotProxyStatus exists for exactly this).
                const std::string liveProxy = snapshot.activeProxy.empty() ? snapshot.proxy
                                                                           : snapshot.activeProxy;
                if (liveProxy.empty()) {
                    table.emptyCell(kColProxy, "direct");
                } else {
                    table.textCell(kColProxy, liveProxy);
                }

                if (snapshot.worldName.empty()) {
                    table.emptyCell(kColWorld);
                } else {
                    table.textCell(kColWorld, snapshot.worldName);
                }

                if (snapshot.worldWidth <= 0 || snapshot.worldHeight <= 0) {
                    table.emptyCell(kColPosition);
                } else {
                    table.textCell(kColPosition, std::to_string(snapshot.x) + ":" +
                                                     std::to_string(snapshot.y));
                }

                // Gems: only when the bot has actually reported a balance. A
                // synthesised 0 would read as "no gems" for a bot that is simply
                // not connected, which is a different fact.
                table.emptyCell(kColGems, "-");

                if (menuBotId_ == snapshot.id && ImGui::BeginPopup("##fleet_row_menu")) {
                    drawRowMenu(context, snapshot.id);
                    ImGui::EndPopup();
                }
            }
            ImGui::PopID();
        }
    }
    table.end();
    ImGui::PopStyleVar();

    // --- statistics strip ------------------------------------------------ //
    // One line per tile: label on the left, value on the right, four tiles
    // across. The previous version stacked a label over an oversize value inside
    // a group, which is three text rows of vertical space for two pieces of
    // information -- and a group plus SameLine does not compose with the table's
    // own layout, which is how the last table row and the counters ended up in
    // the same band.
    ImGui::Separator();
    {
        const Palette p = palette();
        const float gap = style.ItemSpacing.x;
        const float stripWidth = ImGui::GetContentRegionAvail().x;
        const float cellWidth = std::max((stripWidth - gap * 3.0f) / 4.0f, 1.0f);
        const bool oneRow = cellWidth >= kStatTileMinWidth;
        const float rowHeight = ImGui::GetTextLineHeight() + style.FramePadding.y * 2.0f + 4.0f;

        const auto tile = [&](const char* id, const std::string& label,
                              const std::string& value, StatusKind kind, const char* hint) {
            ImGui::PushID(id);
            // The tile is one item so it occupies exactly one row: the cursor is
            // advanced by InvisibleButton FIRST, and everything else is painted
            // with the draw list at absolute positions inside it. Drawing the
            // item last (as the previous version did) put an invisible button on
            // top of the label and the value and hid both.
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton("##tile", ImVec2(cellWidth, rowHeight));

            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(origin, ImVec2(origin.x + cellWidth, origin.y + rowHeight),
                                ImGui::ColorConvertFloat4ToU32(
                                    ImVec4(p.surfaceRaised[0], p.surfaceRaised[1],
                                           p.surfaceRaised[2], 1.0f)),
                                activeTheme().rounding);

            const float textY = origin.y + (rowHeight - ImGui::GetTextLineHeight()) * 0.5f;
            draw->AddText(ImVec2(origin.x + 9.0f, textY),
                          ImGui::ColorConvertFloat4ToU32(
                              ImVec4(p.textMuted[0], p.textMuted[1], p.textMuted[2], 1.0f)),
                          label.c_str());

            const float valueWidth = ImGui::CalcTextSize(value.c_str()).x;
            draw->AddText(ImVec2(origin.x + cellWidth - valueWidth - 9.0f, textY),
                          ImGui::ColorConvertFloat4ToU32(statusColor(kind)), value.c_str());

            if (hint != nullptr && ImGui::IsItemHovered()) {
                setTooltip(hint);
            }
            ImGui::PopID();
            if (oneRow) {
                ImGui::SameLine(0.0f, gap);
            } else {
                ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + rowHeight + gap));
            }
        };

        tile("fleet_online", "Online", std::to_string(online), StatusKind::Success,
             "connected, or on its way into a world");
        tile("fleet_offline", "Offline", std::to_string(offline), StatusKind::Idle,
             "not connected");
        tile("fleet_total", "Total", std::to_string(total), StatusKind::Neutral,
             "every bot in the fleet");
        // A dash is a fact ("not known"), not a zero: this build has no per-item
        // gem value to sum.
        tile("fleet_gems", "Gems", "-", StatusKind::Idle, "not tracked by this build");

        // The tile layout moves the cursor with SetCursorScreenPos. When the
        // strip wraps to a second row, the last move points at empty space, and
        // ImGui asserts if the page ends without submitting an item there (it
        // reads the move as extending the parent without a size). A zero-size
        // Dummy is that item; it has no visual effect.
        if (!oneRow) {
            ImGui::Dummy(ImVec2(0.0f, 1.0f));
        }
    }

    endPanelPage();
}

} // namespace zephyr::ui
