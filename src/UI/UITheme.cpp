#include "UI/UITheme.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <imgui.h>

#include "UI/UIFonts.hpp"

namespace zephyr::ui {

namespace {

Theme g_theme;
bool g_initialized = false;

/// ImGuiContext creates the style already populated with defaults; keeping a copy
/// lets a DPI change be applied by ScaleAllSizes without compounding.
ImGuiStyle g_baseStyle;

ImVec4 toVec4(const float* color, float alpha = 1.0f) {
    return ImVec4(color[0], color[1], color[2], alpha);
}

} // namespace

Theme& activeTheme() { return g_theme; }

float baseFontSize() {
    const float scale = g_theme.fontScale > 0.0f ? g_theme.fontScale : 1.0f;
    return fontMetrics().ui * scale;
}

namespace {
float effectiveScale() {
    const float dpi = g_theme.dpiScale > 0.0f ? g_theme.dpiScale : 1.0f;
    return dpi;
}
} // namespace

float textSize(TextStyle style) {
    float factor = 1.0f;
    switch (style) {
    case TextStyle::Caption: factor = 0.85f; break;
    case TextStyle::Body: factor = 1.0f; break;
    // Card and section titles are one deliberate step over body, bold. This
    // ratio is applied once now that PushFont no longer double-scales by the
    // monitor DPI: 1.06 was chosen while an H2 was silently 1.58x body, and
    // with that corrected it would be almost indistinguishable from a label.
    case TextStyle::H2: factor = 1.15f; break;
    case TextStyle::H1: factor = 1.40f; break;
    case TextStyle::Display: factor = 1.63f; break;
    }
    return baseFontSize() * effectiveScale() * factor;
}

TextStyleScope::TextStyleScope(TextStyle style) {
    const bool heading = style == TextStyle::H1 || style == TextStyle::H2 ||
                         style == TextStyle::Display;
    ImFont* font = heading && boldFont() != nullptr
                       ? boldFont()
                       : (uiFont() != nullptr ? uiFont() : ImGui::GetFont());
    // textSize() is the on-screen pixel size. PushFont() takes the *unscaled*
    // base size and ImGui multiplies it by FontScaleDpi itself, so handing it
    // textSize() applies the monitor scale twice: at 150% a 13.5px body became
    // 20.25, a 0.85 caption became 26, and an H1 became 43. That made the type
    // scale an accident of multiplication instead of the designed ratio (the
    // header title dominated every page and captions read as body text).
    const float pixels = textSize(style);
    const float dpi = ImGui::GetStyle().FontScaleDpi;
    ImGui::PushFont(font, dpi > 0.0f ? pixels / dpi : pixels);
}

TextStyleScope::~TextStyleScope() { ImGui::PopFont(); }

float space(int steps) { return 4.0f * static_cast<float>(steps) * effectiveScale(); }
float rowHeightToken() { return 30.0f * effectiveScale(); }
float toolbarRowHeight() {
    // Dense command rows should clear the current frame without becoming a
    // second header. At 150% DPI the old 34px token became 51px around a ~30px
    // control, leaving more empty space than control in stacked toolbars.
    return std::max(30.0f * effectiveScale(), baseFontSize() + 12.0f * effectiveScale());
}
float headerHeight() {
    // Sized for the H1 it actually holds. It was 38 logical px while the title
    // was accidentally 43 physical px tall on a 150% display, so the row only
    // looked right because the title overflowed it.
    return std::max(32.0f * effectiveScale(), baseFontSize() + 12.0f * effectiveScale());
}
float statusBarHeight() { return 26.0f * effectiveScale(); }

void colorFromHex(const std::string& hex, float out[4]) {
    unsigned int value = 0;
    std::string text = hex;
    if (!text.empty() && text[0] == '#') {
        text = text.substr(1);
    }
    if (text.size() >= 6) {
        value = static_cast<unsigned int>(std::strtoul(text.substr(0, 6).c_str(), nullptr, 16));
    }
    out[0] = static_cast<float>((value >> 16) & 0xFF) / 255.0f;
    out[1] = static_cast<float>((value >> 8) & 0xFF) / 255.0f;
    out[2] = static_cast<float>(value & 0xFF) / 255.0f;
    out[3] = 1.0f;
}

Palette palette() {
    Palette p;
    const Theme& theme = g_theme;
    for (int i = 0; i < 4; ++i) {
        p.background[i] = theme.background[i];
        p.surface[i] = theme.surface[i];
        p.accent[i] = theme.accent[i];
        p.success[i] = theme.success[i];
        p.checkOk[i] = theme.checkOk[i];
        p.warning[i] = theme.warning[i];
        p.error[i] = theme.error[i];
        p.info[i] = theme.info[i];
        p.textMuted[i] = theme.textMuted[i];
        p.border[i] = theme.border[i];
        p.surfaceRaised[i] = theme.surfaceRaised[i];
        p.surfaceOverlay[i] = theme.surfaceOverlay[i];
        p.text[i] = theme.text[i];
        p.surfaceHover[i] = theme.surfaceHover[i];
        p.surfaceActive[i] = theme.surfaceActive[i];
        p.editorBg[i] = theme.editorBg[i];
        p.editorGutter[i] = theme.editorGutter[i];
        p.editorCurrentLine[i] = theme.editorCurrentLine[i];
        p.editorSelection[i] = theme.editorSelection[i];
        p.editorCaret[i] = theme.editorCaret[i];
        p.textDim[i] = theme.textDim[i];
        p.accentHover[i] = theme.accentHover[i];
        p.accentActive[i] = theme.accentActive[i];
        p.accentSoft[i] = theme.accentSoft[i];
        p.live[i] = theme.live[i];
        p.liveSoft[i] = theme.liveSoft[i];
        p.glow[i] = theme.glow[i];
        p.shadow[i] = theme.shadow[i];
    }
    return p;
}

void applyTheme(const Theme& theme) {
    g_theme = theme;

    if (!g_initialized) {
        ImGui::StyleColorsDark();
        g_baseStyle = ImGui::GetStyle();
        g_initialized = true;
    }

    ImGuiStyle& style = g_baseStyle;
    const auto set = [&](ImGuiCol index, const float* color, float alpha = 1.0f) {
        style.Colors[index] = toVec4(color, alpha);
    };

    // Surfaces
    set(ImGuiCol_WindowBg, theme.background);
    set(ImGuiCol_ChildBg, theme.surface);
    set(ImGuiCol_PopupBg, theme.surfaceRaised);
    set(ImGuiCol_Border, theme.border);
    // Was background at alpha 0 (fully off). A flat monochrome UI with no
    // shadow anywhere reads as a stack of paper cutouts: a card, a popup and
    // the window behind it all sit at the same visual depth with only a 1px
    // border to say otherwise. This is deliberately subtle -- see
    // Theme::shadow -- so it reads as depth, not as a new line colour.
    set(ImGuiCol_BorderShadow, theme.shadow, theme.shadow[3]);

    // Text
    set(ImGuiCol_Text, theme.text);
    // Disabled text is a label the user cannot act on yet, not invisible text:
    // `textDim` (#6A6A75) on the graphite surface was dark enough that a
    // disabled full-width button read as empty, which is why "Create bot" looked
    // like it had lost its icon and label. Blended toward the normal text colour
    // so the words and the glyph stay legible while still reading as off.
    float disabled[4] = {theme.textDim[0], theme.textDim[1], theme.textDim[2], theme.textDim[3]};
    for (int channel = 0; channel < 3; ++channel) {
        disabled[channel] += (theme.text[channel] - disabled[channel]) * 0.45f;
    }
    set(ImGuiCol_TextDisabled, disabled);

    // Frames (inputs)
    set(ImGuiCol_FrameBg, theme.surfaceOverlay);
    set(ImGuiCol_FrameBgHovered, theme.surfaceHover);
    set(ImGuiCol_FrameBgActive, theme.surfaceActive);

    // Title / menu / scrollbar
    set(ImGuiCol_TitleBg, theme.background);
    set(ImGuiCol_TitleBgActive, theme.background);
    set(ImGuiCol_TitleBgCollapsed, theme.background);
    set(ImGuiCol_MenuBarBg, theme.surface);
    set(ImGuiCol_ScrollbarBg, theme.background, 0.0f);
    set(ImGuiCol_ScrollbarGrab, theme.border);
    set(ImGuiCol_ScrollbarGrabHovered, theme.borderStrong);
    set(ImGuiCol_ScrollbarGrabActive, theme.accent, 0.55f);

    // Accent
    set(ImGuiCol_CheckMark, theme.checkOk);
    set(ImGuiCol_SliderGrab, theme.accent);
    set(ImGuiCol_SliderGrabActive, theme.accentHover);
    set(ImGuiCol_Separator, theme.border);
    set(ImGuiCol_SeparatorHovered, theme.borderStrong);
    set(ImGuiCol_SeparatorActive, theme.accent);

    // Buttons and headers: flat, no gradient, hover lifts one step.
    set(ImGuiCol_Button, theme.surfaceOverlay);
    set(ImGuiCol_ButtonHovered, theme.surfaceHover);
    set(ImGuiCol_ButtonActive, theme.surfaceActive);
    set(ImGuiCol_Header, theme.surfaceOverlay);
    set(ImGuiCol_HeaderHovered, theme.surfaceHover);
    set(ImGuiCol_HeaderActive, theme.surfaceActive);

    // Tabs share the button colours; the bar itself recedes into the background.
    set(ImGuiCol_Tab, theme.background);
    set(ImGuiCol_TabHovered, theme.surfaceHover);
    set(ImGuiCol_TabSelected, theme.surfaceActive);
    set(ImGuiCol_TabSelectedOverline, theme.accent);
    set(ImGuiCol_TabDimmed, theme.background);
    set(ImGuiCol_TabDimmedSelected, theme.surfaceHover);

    set(ImGuiCol_PlotLines, theme.border);
    set(ImGuiCol_PlotLinesHovered, theme.accent);
    set(ImGuiCol_PlotHistogram, theme.accent);
    set(ImGuiCol_PlotHistogramHovered, theme.accentHover);

    set(ImGuiCol_TableHeaderBg, theme.surfaceOverlay, 0.85f);
    set(ImGuiCol_TableBorderStrong, theme.border, 0.0f);
    set(ImGuiCol_TableBorderLight, theme.border, 0.35f);
    set(ImGuiCol_TableRowBg, theme.surface, 0.0f);
    set(ImGuiCol_TableRowBgAlt, theme.surfaceRaised, 0.28f);

    set(ImGuiCol_TextSelectedBg, theme.accentSoft);
    set(ImGuiCol_DockingPreview, theme.accentSoft);
    set(ImGuiCol_DockingEmptyBg, theme.background);
    set(ImGuiCol_NavCursor, theme.accent);
    set(ImGuiCol_NavWindowingHighlight, theme.accent);
    set(ImGuiCol_NavWindowingDimBg, theme.background, 0.6f);
    set(ImGuiCol_ModalWindowDimBg, theme.background, 0.75f);
    set(ImGuiCol_ResizeGrip, theme.accentSoft);
    set(ImGuiCol_ResizeGripHovered, theme.accent);
    set(ImGuiCol_ResizeGripActive, theme.accent);

    // Colours ImGui 1.93 added. Left unset they fall back to the stock style's
    // blue, which is the one thing that makes a themed tool look unthemed.
    // Note there is no ImGuiCol_TextLinkHovered in this tree: only TextLink.
    set(ImGuiCol_TextLink, theme.accent, 1.0f);
    set(ImGuiCol_UnsavedMarker, theme.warning);
    set(ImGuiCol_TabActive, theme.surfaceActive);
    set(ImGuiCol_TabUnfocused, theme.background);
    set(ImGuiCol_TabUnfocusedActive, theme.surfaceActive);
    set(ImGuiCol_TabDimmedSelectedOverline, theme.borderStrong);
    set(ImGuiCol_CheckboxSelectedBg, theme.accent, 0.35f);
    set(ImGuiCol_InputTextCursor, theme.accent, 0.85f);
    set(ImGuiCol_DragDropTarget, theme.accent);
    set(ImGuiCol_DragDropTargetBg, theme.accentSoft);
    set(ImGuiCol_TreeLines, theme.border);
    set(ImGuiCol_NavHighlight, theme.accent, 0.45f);

    // Metrics
    style.WindowRounding = theme.rounding + 1.0f;
    style.ChildRounding = theme.rounding;
    // One step rounder than a card. A popup/combo/context-menu is a floating
    // element, not a structural container the way a card is, and sharing the
    // card's exact radius was making the command palette and every dropdown
    // read as "another card" instead of something that floats above the page.
    style.PopupRounding = theme.rounding + 2.0f;
    // Compact controls use tighter corners than the panels around them.
    style.FrameRounding = std::clamp(theme.rounding, 0.0f, 3.0f);
    style.ScrollbarRounding = theme.rounding + 1.0f;
    style.GrabRounding = theme.rounding - 1.0f;
    style.TabRounding = style.FrameRounding;
    style.MenuItemRounding = theme.rounding - 1.0f;

    // Compact rows tightens the vertical rhythm only. Widths are left alone so
    // a table's columns keep their content sized, and the font is untouched so
    // text stays legible: this is about fitting more rows on screen, not
    // shrinking the text. The flag used to be read from the config and then
    // never used, so the checkbox did nothing; it works now.
    // Keep compact mode dense enough for tables, but not so tight that a new
    // user has difficulty identifying the row or clicking a control.
    const float rowScale = theme.compactRows ? 0.72f : 1.0f;
    const float spacing = theme.itemSpacing * rowScale;
    const float frame = theme.framePadding * rowScale;

    style.WindowPadding = ImVec2(theme.windowPadding, theme.windowPadding * rowScale);
    style.FramePadding = ImVec2(frame, frame * 0.6f);
    style.ItemSpacing = ImVec2(spacing, spacing * 0.8f);
    style.ItemInnerSpacing = ImVec2(spacing * 0.6f, spacing * 0.5f);
    style.CellPadding = ImVec2(spacing * 0.6f, frame * 0.5f);
    style.ScrollbarSize = theme.scrollbarSize * rowScale;
    style.ScrollbarPadding = 2.0f;
    style.GrabMinSize = 10.0f;
    style.TabMinWidthBase = 24.0f;
    style.TabMinWidthShrink = 12.0f;
    style.TabCloseButtonMinWidthSelected = 16.0f;
    style.TabCloseButtonMinWidthUnselected = 0.0f;
    style.IndentSpacing = 18.0f;
    style.ColumnsMinSpacing = theme.itemSpacing + 2.0f;
    style.WindowBorderSize = 0.0f;
    style.ChildBorderSize = 1.0f;
    style.PopupBorderSize = 1.0f;
    style.FrameBorderSize = 1.0f;
    style.TabBarBorderSize = 1.0f;
    style.TabBarOverlineSize = 2.0f;
    style.SeparatorSize = 1.0f;
    style.SeparatorTextBorderSize = 1.0f;
    style.SeparatorTextPadding = ImVec2(theme.itemSpacing, theme.framePadding * 0.4f);
    style.DockingSeparatorSize = 1.0f;
    style.DragDropTargetBorderSize = 1.0f;
    style.InputTextCursorSize = 1.0f;
    style.WindowMenuButtonPosition = ImGuiDir_None;
    style.MouseCursorScale = 1.0f;
    style.AntiAliasedLines = true;
    style.AntiAliasedLinesUseTex = true;
    style.AntiAliasedFill = true;
    style.CircleTessellationMaxError = 0.18f;
    style.CurveTessellationMaxError = 1.25f;
    style.DisabledAlpha = 0.5f;

    style.FontSizeBase = baseFontSize();

    ImGui::GetStyle() = g_baseStyle;
    // ScaleAllSizes covers padding, rounding and thickness but explicitly does
    // not touch fonts; FontScaleDpi does that, so DPI lands on both halves.
    ImGui::GetStyle().ScaleAllSizes(theme.dpiScale > 0.0f ? theme.dpiScale : 1.0f);
    ImGui::GetStyle().FontScaleDpi = theme.dpiScale > 0.0f ? theme.dpiScale : 1.0f;

    ImGui::GetIO().ConfigWindowsMoveFromTitleBarOnly = true;
}

} // namespace zephyr::ui
