#include "UI/Panels/BotsPanel.hpp"
#include "UI/Panels/BotStatusText.hpp"
#include "UI/Login/GrowIdGenerator.hpp"
#include "UI/UIAsync.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"
#include "UI/UINotify.hpp"


#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Bot/GrowtopiaAuthenticator.hpp"
#include "Core/Application.hpp"
#include "Core/TaskManager.hpp"
#include "Game/Net/GrowtopiaLogin.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/UIIcons.hpp"

namespace sylphie::ui {

namespace {

/// Column indices into the bots table, shared by the sort below and the row
/// drawing. Kept as constants because a sort that disagrees with the cell order
/// sorts the wrong field, which is invisible until a user notices Id sorted by
/// name.
enum BotColumn {
    kColId = 0,
    kColName,
    kColPing,
    kColStatus,
    kColProxy,
    kColWorld,
    kColScript,
    kColTask,
    kColSpacer,
    kColActions,
};

/// What ImGui adds on top of a declared fixed column width. A column is never
/// narrower than its own cell padding plus its border, so each one comes out
/// about 11px wider than the number in the column list. Measured on this table
/// at a 930px window: 36 -> 47, 92 -> 103, 70 -> 81, 48 -> 59, 60 -> 71, 72 -> 83.
constexpr float kColumnOverhead = 11.0f;
/// What the table costs with every column shown. A split that leaves the list
/// narrower than this clips the last columns away, and they are not reachable by
/// scrolling (DataTable strips ScrollX on purpose, G-4/G-11), so below it the
/// create form goes under the list instead of beside it. Keep in step with the
/// widths in drawTable().
/// Width of the actions column. Four small buttons -- Start, Stop, Log and
/// Remove -- are its content, and a column too narrow for all four renders the
/// last one past the table's right edge, where ImGui hover-tests nothing. The
/// Remove button needs its own confirmation, so the buttons are also the reason
/// this column is the widest fixed one.
constexpr float kActionsWidth = 150.0f;

constexpr float kBotTableFullCost = (36.0f + 170.0f + 48.0f + 92.0f + 84.0f + 70.0f + 60.0f +
                                     72.0f + kActionsWidth) +
                                    9.0f * kColumnOverhead;
/// The table's column set never changes (see drawTable): changing it makes ImGui
/// reconcile the column IDs, and in this branch that reordered the last two.
/// Narrow windows shrink the widths instead, so the actions stay reachable.

/// Orders the rows for the column the shared table header is sorted by
/// (PRD G-5). The component owns *which* column; this owns what comparing two
/// rows means, because only here is it known that Ping sorts numerically and
/// State sorts by lifecycle position rather than alphabetically.
///
/// An unsorted column (`-1`) leaves the order alone. That matters: the snapshot
/// order is id order, which is what a user expects to see by default, and
/// re-sorting it by name just because a column is clickable would be noise.
void sortBots(std::vector<sylphie::bot::BotSnapshot>& rows, int column, bool ascending,
              const sylphie::bot::ProxyPool& pool) {
    if (column < 0 || column == kColActions || column == kColSpacer) {
        return;
    }
    // A string compare on a bot name is case insensitive: "alice" and "Alice"
    // next to each other is noise, and Growtopia names are mixed case.
    const auto byText = [ascending](const std::string& a, const std::string& b) {
        int result = 0;
        const int compared = _stricmp(a.c_str(), b.c_str());
        result = compared;
        return ascending ? result < 0 : result > 0;
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const auto& a, const auto& b) {
        switch (column) {
        case kColId:
            return ascending ? a.id < b.id : a.id > b.id;
        case kColName:
            return byText(a.name, b.name);
        case kColStatus:
            // Lifecycle order, not the enum's numeric order: a user sorting by
            // status wants the broken ones together, and "Connecting" sorting
            // before "Disconnected" alphabetically is the wrong answer.
            return ascending ? static_cast<int>(a.state) < static_cast<int>(b.state)
                             : static_cast<int>(a.state) > static_cast<int>(b.state);
        case kColWorld:
            return byText(a.worldName, b.worldName);
        case kColPing:
            return ascending ? a.pingMs < b.pingMs : a.pingMs > b.pingMs;
        case kColScript:
            return byText(a.scriptName, b.scriptName);
        case kColProxy:
            return byText(sylphie::bot::toString(
                              sylphie::bot::resolveProxyStatus(a, pool).state),
                          sylphie::bot::toString(
                              sylphie::bot::resolveProxyStatus(b, pool).state));
        case kColTask:
            return byText(a.taskName, b.taskName);
        default:
            return false;
        }
    });
}

} // namespace

void BotsPanel::draw(PanelContext& context) {
    // The page child is sized to exactly the space left under the section tabs
    // and the stat tiles, and it does not scroll. A 0-height scrolling child
    // would grow to its content (the toolbar plus the whole create form) and
    // push a scrollbar onto the tab; sized and non-scrolling, only the bot table
    // scrolls, and only when it has more rows than fit. The height is read from
    // GetContentRegionAvail(), so it follows the window size and DPI instead of
    // a hardcoded number.
    beginPanelPage("bots");
    core::AppContext& app = *context.app;
    if (app.bots == nullptr) {
        emptyState("bot manager unavailable");
        endPanelPage();
        return;
    }

    // The toolbar is one row at a comfortable width and two at 720x480. It used
    // to be a fixed-height child with every control on one line, so at the
    // documented minimum size the last button and the whole search field were
    // clipped away -- `Save` read "Sav" and the filter could not be reached.
    const sylphie::bot::ManagerStats toolbarStats = app.bots->stats();
    // Start all is refused before it spends a login when every bot would leave
    // through this machine's own address. The same call decides whether the
    // button is enabled, so the rule lives in one place and the button cannot
    // disagree with it. `true` because this button starts every bot, including a
    // `start_paused` one, so those count as logins here.
    const core::Status fleetStart = app.bots->preflightStartAll(true);
    // One row of verbs, then the filter. Fit-content widths keep the Primary from
    // becoming a half-page slab, and the fleet counts moved to the status bar --
    // the page no longer prints the same sentence the footer already does. Only
    // logins/h stays, beside the button that is about to spend it.
    const std::string startAllHint = fleetStart.isOk()
                                         ? "Start every bot in the fleet"
                                         : std::string(fleetStart.error().message());
    const float addWidth = ImGui::CalcTextSize("Add bot").x + 46.0f;
    if (actionButton(icon::Bots, "Add bot", true, "Create a new bot", 0, addWidth,
                     ButtonVariant::Primary)) {
        ImGui::OpenPopup("Add bot##add_bot_modal");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!fleetStart.isOk());
    if (actionButton(icon::Run, "Start all", fleetStart.isOk(), startAllHint.c_str())) {
        static_cast<void>(startAllBotsAsync(app));
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (actionButton(icon::Stop, "Stop all", true, "Disconnect every bot")) {
        static_cast<void>(app.bots->stopAll());
    }
    ImGui::SameLine();
    if (actionButton(icon::Save, "Save", true, "Write bots.json")) {
        const core::Status status = app.bots->save();
        if (!status.isOk()) {
            context.runCommand("status");
        }
    }
    searchInput("bots_filter", filter_, "Filter bots by name or world");
    ImGui::SameLine();
    mutedText("· " + std::to_string(toolbarStats.loginsLastHour) + " logins/h");
    setTooltip("Every login attempt in the last hour, all bots summed. The server counts logins "
               "per account, so this is the budget a Start press is about to spend.");

    // The create form is the same function the sidebar used to host; here it
    // gets a modal with a scrollable body so every field and the Create button
    // stay reachable at 720x480.
    ImGui::SetNextWindowSizeConstraints(ImVec2(400.0f, 0.0f),
                                        ImVec2(560.0f, ImGui::GetIO().DisplaySize.y * 0.9f));
    if (ImGui::BeginPopupModal("Add bot##add_bot_modal", nullptr,
                               ImGuiWindowFlags_AlwaysAutoResize)) {
        const float formHeight =
            std::max(240.0f, std::min(420.0f, ImGui::GetIO().DisplaySize.y * 0.62f));
        if (ImGui::BeginChild("##add_bot_form", ImVec2(0.0f, formHeight))) {
            drawCreateForm(context);
        }
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        if (ImGui::Button("Close", ImVec2(-1.0f, 0.0f))) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (!fleetStart.isOk()) {
        // A disabled button with no reason reads as a broken app, so the refusal
        // is drawn where the button is. Wrapped: the sentence says what to do
        // next, and a tooltip on a cut-off line is not where a user looks.
        coloredText(std::string(fleetStart.error().message()), StatusKind::Warning, true);
    }


    sectionHeader("Your bots", "· Select a bot to view details, or use its row actions");

    // Split: list on the left, the selected bot and the create form on the
    // right. The create form has to be reachable or there is no way to make a
    // bot from the UI at all.
    //
    // The split is sized to the remaining page height, and NoHostExtendY keeps
    // it from growing past that. Without the explicit size the table sized to
    // its content, the sidebar (create form + selected bot) pushed it taller
    // than the window, and the whole page grew a scrollbar — so scrolling down
    // scrolled the sidebar away and the task list lost its header. Fixed here,
    // the page never scrolls; only the sidebar's own child scrolls, and only
    // when the window is genuinely too short for the form.
    // The split always gets a usable minimum height. The stat tiles and toolbar
    // above are charged for their real space, but at a short window their sum
    // once left the split with almost nothing, and the whole right column —
    // including Add bot — collapsed to a sliver that read as "missing". A
    // minimum keeps the form visible; the page child scrolls if the window is
    // genuinely too small to hold everything, which is the escape hatch instead
    // of an invisible layout.
    // The split gets a usable height and the page child scrolls if the window
    // cannot hold it. The page child used to be sized to the exact remainder,
    // which shrank the split to nothing and clipped the table and the sidebar
    // away; an auto-filling, scrollable page keeps both reachable at any window
    // size.
    // 8px, not 4: the section header and the toolbar's own 2px gap still added
    // up past the page's bottom and left a scrollbar on a page that fit.
    const float splitHeight =
        std::max(ImGui::GetContentRegionAvail().y - 8.0f, ImGui::GetTextLineHeightWithSpacing() * 16.0f);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float totalWidth = ImGui::GetContentRegionAvail().x;

    // The bot table needs kBotTableFullCost to show every column. A split that
    // leaves the list narrower than that clips the table's last columns behind
    // the form, which is the one thing this layout must never do: the columns are
    // not reachable by scrolling either, because DataTable strips ScrollX on
    // purpose (G-4/G-11). So below that width the form moves under the list and
    // the table gets the whole page.
    const float sidebarWidth = std::min(totalWidth * 0.45f, 300.0f);
    const bool sideBySide =
        totalWidth - sidebarWidth - style.ItemSpacing.x >= kBotTableFullCost;
    const float minPaneHeight = ImGui::GetTextLineHeightWithSpacing() * 8.0f;

    if (sideBySide) {
        // The split is a single-row table, not two stacked children. Two
        // full-height children in the page child do not work: the first consumes
        // the whole height, and after EndChild the cursor sits at the bottom, so
        // the second child of full height is off-screen and ImGui clips it away
        // -- which is what made the sidebar, Add bot and all, invisible. A
        // single-row table owns the height itself and each cell gets a child
        // sized to the table, so neither can clip the other.
        //
        // The widths leave room for the gap between the two columns. Without it
        // the right child starts a few pixels past the region and ImGui clips it
        // away entirely -- BeginChild returns false and its whole body, Add bot
        // included, is skipped.
        const float listWidth = std::max(totalWidth - sidebarWidth - style.ItemSpacing.x, 100.0f);
        const bool splitVisible = ImGui::BeginTable(
            "##botssplit", 2, ImGuiTableFlags_SizingStretchProp, ImVec2(totalWidth, splitHeight));
        if (splitVisible) {
            ImGui::TableSetupColumn("##list", ImGuiTableColumnFlags_WidthFixed, listWidth);
            ImGui::TableSetupColumn("##side", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            if (ImGui::BeginChild("##botlist_pane", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None)) {
                drawTable(context);
            }
            ImGui::EndChild();

            ImGui::TableNextColumn();
            if (ImGui::BeginChild("##botside", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None)) {
                drawSelectedBot(context);
            }
            ImGui::EndChild();
            ImGui::EndTable();
        }
    } else {
        // Narrow: the list on top, the form under it. Both heights are explicit
        // so the pair adds up to the same total as the split above and the page
        // height does not change with the breakpoint.
        //
        // The list gets the smaller share on purpose: it is the thing that can
        // scroll, and a form the user cannot see is worse than a table showing
        // eight rows instead of twelve.
        const float listHeight = std::max(splitHeight * 0.4f, minPaneHeight);
        const float sideHeight =
            std::max(splitHeight - listHeight - style.ItemSpacing.y, minPaneHeight);
        if (ImGui::BeginChild("##botlist_pane", ImVec2(0.0f, listHeight), ImGuiChildFlags_None)) {
            drawTable(context);
        }
        ImGui::EndChild();
        if (ImGui::BeginChild("##botside", ImVec2(0.0f, sideHeight), ImGuiChildFlags_None)) {
            drawSelectedBot(context);
        }
        ImGui::EndChild();
    }

    endPanelPage();
}

void BotsPanel::drawTable(PanelContext& context) {
    core::AppContext& app = *context.app;

    // The shared table (PRD G-4). Every list in the app goes through this, so
    // the fixed-column rules and the ellipsising are the same everywhere
    // instead of being re-remembered per panel.
    //
    // Only the actions column stretches, and it is the last one: ImGui's own
    // documentation calls trailing stretch the layout that behaves predictably,
    // where a stretch column in the middle has side effects on how the fixed ones
    // react. The widths are deliberately tight, on top of the ~11px per column
    // ImGui adds by itself (kColumnOverhead); the actions column is the widest of
    // them because three small buttons ("Start", "Stop", "Log") are its content
    // and a column too narrow for them reads as a button that is missing.
    //
    // Long bot names ellipsise at 170px with the full name in the tooltip, which
    // is what the table component does for every cell.
    // The column *set* is fixed: removing a column changes the IDs at every
    // following index, which sends this ImGui branch through its column
    // reconcile path and reorders the tail of the table. Only the widths adapt,
    // so every column keeps its identity and the row actions stay inside the
    // table at 860px.
    const float tableWidth = ImGui::GetContentRegionAvail().x;
    float idW = 36.0f;
    float nameW = 170.0f;
    float pingW = 48.0f;
    float statusW = 80.0f;
    float proxyW = 72.0f;
    float worldW = 64.0f;
    float scriptW = 60.0f;
    float taskW = 72.0f;
    if (tableWidth < 880.0f) {
        // Medium: name and the detail columns give way so the actions column
        // keeps room for all four icons.
        idW = 28.0f;
        nameW = 104.0f;
        pingW = 44.0f;
        statusW = 64.0f;
        proxyW = 56.0f;
        worldW = 50.0f;
        scriptW = 44.0f;
        taskW = 48.0f;
        // These are the widths that fit a ~698px table. Anything wider used to
        // leave the difference to the stretch spacer, so a compact rail at
        // 860px handed the table 80px it never spent and names still ellipsised
        // to "Demo...". The columns a reader scans get the surplus instead.
        constexpr float kMediumBudget = 698.0f;
        const float extra = std::max(0.0f, tableWidth - kMediumBudget);
        // Name, status and world are what a fleet row is read for; the rest
        // already fit their placeholders at the base widths. This is what turns
        // "creat..." back into "created" and "W..." back into "World".
        nameW += extra * 0.35f;
        statusW += extra * 0.28f;
        worldW += extra * 0.37f;
    }
    if (tableWidth < 700.0f) {
        // Narrow: still every column, but the least-informative ones are only
        // readable on hover rather than clipped off the edge.
        idW = 26.0f;
        nameW = 84.0f;
        pingW = 40.0f;
        statusW = 58.0f;
        proxyW = 50.0f;
        worldW = 44.0f;
        scriptW = 40.0f;
        taskW = 42.0f;
    }

    // The actions column is fixed, not the stretch column: the four buttons
    // need their measured width, and letting the stretch column absorb the
    // leftover squeezed the data columns and the Remove button. A trailing
    // spacer takes the remaining width instead.
    DataTable table("##botlist",
                    {{"ID", idW, false, true, true, false},
                     {"Name", nameW, false, true, false, false},
                     {"Ping", pingW, false, true, true, false},
                     {"Status", statusW, false, true, false, false},
                     {"Proxy", proxyW, false, true, false, false},
                     {"World", worldW, false, true, false, false},
                     {"Script", scriptW, false, true, false, false},
                     {"Task", taskW, false, true, false, false},
                     {"", 0.0f, true, false, false, true},
                     {"", kActionsWidth, false, false, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY);
    // Sort before begin(): the header click that changed the order happened last
    // frame, so reading sortedColumn() now is what makes this frame's rows come
    // out in the order the user just asked for.
    std::vector<sylphie::bot::BotSnapshot> rows = app.bots->snapshots();
    const std::size_t totalBots = rows.size();
    if (!filter_.empty()) {
        std::erase_if(rows, [&](const sylphie::bot::BotSnapshot& snapshot) {
            const std::string haystack =
                snapshot.name + ' ' + snapshot.username + ' ' + snapshot.worldName;
            return haystack.find(filter_) == std::string::npos;
        });
    }
    sortBots(rows, table.sortedColumn(), table.ascending(), app.bots->proxyPool());

    // With nothing to list the columns say nothing, and a table with ScrollY
    // takes every pixel of height it is handed: an empty state drawn *after*
    // it lands past this pane's bottom edge and is clipped away completely, so
    // the list appeared to have no empty state at all. An empty list therefore
    // shows the empty state alone, in the space the table would have used.
    // The two reasons for an empty list are different events and are said
    // differently -- a filter that matches nothing is not an empty fleet.
    if (rows.empty()) {
        if (totalBots == 0) {
            emptyState("no bots yet", "create one to get started");
            // The first-run page should carry the action, not just describe it.
            // The modal itself is drawn by draw(), which has already run this
            // frame; OpenPopup takes effect on the next one.
            const float width = ImGui::CalcTextSize("Add bot").x + 60.0f;
            const float x = ImGui::GetCursorPosX() +
                            std::max(0.0f, (ImGui::GetContentRegionAvail().x - width) * 0.5f);
            ImGui::SetCursorPosX(x);
            if (actionButton(icon::Bots, "Add bot", true, "Create the first bot", 0, width,
                             ButtonVariant::Primary)) {
                ImGui::OpenPopup("Add bot##add_bot_modal");
            }
        } else {
            emptyState("no bots match the filter",
                       "clear the search box to see all " + std::to_string(totalBots) + " bots");
        }
        return;
    }

    const bool tableVisible = table.begin(ImVec2(0.0f, ImGui::GetContentRegionAvail().y));
    if (tableVisible) {
        // Resolved once per frame for the whole list, not per cell: the pool
        // lookup behind resolveProxyStatus walks assignments and health state,
        // and the sort above already asked the same question once per comparison.
        const sylphie::bot::ProxyPool& pool = app.bots->proxyPool();
        for (const sylphie::bot::BotSnapshot& snapshot : rows) {
            ImGui::PushID(static_cast<int>(snapshot.id));
            if (table.nextRow()) {
                table.textCell(kColId, "#" + std::to_string(snapshot.id), StatusKind::Idle);

                const float nameWidth = table.nextColumn(kColName);
                const bool isSelected = context.selectedBotId == snapshot.id;
                // Ellipsize a long name and surface the full one on hover: a
                // Selectable clips silently, so a bot whose name overflows the
                // column would otherwise be unreadable with no way to see it
                // (PRD §6.3).
                const std::string shownName = ellipsize(snapshot.name, nameWidth);
                if (ImGui::Selectable(shownName.c_str(), isSelected,
                                      ImGuiSelectableFlags_SpanAllColumns,
                                      ImVec2(nameWidth, 0.0f))) {
                    context.selectedBotId = snapshot.id;
                }
                // Hovering a bot answers "how long has it been up": the state
                // cell says "in world", not since when, and the duration is the
                // one fact a fleet watcher asks for next.
                if (ImGui::IsItemHovered()) {
                    const std::string uptime =
                        sylphie::bot::isOnline(snapshot.state)
                            ? "online for " + formatClock(snapshot.uptimeMs)
                            : std::string();
                    setTooltip(uptime.empty() ? snapshot.name : snapshot.name + " · " + uptime);
                }

                if (snapshot.pingMs == 0) {
                    table.emptyCell(kColPing);
                } else {
                    table.numberCell(kColPing, std::to_string(snapshot.pingMs) + " ms");
                }

                static_cast<void>(table.nextColumn(kColStatus));
                // A login hold (banned, 2FA, rate limited, …) is what the user
                // actually needs to see: a bare "error" hides why the bot will
                // not come up. The hold's own label wins over the state name.
                const std::string hold = loginHoldLabel(snapshot);
                const bool held = !hold.empty();
                const StatusKind statusKind =
                    held ? loginHoldKind(snapshot) : botStateKind(snapshot.state);
                statusDotSmall(statusKind, held ? hold : sylphie::bot::toString(snapshot.state));
                ImGui::SameLine(0.0f, 4.0f);
                textEllipsized(held ? hold : sylphie::bot::toString(snapshot.state),
                               ImGui::GetContentRegionAvail().x, statusKind);
                if (held && ImGui::IsItemHovered()) {
                    setTooltip(snapshot.loginHoldReason.empty() ? hold : snapshot.loginHoldReason);
                }

                // Proxy: the resolved link state, the same one the Switch page
                // shows. An icon plus a word, because colour alone is not a
                // signal a colour-blind user can read. The words are the short
                // forms: "Not connected" is 13 characters into a column that
                // holds about five, so the whole cell rendered as "No..." and
                // read as a bug. An absent link is the same "-" the other empty
                // cells use, and the hover says what is known.
                const float proxyWidth = table.nextColumn(kColProxy);
                const sylphie::bot::BotProxyStatus proxy =
                    sylphie::bot::resolveProxyStatus(snapshot, pool);
                const StatusKind proxyState = proxyKind(proxy.state);
                if (proxy.state == sylphie::bot::ProxyLinkState::NotConnected) {
                    textEllipsized("-", proxyWidth, StatusKind::Idle);
                    if (ImGui::IsItemHovered()) {
                        setTooltip(proxy.host.empty()
                                       ? std::string("Not connected")
                                       : "Not connected · will use " + proxy.host);
                    }
                } else {
                    const char* proxyIcon = proxyGlyph(proxy.state);
                    const float proxyIconWidth = ImGui::CalcTextSize(proxyIcon).x + 4.0f;
                    const std::string proxyLabel =
                        proxy.state == sylphie::bot::ProxyLinkState::ProxyDown
                            ? "Down"
                            : sylphie::bot::toString(proxy.state);
                    ImGui::PushStyleColor(ImGuiCol_Text, statusColor(proxyState));
                    ImGui::TextUnformatted(proxyIcon);
                    ImGui::PopStyleColor();
                    ImGui::SameLine(0.0f, 4.0f);
                    textEllipsized(proxyLabel, std::max(0.0f, proxyWidth - proxyIconWidth),
                                   proxyState);
                    if (!proxy.host.empty() && ImGui::IsItemHovered()) {
                        setTooltip(proxy.detail.empty() ? proxy.host
                                                        : proxy.host + " — " + proxy.detail);
                    }
                }

                if (snapshot.worldName.empty()) {
                    table.emptyCell(kColWorld);
                } else {
                    table.textCell(kColWorld, snapshot.worldName);
                }

                if (snapshot.scriptName.empty()) {
                    table.emptyCell(kColScript);
                } else {
                    table.textCell(kColScript, snapshot.scriptName);
                }

                if (snapshot.taskName.empty()) {
                    table.emptyCell(kColTask, "idle");
                } else {
                    table.textCell(kColTask, snapshot.taskName + " (" +
                                             sylphie::bot::toString(snapshot.taskState) + ")");
                }

                // The stretch spacer sits before the actions, so the icon group
                // stays at the table's right edge instead of floating mid-row.
                static_cast<void>(table.nextColumn(kColSpacer));
                static_cast<void>(table.nextColumn(kColActions));
                // The login (web handshake + ENet, and any login-gate wait) runs
                // on the task pool, not here: this thread owns the frame, and a
                // bot connect can take tens of seconds and would freeze the GUI.
                // The button is disabled while a transition is in flight so a
                // second click cannot queue a second login for the same bot.
                const bool busy = botIsBusy(snapshot.state);
                // Icons, not labels: four labelled buttons need ~270px, which
                // pushed Remove past the table edge at 860. The label of each
                // action is on its tooltip, and the destructive one still asks
                // for a second press.
                ImGui::BeginDisabled(busy);
                if (ImGui::SmallButton(icon::Run)) {
                    static_cast<void>(startBotAsync(app, snapshot.id));
                }
                if (ImGui::IsItemHovered()) {
                    setTooltip(busy
                                   ? std::string("the bot is ") +
                                         sylphie::bot::toString(snapshot.state)
                                   : std::string("Start this bot"));
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0.0f, 4.0f);
                if (ImGui::SmallButton(icon::Stop)) {
                    static_cast<void>(app.bots->stop(snapshot.id));
                }
                setTooltip("Stop this bot");
                ImGui::SameLine(0.0f, 4.0f);
                // The bot's own Logs tab, World view: the login/console stream
                // this row action is about. The global Console keeps its own
                // filter for reading a whole fleet in one place.
                if (ImGui::SmallButton(icon::Console)) {
                    context.openBotLogsFor = snapshot.id;
                    context.openBotLogsTab = 1;
                }
                setTooltip("Open this bot's Logs, world view");
                ImGui::SameLine(0.0f, 4.0f);
                // Remove deletes the bot *and* the credential SecureStorage holds
                // under its key, which is not something a single stray click
                // should do. The first press arms this row and the second
                // confirms; the arm state is per row (keyed by bot id) so moving
                // to another row cannot confirm a delete the user forgot about.
                if (removalArmed_ == snapshot.id) {
                    const Palette armPalette = palette();
                    ImGui::PushStyleColor(
                        ImGuiCol_Button,
                        ImGui::ColorConvertFloat4ToU32(
                            ImVec4(armPalette.error[0], armPalette.error[1], armPalette.error[2],
                                   0.22f)));
                    ImGui::PushStyleColor(
                        ImGuiCol_Text,
                        ImVec4(armPalette.error[0], armPalette.error[1], armPalette.error[2],
                               1.0f));
                    if (ImGui::SmallButton("Sure?")) {
                        static_cast<void>(app.bots->remove(snapshot.id));
                        if (context.selectedBotId == snapshot.id) {
                            context.selectedBotId = 0;
                        }
                        removalArmed_ = 0;
                    }
                    ImGui::PopStyleColor(2);
                    setTooltip("Click again to remove this bot for good");
                } else {
                    if (ImGui::SmallButton(icon::Delete)) {
                        removalArmed_ = snapshot.id;
                    }
                    setTooltip("Remove this bot (asks for a second click)");
                }
            }
            ImGui::PopID();
        }
    }
    // End the table before anything else is drawn. When begin() returned false
    // the table is clipped away and ImGui requires EndTable() immediately —
    // drawing a widget in between corrupts the table's internal cursor state,
    // which is a crash rather than a layout glitch.
    table.end();
}
void BotsPanel::drawSelectedBot(PanelContext& context) {
    core::AppContext& app = *context.app;
    sylphie::bot::Bot* bot = app.bots->find(context.selectedBotId);
    if (bot == nullptr) {
        // The page's own empty state already says what to do; a stray "select a
        // bot" floating in the sidebar was noise, and with no bots at all there
        // is nothing to select.
        if (app.bots->count() > 0) {
            mutedText("Select a bot to see its summary");
        }
        return;
    }
    const sylphie::bot::BotSnapshot snapshot = bot->snapshot();

    sectionHeader(snapshot.name, "ID " + std::to_string(snapshot.id));
    propertyRow("state", sylphie::bot::toString(snapshot.state));
    propertyRow("activity", sylphie::bot::toString(snapshot.activity));
    propertyRow("world", snapshot.worldName.empty() ? "-" : snapshot.worldName);
    propertyRow("position", std::to_string(snapshot.x) + ", " + std::to_string(snapshot.y));
    propertyRow("ping", std::to_string(snapshot.pingMs) + " ms");
    propertyRow("uptime", formatDuration(snapshot.uptimeMs));
    propertyRow("players", std::to_string(snapshot.playersInWorld));
    propertyRow("inventory", std::to_string(snapshot.inventoryUsed) + " / 200");
    propertyRow("packets", formatCount(snapshot.packetsSent) + " up / " +
                              formatCount(snapshot.packetsReceived) + " down");
    if (!snapshot.lastError.empty()) {
        propertyRow("last error", snapshot.lastError);
        coloredText(snapshot.lastError, StatusKind::Error);
    }

    ImGui::Separator();
    if (beginToolbarRow("bot_actions")) {
        if (ImGui::Button("Reconnect")) {
            static_cast<void>(reconnectBotAsync(app, snapshot.id));
        }
        ImGui::SameLine();
        if (ImGui::Button("World")) {
            // The World page follows selectedBotId, so selecting the bot and
            // asking for the tab is the whole of "show me this bot's world".
            context.selectedBotId = snapshot.id;
            context.requestWorldPage = true;
        }
        ImGui::SameLine();
        if (ImGui::Button("Remove")) {
            static_cast<void>(app.bots->remove(snapshot.id));
            context.selectedBotId = 0;
        }
    }
    endToolbarRow();
}

void BotsPanel::drawCreateForm(PanelContext& context) {
    core::AppContext& app = *context.app;
    // The modal's title is the "Add bot" the form used to draw for itself; a
    // second heading directly under it would be the same words twice.

    // Three ways to sign in, picked from a dropdown. A radio row was too wide
    // for the sidebar and its labels clipped; a combo shows the current choice
    // in full and opens the rest on demand. Only the fields for the chosen mode
    // are shown, which keeps a form that offers three flows from looking like a
    // wall.
    ImGui::SeparatorText("Login method");
    const char* kLoginModes[] = {"Legacy (Grow ID + password)", "Google (browser)",
                                 "Token (paste ltoken)"};
    // The Grow ID field is the width reference for this whole form: the password
    // row shares its line with a Show button, so that field is this width minus
    // the button, and the method combo above them is set to it too. A full-width
    // combo over a narrower field is what made the top of the form overhang the
    // rest of it.
    const float showButtonWidth = ImGui::CalcTextSize("Show").x +
                                  ImGui::GetStyle().FramePadding.x * 2.0f;
    const float formFieldWidth =
        std::max(ImGui::GetContentRegionAvail().x - showButtonWidth -
                     ImGui::GetStyle().ItemSpacing.x,
                 80.0f);
    ImGui::SetNextItemWidth(formFieldWidth);
    if (ImGui::BeginCombo("##login_method", kLoginModes[loginMode_])) {
        for (int i = 0; i < 3; ++i) {
            const bool selected = loginMode_ == i;
            if (ImGui::Selectable(kLoginModes[i], selected)) {
                loginMode_ = i;
                // A method change clears the pending browser token: it belonged
                // to the previous choice and attaching it to a different one
                // would be the exact mix-up the token's own keying avoids.
                pendingLtokenKey_.clear();
                pendingLtokenUser_.clear();
                googleTokenStored_ = false;
                {
                    // Every touch of googleStatus_ takes this lock: the fetch task
                    // writes it from the pool while this frame draws, and a
                    // concurrent clear()/assign on a std::string is a race, not
                    // just a stale read.
                    const std::lock_guard lock(googleUrlMutex_);
                    googleStatus_.clear();
                }
            }
            if (selected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }

    if (loginMode_ == static_cast<int>(LoginMode::Legacy)) {
        // Legacy: the Grow ID and password the web handshake uses. Both fields
        // take the same width, which the combo above them also uses, so the
        // three rows of this form share one right edge.
        textField("growid", username_, "Grow ID", 0, formFieldWidth);
        // Masking is a flag on the same widget rather than a different one, so
        // Show reveals what was actually typed instead of swapping in a second
        // field with its own (empty) buffer.
        textField("password", password_, "Password",
                  showPassword_ ? 0 : ImGuiInputTextFlags_Password, formFieldWidth);
        ImGui::SameLine(0.0f, 4.0f);
        if (ImGui::SmallButton(showPassword_ ? "Hide" : "Show")) {
            showPassword_ = !showPassword_;
        }
    } else if (loginMode_ == static_cast<int>(LoginMode::Google)) {
        // Google: the email is typed into the pane's Google form for you
        // (character by character with a randomised pause), so it has to be
        // right here. The password is yours alone — it is typed in the pane and
        // never reaches Sylphie. The Grow ID doubles as the fallback bot name
        // and, for an email with no Growtopia account, the name submitted to the
        // creation form.
        textField("google_email", googleEmail_, "Google email", 0, formFieldWidth);
        // The Grow ID is the account signed into -- and, when this email has no
        // Growtopia account yet, the name to create. The pane submits it so an
        // account with no Growtopia side is created without a second visit to
        // the browser; blank leaves that form to the user.
        textField("growid_google", username_, "Grow ID  |  or the name to create", 0,
                  formFieldWidth);
    } else {
        // Token: an ltoken obtained elsewhere (a browser, another tool). Two
        // shapes are accepted: a bare ltoken, or the four-field
        // `token|rid|mac|wk` an export carries. The identity fields are used to
        // refresh the token; only the bare token rides the wire. The Grow ID
        // names the bot.
        textField("growid_token", username_, "Grow ID", 0, formFieldWidth);
        textField("manual_ltoken", manualLtoken_, "ltoken  |  token|rid|mac|wk  |  token:..|rid:..",
                  0, formFieldWidth);
    }

    if (ImGui::CollapsingHeader("Options", &showOptions_)) {
        // The display name is optional and `BotManager::create` already falls
        // back to the grow id when it is empty, so it only earns a field for
        // the handful of people who run two accounts off one grow id.
        textField("name", name_, "Display name (optional)");
        textField("world", world_, "World");
        textField("server", serverOverride_, "Server override");

        // Per-bot proxy. Both halves of the game traffic and of the web login
        // go through it, so this is what "one bot, one address" means here.
        ImGui::SeparatorText("Proxy");
        textField("proxyHost", proxyHost_, "SOCKS5 host (blank = direct)");
        ImGui::SetNextItemWidth(-1.0f);
        char portBuffer[16] = {};
        std::snprintf(portBuffer, sizeof(portBuffer), "%u",
                      static_cast<unsigned>(proxyPort_));
        if (ImGui::InputText("##proxyPort", portBuffer, sizeof(portBuffer), ImGuiInputTextFlags_EnterReturnsTrue)) {
            proxyPort_ = static_cast<uint16_t>(std::strtoul(portBuffer, nullptr, 10));
        }
        textField("proxyUser", proxyUser_, "Proxy user (optional)");
        passwordField("proxyPass", proxyPass_, "Proxy password (optional)");

        if (!proxyHost_.empty() && ImGui::Button("Test proxy")) {
            startProxyProbe(app);
        }
        {
            const auto [ok, detail] = proxyProbeResult();
            if (detail.empty()) {
                // Nothing to say until a probe has run.
            } else if (ok) {
                coloredText(detail, StatusKind::Success);
            } else {
                // Fail-closed is the point of the check, so an unusable proxy is
                // reported as an error rather than a warning: creating the bot
                // anyway would make it connect from the real address.
                coloredText(detail, StatusKind::Error);
            }
        }
    }

    static_cast<void>(
        toggleSwitch("remember_credentials", "Remember credentials", rememberCredentials_));

    // The Google pane and its state only matter in Google mode, but the object
    // is kept anyway so a finished sign-in is not lost when the user clicks away
    // to another mode and back.
    if (googleSignIn_ == nullptr) {
        googleSignIn_ = std::make_unique<GoogleSignIn>();
    }
    const bool browserMode = loginMode_ == static_cast<int>(LoginMode::Google);
    if (browserMode) {
        // The worker that fetched the dashboard URL has finished: start the pane,
        // typing the email and password the user entered above.
        std::string url;
        {
            const std::lock_guard lock(googleUrlMutex_);
            if (!pendingGoogleUrl_.empty()) {
                url = pendingGoogleUrl_;
                pendingGoogleUrl_.clear();
            }
        }
        if (!url.empty()) {
            {
                // The fetch is done and the pane is taking over, so the "asking
                // the server where sign-in starts" line has to go: it stayed on
                // the form for the rest of the session otherwise, saying nothing
                // was happening while the browser was right there.
                const std::lock_guard lock(googleUrlMutex_);
                googleStatus_.clear();
            }
            // The name handed to the creation form. A typed Grow ID is used as
            // it is: for an email with no Growtopia account yet, the Grow ID this
            // bot will use *is* the name to create, so asking for it twice would
            // ask for the same string. A blank field used to leave the form to the
            // user, which parks a finished Google sign-in on an empty Growtopia
            // form; a player-shaped name is generated instead, and the bot this
            // sign-in creates is named it (see `googleAccountName_`).
            const bool generatedName = username_.empty();
            googleAccountName_ = generatedName ? generateGrowId() : username_;
            if (generatedName) {
                // A bot's ltoken and password keys are derived from its name, and
                // `performCreate` stores the captured token under that key before
                // it calls `create` -- which is where a duplicate is refused. So a
                // name already in the table would overwrite that bot's token and
                // then fail to create anything. Draw again instead; the space is
                // 128k wide, so this settles on the first or second try.
                for (int attempt = 0;
                     attempt < 8 && app.bots != nullptr &&
                     app.bots->find(googleAccountName_) != nullptr;
                     ++attempt) {
                    googleAccountName_ = generateGrowId();
                }
                LUM_INFO("ui.bots",
                         "[google] no Grow ID typed; the creation form will be given %s",
                         googleAccountName_.c_str());
            }
            googleSignIn_->start(url, googleEmail_, googleAccountName_);
        }
    }
    GoogleSignInResult signIn = googleSignIn_->result();
    // A fresh success is consumed exactly once: the token goes to SecureStorage
    // under the bot's key, and the panel remembers the key rather than the token.
    if (signIn.state == GoogleSignInState::Success && !signIn.ltoken.empty() &&
        !googleTokenStored_) {
        const std::string key =
            username_.empty() ? std::string("ltoken.pending") : ("ltoken.bot." + username_);
        const core::Status stored = app.secrets.store(key, signIn.ltoken);
        if (stored.isOk()) {
            googleTokenStored_ = true;
            pendingLtokenKey_ = key;
            pendingLtokenUser_ = username_;
            // What the pane actually named the account, which is empty when the
            // account already had a GrowID and the creation form never appeared.
            // The bot is named that, not the Google email, because that is the
            // name the account now has.
            googleAccountName_ = signIn.accountName;
            // No "now type the Grow ID" line: the bot is created below whether or
            // not the form carried a name, because the pane has already proved
            // which account this is and a second button press adds nothing.
            const std::lock_guard lock(googleUrlMutex_);
            googleStatus_.clear();
        } else {
            const std::string message = "could not store the token: " + stored.error().toString();
            {
                const std::lock_guard lock(googleUrlMutex_);
                googleStatus_ = message;
            }
            notify(message, StatusKind::Error);
        }
    }

    // A Google sign-in creates the bot on the spot: the pane has already proved
    // the account, so a second button press is a needless step. It runs once per
    // sign-in.
    //
    // This deliberately does not require the email field: a user who signs in
    // entirely inside the pane (2FA, an account chooser, the phone) never typed
    // one, and refusing to create the bot they just signed in for is the whole
    // bug. A name is needed, so when neither the Grow ID nor the email is known
    // one is generated, the same way Token mode names an unnamed token bot.
    if (signIn.state == GoogleSignInState::Success && googleTokenStored_ &&
        !pendingLtokenKey_.empty() && !googleAutoCreated_) {
        googleAutoCreated_ = true;
        performCreate(app, context);
    }

    if (browserMode) {
        std::string status;
        {
            const std::lock_guard lock(googleUrlMutex_);
            status = googleStatus_;
        }
        if (!status.empty()) {
            coloredText(status, StatusKind::Warning);
        }
        if (signIn.state == GoogleSignInState::Running) {
            ImGui::BeginDisabled(true);
            ImGui::Button("Signing in...", ImVec2(-1.0f, 0.0f));
            ImGui::EndDisabled();
            coloredText("Finish any captcha or 2FA in the browser window", StatusKind::Idle, true);
            if (!googleAccountName_.empty()) {
                coloredText("If this account has no Growtopia account yet, it is created as " +
                                googleAccountName_,
                            StatusKind::Idle, true);
            }
        } else {
            // Which path the URL fetch will take, said plainly before the click:
            // the Add-bot proxy field, then the proxy pool, then direct. A user
            // should not have to read the log to know what "proxied" means here.
            {
                const bool haveForm = !proxyHost_.empty() && proxyPort_ != 0;
                const char* path = googleUseDirect_ ? "direct"
                                    : haveForm       ? "Add-bot proxy"
                                                     : "proxy pool (or direct)";
                coloredText(std::string("sign-in fetch will use: ") + path, StatusKind::Idle);
            }
            static_cast<void>(toggleSwitch("google_use_direct", "Force direct (ignore proxy)",
                                           googleUseDirect_));
            if (ImGui::Button("Sign in with Google", ImVec2(-1.0f, 0.0f))) {
                googleTokenStored_ = false;
                googleAutoCreated_ = false;
                googleAccountName_.clear();
                pendingLtokenKey_.clear();
                pendingLtokenUser_.clear();
                {
                    const std::lock_guard lock(googleUrlMutex_);
                    googleStatus_.clear();
                }
                googleReportedFailure_.clear();
                startGoogleSignIn(app);
            }
            if (signIn.state == GoogleSignInState::Success && !pendingLtokenKey_.empty()) {
                coloredText("Google sign-in captured; creating the bot...", StatusKind::Success);
            } else if (signIn.state == GoogleSignInState::Failed && !signIn.detail.empty()) {
                coloredText("Google sign-in: " + signIn.detail, StatusKind::Warning);
                // Once per failure, not once per frame: this used to notify on
                // every frame the failure stood, so one closed window produced a
                // wall of identical toasts.
                if (googleReportedFailure_ != signIn.detail) {
                    googleReportedFailure_ = signIn.detail;
                    notify(signIn.cancelled ? "Google sign-in cancelled"
                                            : "Google sign-in failed: " + signIn.detail,
                           signIn.cancelled ? StatusKind::Warning : StatusKind::Error);
                }
            }
        }
    }

    // Whether Create is allowed depends on the mode. Legacy needs id+password.
    // Google needs only a captured token: the Grow ID is optional and falls back
    // to the account email, because the sign-in has already proved who the
    // account is and making the user type the name too is a needless step.
    // Token mode needs the pasted token; its Grow ID is likewise optional.
    const bool haveCredentials =
        (loginMode_ == static_cast<int>(LoginMode::Legacy) && !username_.empty() &&
         !password_.empty()) ||
        (browserMode && !pendingLtokenKey_.empty()) ||
        (loginMode_ == static_cast<int>(LoginMode::Token) && !manualLtoken_.empty());
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(palette().accent[0], palette().accent[1],
                                                  palette().accent[2], 0.85f));
    ImGui::BeginDisabled(!haveCredentials);
    const bool create = ImGui::Button("Create bot", ImVec2(-1.0f, 0.0f));
    ImGui::EndDisabled();
    ImGui::PopStyleColor();

    if (!haveCredentials) {
        if (loginMode_ == static_cast<int>(LoginMode::Legacy)) {
            coloredText("Enter a Grow ID and a password.", StatusKind::Warning);
        } else if (browserMode) {
            coloredText("Sign in with Google first.", StatusKind::Warning);
        } else {
            coloredText("Paste an ltoken.", StatusKind::Warning);
        }
    }

    // The last create failure stays under the button until the next attempt, so
    // it is readable on a form a user may have scrolled away from the toast.
    if (!createError_.empty()) {
        coloredText(createError_, StatusKind::Error);
    }

    if (create) {
        createError_.clear();
        performCreate(app, context);
    }
}

core::Status BotsPanel::performCreate(core::AppContext& app, PanelContext& context) {
    // A bot needs a name and a key for its stored token. In Google and Token
    // modes the Grow ID is optional, so when it is blank the account email is
    // used (Google) or a generic name is derived from the token's key. The email
    // is unique per account, which is what the name and the token key need.
    std::string effectiveUser = username_;
    if (effectiveUser.empty()) {
        if (loginMode_ == static_cast<int>(LoginMode::Google)) {
            // The name the pane created is the account's GrowID, so the bot takes
            // it. Then the email, when one was typed: a sign-in done entirely
            // inside the pane (2FA, an account chooser) never needs it, so a
            // generated label is the last fallback rather than a refusal to create
            // the bot the pane just earned.
            if (!googleAccountName_.empty()) {
                effectiveUser = googleAccountName_;
            } else if (!googleEmail_.empty()) {
                effectiveUser = googleEmail_;
            } else {
                effectiveUser = app.bots->uniqueTokenBotName();
            }
        } else if (loginMode_ == static_cast<int>(LoginMode::Token)) {
            // "token_bot", then "token_bot2", ... so a second unnamed token bot
            // cannot take the first one's name — or its credential key.
            effectiveUser = app.bots->uniqueTokenBotName();
        }
    }

    sylphie::bot::BotConfig config;
    config.name = name_.empty() ? effectiveUser : name_;
    config.username = effectiveUser;
    config.password = password_;
    config.world = world_;
    config.serverOverride = serverOverride_;
    config.credentialKey = "bot." + effectiveUser;
    config.proxyHost = proxyHost_;
    config.proxyPort = proxyPort_;
    config.proxyUser = proxyUser_;
    config.proxyPassword = proxyPass_;
    // A captured browser token rides its own credential key. The token itself
    // never enters a config file, only SecureStorage.
    if (loginMode_ == static_cast<int>(LoginMode::Google) && !pendingLtokenKey_.empty()) {
        // The token was parked at capture time under the name the form had then,
        // or under one shared "ltoken.pending" key when it had none. It has to
        // live under the name this bot is actually created with, or two Google
        // bots created without a Grow ID would overwrite each other's token.
        std::string key = pendingLtokenKey_;
        const std::string wanted = "ltoken.bot." + effectiveUser;
        if (key != wanted) {
            const core::Result<std::string> token = app.secrets.load(key);
            if (token.hasValue() && app.secrets.store(wanted, token.value()).isOk()) {
                app.secrets.erase(key);
                key = wanted;
            }
        }
        config.ltokenKey = key;
    }
    // A manually pasted token is stored the same way.
    if (loginMode_ == static_cast<int>(LoginMode::Token) && !manualLtoken_.empty()) {
        const std::string key = "ltoken.bot." + effectiveUser;
        const core::Status stored = app.secrets.store(key, manualLtoken_);
        if (stored.isOk()) {
            config.ltokenKey = key;
        } else {
            const std::string message = "could not store the token: " + stored.error().toString();
            coloredText(message, StatusKind::Warning);
            notify(message, StatusKind::Error);
        }
    }

    if (rememberCredentials_ && !username_.empty() && !password_.empty()) {
        const core::Status stored = app.secrets.store(config.credentialKey, password_);
        if (!stored.isOk()) {
            const std::string message = "credential store failed: " + stored.error().toString();
            coloredText(message, StatusKind::Warning);
            notify(message, StatusKind::Error);
        }
    }
    // The proxy password gets its own key rather than sharing the credential one,
    // so the two can be rotated independently and a proxy change does not
    // overwrite the grow id password.
    if (rememberCredentials_ && !proxyHost_.empty() && !proxyPass_.empty()) {
        const core::Status stored = app.secrets.store("proxy." + config.credentialKey, proxyPass_);
        if (!stored.isOk()) {
            const std::string message = "proxy password store failed: " + stored.error().toString();
            coloredText(message, StatusKind::Warning);
            notify(message, StatusKind::Error);
        }
    }

    const core::Result<uint32_t> id = app.bots->create(config);
    if (id.hasError()) {
        // A bot that cannot be created says so on the form, where the field the
        // user just filled in is, and in a toast, for the case where they have
        // scrolled the form away. The inline line persists (createError_) rather
        // than flashing for one frame.
        createError_ = id.error().toString();
        notify(createError_,
               id.error().code() == core::ErrorCode::LICENSE_BOT_LIMIT_EXCEEDED
                   ? StatusKind::Warning
                   : StatusKind::Error);
        return id.error();
    }
    createError_.clear();
    context.selectedBotId = id.value();
    notify("Created bot " + config.name, StatusKind::Success);
    name_.clear();
    username_.clear();
    password_.clear();
    serverOverride_.clear();
    proxyHost_.clear();
    proxyUser_.clear();
    proxyPass_.clear();
    proxyPort_ = 0;
    {
        // The probe worker writes both of these under probeMutex_ (see
        // proxyProbeResult()); clearing them unlocked raced it.
        const std::lock_guard lock(probeMutex_);
        proxyProbeDetail_.clear();
        proxyProbePending_ = false;
    }
    // The credentials of the just-created bot leave the form: a password shown
    // after it was already consumed is a leak waiting for a screenshot.
    googleEmail_.clear();
    googleAccountName_.clear();
    manualLtoken_.clear();
    pendingLtokenKey_.clear();
    pendingLtokenUser_.clear();
    googleTokenStored_ = false;
    {
        const std::lock_guard lock(googleUrlMutex_);
        googleStatus_.clear();
    }
    return core::Status::ok();
}

/// Asks the task pool whether the proxy can carry ENet.
///
/// Deliberately not inline: the handshake is a TCP round trip plus a DNS
/// resolve, and doing it in the draw call would stall the frame for as long as
/// the proxy takes to answer or time out. The result is handed back through the
/// bus, which is what the frame loop already services.
void BotsPanel::startProxyProbe(core::AppContext& app) {
    net::Socks5Options options;
    options.host = proxyHost_;
    options.port = proxyPort_;
    options.username = proxyUser_;
    options.password = proxyPass_;
    // Bounded: a probe that waits on an unreachable proxy must not leave the
    // button spinning for the default connect timeout.
    options.timeoutMs = 3000;

    {
        const std::lock_guard lock(probeMutex_);
        proxyProbePending_ = true;
        proxyProbeOk_ = false;
        proxyProbeDetail_.clear();
    }

    const core::Status scheduled = app.tasks.submit([this, options] {
        const net::ProxyProbeResult probe = net::probeProxyUdp(options);
        const std::lock_guard lock(probeMutex_);
        proxyProbeOk_ = probe.usableForEnet();
        proxyProbeDetail_ =
            probe.usableForEnet()
                ? std::string("Proxy is ") + net::toString(probe.capability) + '.'
                : "Proxy cannot carry the game connection: " + probe.detail;
        proxyProbePending_ = false;
    });
    if (!scheduled.isOk()) {
        const std::lock_guard lock(probeMutex_);
        proxyProbePending_ = false;
        proxyProbeDetail_ = "could not schedule the probe: " + scheduled.error().toString();
    }
}

std::pair<bool, std::string> BotsPanel::proxyProbeResult() const {
    const std::lock_guard lock(probeMutex_);
    return {proxyProbeOk_, proxyProbeDetail_};
}

/// Fetches the dashboard's Google entry URL on the task pool.
///
/// The URL is live server data wrapped in the dashboard HTML, so it costs one
/// server_data round trip and one dashboard POST -- seconds on a bad link, which
/// is exactly why this is not done in the draw call. The result lands in a
/// mutex-protected slot; the next frame picks it up and opens the browser pane.
///
/// The fetch goes through the proxy pool's first entry when one is configured.
/// The dashboard soft-limits an IP that has been logging in a lot ("Please try
/// login again."), and a fetcher from the real address is exactly that address;
/// routing through a pool proxy is what lets the Google pane open for a user
/// whose own IP is in the cooldown. With no pool it falls back to direct, which
/// is the previous behaviour.
void BotsPanel::startGoogleSignIn(core::AppContext& app) {
    // Resolve the proxy on the UI thread, before scheduling: the pool and the
    // secret store are not touched from the worker. Precedence is deliberate and
    // matches what the user sees on the form: the per-bot proxy typed into this
    // Add-bot form wins, then the proxy pool's first entry, then direct.
    std::optional<net::Socks5Options> proxy;
    const char* proxySource = "direct";
    if (googleUseDirect_) {
        proxySource = "direct (forced)";
    } else if (!proxyHost_.empty() && proxyPort_ != 0) {
        net::Socks5Options options;
        options.host = proxyHost_;
        options.port = proxyPort_;
        options.username = proxyUser_;
        options.password = proxyPass_;
        proxy = std::move(options);
        proxySource = "form";
    } else if (app.bots != nullptr) {
        const bot::ProxyPool& pool = app.bots->proxyPool();
        core::Result<bot::ProxyEntry> entry = pool.single();
        if (entry.hasError()) {
            const std::vector<bot::ProxyEntry> entries = pool.entries();
            if (!entries.empty()) {
                entry = core::Result<bot::ProxyEntry>(entries.front());
            }
        }
        if (!entry.hasError() && entry.value().valid()) {
            net::Socks5Options options;
            options.host = entry.value().host;
            options.port = entry.value().port;
            options.username = entry.value().user;
            if (!entry.value().credentialKey.empty()) {
                const core::Result<std::string> password =
                    app.secrets.load(entry.value().credentialKey);
                if (!password.hasError()) {
                    options.password = password.value();
                }
            }
            proxy = std::move(options);
            proxySource = "pool";
        }
    }

    {
        const std::lock_guard lock(googleUrlMutex_);
        googleUrlPending_ = true;
        pendingGoogleUrl_.clear();
        googleStatus_ = proxy.has_value()
                            ? ("asking the server where sign-in starts (via " + proxy->host +
                               ":" + std::to_string(proxy->port) + ", " + proxySource + ")...")
                            : "asking the server where sign-in starts (direct)...";
    }
    LUM_INFO("ui.bots", "[google] sign-in URL fetch starting, proxy=%s (%s)",
             proxy.has_value()
                 ? (proxy->host + ":" + std::to_string(proxy->port)).c_str()
                 : "direct",
             proxySource);
    const core::Status scheduled = app.tasks.submit([this, proxy] {
        bot::GrowtopiaAuthenticator auth;
        if (proxy.has_value()) {
            auth.setProxy(*proxy);
        }
        const core::Result<game::DashboardLinks> links = auth.fetchDashboardLinks();
        const std::lock_guard lock(googleUrlMutex_);
        googleUrlPending_ = false;
        if (links.hasError()) {
            LUM_WARN("ui.bots", "[google] dashboard fetch failed: %s",
                     links.error().toString().c_str());
            googleStatus_ = "could not reach the dashboard: " + links.error().toString();
            return;
        }
        const std::string& entry = links.value().google;
        if (entry.empty()) {
            LUM_WARN("ui.bots", "[google] dashboard answered but offered no Google entry");
            googleStatus_ = "the server did not offer a Google sign-in";
            return;
        }
        LUM_INFO("ui.bots", "[google] entry URL obtained (%zu chars), opening the pane", entry.size());
        pendingGoogleUrl_ = entry;
    });
    if (!scheduled.isOk()) {
        const std::lock_guard lock(googleUrlMutex_);
        googleUrlPending_ = false;
        googleStatus_ = "could not schedule the task: " + scheduled.error().toString();
    }
}

} // namespace sylphie::ui
