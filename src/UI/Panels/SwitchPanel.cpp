#include "UI/Panels/SwitchPanel.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/UIAsync.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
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

StatusKind stateKind(sylphie::bot::BotState state) {
    using sylphie::bot::BotState;
    switch (state) {
    case BotState::InWorld:
    case BotState::Connected:
        return StatusKind::Running;
    case BotState::Connecting:
    case BotState::Authenticating:
    case BotState::JoiningServer:
    case BotState::EnteringWorld:
    case BotState::Reconnecting:
        return StatusKind::Warning;
    case BotState::Error:
        return StatusKind::Error;
    case BotState::Created:
    case BotState::Disconnected:
        return StatusKind::Idle;
    default:
        return StatusKind::Neutral;
    }
}

bool online(sylphie::bot::BotState state) {
    using sylphie::bot::BotState;
    return state == BotState::Connected || state == BotState::InWorld;
}

/// Status kind for the proxy-link indicator. Proxied reads as good, Direct is
/// neutral (it is a valid choice), Proxy down is an error, and not-connected is
/// idle. Colour is never the only signal -- the cell also carries an icon and a
/// word.
StatusKind proxyKind(sylphie::bot::ProxyLinkState state) {
    using sylphie::bot::ProxyLinkState;
    switch (state) {
    case ProxyLinkState::Proxied:
        return StatusKind::Running;
    case ProxyLinkState::Direct:
        return StatusKind::Neutral;
    case ProxyLinkState::ProxyDown:
        return StatusKind::Error;
    case ProxyLinkState::NotConnected:
        return StatusKind::Idle;
    }
    return StatusKind::Neutral;
}

const char* proxyGlyph(sylphie::bot::ProxyLinkState state) {
    using sylphie::bot::ProxyLinkState;
    switch (state) {
    case ProxyLinkState::Proxied:
        return icon::Shield;
    case ProxyLinkState::Direct:
        return icon::User;
    case ProxyLinkState::ProxyDown:
        return icon::Warning;
    case ProxyLinkState::NotConnected:
        return icon::Info;
    }
    return icon::Info;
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
            static_cast<void>(startAllBotsAsync(app));
        }
        ImGui::SameLine();
        if (ImGui::Button(disconnectLabel, ImVec2(buttonWidth(disconnectLabel), 0.0f))) {
            static_cast<void>(app.bots->stopAll());
        }
        ImGui::SameLine();
        if (ImGui::Button(saveLabel, ImVec2(buttonWidth(saveLabel), 0.0f))) {
            const core::Status status = app.bots->save();
            status_ = status.isOk() ? "bot definitions saved" : status.error().toString();
        }
        ImGui::SameLine();
        // Proxy filter. Narrows the rows in memory; no query of its own.
        const char* filters[] = {"All", "Proxied", "Direct"};
        ImGui::SetNextItemWidth(110.0f);
        ImGui::Combo("##proxyfilter", &proxyFilter_, filters, 3);
        ImGui::SameLine();
        ImGui::TextUnformatted(icon::Bots);
        ImGui::SameLine();
        // The summary can get long; textEllipsized keeps it from pushing the
        // toolbar wider than the window at 720px.
        textEllipsizedCurrent(std::to_string(stats.total) + " total, " +
                                  std::to_string(stats.online) + " online, " +
                                  std::to_string(stats.inWorld) + " in world, " +
                                  std::to_string(proxied) + " proxied, " +
                                  std::to_string(direct) + " direct",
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
    DataTable table("##switchtable",
                    {{"Active", 54.0f, false, false, false, false},
                     {"Bot", 160.0f, false, true, false, false},
                     {"State", 110.0f, false, true, false, false},
                     {"World", 0.0f, true, true, false, false},
                     {"Ping", 74.0f, false, true, true, false},
                     {"Uptime", 88.0f, false, true, true, false},
                     {"Script", 120.0f, false, true, false, false},
                     {"Proxy", 132.0f, false, true, false, false},
                     {"", 132.0f, false, false, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY);

    sortRows(visible, table.sortedColumn(), table.ascending());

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
                ImGui::TableNextColumn();
                if (ImGui::RadioButton("##active", context.focusBotId == snapshot.id)) {
                    context.focusBotId = snapshot.id;
                    context.selectedBotId = snapshot.id;
                }

                // Bot: status dot + name, one line, vertically aligned.
                const float botWidth = table.nextColumn(kColBot);
                const float dotWidth = ImGui::GetTextLineHeight() * 0.75f + 4.0f;
                statusDotSmall(stateKind(snapshot.state), snapshot.name);
                ImGui::SameLine(0.0f, 4.0f);
                textEllipsized(snapshot.name.empty() ? snapshot.username : snapshot.name,
                               std::max(0.0f, botWidth - dotWidth),
                               stateKind(snapshot.state));

                // State: icon-as-dot and label on one line.
                const float stateWidth = table.nextColumn(kColState);
                const float glyphWidth = ImGui::CalcTextSize(icon::Ok).x + 4.0f;
                statusDotSmall(stateKind(snapshot.state), sylphie::bot::toString(snapshot.state));
                ImGui::SameLine(0.0f, 4.0f);
                textEllipsized(sylphie::bot::toString(snapshot.state),
                               std::max(0.0f, stateWidth - glyphWidth),
                               stateKind(snapshot.state));

                table.textCell(kColWorld, snapshot.worldName.empty() ? "-" : snapshot.worldName,
                               StatusKind::Idle);
                table.textCell(kColPing, std::to_string(snapshot.pingMs) + " ms");
                table.textCell(kColUptime, formatDuration(snapshot.uptimeMs));
                table.textCell(kColScript,
                               snapshot.scriptName.empty() ? "-" : snapshot.scriptName,
                               StatusKind::Idle);

                // Proxy: the resolved link state, with an icon, a word and a
                // tooltip. Password is never in the status struct.
                const float proxyWidth = table.nextColumn(kColProxy);
                const StatusKind kind = proxyKind(row.proxy.state);
                const char* glyph = proxyGlyph(row.proxy.state);
                const float proxyGlyphWidth = ImGui::CalcTextSize(glyph).x + 4.0f;
                std::string label = sylphie::bot::toString(row.proxy.state);
                if (row.proxy.state == sylphie::bot::ProxyLinkState::NotConnected) {
                    label = row.proxy.host.empty() ? "Direct (not connected)"
                                                   : "Proxy: " + row.proxy.host + " (not connected)";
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
                        row.proxy.host + (row.proxy.detail.empty() ? "" : " -- " + row.proxy.detail);
                    setTooltip(tip);
                } else {
                    setTooltip("No proxy: this bot's traffic leaves from this machine's address");
                }

                // Actions: connect/disconnect/reconnect, one per row.
                ImGui::TableNextColumn();
                if (online(snapshot.state)) {
                    if (ImGui::SmallButton(icon::Stop)) {
                        setTooltip("Disconnect this bot");
                        const core::Status status = app.bots->stop(snapshot.id);
                        status_ = status.isOk() ? "disconnected " + snapshot.name
                                                : status.error().toString();
                    }
                    ImGui::SameLine();
                    if (ImGui::SmallButton(icon::Reload)) {
                        setTooltip("Reconnect this bot");
                        const core::Status status = reconnectBotAsync(app, snapshot.id);
                        status_ = status.isOk() ? "reconnecting " + snapshot.name
                                                : status.error().toString();
                    }
                } else {
                    const bool busy = botIsBusy(snapshot.state);
                    ImGui::BeginDisabled(busy);
                    if (ImGui::SmallButton(icon::Run)) {
                        setTooltip("Connect this bot");
                        const core::Status status = startBotAsync(app, snapshot.id);
                        status_ = status.isOk() ? "connecting " + snapshot.name
                                                : status.error().toString();
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered() && busy) {
                        setTooltip(std::string("the bot is ") +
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
