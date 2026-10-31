#include "UI/Components/DataTable.hpp"

#include <algorithm>
#include <cassert>
#include <map>
#include <utility>

#include <imgui.h>

#include "UI/UIIcons.hpp"
#include "UI/UITheme.hpp"

namespace sylphie::ui {

namespace {

ImVec4 rgba(const float* color, float alpha = 1.0f) {
    return ImVec4(color[0], color[1], color[2], alpha);
}

/// Storage for the sort state, keyed by table id.
///
/// This is deliberately a function-local static rather than a member: a table's
/// sort belongs to the table's *identity*, and two panels can be showing the
/// same table id at different times. A member would reset the order every time
/// the panel was reconstructed, and the user's sort would silently disappear on
/// a page switch.
TableSort& sortFor(const char* id) {
    static std::map<std::string, TableSort> states;
    return states[id != nullptr ? id : ""];
}

} // namespace

int DataTable::forbiddenFlags() noexcept {
    return ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable |
           ImGuiTableFlags_ScrollX | ImGuiTableFlags_Hideable;
}

DataTable::DataTable(const char* id, std::vector<TableColumn> columns, ImGuiTableFlags flags)
    : id_(id != nullptr ? id : "##table"), columns_(std::move(columns)) {
    assert(!columns_.empty() && "a table with no columns cannot be laid out");

    // Enforce the single-stretch rule before any of it reaches ImGui, because
    // two stretch columns would quietly take the space the fixed ones asked for
    // and the layout would drift with the window width.
    int stretchCount = 0;
    for (size_t i = 0; i < columns_.size(); ++i) {
        if (columns_[i].stretch) {
            ++stretchCount;
        }
    }
    if (stretchCount > 1) {
        bool seen = false;
        for (TableColumn& column : columns_) {
            if (column.stretch) {
                column.stretch = !seen;
                seen = true;
            }
        }
    }
    if (stretchCount == 0 && !columns_.empty()) {
        // A table where nothing stretches is a table with a gap on the right.
        // The last column is the least bad place for the leftover width.
        columns_.back().stretch = true;
    }

    // In this ImGui the flags that break G-4 and G-11 are all *opt-in*
    // (Resizable, Reorderable, ScrollX, Hideable), so "enforcing" them means
    // stripping the caller's bits rather than setting any.
    //
    // They are stripped rather than merely not documented because a panel that
    // passes its own flags composes them with `|`, and a panel that got it
    // wrong would ship a table whose columns the user can drag out of order or
    // scroll sideways — which is exactly what G-4 and G-11 forbid.
    // NoSavedSettings: column order and widths must come from this column list
    // every frame. A saved table layout survived a column-count change and put
    // the last two columns in the wrong order; a table whose columns are fixed by
    // contract has nothing to restore.
    flags_ = (flags & ~forbiddenFlags()) | ImGuiTableFlags_NoSavedSettings;
    // G-11: the body scrolls, and only the body. ScrollY is not forced on —
    // a caller embedding a table inside its own scrolling child wants a table
    // that grows with its rows — but ScrollX is, because a data table is never
    // wider than its page by design.
    sort_ = sortFor(id_.c_str());
    pending_ = sort_;
}

bool DataTable::begin(ImVec2 size) {
    assert(!begun_ && "DataTable::begin called twice without end");
    begun_ = true;

    // **EndTable() is only valid if BeginTable() returned true.** This is the
    // opposite of the rule people carry over from ImGui's Begin/End pairs, and
    // it is specific to tables in this version: BeginTableEx has two early-outs
    // that return false *without* pushing a table onto the stack —
    //
    //   * imgui_tables.cpp, `if (outer_window->SkipItems) return false;`
    //   * the clipped case, `IsClippedEx(outer_rect)`, reachable only when the
    //     table uses ScrollX or ScrollY.
    //
    // Calling EndTable() after one of those pops a table that was never pushed,
    // which trips "EndTable() call should only be done while in BeginTable()
    // scope". Because the clipped path depends on where the table lands in the
    // window, that makes it intermittent: it fires on some frames and not others.
    // Push a transparent header bg so ImGui does not paint its flat rectangle
    // over the rounded band drawn below. Popped in end().
    ImGui::PushStyleColor(ImGuiCol_TableHeaderBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    colorPopped_ = false;
    tableOpen_ = ImGui::BeginTable(id_.c_str(), static_cast<int>(columns_.size()), flags_, size);
    if (!tableOpen_) {
        ImGui::PopStyleColor();
        colorPopped_ = true;
        return false;
    }
    ImGui::TableSetupScrollFreeze(0, 1);

    // A soft, rounded header band. ImGui paints its own flat header rectangle,
    // so the header bg is set transparent and this draws a rounded bar in its
    // place -- the tables then match the rounded frame/card language instead of
    // looking like a spreadsheet. The band is drawn from the table's own top
    // edge, one header row tall, before any header cell is laid out.
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const Palette p = palette();
        const ImVec2 topLeft = ImGui::GetCursorScreenPos();
        const float headerHeight = ImGui::GetTextLineHeight() + style.CellPadding.y * 2.0f;
        const float width =
            size.x > 0.0f ? size.x : ImGui::GetContentRegionAvail().x;
        ImDrawList* headerDraw = ImGui::GetWindowDrawList();
        headerDraw->AddRectFilled(topLeft, ImVec2(topLeft.x + width, topLeft.y + headerHeight),
                                  ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceOverlay, 0.85f)),
                                  style.FrameRounding);
    }

    for (size_t i = 0; i < columns_.size(); ++i) {
        const TableColumn& column = columns_[i];
        ImGuiTableColumnFlags columnFlags =
        column.stretch ? ImGuiTableColumnFlags_WidthStretch
                        : ImGuiTableColumnFlags_WidthFixed;
        // A hidden column still needs a unique ID: two hidden columns sharing
        // "##col" collide, and ImGui then reconciles them as if a column moved.
        const std::string hidden = "##col" + std::to_string(i);
        ImGui::TableSetupColumn(column.hiddenLabel ? hidden.c_str() : column.label, columnFlags,
                                column.width);
    }
    ImDrawList* draw = ImGui::GetWindowDrawList();
    applyHeaderClicks(draw);
    // The sort the caller should use was published before begin() ran, so commit
    // the pending state now: the click that changed it happened while drawing
    // the header, and this frame's rows were already sorted by the old one.
    sort_ = pending_;
    return true;
}

void DataTable::applyHeaderClicks(ImDrawList* draw) {
    // The header is drawn by hand rather than by TableHeadersRow, because
    // ImGui's own header row gives no way to tell *which* column was clicked —
    // there is no per-column hit test exposed. One invisible button per column
    // gives an exact answer and lets the sort arrow be drawn in the same place
    // the label is, which is where a user looks for it.
    const ImGuiStyle& style = ImGui::GetStyle();
    const Palette p = palette();
    const float headerHeight = ImGui::GetTextLineHeight() + style.CellPadding.y * 2.0f;
    const float sortWidth = ImGui::CalcTextSize(icon::CaretDown).x + 4.0f;

    // One pass over the columns, and exactly one TableNextColumn() each.
    //
    // This was two loops: the first walked every column, the second walked the
    // non-sortable ones *again* to give them a height. That put the cursor past
    // the last column and then called TableNextColumn() on it, which is an
    // out-of-range access — an assertion in a debug build and silent memory
    // corruption in Release, because IM_ASSERT compiles out. It fired on the
    // Bots page, which is the page the app opens on.
    for (size_t i = 0; i < columns_.size(); ++i) {
        const TableColumn& column = columns_[i];
        ImGui::TableNextColumn();
        if (!column.sortable || column.hiddenLabel) {
            // Still needs an item, or the row's height collapses to nothing and
            // the body jumps up under the header.
            ImGui::Dummy(ImVec2(0.0f, headerHeight));
            // A non-sortable column can still explain itself (a dot column).
            if (column.tooltip[0] != '\0' && ImGui::IsItemHovered()) {
                setTooltip(column.tooltip);
            }
            continue;
        }
        ImGui::PushID(static_cast<int>(i));
        ImGui::InvisibleButton("##header", ImVec2(std::max(1.0f, ImGui::GetContentRegionAvail().x),
                                                  headerHeight));
        const bool hovered = ImGui::IsItemHovered();
        const bool active = sort_.column == static_cast<int>(i);
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        // Arrow first so the label's x does not shift when the column becomes
        // sorted: a label that jumps sideways on click is unreadable on a table
        // with a lot of rows.
        float textX = min.x + style.CellPadding.x;
        if (active) {
            const bool ascending = pending_.ascending;
            draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                          ImVec2(textX, min.y + style.CellPadding.y),
                          ImGui::ColorConvertFloat4ToU32(rgba(p.accent)),
                          ascending ? icon::CaretUp : icon::CaretDown);
            textX += sortWidth;
        }
        const std::string label = ellipsize(column.label, max.x - textX - style.CellPadding.x);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(textX, min.y + style.CellPadding.y),
                      ImGui::ColorConvertFloat4ToU32(
                          rgba(active ? p.text : (hovered ? p.textMuted : p.textDim))),
                      label.c_str());
        if (hovered) {
            // A header that had to be ellipsised still has to say what it is.
            // The column's own explanation wins when it has one; otherwise the
            // full label, then the generic "click to sort" note.
            if (column.tooltip[0] != '\0') {
                setTooltip(column.tooltip);
            } else if (label != column.label) {
                setTooltip(std::string(column.label) + " — click to sort");
            } else {
                setTooltip(active ? (pending_.ascending ? "Sorted ascending. Click to reverse."
                                                         : "Sorted descending. Click to reverse.")
                                  : "Click to sort by this column");
            }
        }
        if (ImGui::IsItemClicked()) {
            // Clicking the sorted column reverses it; clicking another starts
            // ascending. The convention every table the user already knows uses.
            if (pending_.column == static_cast<int>(i)) {
                pending_.ascending = !pending_.ascending;
            } else {
                pending_.column = static_cast<int>(i);
                pending_.ascending = true;
            }
        }
        ImGui::PopID();
    }
}

void DataTable::end() {
    assert(begun_ && "DataTable::end called without begin");
    begun_ = false;
    // Only when BeginTable() actually began a table. See the note in begin().
    if (tableOpen_) {
        tableOpen_ = false;
        ImGui::EndTable();
    }
    if (!colorPopped_) {
        ImGui::PopStyleColor(); // TableHeaderBg pushed in begin()
    }
    sortFor(id_.c_str()) = sort_;
}

bool DataTable::nextRow() {
    // A row cannot be started on a table that BeginTable already clipped away.
    // ImGui ignores it rather than reporting it, which is how a caller ends up
    // with cells drawn into no column at all — so this refuses loudly instead.
    assert(begun_ && "DataTable::nextRow called without begin");
    if (!begun_) {
        return false;
    }
    ImGui::TableNextRow();
    // true means the row is scrolled into view. Returning it lets a caller skip
    // the expensive cells for rows nobody can see, which is what C-10 asks of
    // the log list and what every long table here should be doing.
    return ImGui::IsItemVisible();
}

float DataTable::nextColumn(int index) {
    assert(begun_ && "DataTable::nextColumn called without begin");
    assert(index >= 0 && index < static_cast<int>(columns_.size()));
    if (!begun_ || index < 0 || index >= static_cast<int>(columns_.size())) {
        return 0.0f;
    }
    ImGui::TableNextColumn();
    const TableColumn& column = columns_[static_cast<size_t>(index)];
    // Whatever the column does not spend on its header is the budget a cell
    // gets. Without this the last pixel of padding is counted as available and a
    // cell one character too long clips instead of ellipsising.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float padding = column.rightAlign
                              ? style.CellPadding.x
                              : style.CellPadding.x * 2.0f;
    return std::max(0.0f, ImGui::GetContentRegionAvail().x - padding);
}

void DataTable::textCell(int column, std::string_view text, StatusKind kind) {
    const float available = nextColumn(column);
    textEllipsized(text, available, kind);
}

void DataTable::emptyCell(int column, std::string_view placeholder) {
    const float available = nextColumn(column);
    textEllipsized(placeholder, available, StatusKind::Idle);
}

void DataTable::numberCell(int column, const std::string& value) {
    textCell(column, value);
}

} // namespace sylphie::ui