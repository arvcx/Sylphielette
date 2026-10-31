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

            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            static const char* kTabs[] = {"Blocks", "Floating"};
            const int picked = sectionTabs("growscan_tabs", subTab_, kTabs, 2);
            if (picked >= 0) {
                subTab_ = picked;
            }
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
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
    // Two compact rows rather than one long one: the world identity and its
    // controls first, the filters second. A single row ran out of width at the
    // documented 720x480 minimum and clipped the search field.
    if (beginToolbarRow("growscan_toolbar")) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(icon::label(icon::ViewError, scannedWorld_.c_str()));
        setTooltip("The loaded world, as the server sent it");
        ImGui::SameLine();
        mutedText(std::to_string(scannedW_) + " x " + std::to_string(scannedH_) + " world");
        ImGui::SameLine();
        mutedText(formatCount(scan_.summary.tilesScanned) + " tiles scanned");
        setTooltip("every tile, in one pass under the world's read lock");

        ImGui::SameLine();
        if (ImGui::Button("Refresh", ImVec2(78.0f, 0.0f))) {
            forceScan_ = true;
        }
        setTooltip("Scan the loaded world again now");

        ImGui::SameLine();
        ImGui::Checkbox("Auto", &autoRefresh_);
        setTooltip("Rescan once a second while this page is open");
        ImGui::SameLine();
        mutedText(autoRefresh_ ? "every 1 s" : "manual");
    }
    endToolbarRow();

    // Filters: the search narrows both tabs; the tab-specific control lives on
    // the same line so the page keeps one filter row rather than a stack.
    if (beginToolbarRow("growscan_filters")) {
        searchInput("growscan_query", query_, "Filter by item name or id");
        ImGui::SameLine();
        if (subTab_ == 1) {
            ImGui::Checkbox("Only gems", &onlyGems_);
            setTooltip("Show only the gem drops");
            ImGui::SameLine();
            const game::WorldScanSummary& s = scan_.summary;
            mutedText(formatCount(s.droppedStacks) + " stack(s), " +
                      formatCount(s.droppedAmount) + " item(s) on the floor");
        } else {
            ImGui::SetNextItemWidth(150.0f);
            static const char* kLayers[] = {"All layers", "Foreground", "Background"};
            ImGui::Combo("##growscan_layer", &layer_, kLayers, 3);
            setTooltip("Count foreground blocks, background blocks, or both");
            ImGui::SameLine();
            mutedText(formatCount(static_cast<uint64_t>(scan_.foreground.size() +
                                                        scan_.background.size())) +
                      " distinct id(s) in this world");
        }
    }
    endToolbarRow();
}

void GrowScanPanel::drawSummary(sylphie::bot::Bot& bot) {
    // Two cards instead of a naked property grid: the same facts, but grouped
    // into "the world itself" and "what is lying on it", which is the split the
    // page is answering. Widths follow the Overview grid's rule -- two columns
    // when they fit, one otherwise.
    const game::WorldScanSummary& s = scan_.summary;
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float available = ImGui::GetContentRegionAvail().x;
    constexpr float kMinCardWidth = 280.0f;
    const bool twoColumns = available >= kMinCardWidth * 2.0f + spacing;
    const float cardWidth = twoColumns ? (available - spacing) * 0.5f : 0.0f;

    const auto tilesAndIds = [](uint32_t tiles, uint32_t ids) {
        return formatCount(tiles) + " tiles, " + formatCount(ids) + " id(s)";
    };

    if (beginCard("growscan_world", icon::label(icon::World, "World"), cardWidth)) {
        propertyRow("foreground", tilesAndIds(s.nonEmptyForeground, s.distinctForegroundIds));
        propertyRow("background", tilesAndIds(s.nonEmptyBackground, s.distinctBackgroundIds));
        propertyRow("locks", formatCount(s.locks));
        propertyRow("seeds", formatCount(s.seeds));
        propertyRow("players here",
                    formatCount(s.playersPresent) + " player(s), " + formatCount(s.npcsPresent) +
                        " npc(s)");
    }
    endCard();
    if (twoColumns) {
        ImGui::SameLine();
    }
    if (beginCard("growscan_floor", icon::label(icon::Layers, "On the floor"), cardWidth)) {
        propertyRow("floating",
                    formatCount(s.droppedStacks) + " stack(s), " +
                        formatCount(s.droppedAmount) + " item(s)");
        propertyRow("gems", formatCount(s.gemStacks) + " stack(s), " +
                                formatCount(s.gemsOnFloor) + " gem(s)");
        // Only when the server has said: "0 coins" and "not told yet" are
        // different facts and only one of them is worth printing.
        if (bot.hasBalance()) {
            propertyRow("balance", formatCount(static_cast<uint64_t>(bot.gems())) + " gems, " +
                                       formatCount(static_cast<uint64_t>(bot.coins())) +
                                       " coins");
        } else {
            propertyRow("balance", "not reported yet");
        }
    }
    endCard();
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

    // The list keeps a readable fixed share of the width; the detail pane takes
    // the rest. A flat 340 px list left ~120 px for the detail at the 720 px
    // minimum, which read as a broken page.
    const float splitWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.44f, 250.0f,
                                        380.0f);
    const bool splitOpen =
        ImGui::BeginTable("##growscan_split", 2, ImGuiTableFlags_SizingStretchProp);
    if (splitOpen) {
        ImGui::TableSetupColumn("##scan_list", ImGuiTableColumnFlags_WidthFixed, splitWidth);
        ImGui::TableSetupColumn("##scan_detail", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();

        if (view_.empty()) {
            mutedText(scan_.foreground.empty() && scan_.background.empty()
                          ? "this world has no blocks on either layer"
                          : "no blocks match the filter");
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
            badge(row->background ? "background layer" : "foreground layer",
                  row->background ? StatusKind::Idle : StatusKind::Neutral);
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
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
            propertyRow("tiles", formatCount(row->count));
            propertyRow("share", shareOf(scan_.summary, row->count) + " of all scanned tiles");
            // The same id can sit on both layers, and each layer is counted on
            // its own; saying so here stops "but I counted more dirt than that"
            // from reading as a scan bug.
            const std::vector<game::ScanBlock>& other =
                row->background ? scan_.foreground : scan_.background;
            const auto matchOther = std::find_if(
                other.begin(), other.end(),
                [&](const game::ScanBlock& candidate) { return candidate.id == row->id; });
            if (matchOther != other.end()) {
                propertyRow(row->background ? "also foreground" : "also background",
                            formatCount(matchOther->count) + " tiles");
            }
        } else {
            mutedText("select a block on the left to see its details", true);
        }
        ImGui::EndTable();
    }
}

void GrowScanPanel::drawFloating(sylphie::bot::Bot& bot) {
    static_cast<void>(bot);
    const game::WorldScanSummary& s = scan_.summary;
    // The filter row above carries "Only gems" and the totals; this line is the
    // one fact worth colour: gems are on the floor and worth walking to.
    if (s.gemStacks > 0) {
        coloredText(formatCount(s.gemStacks) + " gem stack(s) on the floor, " +
                        formatCount(s.gemsOnFloor) + " gem(s)",
                    StatusKind::Warning);
    }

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
