#include "UI/Panels/FleetPanel.hpp"

#include "UI/UIIcons.hpp"
#include "UI/PanelSettings.hpp"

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
    kColMalady,
};

/// The page's reference width. Used only to decide whether the statistics strip
/// fits four tiles on one row.
constexpr float kStatTileMinWidth = 150.0f;

std::string compactGems(uint64_t gems) {
    if (gems >= 1000000) return formatCount(gems);
    if (gems >= 1000) return std::to_string(gems / 1000) + "K";
    return std::to_string(gems);
}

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

    if (!settingsSeeded_) {
        // The filter is a view preference, but it is still a preference: it is
        // read from the file once, so the page opens the way it was left.
        onlyOnline_ = configBool(app, "ui.fleet_online_only", onlyOnline_);
        settingsSeeded_ = true;
    }

    if (app.bots == nullptr) {
        emptyState("bot manager unavailable");
        endPanelPage();
        return;
    }

    std::vector<bot::BotSnapshot> rows = app.bots->snapshots();
    std::size_t online = 0;
    std::size_t offline = 0;
    uint64_t totalGems = 0;
    bool hasGemBalance = false;
    for (const bot::BotSnapshot& snapshot : rows) {
        if (snapshot.hasGemBalance) {
            totalGems += snapshot.gems;
            hasGemBalance = true;
        }
        if (countedOnline(snapshot)) {
            ++online;
        } else {
            ++offline;
        }
    }
    const std::size_t total = rows.size();

    // The bulk maintenance actions moved to the bottom of the page, below the
    // table and the statistics strip (PRD 3.2 #4): fleet-wide cleanup must not
    // compete with the table for the top of the page. See the end of draw().
    const ImGuiStyle& style = ImGui::GetStyle();

    // --- filter ---------------------------------------------------------- //
    searchInput("fleet_filter", filter_, "Search bots");
    ImGui::SameLine();
    if (toggleSwitch("fleet_online_only", "Online only", onlyOnline_,
                     toggleSwitchWidth("Online only"))) {
        persistBool(app, "ui.fleet_online_only", onlyOnline_);
    }

    // The maintenance actions at the bottom of the page act on the whole
    // fleet, not on the filtered view, so keep an unfiltered copy.
    const std::vector<bot::BotSnapshot> allRows = rows;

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
            emptyState("No bots yet", "Add a bot on the Bots page to see it here.");
        } else {
            emptyState("No bots match the filter", "Clear the filter to see the whole fleet.");
        }
        endPanelPage();
        return;
    }

    // One compact strip along the bottom. It is measured once and subtracted
    // from the table's height, so the table's last row can never land on top of
    // the counters -- which is what drew a stray "8" onto the stats line.
    const float statGap = style.ItemSpacing.x;
    const float stripWidth = ImGui::GetContentRegionAvail().x;
    const int statColumns = stripWidth >= 4.0f * kStatTileMinWidth + 3.0f * statGap ? 4 : 2;
    const float statTileWidth =
        (stripWidth - (static_cast<float>(statColumns) - 1.0f) * statGap) /
        static_cast<float>(statColumns);
    const float statTileHeight = ImGui::GetFrameHeight() + space(1);
    const float statStripHeight = static_cast<float>(4 / statColumns) *
                                  (statTileHeight + style.ItemSpacing.y) + space(2);
    // The maintenance row at the bottom of the page gets one frame height
    // reserved here, so the table cannot push it below the fold.
    const float maintenanceHeight =
        ImGui::GetTextLineHeightWithSpacing() + style.ItemSpacing.y + 4.0f;
    const float tableHeight =
        std::max(ImGui::GetContentRegionAvail().y - statStripHeight - maintenanceHeight,
                 ImGui::GetTextLineHeightWithSpacing() * 6.0f);

    // Fixed column topology, adaptive widths. Name is the stretch column now:
    // at 1100x700 it absorbs the leftover width instead of a trailing empty
    // spacer, which is what truncated bot names at 140px. Gems stays a real
    // fixed, right-aligned column; as the stretch column it was squeezed off
    // the right edge at 1120 and every width below that. DataTable keeps the
    // columns resizable and reorderable, with no horizontal scroll (G-4).
    const float fleetWidth = ImGui::GetContentRegionAvail().x;
    const float idW = ImGui::CalcTextSize("8888").x;
    float nameW = 180.0f;
    float levelW = 64.0f;
    float pingW = 62.0f;
    float statusW = 110.0f;
    float proxyW = 100.0f;
    float worldW = 84.0f;
    float positionW = 80.0f;
    float gemsW = 56.0f;
    float maladyW = 170.0f;
    if (fleetWidth < 1020.0f) {
        nameW = 110.0f;
        levelW = 56.0f;
        pingW = 58.0f;
        statusW = 80.0f;
        proxyW = 80.0f;
        worldW = 70.0f;
        positionW = 70.0f;
        gemsW = 56.0f;
        maladyW = 123.0f;
    }
    if (fleetWidth < 850.0f) {
        nameW = 90.0f;
        levelW = 48.0f;
        pingW = 54.0f;
        statusW = 70.0f;
        proxyW = 64.0f;
        worldW = 56.0f;
        positionW = 58.0f;
        gemsW = 48.0f;
        maladyW = 94.0f;
    }

    DataTable table("##fleetlist",
                    {{"ID", idW, false, true, true, false},
                     {"Name", nameW, true, true, false, false},
                     {"Level", levelW, false, true, true, false},
                     {"Ping", pingW, false, true, true, false},
                     {"Status", statusW, false, true, false, false},
                     {"Proxy", proxyW, false, true, false, false},
                     {"World", worldW, false, true, false, false},
                     {"Position", positionW, false, true, false, false},
                     {"Gems", gemsW, false, true, true, false},
                     {"Malady", maladyW, false, true, false, false}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY,
                    DataTable::ColumnLayout::Fixed, true);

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
                ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.5f, 0.0f));
                if (ImGui::Selectable(shownName.c_str(), selected,
                                      ImGuiSelectableFlags_SpanAllColumns |
                                          ImGuiSelectableFlags_AllowOverlap,
                                      ImVec2(nameWidth, 0.0f))) {
                    context.selectedBotId = snapshot.id;
                }
                ImGui::PopStyleVar();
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

                if (snapshot.hasLevel) {
                    table.textCell(kColLevel, std::to_string(snapshot.level));
                } else {
                    table.emptyCell(kColLevel);
                }

                if (snapshot.pingMs == 0) {
                    table.emptyCell(kColPing);
                } else {
                    table.textCell(kColPing, std::to_string(snapshot.pingMs) + " ms");
                }

                const float statusWidth = table.nextColumn(kColStatus);
                const std::string hold = loginHoldLabel(snapshot);
                const bool held = !hold.empty();
                const StatusKind statusKind = held ? loginHoldKind(snapshot)
                                                   : botStateKind(snapshot.state);
                const char* stateLabel = bot::toString(snapshot.state);
                const float labelWidth = ImGui::CalcTextSize(held ? hold.c_str() : stateLabel).x;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                                    std::max(0.0f, (statusWidth - labelWidth - 12.0f) * 0.5f));
                statusDotSmall(statusKind, held ? hold : stateLabel);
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

                if (snapshot.hasGemBalance) {
                    const std::string exact = std::to_string(snapshot.gems);
                    const std::string compact = compactGems(snapshot.gems);
                    table.textCell(kColGems, compact);
                    if (compact != exact && ImGui::IsItemHovered()) setTooltip(exact);
                } else {
                    table.emptyCell(kColGems);
                }

                if (snapshot.maladyName.empty()) {
                    table.emptyCell(kColMalady);
                } else {
                    std::string label = snapshot.maladyName;
                    if (snapshot.maladyRemainingMs) {
                        const uint64_t minutes = (*snapshot.maladyRemainingMs + 59999) / 60000;
                        label += " (" + std::to_string(minutes / 60) + "h " +
                                 std::to_string(minutes % 60) + "m)";
                    }
                    table.textCell(kColMalady, label);
                }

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
        int statIndex = 0;
        const auto tile = [&](const std::string& label,
                              const std::string& value, StatusKind kind, const char* hint) {
            if (statIndex++ % statColumns != 0) ImGui::SameLine(0.0f, statGap);
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            ImGui::Dummy(ImVec2(statTileWidth, statTileHeight));

            ImDrawList* draw = ImGui::GetWindowDrawList();
            draw->AddRectFilled(origin, ImVec2(origin.x + statTileWidth, origin.y + statTileHeight),
                                ImGui::ColorConvertFloat4ToU32(
                                    ImVec4(p.surfaceRaised.x, p.surfaceRaised.y,
                                           p.surfaceRaised.z, 1.0f)),
                                activeTheme().rounding);

            const float textY = origin.y + (statTileHeight - ImGui::GetTextLineHeight()) * 0.5f;
            draw->AddText(ImVec2(origin.x + 9.0f, textY),
                          ImGui::ColorConvertFloat4ToU32(
                              ImVec4(p.textMuted.x, p.textMuted.y, p.textMuted.z, 1.0f)),
                          label.c_str());

            const float valueWidth = ImGui::CalcTextSize(value.c_str()).x;
            draw->AddText(ImVec2(origin.x + statTileWidth - valueWidth - 9.0f, textY),
                          ImGui::ColorConvertFloat4ToU32(statusColor(kind)), value.c_str());

            if (hint != nullptr && ImGui::IsItemHovered()) {
                setTooltip(hint);
            }
        };

        tile("Online", std::to_string(online), StatusKind::Success,
             "connected, or on its way into a world");
        tile("Offline", std::to_string(offline), StatusKind::Idle,
             "not connected");
        tile("Total", std::to_string(total), StatusKind::Neutral,
             "every bot in the fleet");
        const std::string gemTotal = hasGemBalance ? std::to_string(totalGems) : "-";
        tile("Gems", hasGemBalance ? compactGems(totalGems) : "-", StatusKind::Idle,
             hasGemBalance ? gemTotal.c_str() : nullptr);

    }

    // --- bulk maintenance (less dominant, PRD 3.2 #4) --------------------- //
    // Fleet-wide cleanup, below the table and the counters. Quiet,
    // fit-content buttons instead of three full-width raw buttons at the top
    // of the page. Names and behaviour are unchanged; the remove also drops
    // the credential SecureStorage holds, which is why it stays in the row
    // menu's two-press rule on the Bots page rather than here.
    ImGui::Separator();
    if (actionButton(icon::Delete, "Remove status", true,
                     "Remove every bot whose last session ended in an error or a ban",
                     0, 0.0f, ButtonVariant::Quiet)) {
        // "Status" in the reference means the bots whose last login was refused
        // or whose session ended in an error: the ones a user clears out after a
        // ban wave. It never touches a bot that is merely offline by choice.
        std::vector<uint32_t> doomed;
        for (const bot::BotSnapshot& snapshot : allRows) {
            if (snapshot.state == bot::BotState::Error || snapshot.state == bot::BotState::Banned) {
                doomed.push_back(snapshot.id);
            }
        }
        for (const uint32_t id : doomed) {
            static_cast<void>(app.bots->remove(id));
        }
        // remove() only drops the in-memory entry; persist so the cleanup
        // survives a restart without a manual save anywhere (there is none).
        if (!doomed.empty()) {
            static_cast<void>(app.bots->save());
        }
    }
    ImGui::SameLine();
    if (actionButton(icon::Proxy, "Remove location-banned proxies", true,
                     "Point every location-banned bot back at a direct connection",
                     0, 0.0f, ButtonVariant::Quiet)) {
        // A "location banned" bot is one whose login hold says the account or
        // its address was refused. The proxy is cleared rather than the bot
        // deleted, because the account is usually still good and the address is
        // what was burned.
        std::vector<uint32_t> cleared;
        for (const bot::BotSnapshot& snapshot : allRows) {
            if (snapshot.loginHoldKind == "banned") {
                cleared.push_back(snapshot.id);
            }
        }
        for (const uint32_t id : cleared) {
            static_cast<void>(app.bots->setProxy(id, std::string(), std::string("0"),
                                                 std::string(), std::string()));
        }
    }
    ImGui::SameLine();
    if (actionButton(icon::Refresh, "Remove offline proxies", true,
                     "Clear the proxy of every bot that is not currently connected",
                     0, 0.0f, ButtonVariant::Quiet)) {
        // Offline bots keep their proxy address so the next start leaves from
        // the same place, which is deliberate (sticky addressing). Clearing it
        // for a bot that is *not* running is therefore safe and is what this
        // button is for: a pool that has gone bad is not worth a reconnect each.
        std::vector<uint32_t> cleared;
        for (const bot::BotSnapshot& snapshot : allRows) {
            if (!countedOnline(snapshot) && !snapshot.proxy.empty()) {
                cleared.push_back(snapshot.id);
            }
        }
        for (const uint32_t id : cleared) {
            static_cast<void>(app.bots->setProxy(id, std::string(), std::string("0"),
                                                 std::string(), std::string()));
        }
    }

    endPanelPage();
}

} // namespace zephyr::ui
