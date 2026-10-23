#include "UI/Panels/ItemPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <imgui.h>

#include "Core/Application.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Render/EmbeddedAtlases.hpp"

namespace sylphie::ui {

void ItemPanel::drawAssets(PanelContext& context) {
    core::AppContext& app = *context.app;

    // The asset section is gone: tiles are downloaded automatically on first run
    // and there is nothing to point at. The only thing worth a row is the honest
    // state of the sprite set, because without it every tile draws as a flat id
    // block and that would otherwise be a silent surprise. The embedded set
    // counts too: with sprites compiled into the executable an empty cache is no
    // longer "tiles render as blocks", and saying so would be a lie the renderer
    // contradicts on the very next page.
    formSection("Sprite atlases");
    const size_t onDisk = app.assets.atlasCount;
    const size_t embedded = embeddedAtlasCount();
    if (onDisk == 0 && embedded == 0) {
        coloredText("No sprite atlases available. Tiles render as plain blocks "
                    "until the download finishes.",
                    StatusKind::Warning);
    } else if (onDisk == 0) {
        coloredText(std::to_string(embedded) + " atlases built into the executable; none on disk.",
                    StatusKind::Success);
    } else {
        coloredText(std::to_string(onDisk) + " atlases on disk, " + std::to_string(embedded) +
                        " built in.",
                    StatusKind::Success);
    }
}

void ItemPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    beginPanelPage("items");

    // The source line is always shown, because whether a real items.dat was
    // read decides how much of the panel is real data.
    mutedText("source: " + app.items.source() + "  (" + std::to_string(app.items.size()) +
              " items)");
    drawAssets(context);
    if (!app.items.loaded()) {
        emptyState("item database not loaded", "place data/items.dat in the storage data directory");
        endPanelPage();
        return;
    }

    searchInput("items_query", query_, "Search by name");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0f);
    // The combo's labels and the enum it filters by are built from the SAME list,
    // and the selection is the enum itself, not a shifted index. The old code did
    // `static_cast<ItemCategory>(category_ - 1)`, which assumed index 1 is enum
    // value 1 and so on — but categories() returns them in encounter order, so
    // the label "Seed" could sit at index 2 while the filter ran on enum value 1
    // (Block). That is what made filtering look like it returned the wrong items.
    const std::vector<sylphie::game::ItemCategory> categoryEnums = app.items.categories();
    std::vector<std::string> categories;
    categories.reserve(categoryEnums.size() + 1);
    categories.emplace_back("All");
    for (const sylphie::game::ItemCategory category : categoryEnums) {
        categories.push_back(sylphie::game::toString(category));
    }
    std::string categoryText = categories[static_cast<size_t>(
        std::clamp(category_, 0, static_cast<int>(categories.size()) - 1))];
    const bool CategoryVisible = ImGui::BeginCombo("##category", categoryText.c_str());
    if (CategoryVisible) {
        for (size_t i = 0; i < categories.size(); ++i) {
            if (ImGui::Selectable(categories[i].c_str(), static_cast<int>(i) == category_)) {
                category_ = static_cast<int>(i);
            }
        }
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    // The real flag word is 16 bits wide; these are the bits the game itself
    // documents, so the filter only offers what can actually be read.
    const char* kFlags[] = {"Any", "Returnable", "Public", "Holiday", "Untradeable"};
    ImGui::SetNextItemWidth(120.0f);
    ImGui::Combo("##flag", &flag_, kFlags, 5);

    ImGui::Separator();

    // List + detail.
    const bool ItemsplitVisible = ImGui::BeginTable("##itemsplit", 2, ImGuiTableFlags_SizingStretchProp);
    if (ItemsplitVisible) {
        ImGui::TableSetupColumn("##list", ImGuiTableColumnFlags_WidthFixed, 260.0f);
        ImGui::TableSetupColumn("##detail", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableNextColumn();

        // The item list through the shared table, so it gets the same fixed
        // columns, header sorting and ellipsising as every other list.
        //
        // No ScrollY on purpose: a short, fixed window of rows is shown, so there
        // is nothing to scroll and nothing to blink. Scrolling a table whose rows
        // are drawn one Selectable at a time was what made the list flicker as the
        // wheel moved.
        DataTable table("##itemlist",
                        {{"Id", 60.0f, false, true, true, false},
                         {"Name", 0.0f, true, true, false, false}},
                        ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_SizingFixedFit);

        // Filter and sort *before* begin(). The header click that changed the
        // order happened on the previous frame, so reading sortedColumn() now is
        // what makes this frame's rows come out in the order the user asked for.
        std::vector<uint32_t> matches;
        // A fixed window of 15 rows, scrolled or not: the list is a picker, not a
        // browser, and one screenful is what fits without a scrollbar. A query
        // still only searches within this window rather than dumping the whole
        // database -- the detail pane on the right is where an item is read.
        constexpr size_t kItemListLimit = 15;
        const size_t limit = kItemListLimit;
        if (category_ == 0) {
            matches = app.items.search(query_, sylphie::game::ItemCategory::Unknown, limit);
        } else {
            // Index into the same enum list the label came from, so the filter
            // and the visible label can never disagree.
            const auto category = categoryEnums[static_cast<size_t>(category_ - 1)];
            matches = app.items.search(query_, category, limit);
        }
        if (flag_ > 0) {
            static const uint16_t kFlagValues[] = {sylphie::game::itemFlags::kReturnable,
                                                    sylphie::game::itemFlags::kPublic,
                                                    sylphie::game::itemFlags::kHoliday,
                                                    sylphie::game::itemFlags::kUntradeable};
            std::vector<uint32_t> filtered;
            for (const uint32_t id : matches) {
                const sylphie::game::ItemDefinition* definition = app.items.find(id);
                if (definition != nullptr && definition->hasFlag(kFlagValues[flag_ - 1])) {
                    filtered.push_back(id);
                }
            }
            matches = std::move(filtered);
        }

        // D-11: sorting by clicking the header, columns fixed. Sorted here on
        // the id sequence rather than inside search(), because the search order
        // is the database's relevance answer and reordering it inside search()
        // would throw that away for every column that is not the sort key.
        if (table.sortedColumn() >= 0) {
            const sylphie::game::ItemDatabase& items = app.items;
            const bool byName = table.sortedColumn() == 1;
            const bool ascending = table.ascending();
            std::stable_sort(matches.begin(), matches.end(), [&](uint32_t a, uint32_t b) {
                if (!byName) {
                    return ascending ? a < b : a > b;
                }
                const sylphie::game::ItemDefinition* left = items.find(a);
                const sylphie::game::ItemDefinition* right = items.find(b);
                // A missing definition sorts last in either direction: an id the
                // database does not resolve has no name to compare, and burying
                // it is better than flipping the whole order around it.
                if (left == nullptr || right == nullptr) {
                    return left != nullptr;
                }
                const int compared = _stricmp(left->name.c_str(), right->name.c_str());
                return ascending ? compared < 0 : compared > 0;
            });
        }

        if (table.begin()) {
            for (const uint32_t id : matches) {
                const sylphie::game::ItemDefinition* definition = app.items.find(id);
                ImGui::PushID(static_cast<int>(id));
                if (table.nextRow()) {
                    table.textCell(0, std::to_string(id), StatusKind::Idle);

                    const float nameWidth = table.nextColumn(1);
                    // D-8: a long name is ellipsised with the full name on hover.
                    // The Selectable spans the column, and its label is what the
                    // ellipsis has to fit into.
                    const std::string full = definition != nullptr ? definition->name : "?";
                    const std::string shown = ellipsize(full, nameWidth);
                    if (ImGui::Selectable(shown.c_str(), selectedItem_ == static_cast<int>(id),
                                          ImGuiSelectableFlags_None,
                                          ImVec2(nameWidth, 0.0f))) {
                        selectedItem_ = static_cast<int>(id);
                    }
                    if (shown != full && ImGui::IsItemHovered()) {
                        setTooltip(full);
                    }
                }
                ImGui::PopID();
            }
        }
        table.end();

        ImGui::TableNextColumn();
        const sylphie::game::ItemDefinition* definition =
            app.items.find(static_cast<uint32_t>(std::max(0, selectedItem_)));
        if (definition == nullptr) {
            mutedText("select an item");
        } else {
            // Short and to the point: the few facts a user looks an item up for,
            // so nothing has to be scrolled for. The raw record fields (material,
            // sprite coordinates, block health, grow time, rarity, individual
            // flags) were noise on a page whose job is "can I wear this, is it a
            // block, is it a seed".
            const bool wearable =
                definition->category == sylphie::game::ItemCategory::Clothing ||
                definition->category == sylphie::game::ItemCategory::Tool;
            const bool block = definition->category == sylphie::game::ItemCategory::Block ||
                               definition->category == sylphie::game::ItemCategory::Platform ||
                               definition->category == sylphie::game::ItemCategory::Ladder;

            sectionHeader(definition->name, "#" + std::to_string(definition->id));
            if (!definition->description.empty()) {
                mutedText(definition->description);
            }
            formSection("At a glance");
            propertyRow("category", sylphie::game::toString(definition->category));
            propertyRow("type", definition->typeName());
            propertyRow("wearable", wearable ? "yes" : "no");
            propertyRow("block", block ? "yes" : "no");
            propertyRow("seed", definition->isSeedItem() ? "yes" : "no");
            propertyRow("tradeable",
                        definition->hasFlag(sylphie::game::itemFlags::kUntradeable) ? "no" : "yes");
            if (wearable && definition->clothingType != sylphie::game::clothingSlot::kNone) {
                propertyRow("slot", sylphie::game::clothingSlot::name(definition->clothingType));
            }
        }
        // Only when BeginTable() returned true; a false return means no table was
        // pushed. See DataTable::begin().
        ImGui::EndTable();
    }

    endPanelPage();
}

} // namespace sylphie::ui
