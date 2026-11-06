#include "UI/UIChrome.hpp"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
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
    {Page::Bots, "Bots", icon::Bots, "", "Fleet and accounts"},
    {Page::List, "Overview", icon::List, "", "Fleet health and selected bot"},
    {Page::Executor, "Executor", icon::Executor, "", "Lua script editor"},
    {Page::Console, "Console", icon::Console, "", "Every bot's log"},
    {Page::World, "World", icon::World, "", "Loaded map"},
    {Page::Proxy, "Proxy", icon::Proxy, "", "SOCKS5 proxy pool"},
    {Page::Switch, "Switch", icon::Switch, "", "Quick bot switching"},
    {Page::Database, "Database", icon::Database, "", "Item catalogue"},
    {Page::GrowScan, "GrowScan", icon::ViewError, "", "World contents"},
};

constexpr int kPageCount = static_cast<int>(sizeof(kPages) / sizeof(kPages[0]));



/// The status line drawn at the foot of the workspace. Assigned by the UI
/// manager before beginContentRegion(), read by endContentRegion().
WorkspaceStatus g_workspaceStatus;

/// The page change transition, also a plain statics pair: there is only ever
/// one content region, so a keyed value would buy nothing.
float g_pageFade = 1.0f;
Page g_pageShown = Page::Bots;
bool g_pagePrimed = false;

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
    const float gap = space(2);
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
    const float rounding = activeTheme().rounding;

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

bool beginHost() {
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    // NoDecoration drops the title bar; NoMove/NoResize/NoCollapse pin the host
    // to the viewport, so nothing can be dragged out into a floating window.
    const bool open =
        ImGui::Begin("##zephyr_host", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                         ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBringToFrontOnFocus);

    // A soft vertical gradient (raised surface at the top, near-black at the
    // foot) so the window reads as depth rather than one flat fill. Drawn as
    // bands on top of the window background; ImDrawList has no gradient fill, so
    // equal steps of colour are the cheap stand-in and are indistinguishable at
    // this contrast. The children below draw over it. The three channels are
    // scaled by the same factor: the old violet palette scaled blue less to keep
    // its hue, which on a neutral grey is just a blue cast at the top.
    const Palette p = palette();
    const ImVec2 min = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float top[3] = {p.surfaceRaised[0] * 0.6f, p.surfaceRaised[1] * 0.6f,
                          p.surfaceRaised[2] * 0.6f};
    const float bottom[3] = {p.background[0] * 0.5f, p.background[1] * 0.5f,
                             p.background[2] * 0.5f};
    constexpr int kBandCount = 6;
    for (int i = 0; i < kBandCount; ++i) {
        const float t0 = static_cast<float>(i) / static_cast<float>(kBandCount);
        const float t1 = static_cast<float>(i + 1) / static_cast<float>(kBandCount);
        const ImU32 colour = ImGui::ColorConvertFloat4ToU32(
            ImVec4(top[0] + (bottom[0] - top[0]) * ((t0 + t1) * 0.5f),
                   top[1] + (bottom[1] - top[1]) * ((t0 + t1) * 0.5f),
                   top[2] + (bottom[2] - top[2]) * ((t0 + t1) * 0.5f), 1.0f));
        draw->AddRectFilled(ImVec2(min.x, min.y + size.y * t0),
                            ImVec2(min.x + size.x, min.y + size.y * t1), colour);
    }
    return open;
}

void endHost() { ImGui::End(); }

NavResult drawTopNavigation(Page current, const NavFooter& footer,
                            ImTextureID logoTexture, ImVec2 logoSize) {
    const Palette p = palette();
    NavResult result;
    result.page = current;

    ImGui::PushID("top_navigation");
    ImGui::PushStyleColor(ImGuiCol_ChildBg, rgba(p.surface));
    const float availableWidth = ImGui::GetContentRegionAvail().x;
    const float brandTextWidth = rowFont(true)->CalcTextSizeA(
        ImGui::GetFontSize(), FLT_MAX, 0.0f, "ZEPHYR").x;
    // Heights derive from the font and the spacing scale so the bar and its
    // rows track DPI: at 150% a fixed 40px bar held 20px text with half the
    // padding of every other row in the app.
    const float itemHeight = ImGui::GetFontSize() + space(4);
    const float brandTile = std::max(space(7), itemHeight - space(2));
    const float accountWidth = itemHeight + space(2);
    const float brandWidth = availableWidth < 800.0f ? brandTile + space(2)
        : std::max(brandTile + brandTextWidth + space(4), brandTile + space(6));
    const float navWidth = std::max(1.0f, availableWidth - brandWidth - accountWidth - space(3));
    float neededWidth = 0.0f;
    for (const PageDescriptor& page : kPages) {
        const std::string label = std::string(page.glyph) + "  " + page.label;
        neededWidth += ImGui::CalcTextSize(label.c_str()).x + space(7);
    }
    const bool wrapped = neededWidth > navWidth;
    const float kBarHeight = wrapped ? itemHeight * 2.0f + space(2) : itemHeight + space(2);
    const float kItemHeight = itemHeight;
    ImGui::BeginChild("##topbar", ImVec2(0.0f, kBarHeight), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();

    const ImVec2 min = ImGui::GetWindowPos();
    const ImVec2 max = ImVec2(min.x + ImGui::GetWindowSize().x,
                              min.y + ImGui::GetWindowSize().y);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddLine(ImVec2(min.x, max.y - 1.0f), ImVec2(max.x, max.y - 1.0f),
                  ImGui::ColorConvertFloat4ToU32(rgba(p.border)));

    const ImVec2 brandPos(min.x + space(3), min.y + (kBarHeight - brandTile) * 0.5f);
    const bool logoReady = logoTexture != ImTextureID_Invalid && logoSize.x > 0.0f
        && logoSize.y > 0.0f;
    draw->AddRectFilled(brandPos, ImVec2(brandPos.x + brandTile, brandPos.y + brandTile),
                        ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceRaised)),
                        activeTheme().rounding);
    if (logoReady) {
        // Pad the mark so it does not touch the rounded rect's edge; UVs cover
        // the whole image, drawn unscaled into the box.
        const float pad = space(1) * 0.5f;
        draw->AddImage(ImTextureRef(logoTexture),
                       ImVec2(brandPos.x + pad, brandPos.y + pad),
                       ImVec2(brandPos.x + brandTile - pad, brandPos.y + brandTile - pad));
    } else {
        const ImVec2 glyphSize = ImGui::CalcTextSize(icon::Bots);
        draw->AddText(rowFont(true), ImGui::GetFontSize(),
                      ImVec2(brandPos.x + (brandTile - glyphSize.x) * 0.5f, brandPos.y + (brandTile - glyphSize.y) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.accent)), icon::Bots);
    }
    if (brandWidth > brandTile + space(2)) {
        draw->AddText(rowFont(true), ImGui::GetFontSize(),
                      ImVec2(brandPos.x + brandTile + space(2), min.y + (kBarHeight - ImGui::GetFontSize()) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.text)), "Zephyr");
    }
    ImGui::SetCursorPos(ImVec2(brandWidth, 0.0f));
    ImGui::BeginChild("##toplinks", ImVec2(navWidth, kBarHeight - 1.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float gap = space(1);
    const auto drawLink = [&](const char* id, const char* label, bool selected,
                              float itemWidth) {
        ImGui::PushID(id);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##page", ImVec2(itemWidth, kItemHeight));
        const bool hovered = ImGui::IsItemHovered();
        if (hovered || selected) {
            const ImVec4 fill = selected ? rgba(p.surfaceRaised, 0.92f)
                                         : rgba(p.surfaceOverlay, 0.55f);
            draw->AddRectFilled(pos, ImVec2(pos.x + itemWidth, pos.y + kItemHeight),
                                ImGui::ColorConvertFloat4ToU32(fill), activeTheme().rounding);
        }
        const ImU32 text = ImGui::ColorConvertFloat4ToU32(
            mix(p.textMuted, p.text, selected ? 1.0f : (hovered ? 0.78f : 0.0f)));
        const float textY = pos.y + (kItemHeight - ImGui::GetFontSize()) * 0.5f;
        const float textWidth = ImGui::CalcTextSize(label).x;
        draw->AddText(rowFont(selected), ImGui::GetFontSize(),
                      ImVec2(pos.x + std::max(space(2), (itemWidth - textWidth) * 0.5f), textY),
                      text, label);
        if (selected) {
            draw->AddRectFilled(ImVec2(pos.x + space(2), pos.y + kItemHeight - 3.0f),
                                ImVec2(pos.x + itemWidth - space(2), pos.y + kItemHeight - 1.0f),
                                ImGui::ColorConvertFloat4ToU32(rgba(p.accent)), 1.0f);
        }
        const bool clicked = ImGui::IsItemClicked();
        ImGui::PopID();
        return clicked;
    };

    const int firstRowCount = wrapped ? (navWidth < 650.0f ? 4 : 5) : kPageCount;
    float nextX = wrapped ? 0.0f : std::max(0.0f, (navWidth - neededWidth) * 0.5f);
    int row = 0;
    for (int i = 0; i < kPageCount; ++i) {
        const PageDescriptor& descriptor = kPages[i];
        const std::string navLabel = std::string(descriptor.glyph) + "  " + descriptor.label;
        const int rowCount = i < firstRowCount ? firstRowCount : kPageCount - firstRowCount;
        const float itemWidth = wrapped
            ? (navWidth - gap * static_cast<float>(rowCount - 1)) / static_cast<float>(rowCount)
            : ImGui::CalcTextSize(navLabel.c_str()).x + space(6);
        if (wrapped && i == firstRowCount) {
            nextX = 0.0f;
            ++row;
        }
        ImGui::SetCursorPos(ImVec2(nextX, row * kItemHeight));
        if (drawLink(descriptor.label, navLabel.c_str(), descriptor.page == current, itemWidth)) {
            result.page = descriptor.page;
        }
        // No tooltip here. Every nav item already carries a clear glyph + text
        // label, and the old tooltip repeated the page's subtitle beside it,
        // which obscured neighbouring labels on hover. The account button
        // below is icon-only and keeps its tooltip via setTooltip (DelayShort).
        nextX += itemWidth + gap;
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorPosY((kBarHeight - accountWidth) * 0.5f);
    ImGui::BeginChild("##topaccount", ImVec2(accountWidth, accountWidth), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::SetCursorPos(ImVec2(space(1), space(1)));
    if (ImGui::Button(icon::User, ImVec2(brandTile, brandTile))) {
        ImGui::OpenPopup("##top_account_popup");
    }
    setTooltip("Account, license and links");
    if (ImGui::BeginPopup("##top_account_popup")) {
        ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textMuted));
        ImGui::TextUnformatted(footer.version.c_str());
        ImGui::PopStyleColor();
        if (!footer.updateText.empty() && ImGui::MenuItem(footer.updateText.c_str())) {
            result.openUpdate = true;
        }
        if (!footer.licenseText.empty() && ImGui::MenuItem(footer.licenseText.c_str())) {
            result.openLicense = true;
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Community")) result.openCommunity = true;
        if (ImGui::MenuItem("Hub")) result.openHub = true;
        if (footer.showSignOut) {
            ImGui::Separator();
            if (ImGui::MenuItem("Sign out")) result.signOut = true;
        }
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::EndChild();
    ImGui::PopID();
    return result;
}

bool beginContentRegion(Page page) {
    if (!g_pagePrimed) {
        g_pagePrimed = true;
        g_pageShown = page;
    }
    if (page != g_pageShown) {
        g_pageShown = page;
        g_pageFade = 0.0f;
    }
    g_pageFade = anim::approach(g_pageFade, 1.0f, 13.0f);
    const float eased = anim::ease(g_pageFade);

    // A fade and a six pixel lift. The alpha floor keeps the swap legible in
    // the first frame instead of flashing an empty region.
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.35f + 0.65f * eased);
    // The workspace owns the page area and the status bar under it, so every
    // page keeps the same footer without adding one to each panel. Its own
    // border is off: the content child already draws one, and a border around
    // the pair would read as a double frame.
    ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, 0.0f);
    ImGui::BeginChild("##workspace", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 pos = ImGui::GetCursorScreenPos();
    ImGui::SetNextWindowPos(ImVec2(pos.x, pos.y + 6.0f * (1.0f - eased)));
    return ImGui::BeginChild("##content", ImVec2(0.0f, -statusBarHeight()),
                             ImGuiChildFlags_None);
}

void endContentRegion() {
    ImGui::EndChild();  // page content
    ImGui::PopStyleVar();

    const Palette p = palette();
    const ImVec4 muted = rgba(p.textMuted);
    const ImVec4 dim = rgba(p.textDim);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, rgba(p.surface));
    ImGui::BeginChild("##statusbar", ImVec2(0.0f, statusBarHeight()), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float right = ImGui::GetContentRegionMax().x;
    {
        TextStyleScope caption(TextStyle::Caption);
        const ImVec2 dotPos = ImGui::GetCursorScreenPos();
        const float baseline = dotPos.y + 2.0f;
        if (!g_workspaceStatus.botName.empty()) {
            ImGui::GetWindowDrawList()->AddText(
                ImGui::GetFont(), ImGui::GetFontSize(),
                ImVec2(dotPos.x + 8.0f, baseline),
                ImGui::ColorConvertFloat4ToU32(statusColor(g_workspaceStatus.botKind)),
                icon::CircleDot);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 22.0f);
            // A long bot name must not run under the right-hand summary. It is
            // ellipsised to a share of the bar and the full name is on hover.
            const std::string shownName =
                ellipsize(g_workspaceStatus.botName, std::max(80.0f, right * 0.42f));
            ImGui::PushStyleColor(ImGuiCol_Text, muted);
            ImGui::TextUnformatted(shownName.c_str());
            ImGui::PopStyleColor();
            if (shownName != g_workspaceStatus.botName) {
                setTooltip(g_workspaceStatus.botName);
            }
            if (!g_workspaceStatus.botState.empty()) {
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, dim);
                ImGui::TextUnformatted(("· " + g_workspaceStatus.botState).c_str());
                ImGui::PopStyleColor();
            }
            if (!g_workspaceStatus.world.empty()) {
                ImGui::SameLine();
                ImGui::PushStyleColor(ImGuiCol_Text, muted);
                ImGui::TextUnformatted(("· " + g_workspaceStatus.world).c_str());
                ImGui::PopStyleColor();
            }
        } else {
            // The same dot and indent as the selected state, in the dim colour:
            // an empty half would read as "this bar failed to load", and the
            // status bar is the one line that is always on screen.
            ImGui::GetWindowDrawList()->AddText(
                ImGui::GetFont(), ImGui::GetFontSize() * 0.9f,
                ImVec2(dotPos.x + 9.0f, baseline + 1.0f),
                ImGui::ColorConvertFloat4ToU32(rgba(p.textDim)), icon::CircleDot);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 22.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, dim);
            ImGui::TextUnformatted("No bot selected");
            ImGui::PopStyleColor();
        }
        // The right-hand summary is built against the space the left context
        // actually left over, not against the bar's full width: at 860px the two
        // used to overlap, and the bar is the one line always on screen. Segments
        // are added by importance and the ones that do not fit are dropped
        // instead of colliding or being cut mid-word.
        const float leftEdge = ImGui::GetItemRectMax().x - ImGui::GetWindowPos().x;
        const float budget = std::max(0.0f, right - leftEdge - 24.0f);
        std::string rightText;
        const auto appendIfFits = [&rightText, budget](const std::string& part) {
            if (part.empty()) {
                return;
            }
            const std::string candidate = rightText.empty() ? part : rightText + " · " + part;
            if (ImGui::CalcTextSize(candidate.c_str()).x <= budget) {
                rightText = candidate;
            }
        };
        appendIfFits(g_workspaceStatus.fleet);
        appendIfFits(g_workspaceStatus.proxy);
        appendIfFits(g_workspaceStatus.license);
        appendIfFits(g_workspaceStatus.version);
        if (!rightText.empty()) {
            const float width = ImGui::CalcTextSize(rightText.c_str()).x;
            ImGui::SameLine(right - width);
            ImGui::PushStyleColor(ImGuiCol_Text, dim);
            ImGui::TextUnformatted(rightText.c_str());
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::EndChild();  // workspace
    ImGui::PopStyleVar();
}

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
    const float rounding = activeTheme().rounding;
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

void setWorkspaceStatus(const WorkspaceStatus& status) { g_workspaceStatus = status; }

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
