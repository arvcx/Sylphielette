#include "UI/Panels/PlayerPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"

namespace sylphie::ui {

void PlayerPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    beginPanelPage("players");

    if (app.bots == nullptr || app.bots->count() == 0) {
        emptyState("no bots", "players appear once a bot joins a world");
        endPanelPage();
        return;
    }

    searchInput("players_filter", filter_, "Filter by name");
    ImGui::SameLine();
    static_cast<void>(toggleSwitch("players_local_only", "Local only", onlyLocal_,
                                   toggleSwitchWidth("Local only")));
    ImGui::Separator();

    const bool PlayersVisible = ImGui::BeginTable("##players", 7,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY);
    if (PlayersVisible) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Bot");
        ImGui::TableSetupColumn("Id", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("Name");
        ImGui::TableSetupColumn("X", ImGuiTableColumnFlags_WidthFixed, 50.0f);
        ImGui::TableSetupColumn("Y", ImGuiTableColumnFlags_WidthFixed, 50.0f);
        ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 100.0f);
        ImGui::TableSetupColumn("Local", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableHeadersRow();

        for (sylphie::bot::Bot* bot : app.bots->all()) {
            for (const sylphie::game::Player* player : bot->players().snapshot()) {
                if (onlyLocal_ && !player->isLocal) {
                    continue;
                }
                if (!filter_.empty() && player->name.find(filter_) == std::string::npos) {
                    continue;
                }
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                // Names can be arbitrarily long; a raw TextUnformatted in a table
                // cell clips with no way to read it. textEllipsizedCurrent adds
                // the "..." and the full value on hover (PRD §6.3).
                textEllipsizedCurrent(bot->name(), StatusKind::Neutral);
                ImGui::TableNextColumn();
                ImGui::Text("%d", player->netId);
                ImGui::TableNextColumn();
                textEllipsizedCurrent(player->name, StatusKind::Neutral);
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
        }
        // Inside the guard, deliberately: a false return from BeginTable() means
        // no table was pushed, so EndTable() here would pop a table that does
        // not exist. See DataTable::begin().
        ImGui::EndTable();
    }

    endPanelPage();
}

} // namespace sylphie::ui
