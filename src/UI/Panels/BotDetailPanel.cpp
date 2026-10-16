#include "UI/Panels/BotDetailPanel.hpp"
#include "UI/Components/WorldCanvas.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"
#include "UI/UIFonts.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <vector>

#include <imgui.h>

#include "Bot/Automation/AutomationManager.hpp"
#include "Bot/Automation/Presets.hpp"
#include "Bot/BotActions.hpp"
#include "Bot/FleetState.hpp"
#include "Bot/BotManager.hpp"
#include "Bot/BotState.hpp"
#include "Bot/Farming/FarmingEngine.hpp"
#include "Bot/Pathfinding/Pathfinder.hpp"
#include "Core/Application.hpp"
#include "Core/Logger.hpp"

namespace sylphie::ui {

namespace {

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
            // The status chip, coloured by state, is the one number a user
            // watches on this page.
            const StatusKind stateKind =
                bot->state() == bot::BotState::InWorld  ? StatusKind::Success
                : !bot::isOnline(bot->state())          ? StatusKind::Idle
                                                        : StatusKind::Running;
            badge(bot::toString(headerSnap.state), stateKind);
            ImGui::SameLine();
            ImGui::TextDisabled("%s  (%d, %d)", headerSnap.worldName.c_str(), headerSnap.x,
                                headerSnap.y);
            ImGui::EndChild();
        }
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
    }

    const char* tabGlyphs[] = {icon::Chart, icon::World, icon::Bots, icon::UserGroup,
                               icon::ListCheck, icon::Console};
    const char* tabLabels[] = {"Overview", "World", "Inventory", "Players", "Tasks", "Logs"};
    constexpr int tabCount = 6;

    // Sub-tab selector: a row of equal-width toggle buttons with an icon and a
    // label. Taller than a default button (40px) so it reads as a navigation
    // band rather than a second toolbar, and the active one carries the accent.
    if (ImGui::BeginChild("##botdetailtabs_bar", ImVec2(0.0f, 44.0f), ImGuiChildFlags_None)) {
        const ImGuiStyle& style = ImGui::GetStyle();
        // A negative width in ImGui means "fill to the right edge minus this",
        // not "one nth of the row". Compute the real equal width and take out the
        // spacing the row will spend.
        const float tabsWidth =
            (ImGui::GetContentRegionAvail().x -
             style.ItemSpacing.x * static_cast<float>(tabCount - 1)) /
            static_cast<float>(tabCount);
        const Palette p = palette();
        for (int i = 0; i < tabCount; ++i) {
            if (i > 0) {
                ImGui::SameLine();
            }
            const bool active = tab_ == i;
            if (active) {
                ImGui::PushStyleColor(ImGuiCol_Button,
                                      ImVec4(p.accent[0], p.accent[1], p.accent[2], 0.90f));
                ImGui::PushStyleColor(
                    ImGuiCol_ButtonHovered,
                    ImVec4(p.accentHover[0], p.accentHover[1], p.accentHover[2], 1.0f));
                ImGui::PushStyleColor(
                    ImGuiCol_ButtonActive,
                    ImVec4(p.accentActive[0], p.accentActive[1], p.accentActive[2], 1.0f));
            }
            if (ImGui::Button(icon::label(tabGlyphs[i], tabLabels[i]), ImVec2(tabsWidth, 40.0f))) {
                tab_ = i;
            }
            if (active) {
                ImGui::PopStyleColor(3);
            }
        }
        ImGui::EndChild();
    }
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    // Content
    if (ImGui::BeginChild("##botdetail_content", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None)) {
        switch (tab_) {
            case 0: drawOverview(*bot); break;
            case 1: drawWorld(*bot, context); break;
            case 2: drawInventory(*bot); break;
            case 3: drawPlayers(*bot); break;
            case 4: drawTasks(*bot); break;
            case 5: drawLogs(*bot); break;
        }
        ImGui::EndChild();
    }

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
        ImGui::EndChild();
    }
    WorldCanvas canvas;
    canvas.draw(bot, context.worldCanvas, *context.atlas);
}


void BotDetailPanel::drawOverview(sylphie::bot::Bot& bot) {
    const sylphie::bot::BotSnapshot snapshot = bot.snapshot();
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

    const bot::ConnectionStats stats = bot.connection().stats();

    // Two cards instead of eleven rows in one flat column. Session state and
    // traffic counters are what a user reads separately, and a wall of rows is
    // what made the tab unscannable.
    if (beginCard("overview_session", "Session")) {
        propertyRow("state", sylphie::bot::toString(snapshot.state));
        propertyRow("activity", sylphie::bot::toString(snapshot.activity));
        propertyRow("world", snapshot.worldName + " (" + std::to_string(snapshot.worldWidth) + "x" +
                                  std::to_string(snapshot.worldHeight) + ")");
        propertyRow("position", std::to_string(snapshot.x) + ", " + std::to_string(snapshot.y));
        propertyRow("uptime", formatDuration(snapshot.uptimeMs));
        propertyRow("server", stats.serverHost + ':' + std::to_string(stats.serverPort));
    }
    endCard();

    if (beginCard("overview_traffic", "Traffic")) {
        propertyRow("ping", std::to_string(snapshot.pingMs) + " ms");
        propertyRow("packets sent", std::to_string(snapshot.packetsSent));
        propertyRow("packets received", std::to_string(snapshot.packetsReceived));
        propertyRow("actions", std::to_string(snapshot.actionsCompleted) + " ok, " +
                                   std::to_string(snapshot.actionsFailed) + " failed");
        propertyRow("reconnects", std::to_string(stats.reconnects));
    }
    endCard();

    if (!snapshot.lastError.empty()) {
        coloredText(snapshot.lastError, StatusKind::Error);
    }
}

void BotDetailPanel::drawInventory(sylphie::bot::Bot& bot) {
    const sylphie::game::Inventory& inventory = bot.inventory();
    const std::vector<std::pair<size_t, uint16_t>> slots = [&] {
        std::vector<std::pair<size_t, uint16_t>> out;
        for (size_t i = 0; i < sylphie::game::kTotalSlots; ++i) {
            out.emplace_back(i, inventory.itemAt(i));
        }
        return out;
    }();

    ImGui::Text("%zu of %zu slots used", inventory.usedSlots(), sylphie::game::kTotalSlots);
    ImGui::Separator();

    // Twenty fixed 70px columns is wider than the panel, so the grid used to
    // clip and the labels collided. Fit as many equal cells as the width holds,
    // between a floor of 6 and the 20-slot hotbar.
    constexpr float kCellWidth = 84.0f;
    const int columns = std::clamp(
        static_cast<int>(ImGui::GetContentRegionAvail().x / kCellWidth), 6, 20);
    const bool InventoryVisible =
        ImGui::BeginTable("##inventory", columns,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_SizingStretchSame);
    if (InventoryVisible) {
        for (size_t i = 0; i < slots.size(); ++i) {
            if (i % static_cast<size_t>(columns) == 0) {
                ImGui::TableNextRow();
            }
            ImGui::TableNextColumn();
            const uint16_t itemId = slots[i].second;
            const bool hotbar = slots[i].first < sylphie::game::kHotbarSlots;
            const std::string label =
                itemId == sylphie::game::kEmptySlot
                    ? std::to_string(slots[i].first)
                    : (bot.items() != nullptr ? bot.items()->nameOf(itemId)
                                              : std::to_string(itemId));
            ImGui::PushID(static_cast<int>(slots[i].first));
            // A negative width stretches the cell to the column and clips a
            // long item name instead of letting it bleed into the next slot.
            if (ImGui::Selectable(label.c_str(), static_cast<int>(slots[i].first) == selectedSlot_,
                                  ImGuiSelectableFlags_AllowDoubleClick,
                                  ImVec2(-1.0f, 0.0f))) {
                selectedSlot_ = static_cast<int32_t>(slots[i].first);
            }
            if (hotbar && ImGui::IsItemHovered()) {
                setTooltip("hotbar slot");
            }
            ImGui::PopID();
        }
        // Only when BeginTable() returned true; a false return means no table was
        // pushed. See DataTable::begin().
        ImGui::EndTable();
    }

    const uint16_t selected = inventory.itemAt(static_cast<size_t>(std::max(0, selectedSlot_)));
    ImGui::Separator();
    if (selected == sylphie::game::kEmptySlot) {
        mutedText("slot " + std::to_string(selectedSlot_) + " is empty");
    } else {
        const std::string name =
            bot.items() != nullptr ? bot.items()->nameOf(selected) : std::to_string(selected);
        propertyRow("slot", std::to_string(selectedSlot_));
        propertyRow("item", name + " (#" + std::to_string(selected) + ')');
        propertyRow("count", std::to_string(inventory.countOf(selected)));
        if (ImGui::Button("Drop")) {
            const core::Status status = bot.drop(selected);
            if (!status.isOk()) {
                coloredText(status.error().toString(), StatusKind::Warning);
            }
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

void BotDetailPanel::drawTasks(sylphie::bot::Bot& bot) {
    if (bot.automation() == nullptr) {
        mutedText("automation is not available");
        return;
    }
    // Actions first: running something is what this tab is for, so the buttons
    // lead and the counters sit under them instead of pushing them below the
    // fold.
    sectionHeader("Queue", "run one task on this bot now");
    if (beginToolbarRow("task_actions")) {
        if (ImGui::Button("Farm", ImVec2(70.0f, 0.0f))) {
            sylphie::bot::FarmProfile profile;
            profile.world = bot.world().name().empty() ? "FARM" : bot.world().name();
            static_cast<void>(
                bot.automation()->enqueue(std::make_shared<sylphie::bot::FarmingTask>(profile)));
        }
        ImGui::SameLine();
        if (ImGui::Button("Replant", ImVec2(70.0f, 0.0f))) {
            static_cast<void>(bot.automation()->enqueue(
                std::make_shared<sylphie::bot::ReplantTask>(16, 6, 110)));
        }
        ImGui::SameLine();
        if (ImGui::Button("Collect", ImVec2(70.0f, 0.0f))) {
            static_cast<void>(bot.automation()->enqueue(
                std::make_shared<sylphie::bot::AutoCollectTask>(sylphie::bot::CollectProfile{})));
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(70.0f, 0.0f))) {
            static_cast<void>(bot.automation()->cancelAll());
        }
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
        }
    }
    endToolbarRow();

    const sylphie::bot::AutomationStats stats = bot.automation()->stats();
    if (beginCard("task_stats", "Automation")) {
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
        int warpMs = static_cast<int>(current.warpMs);
        int jitterMs = static_cast<int>(current.jitterMs);
        bool changed = false;
        changed |= ImGui::SliderInt("##walk_ms", &walkMs, 0, 3000, "walk %d ms");
        changed |= ImGui::SliderInt("##tile_ms", &tileMs, 0, 2000, "tile %d ms");
        // A wider range than the others because the default is three seconds
        // and the useful upper end is a deliberate "rarely" rather than a
        // cosmetic number. Dropping to walk's 3s ceiling would make the default
        // unreachable.
        changed |= ImGui::SliderInt("##warp_ms", &warpMs, 0, 30000, "warp %d ms");
        changed |= ImGui::SliderInt("##jitter_ms", &jitterMs, 0, 2000, "jitter 0-%d ms");
        if (changed) {
            sylphie::bot::ActionPacer::Settings pacing = current;
            pacing.walkMs = static_cast<uint32_t>(walkMs);
            pacing.tileMs = static_cast<uint32_t>(tileMs);
            pacing.warpMs = static_cast<uint32_t>(warpMs);
            pacing.jitterMs = static_cast<uint32_t>(jitterMs);
            bot.pacer().setSettings(pacing);
        }
        propertyRow("allowed", std::to_string(bot.pacer().allowed()));
        propertyRow("refused", std::to_string(bot.pacer().refused()));
        propertyRow("last delay", std::to_string(bot.pacer().lastDelayMs()) + " ms");
        if (bot.pacer().refused() > 0) {
            mutedText("Refused actions are waiting, not failing.");
        }
    }
    endCard();

    // sectionHeader draws its own rule, so a separator above it would double up.
    sectionHeader("History");
    for (const std::string& line : bot.automation()->history()) {
        mutedText(line);
    }
}

void BotDetailPanel::drawLogs(sylphie::bot::Bot& bot) {
    // A snapshot of this bot's own log. Every login step, state change and
    // server message the bot emitted is here, in order, without the rest of the
    // fleet mixed in.
    const std::vector<sylphie::bot::BotLogRecord> records = bot.logRecords();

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
                if (!logFilter_.empty() && record.message.find(logFilter_) == std::string::npos) {
                    continue;
                }
                text += formatLogClock(record.time);
                text += ' ';
                text += '[';
                text += core::toString(record.level);
                text += "] ";
                text += record.message;
                text += '\n';
            }
            ImGui::SetClipboardText(text.c_str());
        }
        setTooltip("Copy the filtered lines to the clipboard");
        ImGui::SameLine();
        ImGui::Checkbox("Auto scroll", &logAutoScroll_);
        ImGui::SameLine();
        searchInput("bot_logs_filter", logFilter_, "Search messages");
        ImGui::SameLine();
        const char* kSeverities[] = {"All", "Trace", "Debug", "Info", "Warn", "Error", "Fatal"};
        ImGui::SetNextItemWidth(90.0f);
        ImGui::Combo("##bot_severity", &logSeverity_, kSeverities, 7);
    }
    endToolbarRow();

    mutedText(std::to_string(records.size()) + " record(s) for this bot");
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
            if (!logFilter_.empty() && record.message.find(logFilter_) == std::string::npos) {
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

            const std::string clock = formatLogClock(record.time);
            const std::string prefix = std::string("[") + core::toString(record.level) + "]";
            ImGui::PushID(&record);
            ImGui::TextColored(timeColor, "%s", clock.c_str());
            ImGui::SameLine(72.0f);
            ImGui::TextColored(timeColor, "%s", prefix.c_str());
            ImGui::SameLine(140.0f);
            ImGui::TextColored(statusColor(kind), "%s", record.message.c_str());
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
