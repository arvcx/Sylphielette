#include "UI/Panels/ItemPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UINotify.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <imgui.h>

#include "Core/Application.hpp"
#include "UI/Components/DataTable.hpp"
#include "UI/Render/AtlasTextures.hpp"
#include "UI/Render/EmbeddedAtlases.hpp"

namespace zephyr::ui {

/// The selected item's sprite on a checkerboard tile, iOS-specimen style: a
/// big tile first, the name underneath. The checkerboard is what makes
/// transparency read as transparency instead of "the palette is broken".
/// The sprite comes from the same texture cache the world renderer uses
/// (context.atlas); when it is not resident yet the honest fallback is the
/// flat placeholder block carrying the real id.
static void drawItemSpecimen(AtlasTextures* atlas, const game::ItemDefinition* definition,
                             float size) {
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    const float avail = ImGui::GetContentRegionAvail().x;
    const ImVec2 origin{pos.x + std::max(0.0f, (avail - size) * 0.5f), pos.y};
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const Palette p = palette();
    // Checkerboard: two near-identical surfaces alternating, like every
    // product tile behind a transparent asset.
    constexpr int kCells = 4;
    const float cell = size / static_cast<float>(kCells);
    const ImU32 dark = ImGui::ColorConvertFloat4ToU32(
        ImVec4(p.surface[0], p.surface[1], p.surface[2], 1.0f));
    const ImU32 light = ImGui::ColorConvertFloat4ToU32(
        ImVec4(p.surfaceRaised[0], p.surfaceRaised[1], p.surfaceRaised[2], 1.0f));
    for (int y = 0; y < kCells; ++y) {
        for (int x = 0; x < kCells; ++x) {
            draw->AddRectFilled(ImVec2(origin.x + x * cell, origin.y + y * cell),
                                ImVec2(origin.x + (x + 1) * cell, origin.y + (y + 1) * cell),
                                ((x + y) % 2 == 0) ? light : dark);
        }
    }
    draw->AddRect(origin, ImVec2(origin.x + size, origin.y + size),
                  ImGui::ColorConvertFloat4ToU32(ImVec4(p.border[0], p.border[1], p.border[2], 1.0f)),
                  8.0f, 0, 1.0f);
    const float pad = cell * 0.5f;
    const ImVec2 spriteOrigin{origin.x + pad, origin.y + pad};
    const float spriteSize = size - pad * 2.0f;
    AtlasTextures::EntryState state = AtlasTextures::EntryState::Missing;
    const AtlasRef ref = atlas != nullptr ? atlas->acquireSprite(*definition, state) : AtlasRef{};
    if (ref.ready()) {
        // Nearest sampling, same callback pair the world canvas installs:
        // pixel art must not be filtered. The cache holds the sprite already
        // cropped, so the quad is the whole texture (UV 0..1).
        const ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
        if (platform.DrawCallback_SetSamplerNearest != nullptr) {
            draw->AddCallback(platform.DrawCallback_SetSamplerNearest);
        }
        draw->AddImage(ImTextureRef(ref.texture), spriteOrigin,
                       ImVec2(spriteOrigin.x + spriteSize, spriteOrigin.y + spriteSize),
                       ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f));
        if (platform.DrawCallback_SetSamplerLinear != nullptr) {
            draw->AddCallback(platform.DrawCallback_SetSamplerLinear);
        }
    } else {
        // Honest fallback when the sprite is not resident: a flat block
        // carrying the real id, so the tile never reads as empty.
        const uint32_t hash = static_cast<uint32_t>(definition->id) * 2654435761u;
        const float hue = static_cast<float>((hash >> 8) & 0xFF) / 255.0f;
        const float sector = hue * 6.0f;
        const int index = static_cast<int>(sector);
        const float fraction = sector - static_cast<float>(index);
        float rgb[3] = {0.55f, 0.55f * 0.65f, 0.0f};
        switch (index % 6) {
        case 0: rgb[0] = 0.55f; rgb[1] = 0.55f * (1.0f - 0.35f * fraction); break;
        case 1: rgb[0] = 0.55f * (1.0f - 0.35f * fraction); rgb[1] = 0.55f; break;
        case 2: rgb[1] = 0.55f; rgb[2] = 0.55f * (1.0f - 0.35f * fraction); break;
        case 3: rgb[1] = 0.55f * (1.0f - 0.35f * fraction); rgb[2] = 0.55f; break;
        case 4: rgb[0] = 0.55f * (1.0f - 0.35f * fraction); rgb[2] = 0.55f; break;
        default: rgb[0] = 0.55f; rgb[2] = 0.55f * (1.0f - 0.35f * fraction); break;
        }
        draw->AddRectFilled(spriteOrigin,
                            ImVec2(spriteOrigin.x + spriteSize, spriteOrigin.y + spriteSize),
                            ImGui::ColorConvertFloat4ToU32(ImVec4(rgb[0], rgb[1], rgb[2], 1.0f)));
        const std::string idText = std::to_string(definition->id);
        const ImVec2 textSize = ImGui::CalcTextSize(idText.c_str());
        draw->AddText(ImVec2(spriteOrigin.x + (spriteSize - textSize.x) * 0.5f,
                             spriteOrigin.y + (spriteSize - textSize.y) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 1.0f, 1.0f, 0.9f)),
                      idText.c_str());
    }
    ImGui::Dummy(ImVec2(0.0f, size));
}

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
        coloredText("No sprite atlases available; tiles render as plain blocks carrying "
                    "their item ID.",
                    StatusKind::Warning, true);
    } else if (onDisk == 0) {
        // Embedded atlases exist; nothing to say — the renderer draws them.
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
    mutedText("Source: " + app.items.source() + "  (" + std::to_string(app.items.size()) +
              " items)");
    drawAssets(context);
    if (!app.items.loaded()) {
        emptyState("item database not loaded", "place data/items.dat in the storage data directory");
        endPanelPage();
        return;
    }

    // The specimen's sprite is decoded off the render path: acquireSprite only
    // queues it. Without a pump here it stays Pending forever and the detail
    // pane shows the placeholder block (WorldPage pumps inside its canvas
    // draw; this page has no canvas, so it pumps itself).
    if (context.atlas != nullptr) {
        const size_t budget =
            static_cast<size_t>(std::max<int64_t>(1, app.config.getInt("assets.atlas_load_budget", 2)));
        context.atlas->pump(budget);
    }

    searchInput("items_query", query_, "Search by name or ID");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(140.0f);
    // The combo's labels and the enum it filters by are built from the SAME list,
    // and the selection is the enum itself, not a shifted index. The old code did
    // `static_cast<ItemCategory>(category_ - 1)`, which assumed index 1 is enum
    // value 1 and so on — but categories() returns them in encounter order, so
    // the label "Seed" could sit at index 2 while the filter ran on enum value 1
    // (Block). That is what made filtering look like it returned the wrong items.
    //
    // The list is cached: `categories()` walks all 16,000+ records, which costs
    // about 11 ms per call in a Debug build, and it cannot change while the
    // catalogue behind it stays the same. Opening this page used to pay that on
    // every frame, which is why it felt heavy.
    refreshCategories(app.items);
    std::vector<std::string> categories;
    categories.reserve(categories_.size() + 1);
    categories.emplace_back("All");
    for (const zephyr::game::ItemCategory category : categories_) {
        categories.push_back(zephyr::game::toString(category));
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
        // The list keeps a share, not a fixed 260: on the 720px minimum that left
        // the detail pane at roughly a third of the page and clipped long values.
        ImGui::TableSetupColumn(
            "##list", ImGuiTableColumnFlags_WidthFixed,
            std::min(280.0f, ImGui::GetContentRegionAvail().x * 0.42f));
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
                        {{"ID", 60.0f, false, true, true, false},
                         {"Name", 0.0f, true, true, false, false}},
                        ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                            ImGuiTableFlags_SizingFixedFit);

        // Filter and sort *before* begin(). The header click that changed the
        // order happened on the previous frame, so reading sortedColumn() now is
        // what makes this frame's rows come out in the order the user asked for.
        //
        // The filter output is cached against (query, category, flag): a query
        // search lowercases a name for every record it scans, and redoing that
        // on every frame made typing the expensive part of this page.
        refreshMatches(app.items, categories_);
        std::vector<uint32_t> matches = matches_;
        // D-13: cap the visible list at 13 rows so a search that matches
        // hundreds of items never grows a scrollable list past the page.
        if (matches.size() > 13) {
            matches.resize(13);
        }

        // D-11: sorting by clicking the header, columns fixed. Sorted here on
        // the id sequence rather than inside search(), because the search order
        // is the database's relevance answer and reordering it inside search()
        // would throw that away for every column that is not the sort key.
        if (table.sortedColumn() >= 0) {
            const zephyr::game::ItemDatabase& items = app.items;
            const bool byName = table.sortedColumn() == 1;
            const bool ascending = table.ascending();
            std::stable_sort(matches.begin(), matches.end(), [&](uint32_t a, uint32_t b) {
                if (!byName) {
                    return ascending ? a < b : a > b;
                }
                const zephyr::game::ItemDefinition* left = items.find(a);
                const zephyr::game::ItemDefinition* right = items.find(b);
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
                const zephyr::game::ItemDefinition* definition = app.items.find(id);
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
                        // A click copies the id: it is the value a script, a
                        // bots.json or a preset needs, and retyping it from the
                        // id column is where a wrong id comes from.
                        const std::string idText = std::to_string(id);
                        ImGui::SetClipboardText(idText.c_str());
                        notify(full + " (ID " + idText + ") copied", StatusKind::Success);
                    }
                    if (ImGui::IsItemHovered()) {
                        setTooltip(full + " · click to copy ID " + std::to_string(id));
                    }
                }
                ImGui::PopID();
            }
        }
        table.end();

        ImGui::TableNextColumn();
        const zephyr::game::ItemDefinition* definition =
            app.items.find(static_cast<uint32_t>(std::max(0, selectedItem_)));
        // Keep the inspector compact. Letting propertyRow see the full table
        // cell pushed every value to the far-right edge of a wide window and
        // left a large, meaningless gap between each label and value.
        const float detailWidth = std::min(480.0f, ImGui::GetContentRegionAvail().x);
        const bool detailVisible = ImGui::BeginChild(
            "##item_detail", ImVec2(detailWidth, 0.0f),
            ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        if (detailVisible && definition == nullptr) {
            emptyState("select an item", "its details will appear here");
        } else if (detailVisible) {
            // Short and to the point: the few facts a user looks an item up for,
            // so nothing has to be scrolled for. The raw record fields (material,
            // sprite coordinates, block health, grow time, rarity, individual
            // flags) were noise on a page whose job is "can I wear this, is it a
            // block, is it a seed".
            const bool wearable =
                definition->category == zephyr::game::ItemCategory::Clothing ||
                definition->category == zephyr::game::ItemCategory::Tool;
            const bool block = definition->category == zephyr::game::ItemCategory::Block ||
                               definition->category == zephyr::game::ItemCategory::Platform ||
                               definition->category == zephyr::game::ItemCategory::Ladder;

            // Specimen first, then the name: the item reads as a product tile
            // (sprite, name, id) instead of a text row. What the table on the
            // left selects is now answered mainly by what is on the right.
            drawItemSpecimen(context.atlas, definition, 96.0f);
            const std::string heading = definition->name + "  #" + std::to_string(definition->id);
            const ImVec2 headingSize = ImGui::CalcTextSize(heading.c_str());
            ImGui::SetCursorPosX(
                ImGui::GetCursorPosX() + std::max(0.0f, (ImGui::GetContentRegionAvail().x -
                                                        headingSize.x) * 0.5f));
            ImGui::TextUnformatted(heading.c_str());
            if (ImGui::Button("Copy ID", ImVec2(90.0f, 0.0f))) {
                const std::string idText = std::to_string(definition->id);
                ImGui::SetClipboardText(idText.c_str());
                notify(definition->name + " (ID " + idText + ") copied", StatusKind::Success);
            }
            if (!definition->description.empty()) {
                mutedText(definition->description, true);
            }
            formSection("At a glance");
            propertyRow("category", zephyr::game::toString(definition->category));
            propertyRow("type", definition->typeName());
            propertyRow("wearable", wearable ? "yes" : "no");
            propertyRow("block", block ? "yes" : "no");
            propertyRow("seed", definition->isSeedItem() ? "yes" : "no");
            propertyRow("tradeable",
                        definition->hasFlag(zephyr::game::itemFlags::kUntradeable) ? "no" : "yes");
            if (wearable && definition->clothingType != zephyr::game::clothingSlot::kNone) {
                propertyRow("slot", zephyr::game::clothingSlot::name(definition->clothingType));
            }
        }
        ImGui::EndChild();
        // Only when BeginTable() returned true; a false return means no table was
        // pushed. See DataTable::begin().
        ImGui::EndTable();
    }

    endPanelPage();
}

void ItemPanel::refreshCategories(const zephyr::game::ItemDatabase& items) {
    if (categoriesForSize_ == items.size() && categoriesForSource_ == items.source()) {
        return;
    }
    categories_ = items.categories();
    categoriesForSize_ = items.size();
    categoriesForSource_ = items.source();
    // A different catalogue can also change every id the filters return.
    ++catalogueGeneration_;
}

void ItemPanel::refreshMatches(const zephyr::game::ItemDatabase& items,
                               const std::vector<zephyr::game::ItemCategory>& categories) {
    if (matchesForGeneration_ == catalogueGeneration_ && matchesForQuery_ == query_ &&
        matchesForCategory_ == category_ && matchesForFlag_ == flag_) {
        return;
    }
    matchesForGeneration_ = catalogueGeneration_;
    matchesForQuery_ = query_;
    matchesForCategory_ = category_;
    matchesForFlag_ = flag_;

    // A fixed window of 15 rows, scrolled or not: the list is a picker, not a
    // browser, and one screenful is what fits without a scrollbar. The filters
    // are applied *before* the window: the old order asked search() for fifteen
    // name matches and only then removed the ones without the flag, so a flag
    // filter usually returned an empty list while matches existed further down.
    constexpr size_t kItemListLimit = 15;
    const zephyr::game::ItemCategory category =
        (category_ > 0 && category_ <= static_cast<int>(categories.size()))
            ? categories[static_cast<size_t>(category_ - 1)]
            : zephyr::game::ItemCategory::Unknown;
    const auto lower = [](std::string text) {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return text;
    };
    const bool numericQuery =
        !query_.empty() &&
        std::all_of(query_.begin(), query_.end(),
                    [](unsigned char c) { return std::isdigit(c) != 0; });
    const std::string needle = lower(query_);
    static const uint16_t kFlagValues[] = {zephyr::game::itemFlags::kReturnable,
                                           zephyr::game::itemFlags::kPublic,
                                           zephyr::game::itemFlags::kHoliday,
                                           zephyr::game::itemFlags::kUntradeable};
    std::vector<uint32_t> found;
    found.reserve(kItemListLimit);
    for (const uint32_t id : items.ids()) {
        const zephyr::game::ItemDefinition* definition = items.find(id);
        if (definition == nullptr) {
            continue;
        }
        if (category != zephyr::game::ItemCategory::Unknown &&
            definition->category != category) {
            continue;
        }
        if (flag_ > 0 && flag_ <= 4 && !definition->hasFlag(kFlagValues[flag_ - 1])) {
            continue;
        }
        if (!query_.empty()) {
            if (numericQuery) {
                // An id prefix, so "2" finds 2, 20..29, 200..; copying an id from
                // the detail pane and pasting it here is the intended path.
                if (std::to_string(id).rfind(query_, 0) != 0) {
                    continue;
                }
            } else if (lower(definition->name).find(needle) == std::string::npos) {
                continue;
            }
        }
        found.push_back(id);
        if (found.size() >= kItemListLimit) {
            break;
        }
    }
    matches_ = std::move(found);
}

} // namespace zephyr::ui
