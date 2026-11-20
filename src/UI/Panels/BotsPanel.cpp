#include "UI/Panels/BotsPanel.hpp"
#include "UI/Panels/AccountFile.hpp"
#include "UI/Panels/BotStatusText.hpp"
#include "UI/Panels/BotDetailPanel.hpp"
#include "UI/Login/GrowIdGenerator.hpp"
#include "UI/UIAsync.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"
#include "UI/UINotify.hpp"
#include "UI/PanelSettings.hpp"


#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Bot/GrowtopiaAuthenticator.hpp"
#include "Core/Application.hpp"
#include "Core/TaskManager.hpp"
#include "Game/Net/GrowtopiaLogin.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/UIIcons.hpp"

namespace zephyr::ui {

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
void sortBots(std::vector<zephyr::bot::BotSnapshot>& rows, int column, bool ascending,
              const zephyr::bot::ProxyPool& pool) {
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
            return byText(zephyr::bot::toString(
                              zephyr::bot::resolveProxyStatus(a, pool).state),
                          zephyr::bot::toString(
                              zephyr::bot::resolveProxyStatus(b, pool).state));
        case kColTask:
            return byText(a.taskName, b.taskName);
        default:
            return false;
        }
    });
}

} // namespace

void BotsPanel::drawWorkspace(PanelContext& context, BotDetailPanel* detail) {
    beginPanelPage("bots_workspace");
    core::AppContext& app = *context.app;
    if (app.bots == nullptr) {
        emptyState("Bot manager unavailable");
        endPanelPage();
        return;
    }
    const auto all = app.bots->snapshots();
    std::erase_if(batchSelection_, [&](uint32_t id) {
        return std::none_of(all.begin(), all.end(),
                            [id](const auto& row) { return row.id == id; });
    });
    if (all.empty()) {
        context.selectedBotId = 0;
        filter_.clear();
    } else if (app.bots->find(context.selectedBotId) == nullptr) {
        context.selectedBotId = all.front().id;
    }
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float width = available.x;
    const float height = std::max(ImGui::GetFrameHeight(), available.y - 2.0f);
    const bool stacked = width < 650.0f;
    bool openAddBot = false;
    const auto sidebar = [&] {
        searchInput("bots_filter", filter_, "Search");
        const auto matchesFilter = [&](const bot::BotSnapshot& row) {
            return filter_.empty() ||
                   (botDisplayName(row) + " " + row.worldName).find(filter_) != std::string::npos;
        };
        const bool hasMatches = std::ranges::any_of(all, matchesFilter);
        bool running = false;
        size_t completed = 0, total = 0, failed = 0;
        std::string current;
        {
            const std::lock_guard lock(reconnectBatch_->mutex);
            running = reconnectBatch_->running;
            completed = reconnectBatch_->completed;
            total = reconnectBatch_->total;
            failed = reconnectBatch_->failed;
            current = reconnectBatch_->current;
        }
        // The selection row only exists while something is selected. It used
        // to be always there: "Select all | 0 selected" and a disabled
        // "Reconnect selected" on every page load, which is two controls that
        // do nothing and a count of nothing.
        if (!batchSelection_.empty()) {
            ImGui::BeginDisabled(running);
            if (ImGui::SmallButton("Clear selection")) {
                batchSelection_.clear();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            mutedText(std::to_string(batchSelection_.size()) + " selected");
        } else {
            ImGui::BeginDisabled(!hasMatches);
            if (ImGui::SmallButton(filter_.empty() ? "Select all" : "Select matches")) {
                for (const auto& row : all) {
                    if (matchesFilter(row)) batchSelection_.insert(row.id);
                }
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            mutedText(countLabel(all.size(), "bot"));
        }
        // The batch action only exists while there is a selection to act on.
        if (!batchSelection_.empty()) {
            ImGui::BeginDisabled(running);
            if (ImGui::Button("Reconnect selected", ImVec2(-1, 0))) {
                std::vector<uint32_t> ids;
                for (const auto& row : all) if (batchSelection_.contains(row.id)) ids.push_back(row.id);
                auto progress = reconnectBatch_;
                {
                    const std::lock_guard lock(progress->mutex);
                    progress->running = true;
                    progress->completed = progress->failed = 0;
                    progress->total = ids.size();
                }
                const core::Status posted = app.tasks.submit([progress, bots = app.bots, ids, &app] {
                    for (uint32_t id : ids) {
                        if (app.shuttingDown.load()) break;
                        {
                            const std::lock_guard lock(progress->mutex);
                            progress->current = std::to_string(id);
                        }
                        const core::Status result = bots->reconnect(id);
                        const std::lock_guard lock(progress->mutex);
                        ++progress->completed;
                        if (!result.isOk()) ++progress->failed;
                    }
                    const std::lock_guard lock(progress->mutex);
                    progress->running = false;
                    progress->current.clear();
                });
                if (!posted.isOk()) {
                    const std::lock_guard lock(progress->mutex);
                    progress->running = false;
                }
            }
            ImGui::EndDisabled();

            const auto selectedActive = [&](const bot::BotSnapshot& row) {
                return batchSelection_.contains(row.id) && botIsBusy(row.state) &&
                       row.state != bot::BotState::Disconnecting;
            };
            if (actionButton(icon::Stop, "Stop selected",
                             !running && std::ranges::any_of(all, selectedActive),
                             "Disconnect selected bots and cancel their pending connections",
                             1, 0.0f, ButtonVariant::Secondary)) {
                std::size_t failedStops = 0;
                for (const auto& row : all) {
                    if (selectedActive(row) && !app.bots->stop(row.id).isOk()) {
                        ++failedStops;
                    }
                }
                if (failedStops != 0) {
                    notify("Could not stop " + std::to_string(failedStops) + " selected bot(s)",
                           StatusKind::Error);
                }
            }
        }
        const float footerHeight = 3.0f * ImGui::GetFrameHeightWithSpacing();
        if (ImGui::BeginChild("##bot_rows", ImVec2(0, -footerHeight), ImGuiChildFlags_Borders)) {
            for (const auto& row : all) {
                if (!matchesFilter(row)) continue;
                ImGui::PushID(static_cast<int>(row.id));
                bool checked = batchSelection_.contains(row.id);
                // Smaller checkbox for this dense sidebar. ImGui has no
                // SmallCheckbox member, so it comes from the theme's style var
                // (GrabPadding) like the other small controls.
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 2.0f));
                const bool edited = ImGui::Checkbox("##batch", &checked);
                ImGui::PopStyleVar();
                if (edited) {
                    if (checked) batchSelection_.insert(row.id);
                    else batchSelection_.erase(row.id);
                }
                ImGui::SameLine();
                std::string name = botDisplayName(row);
                const bool banned = botIsBanned(row);
                if (banned) name += " (BANNED)";
                const bool online = bot::isOnline(row.state);
                if (online || banned) {
                    ImGui::PushStyleColor(ImGuiCol_Text, statusColor(
                        online ? StatusKind::Success : StatusKind::Error));
                }
                const float selectableWidth = ImGui::GetContentRegionAvail().x;
                const std::string visibleName = ellipsize(name, selectableWidth);
                if (ImGui::Selectable((visibleName + "###bot_name").c_str(),
                                      context.selectedBotId == row.id || checked,
                                      0, ImVec2(0, ImGui::GetFrameHeight()))) {
                    context.selectedBotId = row.id;
                    if (!running && ImGui::GetIO().KeyCtrl) {
                        if (checked) batchSelection_.erase(row.id);
                        else batchSelection_.insert(row.id);
                    }
                }
                if (online || banned) ImGui::PopStyleColor();
                // A name wider than the row is clipped by the Selectable itself,
                // so the full name (with the BANNED suffix) is disclosed on
                // hover. Measured, not always-on: short names get no tooltip.
                // Skipped while the row's popup is open, so it cannot draw
                // over the right-click menu.
                if (visibleName != name &&
                    !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) {
                    setTooltip(name);
                }
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && (online || !banned)) {
                    context.selectedBotId = row.id;
                    ImGui::OpenPopup("##bot_menu");
                }
                if (ImGui::BeginPopup("##bot_menu")) {
                    const bool actEnabled = !botIsBusy(row.state) && !running;
                    if (online) {
                        if (ImGui::MenuItem("Disconnect", nullptr, false, actEnabled)) {
                            if (bot::Bot* bot = app.bots->find(row.id)) {
                                static_cast<void>(bot->stop(bot::DisconnectReason::UserRequest));
                            }
                            ImGui::CloseCurrentPopup();
                        }
                    } else if (!banned) {
                        if (ImGui::MenuItem("Connect", nullptr, false, actEnabled)) {
                            static_cast<void>(startBotAsync(app, row.id));
                            ImGui::CloseCurrentPopup();
                        }
                        if (ImGui::MenuItem("Reconnect", nullptr, false, actEnabled)) {
                            static_cast<void>(reconnectBotAsync(app, row.id));
                            ImGui::CloseCurrentPopup();
                        }
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
            if (!hasMatches) mutedText("No matching bots", true);
        }
        ImGui::EndChild();
        openAddBot = actionButton(icon::User, "Add bot", true,
                                  "Add a bot by credentials or by a seller token", 1, 0.0f,
                                  ButtonVariant::Primary);
        const size_t deleteCount = batchSelection_.empty() ? (app.bots->find(context.selectedBotId) ? 1u : 0u)
                                                           : batchSelection_.size();
        if (actionButton(icon::Delete, deleteCount > 1 ? "Remove selected" : "Remove bot",
                         deleteCount > 0 && !running,
                         "Remove the selected bot(s) and clear their stored credentials", 1, 0.0f,
                         ButtonVariant::Destructive)) {
            pendingDeleteIds_.clear();
            if (batchSelection_.empty()) pendingDeleteIds_.push_back(context.selectedBotId);
            else pendingDeleteIds_.assign(batchSelection_.begin(), batchSelection_.end());
            confirmDeleteOpen_ = true;
        }
        const float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button("Start all", ImVec2(half, 0))) static_cast<void>(startAllBotsAsync(app));
        ImGui::SameLine();
        if (ImGui::Button("Stop all", ImVec2(half, 0))) static_cast<void>(app.bots->stopAll());
    };
    const auto details = [&] { if (detail != nullptr) detail->draw(context, true); };
    if (all.empty()) {
        const float cardWidth = std::min(space(74), width);
        const auto& style = ImGui::GetStyle();
        const float cardHeight = textSize(TextStyle::H1) + ImGui::GetTextLineHeight() +
                                 ImGui::GetFrameHeight() + space(2) +
                                 3.0f * style.ItemSpacing.y + 2.0f * style.WindowPadding.y;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (width - cardWidth) * 0.5f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + std::max(0.0f, (available.y - cardHeight) * 0.5f));
        if (beginCard("empty_fleet", "", cardWidth)) {
            const auto center = [](float itemWidth) {
                const float offset = (ImGui::GetContentRegionAvail().x - itemWidth) * 0.5f;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, offset));
            };
            {
                constexpr const char* heading = "No bots yet";
                const TextStyleScope title(TextStyle::H1);
                center(ImGui::CalcTextSize(heading).x);
                ImGui::TextUnformatted(heading);
            }
            constexpr const char* description = "Add your first bot to get started.";
            center(ImGui::CalcTextSize(description).x);
            mutedText(description, true);
            ImGui::Dummy(ImVec2(0.0f, space(2)));
            const float buttonWidth = std::min(space(26), ImGui::GetContentRegionAvail().x);
            center(buttonWidth);
            openAddBot = actionButton(icon::User, "Add bot", true, nullptr, 0, buttonWidth,
                                      ButtonVariant::Primary);
        }
        endCard();
    } else if (!stacked) {
        if (ImGui::BeginTable("##bots_workspace_split", 2, ImGuiTableFlags_SizingStretchProp,
                              ImVec2(width, height))) {
            ImGui::TableSetupColumn("##list", ImGuiTableColumnFlags_WidthFixed,
                                    std::clamp(width * 0.20f, 192.0f, 240.0f));
            ImGui::TableSetupColumn("##details", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (ImGui::BeginChild("##bots_sidebar", ImVec2(0, 0), ImGuiChildFlags_Borders)) sidebar();
            ImGui::EndChild();
            ImGui::TableNextColumn();
            if (ImGui::BeginChild("##bots_details", ImVec2(0, 0), ImGuiChildFlags_Borders)) details();
            ImGui::EndChild();
            ImGui::EndTable();
        }
    } else {
        // Stacked split shares the available height instead of fixed 260/360:
        // at 1100x700 the fixed pair exceeded the content region and the
        // details child clipped fleet rows. Both children scroll internally.
        const float sidebarMax = height * 0.6f;
        const float sidebarH = std::clamp(height * 0.42f, std::min(180.0f, sidebarMax), sidebarMax);
        const float detailsH = std::max(120.0f, height - sidebarH - space(1));
        if (ImGui::BeginChild("##bots_sidebar", ImVec2(0, sidebarH), ImGuiChildFlags_Borders)) sidebar();
        ImGui::EndChild();
        if (ImGui::BeginChild("##bots_details", ImVec2(0, detailsH),
                              ImGuiChildFlags_Borders)) details();
        ImGui::EndChild();
    }
    if (openAddBot) ImGui::OpenPopup("Add bot##add_bot_modal");
    // Form height derives from the page content height, not DisplaySize.y:
    // the old 0.62*DisplaySize form was oversized on small windows.
    const float formH = std::clamp(height * 0.62f, 240.0f, 420.0f);
    ImGui::SetNextWindowSizeConstraints(ImVec2(400, 0), ImVec2(560, std::max(320.0f, height + 80.0f)));
    if (ImGui::BeginPopupModal("Add bot##add_bot_modal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::BeginTabBar("##add_bot_modes")) {
            if (ImGui::BeginTabItem("Single bot")) {
                if (ImGui::BeginChild("##add_bot_form", ImVec2(0, formH))) drawCreateForm(context);
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Bulk ltoken")) {
                if (ImGui::BeginChild("##bulk_token_form", ImVec2(0, formH))) drawBulkTokens(context);
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        if (ImGui::Button("Close", ImVec2(-1, 0))) {
            std::ranges::fill(bulkTokens_, '\0');
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // Batch-delete confirmation, same two-press shape as proxy removal.
    if (confirmAction("bots_delete", confirmDeleteOpen_,
                     pendingDeleteIds_.size() == 1
                         ? std::string("Delete 1 bot?")
                         : std::string("Delete ") + std::to_string(pendingDeleteIds_.size()) + " bots?",
                     "Selected bot(s) will be removed and their stored credentials cleared. "
                     "This cannot be undone.",
                     "Delete")) {
        std::vector<uint32_t> ids = pendingDeleteIds_;
        bool anyFailed = false;
        for (uint32_t id : ids) {
            const core::Status status = app.bots->remove(id);
            if (!status.isOk()) {
                anyFailed = true;
                notify(std::string("Delete bot #") + std::to_string(id) + " failed: " +
                       std::string(status.error().message()),
                       StatusKind::Error);
            }
        }
        batchSelection_.clear();
        pendingDeleteIds_.clear();
        if (std::find(ids.begin(), ids.end(), context.selectedBotId) != ids.end()) context.selectedBotId = 0;
        if (!anyFailed) {
            notify(ids.size() == 1
                       ? std::string("Bot deleted.")
                       : std::string("Deleted ") + std::to_string(ids.size()) + " bots.",
                   StatusKind::Success);
        }
        // Persist so removals survive a restart.
        static_cast<void>(app.bots->save());
        static_cast<void>(app.saveAll());
    }

    endPanelPage();
}

void BotsPanel::draw(PanelContext& context, BotDetailPanel* detail) {
    drawWorkspace(context, detail);
}

void BotsPanel::drawBulkTokens(PanelContext& context) {
    ImGui::TextWrapped("Paste one ltoken per line. Use name|ltoken to name a bot.");
    ImGui::InputTextMultiline(
        "##bulk_ltokens", bulkTokens_.data(), bulkTokens_.size(),
        ImVec2(-1, ImGui::GetTextLineHeightWithSpacing() * 8),
        ImGuiInputTextFlags_NoUndoRedo | ImGuiInputTextFlags_CallbackResize,
        [](ImGuiInputTextCallbackData* data) {
            auto& buffer = *static_cast<std::vector<char>*>(data->UserData);
            buffer.resize(static_cast<size_t>(data->BufSize));
            data->Buf = buffer.data();
            return 0;
        },
        &bulkTokens_);
    ImGui::BeginDisabled(bulkTokens_.front() == '\0');
    const bool import = ImGui::Button("Import tokens", ImVec2(-1, 0));
    ImGui::EndDisabled();
    if (!import) return;

    auto& bots = *context.app->bots;
    const AccountFile parsed = parseBulkTokens(bulkTokens_.data());
    const auto foldName = [](std::string name) {
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) {
            return static_cast<char>(std::tolower(ch));
        });
        return name;
    };
    std::unordered_set<std::string> taken;
    constexpr std::string_view tokenKeyPrefix = "ltoken.bot.";
    for (const auto* bot : bots.all()) {
        const auto config = bot->configSnapshot();
        taken.insert(foldName(config.name));
        taken.insert(foldName(config.username));
        std::string_view key = config.ltokenKey;
        if (key.starts_with(tokenKeyPrefix)) {
            key.remove_prefix(tokenKeyPrefix.size());
            taken.insert(foldName(std::string(key)));
        }
    }
    std::unordered_set<std::string_view> importedTokens;
    std::string firstError;
    size_t added = 0;
    size_t next = 1;
    for (const auto& account : parsed.accounts) {
        if (importedTokens.contains(account.ltoken)) continue;
        std::string name = account.name;
        if (name.empty()) {
            do {
                name = "token_bot" + std::to_string(next++);
            } while (taken.contains(name));
        }
        const auto key = foldName(name);
        if (taken.contains(key)) continue;

        bot::BotConfig config;
        config.name = name;
        const auto result = bots.createFromToken(name, account.ltoken, config);
        if (result.hasError()) {
            const auto& error = result.error();
            if (firstError.empty()) firstError = error.message();
            if (error.code() == core::ErrorCode::LICENSE_BOT_LIMIT_EXCEEDED ||
                error.code() == core::ErrorCode::PROXY_LIMIT_EXCEEDED) break;
            continue;
        }
        taken.insert(key);
        importedTokens.insert(account.ltoken);
        if (added++ == 0) context.selectedBotId = result.value();
    }

    const size_t skipped = parsed.accounts.size() + parsed.rejectedLines.size() - added;
    std::string summary = "Imported " + std::to_string(added) + " · " +
                          std::to_string(skipped) + " skipped";
    if (!firstError.empty()) summary += ". " + firstError;
    if (added != 0) {
        std::ranges::fill(bulkTokens_, '\0');
        if (!bots.save().isOk()) {
            notify(summary + ". Could not save the fleet.", StatusKind::Error);
            return;
        }
    }
    notify(summary, skipped == 0 && added != 0 ? StatusKind::Success : StatusKind::Warning);
}

void BotsPanel::drawCreateForm(PanelContext& context) {
    core::AppContext& app = *context.app;
    if (!settingsSeeded_) {
        // The two choices this form makes that outlive the form: whether the
        // password is remembered, and whether the sign-in fetch skips the
        // proxy. Read once, so a value the file holds is the value the form
        // opens with.
        rememberCredentials_ = configBool(app, "bots.remember_credentials", rememberCredentials_);
        googleUseDirect_ = configBool(app, "proxy.force_direct", googleUseDirect_);
        settingsSeeded_ = true;
    }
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
                    // Every touch of signInStatus_ takes this lock: the fetch task
                    // writes it from the pool while this frame draws, and a
                    // concurrent clear()/assign on a std::string is a race, not
                    // just a stale read.
                    const std::lock_guard lock(googleUrlMutex_);
                    signInStatus_.clear();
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
        // never reaches Zephyr. The Grow ID doubles as the fallback bot name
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
        textField("proxyHost", proxyHost_, "SOCKS5 host (blank = auto)");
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

    if (toggleSwitch("remember_credentials", "Remember credentials", rememberCredentials_)) {
        persistBool(app, "bots.remember_credentials", rememberCredentials_);
    }

    // The Google pane and its state only matter in Google mode, but the object
    // is kept anyway so a finished sign-in is not lost when the user clicks away
    // to another mode and back. The WebView2 pane runs when the Runtime is
    // installed; otherwise a spawned Chromium drives the same flow through its
    // debugger, so a VPS without WebView2 is not a dead end.
    SignInBackend* backend = ensureSignIn();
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
                signInStatus_.clear();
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
            backend->start(url, googleEmail_, googleAccountName_);
        }
    }
    GoogleSignInResult signIn = backend->result();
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
            signInStatus_.clear();
        } else {
            const std::string message = "could not store the token: " + stored.error().toString();
            {
                const std::lock_guard lock(googleUrlMutex_);
                signInStatus_ = message;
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
            status = signInStatus_;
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
            if (toggleSwitch("google_use_direct", "Force direct (ignore proxy)",
                             googleUseDirect_)) {
                persistBool(app, "proxy.force_direct", googleUseDirect_);
            }
            if (ImGui::Button("Sign in with Google", ImVec2(-1.0f, 0.0f))) {
                googleTokenStored_ = false;
                googleAutoCreated_ = false;
                googleAccountName_.clear();
                pendingLtokenKey_.clear();
                pendingLtokenUser_.clear();
                {
                    const std::lock_guard lock(googleUrlMutex_);
                    signInStatus_.clear();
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
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(palette().accent.x, palette().accent.y,
                                                  palette().accent.z, 0.85f));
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

    zephyr::bot::BotConfig config;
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
    // create() only registers the bot in memory; persist at once so a new bot
    // survives a restart without a manual save anywhere (there is none).
    static_cast<void>(app.bots->save());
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
        signInStatus_.clear();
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

SignInBackend* BotsPanel::ensureSignIn() {
    if (signInBackend_ != nullptr) {
        return signInBackend_.get();
    }
    if (webView2RuntimePresent()) {
        signInBackend_ = std::make_unique<GoogleSignIn>();
        LUM_INFO("ui.bots", "[google] WebView2 Runtime present; using the embedded pane");
    } else {
        signInBackend_ = std::make_unique<BrowserSignIn>();
        LUM_INFO("ui.bots", "[google] no WebView2 Runtime; falling back to a spawned Chromium");
    }
    return signInBackend_.get();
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
        const auto entries = pool.entries();
        const auto available = std::find_if(entries.begin(), entries.end(),
                                            [](const bot::ProxyEntry& entry) { return !entry.isDown(); });
        if (available == entries.end() && !entries.empty()) {
            signInStatus_ = "No usable proxy in the pool";
            return;
        }
        if (available != entries.end()) {
            net::Socks5Options options;
            options.host = available->host;
            options.port = available->port;
            options.username = available->user;
            if (!available->credentialKey.empty()) {
                const core::Result<std::string> password =
                    app.secrets.load(available->credentialKey);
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
        signInStatus_ = proxy.has_value()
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
            signInStatus_ = "could not reach the dashboard: " + links.error().toString();
            return;
        }
        const std::string& entry = links.value().google;
        if (entry.empty()) {
            LUM_WARN("ui.bots", "[google] dashboard answered but offered no Google entry");
            signInStatus_ = "the server did not offer a Google sign-in";
            return;
        }
        LUM_INFO("ui.bots", "[google] entry URL obtained (%zu chars), opening the pane", entry.size());
        pendingGoogleUrl_ = entry;
    });
    if (!scheduled.isOk()) {
        const std::lock_guard lock(googleUrlMutex_);
        googleUrlPending_ = false;
        signInStatus_ = "could not schedule the task: " + scheduled.error().toString();
    }
}

} // namespace zephyr::ui
