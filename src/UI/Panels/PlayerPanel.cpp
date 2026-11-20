#include "UI/Panels/PlayerPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"
#include "UI/PanelSettings.hpp"

#include <algorithm>
#include <cctype>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"
#include "Game/Text/ColorCodes.hpp"
#include "UI/Components/DataTable.hpp"

namespace zephyr::ui {

void PlayerPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    beginPanelPage("players");

    if (!settingsSeeded_) {
        // The filter is a view preference, but it is still a preference: it is
        // read from the file once, so the page opens the way it was left.
        onlyLocal_ = configBool(app, "ui.players_local_only", onlyLocal_);
        settingsSeeded_ = true;
    }

    if (app.bots == nullptr || app.bots->count() == 0) {
        emptyState("No bots", "Add a bot on the Bots page to see its players here.");
        endPanelPage();
        return;
    }

    searchInput("players_filter", filter_, "Filter by name");
    ImGui::SameLine();
    if (toggleSwitch("players_local_only", "Local only", onlyLocal_,
                     toggleSwitchWidth("Local only"))) {
        persistBool(app, "ui.players_local_only", onlyLocal_);
    }
    ImGui::Separator();

    struct PlayerRow {
        zephyr::bot::Bot* bot = nullptr;
        const zephyr::game::Player* player = nullptr;
    };
    // Filter matches what the user sees: a capitalised name must match a
    // lowercase query, so both sides are folded before comparing.
    const auto folded = [](const std::string& text) {
        std::string out = text;
        std::transform(out.begin(), out.end(), out.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return out;
    };
    const std::string needle = folded(filter_);
    std::vector<PlayerRow> rows;
    bool anyPlayer = false;
    for (zephyr::bot::Bot* bot : app.bots->all()) {
        for (const zephyr::game::Player* player : bot->players().snapshot()) {
            anyPlayer = true;
            if (onlyLocal_ && !player->isLocal) continue;
            if (!needle.empty() && folded(game::colorStripped(player->name)).find(needle) == std::string::npos) continue;
            rows.push_back(PlayerRow{bot, player});
        }
    }

    if (rows.empty()) {
        if (!needle.empty()) {
            emptyState("No players match the filter", "Clear the filter to see everyone.");
        } else if (anyPlayer) {
            emptyState("No local players", "Turn off \"Local only\" to see the other players.");
        } else {
            emptyState("No players in a world", "Warp a bot into a world to see who is there.");
        }
        endPanelPage();
        return;
    }

    DataTable table("##players",
                    {{"Bot", 140.0f, false, true, false, false},
                     {"ID", 64.0f, false, true, true, false},
                     {"Name", 0.0f, true, true, false, false},
                     {"X", 52.0f, false, true, true, false},
                     {"Y", 52.0f, false, true, true, false},
                     {"State", 112.0f, false, true, false, false},
                     {"Local", 68.0f, false, false, false, false}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_ScrollY);
    // The table owns which column is sorted; the panel owns the comparator.
    // Reading the state before begin() applies last frame's header click.
    if (const int sortColumn = table.sortedColumn(); sortColumn >= 0) {
        const bool ascending = table.ascending();
        const auto by = [sortColumn](const PlayerRow& a, const PlayerRow& b) {
            switch (sortColumn) {
                case 0: return a.bot->name() < b.bot->name();
                case 1: return a.player->netId < b.player->netId;
                case 3: return a.player->x < b.player->x;
                case 4: return a.player->y < b.player->y;
                case 5: return zephyr::game::toString(a.player->state) <
                                   zephyr::game::toString(b.player->state);
                default: return game::colorStripped(a.player->name) < game::colorStripped(b.player->name);
            }
        };
        std::sort(rows.begin(), rows.end(), [by, ascending](const PlayerRow& a, const PlayerRow& b) {
            return ascending ? by(a, b) : by(b, a);
        });
    }
    if (table.begin(ImVec2(0.0f, ImGui::GetContentRegionAvail().y))) {
        for (const PlayerRow& row : rows) {
            if (!table.nextRow()) continue;
            table.textCell(0, row.bot->name());
            table.numberCell(1, std::to_string(row.player->netId));
            const float width = table.nextColumn(2);
            growtopiaText(row.player->name, ImGui::GetColorU32(ImGuiCol_Text), width);
            table.numberCell(3, std::to_string(row.player->x));
            table.numberCell(4, std::to_string(row.player->y));
            table.textCell(5, zephyr::game::toString(row.player->state));
            static_cast<void>(table.nextColumn(6));
            if (row.player->isLocal) badge("local", StatusKind::Neutral);
        }
    }
    table.end();

    endPanelPage();
}

} // namespace zephyr::ui
