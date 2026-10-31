#include "UI/Panels/SwitchPanel.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Panels/BotStatusText.hpp"
#include "UI/UIAsync.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <array>
#include <string>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Bot/BotProxyStatus.hpp"
#include "Core/Application.hpp"
#include "UI/UIIcons.hpp"
namespace sylphie::ui {

namespace {

/// Column indices, shared by the sort and the row drawing. Kept as constants
/// because a sort that disagrees with the cell order sorts the wrong field,
/// which is invisible until someone notices World sorted by name.
enum SwitchColumn {
    kColActive = 0,
    kColBot,
    kColState,
    kColWorld,
    kColPing,
    kColUptime,
    kColScript,
    kColProxy,
    kColActions,
};

bool online(sylphie::bot::BotState state) {
    using sylphie::bot::BotState;
    return state == BotState::Connected || state == BotState::InWorld;
}

/// One row of the resolved table, so the sort and the drawing agree on what a
/// row is and the proxy status is computed once, before drawing, on the frame
/// thread reading a snapshot rather than a live Bot.
struct Row {
    sylphie::bot::BotSnapshot snapshot;
    sylphie::bot::BotProxyStatus proxy;
};

void sortRows(std::vector<Row>& rows, int column, bool ascending) {
    if (column < 0 || column == kColActions || column == kColActive) {
        return;
    }
    const auto byText = [ascending](const std::string& a, const std::string& b) {
        const int compared = _stricmp(a.c_str(), b.c_str());
        return ascending ? compared < 0 : compared > 0;
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        switch (column) {
        case kColBot:
            return byText(a.snapshot.name, b.snapshot.name);
        case kColState:
            return ascending ? static_cast<int>(a.snapshot.state) < static_cast<int>(b.snapshot.state)
                             : static_cast<int>(a.snapshot.state) > static_cast<int>(b.snapshot.state);
        case kColWorld:
            return byText(a.snapshot.worldName, b.snapshot.worldName);
        case kColPing:
            return ascending ? a.snapshot.pingMs < b.snapshot.pingMs
                             : a.snapshot.pingMs > b.snapshot.pingMs;
        case kColUptime:
            return ascending ? a.snapshot.uptimeMs < b.snapshot.uptimeMs
                             : a.snapshot.uptimeMs > b.snapshot.uptimeMs;
        case kColScript:
            return byText(a.snapshot.scriptName, b.snapshot.scriptName);
        case kColProxy:
            return ascending ? static_cast<int>(a.proxy.state) < static_cast<int>(b.proxy.state)
                             : static_cast<int>(a.proxy.state) > static_cast<int>(b.proxy.state);
        default:
            return false;
        }
    });
}

} // namespace

void SwitchPanel::draw(PanelContext& context) {
    beginPanelPage("switch", ImGui::GetContentRegionAvail(),
                   ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    core::AppContext& app = *context.app;
    if (app.bots == nullptr) {
        emptyState("bot manager unavailable");
        endPanelPage();
        return;
    }

    const std::vector<sylphie::bot::BotSnapshot> snapshots = app.bots->snapshots();
    const sylphie::bot::ProxyPool& pool = app.bots->proxyPool();

    // Resolve every row's proxy status once, up front, from the snapshot and the
    // pool. Doing it here rather than inside the draw loop means the toolbar
    // summary, the filter and the cells all count the same way, and it is the
    // single seam the SOCKS5 health-check rework plugs into.
    std::vector<Row> rows;
    rows.reserve(snapshots.size());
    for (const sylphie::bot::BotSnapshot& snapshot : snapshots) {
        rows.push_back(Row{snapshot, sylphie::bot::resolveProxyStatus(snapshot, pool)});
    }

    const sylphie::bot::ManagerStats stats = app.bots->stats();
    size_t proxied = 0;
    size_t direct = 0;
    for (const Row& row : rows) {
        using sylphie::bot::ProxyLinkState;
        if (row.proxy.state == ProxyLinkState::Proxied) {
            ++proxied;
        } else if (row.proxy.state == ProxyLinkState::Direct) {
            ++direct;
        }
    }

    if (beginToolbarRow("switch_toolbar")) {
        ImGui::AlignTextToFramePadding();
        const ImGuiStyle& style = ImGui::GetStyle();
        // Button width from the label's own text size, so an icon+word that is
        // wider than a guess is never clipped. The old fixed widths were the
        // reason "Disconnect all" read as "Disconnect a".
        const auto buttonWidth = [&](const char* text) {
            return ImGui::CalcTextSize(text).x + style.FramePadding.x * 2.0f + 10.0f;
        };
        const char* connectLabel = icon::label(icon::RunCircle, "Connect all");
        const char* disconnectLabel = icon::label(icon::StopCircle, "Disconnect all");
        const char* saveLabel = icon::label(icon::Save, "Save bots");

        if (ImGui::Button(connectLabel, ImVec2(buttonWidth(connectLabel), 0.0f))) {
            // The fleet start can be refused before it spends a login (no proxy
            // for more than one bot), and a refusal that only reached the log
            // would read as a dead button here.
            const core::Status status = startAllBotsAsync(app);
            status_ = status.isOk() ? "Connecting every bot" : status.error().toString();
        }
        ImGui::SameLine();
        if (ImGui::Button(disconnectLabel, ImVec2(buttonWidth(disconnectLabel), 0.0f))) {
            static_cast<void>(app.bots->stopAll());
        }
        ImGui::SameLine();
        if (ImGui::Button(saveLabel, ImVec2(buttonWidth(saveLabel), 0.0f))) {
            const core::Status status = app.bots->save();
            status_ = status.isOk() ? "Bot definitions saved" : status.error().toString();
        }
        ImGui::SameLine();
        // Proxy filter. Narrows the rows in memory; no query of its own.
        const char* filters[] = {"All", "Proxied", "Direct"};
        ImGui::SetNextItemWidth(110.0f);
        ImGui::Combo("##proxyfilter", &proxyFilter_, filters, 3);
        ImGui::SameLine();
        ImGui::TextUnformatted(icon::Bots);
        ImGui::SameLine();
        // Just the split this page filters by. The online and in-world counts
        // were here too, which is what the status bar already prints: at 720px
        // the line was cut mid-word rather than stating anything.
        textEllipsizedCurrent(countLabel(stats.total, "bot") + " · " +
                                  countLabel(proxied, "proxied", "proxied") + " · " +
                                  countLabel(direct, "direct", "direct"),
                              StatusKind::Idle);
    }
    endToolbarRow();

    if (rows.empty()) {
        emptyState("no bots yet", "create one on the Bots page");
        endPanelPage();
        return;
    }

    // Apply the filter after resolving, so the summary above counts every bot
    // while the table shows the picked subset.
    std::vector<Row> visible;
    visible.reserve(rows.size());
    for (const Row& row : rows) {
        using sylphie::bot::ProxyLinkState;
        if (proxyFilter_ == 1 && row.proxy.state != ProxyLinkState::Proxied) {
            continue;
        }
        if (proxyFilter_ == 2 && row.proxy.state != ProxyLinkState::Direct) {
            continue;
        }
        visible.push_back(row);
    }

    // The shared table (PRD G-4): fixed columns plus one stretch, no resize, no
    // reorder, no horizontal scroll, ellipsis with a tooltip, sortable headers.
    // World stretches because world names are the variable-length field.
    //
    // The optional columns are dropped by width. A fixed nine-column set came to
    // ~870px, so on the documented 720px window the actions column landed past
    // the table's right edge -- where ImGui hover-tests nothing -- and Connect
    // was drawn but unpressable. The reverse map translates a table column back
    // to its logical column so the sort still sorts the field the header named.
    const float tableWidth = ImGui::GetContentRegionAvail().x;
    std::vector<TableColumn> columns;
    std::array<int, kColActions + 1> columnIndex;
    std::array<int, kColActions + 1> logicalOf;
    columnIndex.fill(-1);
    logicalOf.fill(-1);
    const auto addColumn = [&](int logical, TableColumn column) {
        columnIndex[static_cast<size_t>(logical)] = static_cast<int>(columns.size());
        logicalOf[static_cast<size_t>(columns.size())] = logical;
        columns.push_back(std::move(column));
    };
    // The world column is the stretch one, so every pixel the fixed columns give
    // back goes to the header that was reading "W.". The values still ellipsise
    // with a tooltip at narrow widths.
    addColumn(kColActive, {"Active", 46.0f, false, false, false, false});
    addColumn(kColBot, {"Bot", 124.0f, false, true, false, false});
    addColumn(kColState, {"State", 104.0f, false, true, false, false});
    addColumn(kColWorld, {"World", 0.0f, true, true, false, false});
    addColumn(kColPing, {"Ping", 58.0f, false, true, true, false});
    if (tableWidth >= 800.0f) {
        addColumn(kColUptime, {"Uptime", 84.0f, false, true, true, false});
    }
    if (tableWidth >= 690.0f) {
        addColumn(kColScript, {"Script", 92.0f, false, true, false, false});
    }
    if (tableWidth >= 610.0f) {
        addColumn(kColProxy, {"Proxy", 108.0f, false, true, false, false});
    }
    addColumn(kColActions, {"", 110.0f, false, false, false, true});

    // The column set changes with the width, and ImGui reconciles the columns
    // by position when a table's set changes between frames: resizing the
    // window across a breakpoint reordered the tail (the action icons landed in
    // the Proxy column and "Script" moved after them). A table id per set means
    // the new layout starts as a new table instead of being reconciled against
    // the old one. Crossing a breakpoint costs one frame, which is correct.
    std::string tableId = "##switchtable";
    if (tableWidth < 610.0f) {
        tableId += "_min";
    } else if (tableWidth < 690.0f) {
        tableId += "_no_script";
    } else if (tableWidth < 800.0f) {
        tableId += "_no_uptime";
    }
    DataTable table(tableId.c_str(), std::move(columns),
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY);

    const int sorted = table.sortedColumn();
    sortRows(visible,
             sorted >= 0 && sorted < static_cast<int>(logicalOf.size()) ? logicalOf[sorted] : -1,
             table.ascending());

    // Reserve a line for the status message when there is one, so the table
    // never pushes it below the fold. The page itself does not scroll.
    const float statusHeight =
        status_.empty() ? 0.0f : (ImGui::GetTextLineHeightWithSpacing() + 8.0f);
    const bool tableVisible =
        table.begin(ImVec2(0.0f, std::max(0.0f, ImGui::GetContentRegionAvail().y - statusHeight)));
    if (tableVisible) {
        for (const Row& row : visible) {
            const sylphie::bot::BotSnapshot& snapshot = row.snapshot;
            ImGui::PushID(static_cast<int>(snapshot.id));
            if (table.nextRow()) {
                // Active: a radio, unchanged semantics.
                table.nextColumn(columnIndex[kColActive]);
                // The radio shows the *shared* selection, not a second one of
                // its own: it used to read focusBotId, which nothing else set, so
                // the Bots page and this page could disagree about "active".
                if (ImGui::RadioButton("##active", context.selectedBotId == snapshot.id)) {
                    context.focusBotId = snapshot.id;
                    context.selectedBotId = snapshot.id;
                }

                // Bot: status dot + name, one line, vertically aligned.
                const float botWidth = table.nextColumn(columnIndex[kColBot]);
                const float dotWidth = ImGui::GetTextLineHeight() * 0.75f + 4.0f;
                statusDotSmall(botStateKind(snapshot.state), snapshot.name);
                ImGui::SameLine(0.0f, 4.0f);
                textEllipsized(snapshot.name.empty() ? snapshot.username : snapshot.name,
                               std::max(0.0f, botWidth - dotWidth),
                               botStateKind(snapshot.state));

                // State: icon-as-dot and label on one line.
                const float stateWidth = table.nextColumn(columnIndex[kColState]);
                const float glyphWidth = ImGui::CalcTextSize(icon::Ok).x + 4.0f;
                statusDotSmall(botStateKind(snapshot.state), sylphie::bot::toString(snapshot.state));
                ImGui::SameLine(0.0f, 4.0f);
                textEllipsized(sylphie::bot::toString(snapshot.state),
                               std::max(0.0f, stateWidth - glyphWidth),
                               botStateKind(snapshot.state));

                table.textCell(columnIndex[kColWorld],
                               snapshot.worldName.empty() ? "-" : snapshot.worldName,
                               StatusKind::Idle);
                // "0 ms" is not a measurement, it is the absence of one: the
                // same "-" the other columns use keeps a stopped bot from
                // looking like a session with no latency.
                if (snapshot.pingMs == 0) {
                    table.emptyCell(columnIndex[kColPing]);
                } else {
                    table.textCell(columnIndex[kColPing], std::to_string(snapshot.pingMs) + " ms");
                }
                if (columnIndex[kColUptime] >= 0) {
                    if (online(snapshot.state)) {
                        table.textCell(columnIndex[kColUptime],
                                       formatDuration(snapshot.uptimeMs));
                    } else {
                        table.emptyCell(columnIndex[kColUptime]);
                    }
                }
                if (columnIndex[kColScript] >= 0) {
                    table.textCell(columnIndex[kColScript],
                                   snapshot.scriptName.empty() ? "-" : snapshot.scriptName,
                                   StatusKind::Idle);
                }

                // Proxy: the resolved link state, with an icon, a word and a
                // tooltip. Password is never in the status struct.
                if (columnIndex[kColProxy] >= 0) {
                    const float proxyWidth = table.nextColumn(columnIndex[kColProxy]);
                    const StatusKind kind = proxyKind(row.proxy.state);
                    const char* glyph = proxyGlyph(row.proxy.state);
                    const float proxyGlyphWidth = ImGui::CalcTextSize(glyph).x + 4.0f;
                    std::string label = sylphie::bot::toString(row.proxy.state);
                    if (row.proxy.state == sylphie::bot::ProxyLinkState::NotConnected) {
                        // The column is 108px: "Direct (not connected)" cut to
                        // "Direct (n..." and said nothing. The word says which
                        // path the next start will take; the tooltip carries
                        // the host and the "not connected" part.
                        label = row.proxy.host.empty() ? "Direct" : "Proxy";
                    }
                    ImGui::PushStyleColor(ImGuiCol_Text, statusColor(kind));
                    ImGui::TextUnformatted(glyph);
                    ImGui::PopStyleColor();
                    ImGui::SameLine(0.0f, 4.0f);
                    textEllipsized(label, std::max(0.0f, proxyWidth - proxyGlyphWidth), kind);
                    if (!row.proxy.host.empty()) {
                        const std::string tip =
                            (row.proxy.state == sylphie::bot::ProxyLinkState::NotConnected
                                 ? "Will connect through "
                                 : "All of this bot's traffic goes through ") +
                            row.proxy.host +
                            (row.proxy.detail.empty() ? "" : " -- " + row.proxy.detail);
                        setTooltip(tip);
                    } else {
                        setTooltip(
                            "No proxy: this bot's traffic leaves from this machine's address");
                    }
                }

                // Actions: connect/disconnect/reconnect, one per row.
                table.nextColumn(columnIndex[kColActions]);
                if (online(snapshot.state)) {
                    if (ImGui::SmallButton(icon::Stop)) {
                        setTooltip("Disconnect this bot");
                        const core::Status status = app.bots->stop(snapshot.id);
                        status_ = status.isOk() ? "Disconnected " + snapshot.name
                                                : status.error().toString();
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton(icon::Refresh)) {
                        setTooltip("Reconnect this bot");
                        const core::Status status = reconnectBotAsync(app, snapshot.id);
                        status_ = status.isOk() ? "Reconnecting " + snapshot.name
                                                : status.error().toString();
                    }
                } else {
                    const bool busy = botIsBusy(snapshot.state);
                    ImGui::BeginDisabled(busy);
                    if (ImGui::SmallButton(icon::Run)) {
                        setTooltip("Connect this bot");
                        const core::Status status = startBotAsync(app, snapshot.id);
                        status_ = status.isOk() ? "Connecting " + snapshot.name
                                                : status.error().toString();
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered() && busy) {
                        setTooltip(std::string("The bot is ") +
                                   sylphie::bot::toString(snapshot.state));
                    } else {
                        setTooltip("Connect this bot");
                    }
                }
            }
            ImGui::PopID();
        }
        table.end();
    }

    if (tableVisible && visible.empty()) {
        emptyState("no bots match the filter",
                   proxyFilter_ == 1 ? "no bot is currently proxied"
                                     : "no bot is currently direct");
    }

    if (!status_.empty()) {
        ImGui::Separator();
        coloredText(status_, StatusKind::Idle);
    }
    endPanelPage();
}

} // namespace sylphie::ui
