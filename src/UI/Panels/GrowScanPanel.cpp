#include "UI/Panels/GrowScanPanel.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <imgui.h>

#include "Bot/Bot.hpp"
#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"
#include "Game/Players/Player.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UIWidgets.hpp"

namespace sylphie::ui {

namespace {

std::string lowered(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string blockName(const sylphie::game::ScanBlock& block) {
    return block.name.empty() ? ("unknown item #" + std::to_string(block.id)) : block.name;
}

std::string shareOf(const sylphie::game::WorldScanSummary& summary, uint32_t count) {
    if (summary.tilesScanned == 0) {
        return "-";
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.1f%%",
                  100.0 * static_cast<double>(count) / static_cast<double>(summary.tilesScanned));
    return buffer;
}

/// One row of the Floating tab: every stack of an item id collapsed into a group,
/// positioned by its nearest stack. scanWorld returns stacks nearest-first, so
/// the first stack seen for an id is its nearest one.
struct DropGroup {
    uint16_t id = 0;
    std::string name;
    uint32_t stacks = 0;
    uint64_t amount = 0;
    int32_t tileX = 0;
    int32_t tileY = 0;
    int32_t distanceTiles = 0;
    bool isGem = false;
};

std::vector<DropGroup> groupDrops(const sylphie::game::WorldScanResult& scan) {
    std::vector<DropGroup> groups;
    std::unordered_map<uint16_t, size_t> indexOf;
    for (const sylphie::game::ScanDrop& drop : scan.drops) {
        const auto found = indexOf.find(drop.id);
        if (found == indexOf.end()) {
            DropGroup group;
            group.id = drop.id;
            group.name = drop.name;
            group.tileX = drop.tileX;
            group.tileY = drop.tileY;
            group.distanceTiles = drop.distanceTiles;
            group.isGem = drop.isGem;
            indexOf.emplace(drop.id, groups.size());
            groups.push_back(std::move(group));
        }
        DropGroup& group = groups[indexOf[drop.id]];
        ++group.stacks;
        group.amount += drop.count;
    }
    return groups;
}

} // namespace

void GrowScanPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    sylphie::bot::Bot* bot = nullptr;
    if (app.bots != nullptr && context.selectedBotId != 0) {
        bot = app.bots->find(context.selectedBotId);
    }

    if (beginPanelPage("growscan_page")) {
        // Ordered empty states, most fundamental first, each naming its real
        // reason rather than showing an empty frame.
        if (bot == nullptr) {
            if (app.bots == nullptr || app.bots->count() == 0) {
                emptyState("no bots", "create a bot on the Bots page, then scan its world here");
            } else {
                emptyState("no bot selected",
                           "select a bot on the Bots page and its world is scanned here");
            }
        } else if (!bot->hasWorld()) {
            emptyState("the bot is not in a world",
                       std::string(bot->name()) + " has not received a world; join one first");
        } else {
            refreshIfDue(*bot);
            drawToolbar(*bot);
            drawSummary(*bot);

            static const char* kTabs[] = {"Blocks", "Floating"};
            const int picked = sectionTabs("growscan_tabs", subTab_, kTabs, 2);
            if (picked >= 0) {
                subTab_ = picked;
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (subTab_ == 1) {
                drawFloating(*bot);
            } else {
                drawBlocks(*bot);
            }
        }
    }
    endPanelPage();
}

void GrowScanPanel::refreshIfDue(sylphie::bot::Bot& bot) {
    const game::World& world = bot.world().world();
    const bool keyChanged = !hasScan_ || bot.id() != scannedBotId_ ||
                            world.name() != scannedWorld_ || world.width() != scannedW_ ||
                            world.height() != scannedH_;
    const double now = ImGui::GetTime();
    const bool due =
        keyChanged || forceScan_ || (autoRefresh_ && now - lastScanAt_ >= intervalSec_);
    if (!due) {
        return;
    }
    const game::Player* local = bot.localPlayer();
    scan_ = game::scanWorld(world, bot.items(), local != nullptr ? local->x : 0,
                            local != nullptr ? local->y : 0,
                            static_cast<uint32_t>(bot.players().size()));
    hasScan_ = true;
    forceScan_ = false;
    lastScanAt_ = now;
    scannedBotId_ = bot.id();
    scannedWorld_ = world.name();
    scannedW_ = world.width();
    scannedH_ = world.height();
    ++scanGeneration_;
    if (selectedBlock() == nullptr) {
        selectedId_ = 0;
    }
}

void GrowScanPanel::drawToolbar(sylphie::bot::Bot& bot) {
    static_cast<void>(bot);
    if (beginToolbarRow("growscan_toolbar")) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(icon::label(icon::ViewError, scannedWorld_.c_str()));
        ImGui::SameLine();
        mutedText(std::to_string(scannedW_) + " x " + std::to_string(scannedH_));
        setTooltip("world size in tiles");

        ImGui::SameLine();
        mutedText(formatCount(scan_.summary.tilesScanned) + " tiles");
        setTooltip("every tile scanned, in one pass under the world's read lock");

        ImGui::SameLine();
        if (ImGui::Button("Refresh", ImVec2(78.0f, 0.0f))) {
            forceScan_ = true;
        }
        setTooltip("Scan the loaded world again now");

        ImGui::SameLine();
        ImGui::Checkbox("Auto-refresh", &autoRefresh_);
        setTooltip("Rescan once a second while this page is open");

        ImGui::SameLine();
        searchInput("growscan_query", query_, "Filter item name");
    }
    endToolbarRow();
}

void GrowScanPanel::drawSummary(sylphie::bot::Bot& bot) {
    const game::WorldScanSummary& s = scan_.summary;
    const bool open = ImGui::BeginTable("##growscan_summary", 2, ImGuiTableFlags_SizingStretchProp);
    if (open) {
        ImGui::TableSetupColumn("##sum_left", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##sum_right", ImGuiTableColumnFlags_WidthStretch);

        ImGui::TableNextColumn();
        propertyRow("foreground", std::to_string(s.nonEmptyForeground) + " tiles, " +
                                      std::to_string(s.distinctForegroundIds) + " item(s)");
        propertyRow("background", std::to_string(s.nonEmptyBackground) + " tiles, " +
                                      std::to_string(s.distinctBackgroundIds) + " item(s)");
        propertyRow("locks", std::to_string(s.locks));
        propertyRow("seeds", std::to_string(s.seeds));

        ImGui::TableNextColumn();
        propertyRow("floating", std::to_string(s.droppedStacks) + " stack(s), " +
                                    std::to_string(s.droppedAmount) + " item(s)");
        propertyRow("gems on floor",
                    std::to_string(s.gemStacks) + " stack(s), " +
                        std::to_string(s.gemsOnFloor) + " gem(s)");
        propertyRow("players / npcs", std::to_string(s.playersPresent) + " / " +
                                          std::to_string(s.npcsPresent));
        // Only when the server has said: "0 coins" and "not told yet" are
        // different facts and only one of them is worth printing.
        if (bot.hasBalance()) {
            propertyRow("balance", formatCount(static_cast<uint64_t>(bot.gems())) + " gems, " +
                                       formatCount(static_cast<uint64_t>(bot.coins())) +
                                       " coins");
        }
        ImGui::EndTable();
    }
    ImGui::Separator();
}

const sylphie::game::ScanBlock* GrowScanPanel::selectedBlock() const {
    if (selectedId_ == 0) {
        return nullptr;
    }
    const std::vector<game::ScanBlock>& rows =
        selectedBackground_ ? scan_.background : scan_.foreground;
    for (const game::ScanBlock& row : rows) {
        if (row.id == selectedId_) {
            return &row;
        }
    }
    return nullptr;
}

void GrowScanPanel::rebuildView(int sortColumn, bool ascending) {
    view_.clear();
    const std::string needle = lowered(query_);
    const auto append = [&](const std::vector<game::ScanBlock>& rows) {
        for (const game::ScanBlock& row : rows) {
            if (layer_ == 1 && row.background) {
                continue;
            }
            if (layer_ == 2 && !row.background) {
                continue;
            }
            if (!needle.empty() && lowered(row.name).find(needle) == std::string::npos &&
                std::to_string(row.id) != query_) {
                continue;
            }
            view_.push_back(&row);
        }
    };
    append(scan_.foreground);
    append(scan_.background);

    if (sortColumn >= 0) {
        std::stable_sort(view_.begin(), view_.end(), [&](const auto* a, const auto* b) {
            switch (sortColumn) {
            case 0: // id
                return ascending ? a->id < b->id : a->id > b->id;
            case 1: { // name
                const int compared = _stricmp(a->name.c_str(), b->name.c_str());
                return ascending ? compared < 0 : compared > 0;
            }
            case 2: // layer
                return ascending ? a->background < b->background : a->background > b->background;
            case 3: // count
            case 4: // share (same order as count)
                return ascending ? a->count < b->count : a->count > b->count;
            default:
                return false;
            }
        });
    }
    viewForGeneration_ = scanGeneration_;
    viewQuery_ = query_;
    viewLayer_ = layer_;
    viewSort_ = sortColumn;
    viewAscending_ = ascending;
}

void GrowScanPanel::drawBlocks(sylphie::bot::Bot& bot) {
    DataTable table("##growscan_blocks",
                    {{"Id", 54.0f, false, true, true, false},
                     {"Item", 0.0f, true, true, false, false},
                     {"Layer", 42.0f, false, true, false, false},
                     {"Count", 64.0f, false, true, false, true},
                     {"Share", 56.0f, false, true, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY);

    // Read the sort before begin(): the header click that changed it happened on
    // the previous frame, and the view has to be rebuilt in that order.
    const int sortColumn = table.sortedColumn();
    const bool ascending = table.ascending();
    if (viewForGeneration_ != scanGeneration_ || viewQuery_ != query_ ||
        viewLayer_ != layer_ || viewSort_ != sortColumn || viewAscending_ != ascending) {
        rebuildView(sortColumn, ascending);
    }

    const bool splitOpen = ImGui::BeginTable("##growscan_split", 2,
                                             ImGuiTableFlags_SizingStretchProp);
    if (splitOpen) {
        ImGui::TableSetupColumn("##scan_list", ImGuiTableColumnFlags_WidthFixed, 340.0f);
        ImGui::TableSetupColumn("##scan_detail", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();

        // The layer filter sits above the list: it narrows which rows exist,
        // while the toolbar's search narrows both tabs.
        ImGui::SetNextItemWidth(150.0f);
        static const char* kLayers[] = {"All layers", "Foreground", "Background"};
        ImGui::Combo("##growscan_layer", &layer_, kLayers, 3);
        setTooltip("Count foreground blocks, background blocks, or both");

        if (view_.empty()) {
            mutedText("no blocks match the filter");
        } else if (table.begin(ImVec2(0.0f, ImGui::GetContentRegionAvail().y))) {
            for (const game::ScanBlock* row : view_) {
                ImGui::PushID(static_cast<int>(row->id) * 2 + (row->background ? 1 : 0));
                if (table.nextRow()) {
                    table.textCell(0, std::to_string(row->id), StatusKind::Idle);
                    const float nameWidth = table.nextColumn(1);
                    const std::string label = ellipsize(blockName(*row), nameWidth);
                    const bool selected =
                        selectedId_ == row->id && selectedBackground_ == row->background;
                    if (ImGui::Selectable(label.c_str(), selected, ImGuiSelectableFlags_None,
                                          ImVec2(nameWidth, 0.0f))) {
                        selectedId_ = row->id;
                        selectedBackground_ = row->background;
                    }
                    table.textCell(2, row->background ? "bg" : "fg", StatusKind::Idle);
                    table.numberCell(3, std::to_string(row->count));
                    table.numberCell(4, shareOf(scan_.summary, row->count));
                }
                ImGui::PopID();
            }
        }
        table.end();

        ImGui::TableNextColumn();
        if (const game::ScanBlock* row = selectedBlock(); row != nullptr) {
            sectionHeader(blockName(*row));
            propertyRow("id", std::to_string(row->id));
            if (bot.items() != nullptr) {
                if (const game::ItemDefinition* definition = bot.items()->find(row->id);
                    definition != nullptr) {
                    propertyRow("type", definition->typeName());
                    propertyRow("category", game::toString(definition->category));
                } else {
                    propertyRow("type", "not in items.dat");
                }
            } else {
                propertyRow("type", "item catalogue unavailable");
            }
            propertyRow("layer", row->background ? "background" : "foreground");
            propertyRow("count", std::to_string(row->count));
            propertyRow("share", shareOf(scan_.summary, row->count));
        } else {
            mutedText("select a block to see its details");
        }
        ImGui::EndTable();
    }
}

void GrowScanPanel::drawFloating(sylphie::bot::Bot& bot) {
    static_cast<void>(bot);
    const game::WorldScanSummary& s = scan_.summary;
    coloredText(std::to_string(s.gemStacks) + " gem stack(s) on the floor (" +
                    std::to_string(s.gemsOnFloor) + " gem(s))",
                s.gemStacks > 0 ? StatusKind::Warning : StatusKind::Idle);
    ImGui::SameLine();
    ImGui::Checkbox("Only gems", &onlyGems_);
    setTooltip("Show only the gem drops");
    ImGui::SameLine();
    mutedText(formatCount(s.droppedStacks) + " stack(s), " + formatCount(s.droppedAmount) +
              " item(s) in total");
    ImGui::Separator();

    std::vector<DropGroup> groups = groupDrops(scan_);
    const std::string needle = lowered(query_);
    groups.erase(std::remove_if(groups.begin(), groups.end(),
                                [&](const DropGroup& group) {
                                    if (onlyGems_ && !group.isGem) {
                                        return true;
                                    }
                                    if (needle.empty()) {
                                        return false;
                                    }
                                    return lowered(group.name).find(needle) == std::string::npos &&
                                           std::to_string(group.id) != query_;
                                }),
                 groups.end());

    if (groups.empty()) {
        if (scan_.drops.empty()) {
            emptyState("nothing on the floor", "this world has no dropped items right now");
        } else {
            mutedText("no drops match the filter");
        }
        return;
    }

    DataTable table("##growscan_drops",
                    {{"Id", 54.0f, false, true, true, false},
                     {"Item", 0.0f, true, true, false, false},
                     {"Stacks", 54.0f, false, true, false, true},
                     {"Amount", 62.0f, false, true, false, true},
                     {"Nearest", 84.0f, false, true, false, false},
                     {"Distance", 68.0f, false, true, false, true}},
                    ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                        ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY);
    if (table.begin(ImVec2(0.0f, ImGui::GetContentRegionAvail().y))) {
        for (const DropGroup& group : groups) {
            ImGui::PushID(static_cast<int>(group.id));
            if (table.nextRow()) {
                const StatusKind kind = group.isGem ? StatusKind::Warning : StatusKind::Neutral;
                table.textCell(0, std::to_string(group.id), kind);
                const float nameWidth = table.nextColumn(1);
                const std::string label = ellipsize(group.name.empty()
                                                        ? ("unknown item #" +
                                                           std::to_string(group.id))
                                                        : group.name,
                                                    nameWidth);
                ImGui::TextUnformatted(label.c_str());
                if (group.name.empty() && ImGui::IsItemHovered()) {
                    setTooltip("the item catalogue does not know this id");
                }
                table.numberCell(2, std::to_string(group.stacks));
                table.numberCell(3, std::to_string(group.amount));
                table.textCell(4, std::to_string(group.tileX) + "," + std::to_string(group.tileY),
                               kind);
                table.numberCell(5, std::to_string(group.distanceTiles) + "t");
            }
            ImGui::PopID();
        }
    }
    table.end();
}

} // namespace sylphie::ui
