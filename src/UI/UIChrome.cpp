#include "UI/UIChrome.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <iterator>
#include <string>

#include <imgui.h>

#include "Core/DiscordConstants.hpp"
#include "Core/Version.hpp"
#include "UI/UIAnim.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UIIcons.hpp"
#include "UI/UITheme.hpp"

namespace zephyr::ui {

namespace {

const PageDescriptor kPages[] = {
    {Page::Bots, "Bots", icon::Bots, "", "Accounts, sessions and per-bot controls."},
    {Page::List, "List", icon::List, "", "Every bot in one table, with live state."},
    {Page::Executor, "Executor", icon::Executor, "", "Lua scripts: write, run and watch them."},
    {Page::Console, "Console", icon::Console, "", "Server lines, chat and the wire."},
    {Page::World, "World", icon::World, "", "The world map and what is standing in it."},
    {Page::Proxy, "Proxy", icon::Proxy, "", "SOCKS5 proxies for the fleet, and their health."},
    {Page::Switch, "Switch", icon::Switch, "", "Move bots between worlds."},
    {Page::Database, "Database", icon::Database, "", "The item catalogue and the game files on disk."},
    {Page::GrowScan, "GrowScan", icon::ViewError, "", "Find seeds and blocks on the ground."},
    {Page::Settings, "Settings", icon::Settings, "", "Appearance, startup, licence and updates."},
};

constexpr int kPageCount = static_cast<int>(sizeof(kPages) / sizeof(kPages[0]));



ImVec4 rgba(const float* color, float alpha = 1.0f) {
    return ImVec4(color[0], color[1], color[2], alpha);
}

ImVec4 mix(const float* from, const float* to, float t) {
    return ImVec4(from[0] + (to[0] - from[0]) * t, from[1] + (to[1] - from[1]) * t,
                  from[2] + (to[2] - from[2]) * t, 1.0f);
}

/// Pushes the widget column width so the widget fills the rest of the row.
struct FormRow {
    FormRow() {
        ImGui::PushItemWidth(ImGui::GetContentRegionAvail().x * (1.0f - kLabelColumnFraction));
    }
    ~FormRow() { ImGui::PopItemWidth(); }
};

/// Left column of a settings row: the label, with its own hover tooltip so a hint
/// never leaks onto a neighbouring widget.
void labelColumn(const char* label, const char* hint) {
    const Palette p = palette();
    ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.text));
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    if (hint != nullptr) {
        setTooltip(hint);
    }
    ImGui::SameLine();
    ImGui::SameLine(ImGui::GetContentRegionAvail().x * kLabelColumnFraction -
                    ImGui::GetStyle().ItemSpacing.x);
}

void hintTooltip(const char* hint) {
    if (hint != nullptr) {
        setTooltip(hint);
    }
}

/// RAII helper so the bold face is only pushed when it is actually different.
struct BoldScope {
    bool pushed = false;
    BoldScope() {
        ImFont* bold = boldFont();
        if (bold != nullptr && bold != ImGui::GetFont()) {
            ImGui::PushFont(bold);
            pushed = true;
        }
    }
    ~BoldScope() {
        if (pushed) {
            ImGui::PopFont();
        }
    }
};

/// The face a row's label is drawn in. The selected row is bold, which is a
/// second channel of state next to the marker and the colour, so a row is still
/// identifiable without either.
///
/// There is no size argument: the bold face is baked at the same size as the
/// UI face (see UIFonts), so the current font size is the size to draw both at,
/// and AddText finds the baked data already in the cache.
ImFont* rowFont(bool emphasised) {
    ImFont* bold = boldFont();
    if (emphasised && bold != nullptr) {
        return bold;
    }
    return ImGui::GetFont();
}

/// Width of "glyph + gap + label", for centring and for equal width rows.
float pairWidth(const char* glyph, const char* text, float gap) {
    return ImGui::CalcTextSize(glyph).x + gap + ImGui::CalcTextSize(text).x;
}

/// A button drawn by hand rather than by ImGui::Button, so the hover colour can
/// be eased and the press can dip. The invisible button underneath is what
/// carries hit testing and keyboard focus, so the accessibility behaviour is
/// the same as a real ImGui button.
///
/// Returns true on click. `id` names the row in the animation store.
bool motionButton(const char* id, const char* glyph, const char* text, bool enabled, ImVec2 size,
                  ButtonVariant variant) {
    const Palette p = palette();
    const ImGuiStyle& style = ImGui::GetStyle();
    // A text-only button (no glyph) has no gap in front of its label. The gap
    // is there to separate an icon from its word; with no icon it would push
    // the word off centre by half of it.
    const float gap = (glyph != nullptr && glyph[0] != '\0') ? space(2) : 0.0f;
    const ImVec2 content = ImVec2(pairWidth(glyph, text, gap) + style.FramePadding.x * 2.0f,
                                  ImGui::GetTextLineHeight() + style.FramePadding.y * 2.0f);
    if (size.x <= 0.0f) {
        size.x = content.x;
    }
    if (size.y <= 0.0f) {
        size.y = content.y;
    }

    ImGui::BeginDisabled(!enabled);
    ImGui::InvisibleButton(id, size);
    const bool pressed = enabled && ImGui::IsItemClicked();
    const bool hovered = ImGui::IsItemHovered();
    const bool held = hovered && ImGui::IsMouseDown(0);
    const bool focused = ImGui::IsItemFocused();
    ImGui::EndDisabled();

    // Eased hover, so the fill arrives rather than appearing. The key is the
    // label, which is stable per button.
    const std::string key = "btn." + std::string(id);
    const float hover = anim::value(key + ".h", hovered && enabled ? 1.0f : 0.0f, 16.0f);
    // The press is a short dip back towards the resting fill, which reads as
    // the button absorbing the click.
    const float dip = anim::value(key + ".d", held && enabled ? 1.0f : 0.0f, 22.0f);
    const float shade = std::max(0.0f, hover - dip * 0.55f);

    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float rounding = style.FrameRounding;

    ImVec4 fill = mix(p.surfaceOverlay, p.surfaceHover, shade);
    ImVec4 ink = enabled ? mix(p.textMuted, p.text, shade) : mix(p.textDim, p.textMuted, shade);
    if (variant == ButtonVariant::Primary) {
        // Not full-brightness white: the accent is a near-white grey, and at
        // full strength a Primary read as a hole in the dark UI. A 7% step
        // towards the background keeps it the lightest control without glare.
        fill = mix(p.accent, p.accentHover, shade);
        fill.x *= 0.93f;
        fill.y *= 0.93f;
        fill.z *= 0.93f;
        if (dip > 0.01f) {
            fill = mix(p.accentActive, p.accentHover, shade * 0.5f);
        }
        ink = rgba(p.background);
        if (!enabled) {
            fill = mix(p.surfaceOverlay, p.surfaceHover, 0.4f);
            ink = rgba(p.textDim);
        }
    } else if (variant == ButtonVariant::Destructive) {
        fill = ImVec4(p.error[0], p.error[1], p.error[2], 0.16f + 0.12f * shade);
        ink = rgba(p.error);
        if (!enabled) {
            fill = rgba(p.surfaceOverlay);
            ink = rgba(p.textDim);
        }
    } else if (variant == ButtonVariant::Quiet) {
        fill = shade > 0.01f ? rgba(p.surfaceHover, 0.6f * shade) : ImVec4(0, 0, 0, 0);
        ink = enabled ? mix(p.textMuted, p.text, shade) : rgba(p.textDim);
    }
    draw->AddRectFilled(min, max, ImGui::ColorConvertFloat4ToU32(fill), rounding);
    // Keyboard focus is visible on every variant. Quiet (the ghost) gets a
    // fainter ring instead of none: a low-priority button a keyboard user
    // cannot locate is an accessibility gap, not a quieter button.
    if (focused) {
        const float ringAlpha = variant == ButtonVariant::Quiet ? 0.4f : 0.8f;
        draw->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(rgba(p.accent, ringAlpha)), rounding, 0,
                      1.0f);
    }
    if (variant == ButtonVariant::Primary && enabled) {
        draw->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(rgba(p.accent, 0.9f)), rounding, 0,
                      1.0f);
    }

    const ImVec4 colour = ink;
    ImFont* font = rowFont(shade > 0.5f || variant == ButtonVariant::Primary);
    const float fontSize = ImGui::GetFontSize();
    const float textWidth = pairWidth(glyph, text, gap);
    float x = min.x + (max.x - min.x - textWidth) * 0.5f;
    const float baseline = min.y + (max.y - min.y - fontSize) * 0.5f;
    const ImU32 colourU32 = ImGui::ColorConvertFloat4ToU32(colour);
    draw->AddText(font, fontSize, ImVec2(x, baseline), colourU32, glyph);
    x += ImGui::CalcTextSize(glyph).x + gap;
    draw->AddText(font, fontSize, ImVec2(x, baseline), colourU32, text);
    return pressed;
}

} // namespace

const PageDescriptor& pageDescriptor(Page page) {
    const int index = static_cast<int>(page);
    if (index < 0 || index >= kPageCount) {
        return kPages[0];
    }
    return kPages[index];
}

Page pageFromIndex(int index) {
    if (index < 0 || index >= kPageCount) {
        return Page::Bots;
    }
    return kPages[index].page;
}

void pageHeader(Page page) {
    const PageDescriptor& descriptor = pageDescriptor(page);
    const Palette p = palette();

    // The name and its purpose share one baseline. The purpose is a caption
    // and the name is a title, so a purpose set *under* the name read as a
    // second heading; beside it, it reads as what it is: a one-line answer to
    // "what is this page for".
    float titleAscent = 0.0f;
    float titleTop = 0.0f;
    float titleRight = 0.0f;
    {
        TextStyleScope scope(TextStyle::H1);
        ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.text));
        ImGui::TextUnformatted(descriptor.label);
        titleAscent = ImGui::GetFontBaked()->Ascent;
        titleTop = ImGui::GetItemRectMin().y;
        titleRight = ImGui::GetItemRectMax().x;
        ImGui::PopStyleColor();
    }
    if (descriptor.subtitle != nullptr && descriptor.subtitle[0] != '\0') {
        TextStyleScope caption(TextStyle::Caption);
        const float captionAscent = ImGui::GetFontBaked()->Ascent;
        ImGui::SetCursorScreenPos(ImVec2(titleRight + space(2), titleTop + titleAscent - captionAscent));
        ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textMuted));
        ImGui::TextUnformatted(descriptor.subtitle);
        ImGui::PopStyleColor();
    }
    // One step of breathing room before the page's own content. No rule: the
    // navigation bar already draws one, and two rules a few pixels apart read
    // as a mistake.
    ImGui::Dummy(ImVec2(0.0f, space(1)));
}

bool beginHost() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    // NoDecoration drops the title bar; NoMove/NoResize/NoCollapse pin the host
    // to the viewport, so nothing can be dragged out into a floating window.
    return ImGui::Begin("##zephyr_host", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBringToFrontOnFocus);

}

void endHost() { ImGui::End(); }

bool navigationTab(const char* label, const ImVec2& size, bool active) {
    const Palette p = palette();
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Button, active ? rgba(p.surfaceActive) : ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, rgba(p.surfaceHover));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, rgba(p.surfaceActive));
    ImGui::PushStyleColor(ImGuiCol_Text, active ? rgba(p.text) : rgba(p.textMuted));
    const bool clicked = ImGui::Button(label, size);
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();
    if (active) {
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        const float inset = std::min(space(2), (max.x - min.x) * 0.25f);
        const float line = std::max(1.0f, space(1) * 0.4f);
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(min.x + inset, max.y - line),
            ImVec2(max.x - inset, max.y),
            ImGui::GetColorU32(rgba(p.accent)), line * 0.5f);
    }
    return clicked;
}

Page drawTopNavigation(Page current) {
    constexpr Page mainPages[] = {Page::Bots, Page::List, Page::Executor,
                                  Page::Proxy, Page::Switch, Page::Database};
    constexpr Page tools[] = {Page::World, Page::Console, Page::GrowScan};
    constexpr int tabCount = 8;

    Page selected = current;
    ImGui::PushID("top_navigation");
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(space(1), space(1)));

    const float available = ImGui::GetContentRegionAvail().x;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float minWidth = ImGui::CalcTextSize(icon::label(icon::Database, "Database")).x
                           + ImGui::GetStyle().FramePadding.x * 2.0f;
    const int perRow = available >= tabCount * minWidth + (tabCount - 1) * gap
                           ? tabCount : tabCount / 2;
    const float width = (available - (perRow - 1) * gap) / perRow;
    const ImVec2 size(width, ImGui::GetFrameHeight() + space(1));
    const auto button = [&](const char* glyph, const char* label, bool active) {
        return navigationTab(icon::label(glyph, label), size, active);
    };

    int index = 0;
    for (const Page page : mainPages) {
        if (index++ % perRow != 0) ImGui::SameLine();
        const auto& descriptor = pageDescriptor(page);
        if (button(descriptor.glyph, descriptor.label, page == current)) selected = page;
    }

    if (index++ % perRow != 0) ImGui::SameLine();
    const bool toolActive = std::find(std::begin(tools), std::end(tools), current) != std::end(tools);
    if (button(icon::Wrench, "Tools", toolActive)) ImGui::OpenPopup("##tools");
    if (ImGui::BeginPopup("##tools")) {
        for (const Page page : tools) {
            if (ImGui::MenuItem(pageDescriptor(page).label, nullptr, page == current)) {
                selected = page;
            }
        }
        ImGui::EndPopup();
    }

    if (index % perRow != 0) ImGui::SameLine();
    if (button(icon::Settings, "Settings", current == Page::Settings)) {
        selected = Page::Settings;
    }
    ImGui::PopStyleVar();
    ImGui::PopID();
    return selected;
}

bool beginContentRegion() {
    return ImGui::BeginChild("##content", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                             ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
}

void endContentRegion() { ImGui::EndChild(); }

bool beginToolbarRow(const char* id) {
    ImGui::PushID(id);
    return ImGui::BeginChild("##toolbarrow", ImVec2(0.0f, toolbarRowHeight()),
                             ImGuiChildFlags_None);
}

void endToolbarRow() {
    ImGui::EndChild();
    ImGui::PopID();
    // EndChild already participates in ItemSpacing. A Dummy here created one
    // spacing before itself and another before the next row, so a nominal 2px
    // gap became a large empty band at high DPI. One standard gap is enough.
}

bool beginActionBar(const char* id) {
    ImGui::PushID(id);
    return ImGui::BeginChild("##actionbar", ImVec2(0.0f, actionBarHeight()),
                             ImGuiChildFlags_None);
}

float actionBarHeight() { return toolbarRowHeight() + 4.0f; }

void endActionBarRow() {
    ImGui::EndChild();
    ImGui::PopID();
    ImGui::Separator();
}

bool actionButton(const char* glyph, const char* label, bool enabled, const char* tooltip,
                  int buttonCount, float width, ButtonVariant variant) {
    // Content width by default. A caller that wants equal columns either passes
    // the button count of its row, which is what the old hard coded seventh of
    // the row was really trying to say, or computes the width itself when the
    // row has items that are not buttons -- `buttonCount` divides what is left
    // at each call, so it cannot account for a checkbox at the end of the row.
    if (width <= 0.0f && buttonCount > 0) {
        width = ImGui::GetContentRegionAvail().x / static_cast<float>(buttonCount);
    }
    const bool pressed = motionButton(label, glyph, label, enabled, ImVec2(width, 0.0f), variant);
    hintTooltip(tooltip);
    return pressed;
}

bool beginPanelPage(const char* id) { return beginPanelPage(id, ImVec2(0.0f, 0.0f)); }

bool beginPanelPage(const char* id, const ImVec2& size) {
    // Every page's inner padding comes from the theme's spacing scale, not from
    // whatever the surrounding child happened to inherit. That is what makes
    // Bots, Bot detail, Automation and the rest share one edge inset.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space(2), space(2)));
    ImGui::PushID(id);
    return ImGui::BeginChild("##page", size, ImGuiChildFlags_None);
}

bool beginPanelPage(const char* id, const ImVec2& size, ImGuiWindowFlags flags) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(space(2), space(2)));
    ImGui::PushID(id);
    return ImGui::BeginChild("##page", size, ImGuiChildFlags_None, flags);
}

void endPanelPage() {
    ImGui::EndChild();
    ImGui::PopID();
    ImGui::PopStyleVar();
}

int sectionTabs(const char* id, int current, const char* const labels[], int count) {
    if (count <= 0) {
        return -1;
    }
    // One spacing scale for the strip: a scaled horizontal pad, a scaled gap
    // and a row height derived from the font, so two tab rows (Bots sections
    // and Bot detail) line up with each other at every DPI.
    const float padX = space(3);
    const float gap = space(1);
    const float rowHeight = ImGui::GetFontSize() + space(2);
    const float underline = std::max(2.0f, 2.0f * (activeTheme().dpiScale > 0.0f
                                                       ? activeTheme().dpiScale
                                                       : 1.0f));
    float total = 0.0f;
    for (int i = 0; i < count; ++i) {
        total += ImGui::CalcTextSize(labels[i]).x + padX * 2.0f + gap;
    }
    if (total > ImGui::GetContentRegionAvail().x - 4.0f) {
        ImGui::PushID(id);
        ImGui::SetNextItemWidth(std::min(260.0f, ImGui::GetContentRegionAvail().x));
        const int safe = std::clamp(current, 0, count - 1);
        int picked = -1;
        if (ImGui::BeginCombo("##sections_combo", labels[safe])) {
            for (int i = 0; i < count; ++i) {
                ImGui::PushID(i);
                if (ImGui::Selectable(labels[i], i == safe)) {
                    picked = i;
                }
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
        return picked;
    }
    const Palette p = palette();
    const float rounding = ImGui::GetStyle().FrameRounding;
    const int safe = std::clamp(current, 0, count - 1);

    ImGui::PushID(id);
    ImGui::BeginChild("##sections", ImVec2(0.0f, rowHeight + underline),
                      ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float fullLeft = origin.x;
    const float fullRight = ImGui::GetContentRegionMax().x;
    const std::string key = std::string(id) + ".tab";

    // The selected position is computed from the labels *before* drawing, so the
    // animation is keyed to this row's id. It used to be three function-static
    // floats shared by every sectionTabs caller: the Bots section strip's box
    // then animated to coordinates that belonged to the Bot detail tab row,
    // which is the grey rounded box that appeared to float over the tabs.
    float selectedX = fullLeft;
    float selectedWidth = 0.0f;
    for (int i = 0; i < count; ++i) {
        const float width = ImGui::CalcTextSize(labels[i]).x + padX * 2.0f;
        if (i == safe) {
            selectedWidth = width;
        } else if (i < safe) {
            selectedX += width + gap;
        }
    }

    // A dim rule under the whole strip for the baseline the accent bar rides on.
    draw->AddRectFilled(ImVec2(fullLeft, origin.y + rowHeight),
                        ImVec2(fullRight, origin.y + rowHeight + underline),
                        ImGui::ColorConvertFloat4ToU32(rgba(p.border)));
    {
        const float x = anim::value(key + ".x", selectedX, 18.0f);
        const float w = anim::value(key + ".w", selectedWidth, 18.0f);
        draw->AddRectFilled(ImVec2(x, origin.y), ImVec2(x + w, origin.y + rowHeight),
                            ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceOverlay, 0.72f)), rounding);
        draw->AddRectFilled(ImVec2(x, origin.y + rowHeight),
                            ImVec2(x + w, origin.y + rowHeight + underline),
                            ImGui::ColorConvertFloat4ToU32(rgba(p.accent)), 0.0f);
    }

    int pressed = -1;
    float x = fullLeft;
    for (int i = 0; i < count; ++i) {
        const bool selected = i == safe;
        const float width = ImGui::CalcTextSize(labels[i]).x + padX * 2.0f;
        ImGui::SetCursorScreenPos(ImVec2(x, origin.y));
        ImGui::PushID(i);
        ImGui::InvisibleButton("##tab", ImVec2(width, rowHeight));
        const bool clicked = ImGui::IsItemClicked();
        const bool hovered = ImGui::IsItemHovered();
        const bool focused = ImGui::IsItemFocused();
        ImGui::PopID();

        const float shade =
            anim::value(key + "." + std::to_string(i) + ".h",
                        hovered && !selected ? 1.0f : 0.0f, 16.0f);
        if (shade > 0.01f) {
            draw->AddRectFilled(ImVec2(x, origin.y), ImVec2(x + width, origin.y + rowHeight),
                                ImGui::ColorConvertFloat4ToU32(
                                    rgba(p.surfaceHover, 0.5f * shade)),
                                rounding);
        }
        if (focused) {
            draw->AddRect(ImVec2(x, origin.y), ImVec2(x + width, origin.y + rowHeight),
                          ImGui::ColorConvertFloat4ToU32(rgba(p.accent, 0.8f)), rounding, 0, 1.0f);
        }
        ImFont* font = rowFont(selected);
        const ImVec4 colour = selected ? rgba(p.text) : mix(p.textMuted, p.text, shade * 0.6f);
        // Every label shares one baseline, centred in the same row height.
        draw->AddText(font, ImGui::GetFontSize(),
                      ImVec2(x + padX, origin.y + (rowHeight - ImGui::GetFontSize()) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(colour), labels[i]);

        if (clicked) {
            pressed = i;
        }
        x += width + gap;
    }

    ImGui::EndChild();
    ImGui::PopID();
    return pressed;
}

// ---------------------------------------------------------------------------
// Content region + bottom status bar
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Settings form
// ---------------------------------------------------------------------------

void formSection(const char* title) {
    const Palette p = palette();
    ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.text));
    BoldScope bold;
    ImGui::TextUnformatted(title);
    ImGui::PopStyleColor();
    ImGui::Separator();
}

void formValue(const char* label, const std::string& value, StatusKind kind) {
    FormRow row;
    labelColumn(label, nullptr);
    coloredText(value, kind);
}

} // namespace zephyr::ui
