#include "UI/Panels/PlayerPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"
#include "UI/Components/DataTable.hpp"

namespace zephyr::ui {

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

    struct PlayerRow {
        zephyr::bot::Bot* bot = nullptr;
        const zephyr::game::Player* player = nullptr;
    };
    std::vector<PlayerRow> rows;
    for (zephyr::bot::Bot* bot : app.bots->all()) {
        for (const zephyr::game::Player* player : bot->players().snapshot()) {
            if (onlyLocal_ && !player->isLocal) continue;
            if (!filter_.empty() && player->name.find(filter_) == std::string::npos) continue;
            rows.push_back(PlayerRow{bot, player});
        }
    }

    if (rows.empty()) {
        emptyState(filter_.empty() ? "no players in a world" : "no players match the filter",
                   filter_.empty() ? "players appear after a bot enters a world"
                                   : "clear the filter to see everyone");
        endPanelPage();
        return;
    }

    DataTable table("##players",
                    {{"Bot", 140.0f, false, false, false, false},
                     {"ID", 64.0f, false, false, true, false},
                     {"Name", 0.0f, true, false, false, false},
                     {"X", 52.0f, false, false, true, false},
                     {"Y", 52.0f, false, false, true, false},
                     {"State", 112.0f, false, false, false, false},
                     {"Local", 68.0f, false, false, false, false}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_ScrollY);
    if (table.begin(ImVec2(0.0f, ImGui::GetContentRegionAvail().y))) {
        for (const PlayerRow& row : rows) {
            if (!table.nextRow()) continue;
            table.textCell(0, row.bot->name());
            table.numberCell(1, std::to_string(row.player->netId));
            table.textCell(2, row.player->name);
            table.numberCell(3, std::to_string(row.player->x));
            table.numberCell(4, std::to_string(row.player->y));
            table.textCell(5, zephyr::game::toString(row.player->state));
            static_cast<void>(table.nextColumn(6));
            if (row.player->isLocal) badge("local", StatusKind::Running);
        }
    }
    table.end();

    endPanelPage();
}

} // namespace zephyr::ui
