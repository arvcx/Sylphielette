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

/// Rail geometry, in unscaled pixels. The wide form is sized to the longest
/// label ("Database") plus its icon, so no row is truncated and none of the rail
/// is empty; the compact form is one icon column.
constexpr float kNavWidth = 184.0f;
constexpr float kNavCompactWidth = 50.0f;
constexpr float kNavRowHeight = 34.0f;
constexpr float kNavRowGap = 4.0f;
constexpr float kNavTopPadding = 10.0f;
/// The accent bar that marks the selected row.
constexpr float kNavAccentWidth = 3.0f;
constexpr float kNavIndent = 14.0f;
/// Gap between the rail and the page area.
constexpr float kNavGap = 6.0f;

/// The selection marker, remembered between frames. It is drawn before the rows
/// and eased towards the selected row's rectangle, which is only known once
/// that row has been laid out — so the target comes from the previous frame.
/// One frame of lag is 16ms, which is under the threshold of noticing, and it
/// is what lets the marker slide *over* the rows instead of jumping.
float g_pillTargetY = 0.0f;
float g_pillTargetHeight = kNavRowHeight;
bool g_pillPlaced = false;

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
    const float gap = 6.0f;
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
    if (variant == ButtonVariant::Secondary && focused) {
        draw->AddRect(min, max, ImGui::ColorConvertFloat4ToU32(rgba(p.accent, 0.8f)), rounding, 0,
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

void drawHeader(Page page, const std::string& status, const PingReadout& ping,
                const HeaderBot& bot, bool* botClicked) {
    const Palette p = palette();
    const PageDescriptor& descriptor = pageDescriptor(page);
    const float height = headerHeight();

    ImGui::PushID("header");
    ImGui::BeginChild("##header_row", ImVec2(0.0f, height), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::AlignTextToFramePadding();

    // Page identity on the left: icon + title at the H1 size, the shortcut as a
    // caption beside it. This is the one line that says where the user is.
    //
    // The caption block shares the H1 baseline (PRD §5.1). Two things are
    // needed for that in this ImGui branch. The obvious one is to align the two
    // *ascents* rather than the line-box bottoms, because a baseline is what a
    // reader aligns on. The subtle one is to end the H1 line before placing the
    // caption: SameLine() + SetCursorPosY() leaves the H1's origin in the line
    // bookkeeping, so the first caption (the shortcut) lands on the baseline and
    // the second (the subtitle) is drawn back at the top of the title. That was
    // the caption floating a line above its own row.
    float titleAscent = 0.0f;
    ImVec2 titleMin;
    ImVec2 titleMax;
    {
        TextStyleScope title(TextStyle::H1);
        const float tile = std::max(ImGui::GetFontSize() + space(2), height - space(2));
        const ImVec2 tilePos = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(tile, tile));
        const ImVec2 tileMin = ImGui::GetItemRectMin();
        const ImVec2 tileMax = ImGui::GetItemRectMax();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(tileMin, tileMax,
                            ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceOverlay, 0.86f)),
                            activeTheme().rounding - 2.0f);
        draw->AddRect(tileMin, tileMax,
                      ImGui::ColorConvertFloat4ToU32(rgba(p.border, 0.85f)),
                      activeTheme().rounding - 2.0f);
        const ImVec2 glyphSize = ImGui::CalcTextSize(descriptor.glyph);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(tilePos.x + (tile - glyphSize.x) * 0.5f,
                             tilePos.y + (tile - glyphSize.y) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.text)), descriptor.glyph);
        ImGui::SameLine(0.0f, space(2));
        ImGui::TextUnformatted(descriptor.label);
        titleAscent = ImGui::GetFontBaked()->Ascent;
        titleMin = ImGui::GetItemRectMin();
        titleMax = ImGui::GetItemRectMax();
    }
    ImGui::NewLine();
    {
        TextStyleScope caption(TextStyle::Caption);
        const float captionAscent = ImGui::GetFontBaked()->Ascent;
        ImGui::SetCursorScreenPos(
            ImVec2(titleMax.x + 10.0f, titleMin.y + titleAscent - captionAscent));
        ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textDim));
        ImGui::TextUnformatted(descriptor.shortcut);
        if (!status.empty()) {
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::TextUnformatted(status.c_str());
        }
        // A one-line purpose, only when there is room for it: the H1 alone left
        // the wide header half empty and said where but not what for.
        if (descriptor.subtitle != nullptr && descriptor.subtitle[0] != '\0' &&
            ImGui::GetIO().DisplaySize.x >= 900.0f) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textDim));
            ImGui::TextUnformatted("·");
            ImGui::PopStyleColor();
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textMuted));
            ImGui::TextUnformatted(descriptor.subtitle);
            ImGui::PopStyleColor();
        }
        ImGui::PopStyleColor();
    }

    const float right = ImGui::GetContentRegionMax().x;
    // The child's own top, not the cursor: after the title/caption items the
    // cursor is already on the next line, and a pill placed there was clipped
    // out of the 38px header entirely.
    const float rowY = ImGui::GetWindowPos().y + 4.0f;
    const float rowH = std::max(24.0f, height - 8.0f);

    if (bot.valid) {
        // The selected bot is the context every operational page acts on, so it
        // lives in the header instead of being implicit. The pill is the one
        // click that takes the user to the fleet to change it.
        const float eased =
            anim::value("header.ping", static_cast<float>(ping.valid() ? ping.milliseconds : 0), 9.0f);
        const std::string pingText =
            bot.online && ping.valid()
                ? "  ·  " + std::to_string(static_cast<uint32_t>(std::lround(eased))) + " ms"
                : std::string();
        // One dot between every fact, like the status bar below: "DemoBot ·
        // created · FARM · 42 ms" reads as four fields, where plain spaces ran
        // the name and the state together.
        const std::string label = bot.name + "  ·  " + bot.state +
                                  (bot.world.empty() ? std::string() : "  ·  " + bot.world) + pingText;
        const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
        const float pillWidth = std::min(textSize.x + 42.0f, right * 0.55f);
        const float pillX = right - pillWidth;
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + pillX, rowY));
        ImGui::InvisibleButton("##bot_pill", ImVec2(pillWidth, rowH));
        const bool clicked = ImGui::IsItemClicked();
        const bool hovered = ImGui::IsItemHovered();
        if (clicked && botClicked != nullptr) {
            *botClicked = true;
        }
        if (hovered) {
            setTooltip("Selected bot - click to open the fleet and switch");
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        draw->AddRectFilled(min, max,
                            ImGui::ColorConvertFloat4ToU32(
                                rgba(hovered ? p.surfaceHover : p.surfaceOverlay)),
                            activeTheme().rounding);
        const ImVec4 dot = statusColor(bot.online ? StatusKind::Success : StatusKind::Idle);
        const float dotSize = ImGui::GetFontSize() * 0.55f;
        const float baseline = min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f;
        draw->AddText(ImGui::GetFont(), dotSize,
                      ImVec2(min.x + 12.0f, baseline + ImGui::GetFontSize() * 0.25f),
                      ImGui::ColorConvertFloat4ToU32(dot), icon::CircleDot);
        const std::string shown = ellipsize(label, pillWidth - 40.0f);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(min.x + 30.0f, baseline),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.text)), shown.c_str());
        if (shown != label) {
            if (hovered) {
                setTooltip(label);
            }
        }
    } else {
        // No selection is a state worth showing, not an empty corner: a user on
        // World or GrowScan needs to know a bot is the missing prerequisite, and
        // the pill is the same one click to the fleet as the real one.
        const std::string label = "No bot selected  ·  pick one";
        const float pillWidth =
            std::min(ImGui::CalcTextSize(label.c_str()).x + 40.0f, right * 0.5f);
        const float pillX = right - pillWidth;
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetWindowPos().x + pillX, rowY));
        ImGui::InvisibleButton("##no_bot_pill", ImVec2(pillWidth, rowH));
        const bool clicked = ImGui::IsItemClicked();
        const bool hovered = ImGui::IsItemHovered();
        if (clicked && botClicked != nullptr) {
            *botClicked = true;
        }
        if (hovered) {
            setTooltip("No bot is selected - click to open the fleet");
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        draw->AddRectFilled(min, max,
                            ImGui::ColorConvertFloat4ToU32(
                                rgba(hovered ? p.surfaceHover : p.surfaceRaised)),
                            activeTheme().rounding);
        const float baseline = min.y + (max.y - min.y - ImGui::GetFontSize()) * 0.5f;
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * 0.9f,
                      ImVec2(min.x + 12.0f, baseline), ImGui::ColorConvertFloat4ToU32(rgba(p.textDim)),
                      icon::CircleDot);
        const std::string shown = ellipsize(label, pillWidth - 34.0f);
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(min.x + 28.0f, baseline),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.textMuted)), shown.c_str());

        if (ping.valid()) {
            const float eased =
                anim::value("header.ping", static_cast<float>(ping.milliseconds), 9.0f);
            const uint32_t shownPing = static_cast<uint32_t>(std::lround(eased));
            const std::string text = "ping " + std::to_string(shownPing) + " ms";
            const float width = ImGui::CalcTextSize(text.c_str()).x;
            if (width < pillX - 40.0f) {
                ImGui::SameLine(pillX - width - 12.0f);
                const float* colour = p.success;
                if (ping.milliseconds >= 150) {
                    colour = p.error;
                } else if (ping.milliseconds >= 60) {
                    colour = p.warning;
                }
                ImGui::PushStyleColor(ImGuiCol_Text, rgba(colour));
                ImGui::TextUnformatted(text.c_str());
                ImGui::PopStyleColor();
            }
        }
    }

    ImGui::EndChild();
    ImGui::PopID();
    ImGui::Separator();
}

float navigationWidth(bool compact) { return compact ? kNavCompactWidth : kNavWidth; }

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
    const float brandWidth = availableWidth < 800.0f ? 44.0f
        : std::max(116.0f, 50.0f + brandTextWidth + 12.0f);
    const float navWidth = std::max(1.0f, availableWidth - brandWidth - 54.0f);
    float neededWidth = 0.0f;
    for (const PageDescriptor& page : kPages) {
        const std::string label = std::string(page.glyph) + "  " + page.label;
        neededWidth += ImGui::CalcTextSize(label.c_str()).x + 28.0f;
    }
    const bool wrapped = neededWidth > navWidth;
    const float kBarHeight = wrapped ? 68.0f : 40.0f;
    const float kItemHeight = wrapped ? 33.0f : 39.0f;
    ImGui::BeginChild("##topbar", ImVec2(0.0f, kBarHeight), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();

    const ImVec2 min = ImGui::GetWindowPos();
    const ImVec2 max = ImVec2(min.x + ImGui::GetWindowSize().x,
                              min.y + ImGui::GetWindowSize().y);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->AddLine(ImVec2(min.x, max.y - 1.0f), ImVec2(max.x, max.y - 1.0f),
                  ImGui::ColorConvertFloat4ToU32(rgba(p.border)));

    const float accountWidth = 42.0f;
    const ImVec2 brandPos(min.x + 12.0f, min.y + (kBarHeight - 30.0f) * 0.5f);
    const bool logoReady = logoTexture != ImTextureID_Invalid && logoSize.x > 0.0f
        && logoSize.y > 0.0f;
    draw->AddRectFilled(brandPos, ImVec2(brandPos.x + 30.0f, brandPos.y + 30.0f),
                        ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceRaised)),
                        activeTheme().rounding);
    if (logoReady) {
        // Pad the mark so it does not touch the rounded rect's edge; UVs cover
        // the whole image, drawn unscaled into the box.
        const float pad = 2.0f;
        draw->AddImage(ImTextureRef(logoTexture),
                       ImVec2(brandPos.x + pad, brandPos.y + pad),
                       ImVec2(brandPos.x + 30.0f - pad, brandPos.y + 30.0f - pad));
    } else {
        draw->AddText(rowFont(true), ImGui::GetFontSize(),
                      ImVec2(brandPos.x + 7.0f, brandPos.y + 7.0f),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.accent)), icon::Bots);
    }
    if (brandWidth > 44.0f) {
        draw->AddText(rowFont(true), ImGui::GetFontSize(),
                      ImVec2(brandPos.x + 38.0f, min.y + (kBarHeight - ImGui::GetFontSize()) * 0.5f),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.text)), "Zephyr");
    }
    ImGui::SetCursorPos(ImVec2(brandWidth, 0.0f));
    ImGui::BeginChild("##toplinks", ImVec2(navWidth, kBarHeight - 1.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const float gap = 4.0f;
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
                      ImVec2(pos.x + std::max(8.0f, (itemWidth - textWidth) * 0.5f), textY),
                      text, label);
        if (selected) {
            draw->AddRectFilled(ImVec2(pos.x + 8.0f, pos.y + kItemHeight - 3.0f),
                                ImVec2(pos.x + itemWidth - 8.0f, pos.y + kItemHeight - 1.0f),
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
            : ImGui::CalcTextSize(navLabel.c_str()).x + 24.0f;
        if (wrapped && i == firstRowCount) {
            nextX = 0.0f;
            ++row;
        }
        ImGui::SetCursorPos(ImVec2(nextX, row * kItemHeight));
        if (drawLink(descriptor.label, navLabel.c_str(), descriptor.page == current, itemWidth)) {
            result.page = descriptor.page;
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal |
                                 ImGuiHoveredFlags_NoSharedDelay)) {
            setTooltip(descriptor.subtitle);
        }
        nextX += itemWidth + gap;
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorPosY((kBarHeight - 39.0f) * 0.5f);
    ImGui::BeginChild("##topaccount", ImVec2(accountWidth, 39.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::SetCursorPos(ImVec2(4.0f, 4.0f));
    if (ImGui::Button(icon::User, ImVec2(34.0f, 30.0f))) {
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

NavResult drawNavigation(Page current, bool compact, const NavFooter& footer) {
    const Palette p = palette();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = navigationWidth(compact);
    const float gap = 6.0f;
    NavResult result;

    ImGui::PushID("navigation");
    // One step up from the window background, so the rail reads as a region
    // without a border being needed on both sides of it.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, rgba(p.surface));
    ImGui::BeginChild("##rail", ImVec2(width, 0.0f), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleColor();

    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float left = origin.x;
    const float right = origin.x + ImGui::GetContentRegionAvail().x;
    const float railHeight = ImGui::GetContentRegionAvail().y;

    // How tall the footer block will be, worked out from the bottom so it stays
    // pinned as the rows above it change. The count is deliberately a line or two
    // generous: starting a hair high is invisible, overlapping the rows is not.
    // In the icons-only rail the footer is one Account row; the wide footer's
    // line budget must not be reserved there or the rows stop well above the
    // bottom of the rail.
    int footerLines = compact ? 1 : 4;  // version, hub, community, hint
    if (!compact && !footer.updateText.empty()) {
        ++footerLines;
    }
    if (!compact && !footer.licenseText.empty()) {
        ++footerLines;
    }
    if (!compact && footer.showSignOut) {
        ++footerLines;
    }
    const float footerHeight =
        static_cast<float>(footerLines) * (style.FontSizeBase + style.ItemSpacing.y);

    // Row height, shrunk so the eight rows plus the footer always fit the rail.
    // Without this the bottom rows run under the pinned footer on a short window
    // (720x480 is the documented minimum) and are unreachable: the rail has no
    // scrollbar, so there is no way to see the row that is clipped. Shrinking is
    // better than scrolling for chrome this small: every row stays visible and
    // clickable. A floor keeps a row tall enough to hit even at 480px.
    // The brand block sits above the rows, so it comes out of the row budget
    // too; leaving it in would push the last row under the footer on a short
    // window (720x480 is the documented minimum).
    // Two lines now (name + byline), so the block is taller than one row.
    const float brandBlock = kNavRowHeight + ImGui::GetFontSize() * 0.8f + kNavRowGap * 2.0f;
    const float rowsBudget =
        std::max(0.0f, railHeight - footerHeight - kNavTopPadding - brandBlock);
    float rowHeight = kNavRowHeight;
    if (kPageCount > 0) {
        const float fit = rowsBudget / static_cast<float>(kPageCount) - kNavRowGap;
        rowHeight = std::clamp(fit, 20.0f, kNavRowHeight);
    }
    const float rowStep = rowHeight + kNavRowGap;

    // Selection marker first, so the rows draw on top of it while it slides.
    // Nothing is drawn until the selected row's rectangle has been seen once,
    // which stops the marker starting at the top of the rail on frame one and
    // sliding down to the page that was already open.
    if (g_pillPlaced) {
        const float pillY = anim::value("nav.pill.y", g_pillTargetY, 18.0f);
        const float pillHeight = anim::value("nav.pill.h", g_pillTargetHeight, 18.0f);
        // The glow sits behind the indicator and is what makes the bar read as
        // lit rather than painted (PRD2 §6.3). Three stacked passes at falling
        // alpha stand in for a blur, which ImDrawList cannot do: the outermost
        // is widest and faintest, so the falloff reads as a gradient.
        //
        // Only drawn while the marker is moving or when the glow setting is on,
        // because a permanent halo around a static bar is decoration, not
        // feedback.
        const float motion = anim::value("nav.glow", 0.0f, 9.0f);
        if (motion > 0.01f) {
            for (int pass = 3; pass >= 1; --pass) {
                const float spread = static_cast<float>(pass) * 3.0f;
                const float haloAlpha =
                    p.glow[3] * motion * (1.0f / static_cast<float>(pass));
                draw->AddRectFilled(ImVec2(left - spread, pillY - spread * 0.5f),
                                    ImVec2(left + kNavAccentWidth + spread,
                                           pillY + pillHeight + spread * 0.5f),
                                    ImGui::ColorConvertFloat4ToU32(rgba(p.glow, haloAlpha)),
                                    spread * 0.6f);
            }
        }
        // The accent bar carries the location signal; keep the row fill quiet
        // so the rail does not become a stack of bright blocks.
        draw->AddRectFilled(ImVec2(left, pillY), ImVec2(right, pillY + pillHeight),
                            ImGui::ColorConvertFloat4ToU32(rgba(p.surfaceRaised, 0.78f)),
                            activeTheme().rounding - 2.0f);
        // The accent bar is the unambiguous "you are here": colour alone fails
        // for anyone who cannot separate the two shades. Rounded like the pill.
        draw->AddRectFilled(ImVec2(left, pillY + 4.0f),
                            ImVec2(left + 2.0f, pillY + pillHeight - 4.0f),
                            ImGui::ColorConvertFloat4ToU32(rgba(p.accent)), kNavAccentWidth * 0.5f);
    }


    // Brand block above the rows: the name, and under it the author credit in
    // small muted type. The credit is a byline, not part of the product name, so
    // it is a second line rather than a suffix -- "Zephyr by Arv" on one line
    // read as one long title and competed with the page names below it.
    const float brandHeight = rowHeight;
    {
        const float brandY = origin.y + kNavTopPadding * 0.5f;
        ImFont* font = boldFont() != nullptr ? boldFont() : ImGui::GetFont();
        const ImU32 textU32 = ImGui::ColorConvertFloat4ToU32(rgba(p.text));
        const ImU32 dimU32 = ImGui::ColorConvertFloat4ToU32(rgba(p.textMuted));
        const char* name = "Zephyr";
        const char* byline = "by Arv";
        // The byline is deliberately below the name's own size: at the same
        // weight it read as a second product name.
        const float bylineSize = ImGui::GetFontSize() * 0.78f;

        if (compact) {
            // The icons-only rail is 50px wide; the full wordmark does not fit
            // (it was clipped mid-letter). The product mark is the cube glyph,
            // centred over the icon column.
            const ImVec2 glyph = ImGui::CalcTextSize(icon::Bots);
            const float by = brandY + (brandHeight - glyph.y) * 0.5f;
            draw->AddText(font, ImGui::GetFontSize(),
                          ImVec2(left + (right - left - glyph.x) * 0.5f, by), textU32,
                          icon::Bots);
        } else {
            const float bx = left + kNavIndent;
            const float nameY = brandY + 1.0f;
            draw->AddText(font, ImGui::GetFontSize(), ImVec2(bx, nameY), textU32, name);
            draw->AddText(font, bylineSize,
                          ImVec2(bx, nameY + ImGui::GetFontSize() * 0.98f), dimU32, byline);
        }
    }
    const float brandAdvance = brandHeight + ImGui::GetFontSize() * 0.8f + kNavRowGap * 2.0f;

    float y = origin.y + kNavTopPadding + brandAdvance;
    for (int i = 0; i < kPageCount; ++i) {
        const PageDescriptor& descriptor = kPages[i];
        const bool selected = descriptor.page == current;
        ImGui::SetCursorScreenPos(ImVec2(left, y));
        ImGui::PushID(static_cast<int>(descriptor.page));
        ImGui::InvisibleButton("##row", ImVec2(right - left, rowHeight));
        const bool pressed = ImGui::IsItemClicked();
        const bool hovered = ImGui::IsItemHovered();
        ImFont* font = rowFont(selected);
        const ImU32 colour =
            ImGui::ColorConvertFloat4ToU32(mix(p.textMuted, p.text, selected ? 1.0f : (hovered ? 0.7f : 0.0f)));
        const float glyphWidth = ImGui::CalcTextSize(descriptor.glyph).x;
        const float labelWidth = compact ? 0.0f : ImGui::CalcTextSize(descriptor.label).x;
        const float contentWidth = compact ? glyphWidth : glyphWidth + 8.0f + labelWidth;
        float x = left + (right - left - contentWidth) * (compact ? 0.5f : 0.0f);
        if (!compact) {
            x += kNavIndent;
        }
        // The mark is drawn a touch smaller than the label and optically
        // centred on it: a Font Awesome solid glyph carries more ink than a
        // letter at the same point size, so matching the label's size made every
        // row look bold and the rail read as a row of stickers.
        const float iconSize = ImGui::GetFontSize() * 0.9f;
        const float baseline = y + (rowHeight - ImGui::GetFontSize()) * 0.5f;
        const float iconY = baseline + (ImGui::GetFontSize() - iconSize) * 0.5f;
        draw->AddText(font, iconSize, ImVec2(x, iconY), colour, descriptor.glyph);
        if (!compact) {
            draw->AddText(font, ImGui::GetFontSize(), ImVec2(x + glyphWidth + 10.0f, baseline),
                          colour, descriptor.label);
        }
        if (hovered) {
            // The name is the whole tooltip in the icons-only rail; in the wide
            // rail it would just repeat the row under the pointer.
            if (compact) {
                setTooltip(descriptor.label);
            }
        }
        ImGui::PopID();
        if (selected) {
            // The glow follows the marker while it travels and fades out once
            // it has arrived, so the bar flashes on a page change and then
            // settles rather than glowing permanently.
            g_pillTargetY = y;
            g_pillTargetHeight = rowHeight;
            anim::value("nav.glow", 1.0f, 9.0f);
        }
        if (pressed) {
            current = descriptor.page;
        }
        y += rowStep;
    }
    g_pillPlaced = true;

    if (compact) {
        // A 50px rail has no room for the footer text. One account glyph at the
        // foot opens version, update, license, links and sign-out in a popup;
        // the wide footer below is skipped entirely.
        const float lineHeight = style.FontSizeBase + style.ItemSpacing.y;
        const float footerBottom = ImGui::GetWindowPos().y + ImGui::GetContentRegionMax().y;
        ImGui::SetCursorScreenPos(ImVec2(left, footerBottom - lineHeight));
        ImGui::PushID("rail_account_compact");
        ImGui::InvisibleButton("##account",
                               ImVec2(std::max(1.0f, right - left), lineHeight));
        const bool accountHovered = ImGui::IsItemHovered();
        if (accountHovered) {
            setTooltip("Account, license and links");
        }
        if (ImGui::IsItemClicked()) {
            ImGui::OpenPopup("##account_popup_compact");
        }
        const ImVec2 accountPos = ImGui::GetItemRectMin();
        const float accountBaseline =
            accountPos.y + (lineHeight - ImGui::GetFontSize()) * 0.5f;
        const float accountGlyph = ImGui::CalcTextSize(icon::User).x;
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(left + (right - left - accountGlyph) * 0.5f, accountBaseline),
                      ImGui::ColorConvertFloat4ToU32(
                          rgba(accountHovered ? p.text : p.textDim)),
                      icon::User);
        ImGui::SetNextWindowBgAlpha(0.98f);
        if (ImGui::BeginPopup("##account_popup_compact")) {
            ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textMuted));
            ImGui::TextUnformatted(footer.version.c_str());
            ImGui::PopStyleColor();
            if (!footer.updateText.empty() && ImGui::MenuItem(footer.updateText.c_str())) {
                result.openUpdate = true;
            }
            if (!footer.licenseText.empty() &&
                ImGui::MenuItem(footer.licenseText.c_str())) {
                result.openLicense = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Community")) {
                result.openCommunity = true;
            }
            if (ImGui::MenuItem("Hub")) {
                result.openHub = true;
            }
            if (footer.showSignOut) {
                ImGui::Separator();
                if (ImGui::MenuItem("Sign out")) {
                    result.signOut = true;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        ImGui::EndChild();
        ImGui::PopID();
        ImGui::SameLine(0.0f, gap);
        result.page = current;
        return result;
    }

    // Footer: version and channel, the update indicator, the license summary
    // and the community link, stacked at the foot of the rail (PRD V-1..V-9,
    // L-2). In the icons-only rail there is no room for any of it, so the
    // version glyph is the whole footer there.
    const float lineHeight = style.FontSizeBase + style.ItemSpacing.y;
    const float footerRight = left + ImGui::GetContentRegionAvail().x;
    // Screen coordinates, like `left` and the `SetCursorScreenPos` calls below
    // that consume it. `GetContentRegionMax().y` is window relative, so using it
    // directly put the whole footer one window origin too high -- on a short
    // window it was drawn on top of the navigation rows, which is exactly what
    // the row-height budget below exists to prevent. Most visible at the
    // documented 720x480 minimum.
    const float footerBottom = ImGui::GetWindowPos().y + ImGui::GetContentRegionMax().y;

    // One footer row: a hit region of `width` that advances the cursor by exactly
    // `lineHeight`. ImGui::Dummy adds style.ItemSpacing.y on top of the height it
    // is given, so a row drawn with a plain Dummy creeps one spacing further down
    // than a row drawn by footerHit below — and after four or five rows the
    // pinned shortcut hint at the bottom lands on top of the community link. The
    // cursor is re-pinned after the dummy so every row has the same pitch, which
    // is what footerHeight is computed from.
    const auto footerRow = [&](float width) {
        const ImVec2 top = ImGui::GetCursorScreenPos();
        ImGui::Dummy(ImVec2(width, lineHeight));
        ImGui::SetCursorScreenPos(ImVec2(top.x, top.y + lineHeight));
    };

    const auto footerText = [&](const std::string& text, const ImVec4& colour, bool emphasise) {
        if (text.empty()) {
            return;
        }
        const float y = ImGui::GetCursorScreenPos().y;
        const float maxWidth = footerRight - (left + kNavIndent);
        ImFont* font = rowFont(emphasise);
        // G-6: a long value is ellipsised rather than clipped. The rail is a
        // fixed width and a licensee name can be arbitrarily long.
        const std::string shown = ellipsize(text, maxWidth, font);
        draw->AddText(font, ImGui::GetFontSize(), ImVec2(left + kNavIndent, y),
                      ImGui::ColorConvertFloat4ToU32(colour), shown.c_str());
        footerRow(0.0f);
        if (shown != text && ImGui::IsItemHovered()) {
            setTooltip(text);
        }
    };

    // Work out the block from the bottom so the footer stays pinned even as the
    // rows above it change length. The count is deliberately a line or two
    // generous: starting a hair high is invisible, overlapping the rows is not.
    // (footerHeight itself was computed up top, so the row height could be sized
    // against it.)

    // Hit test for a footer row: one invisible button across the rail's width.
    // Returns {clicked, hovered}.
    //
    // Two things this gets right that a naive version does not. The width is
    // clamped because it is a difference, and on a very narrow window (or the
    // icons-only rail) the right edge can sit left of the cursor; a negative-size
    // button is a degenerate rect. And the click is read *before* the tooltip is
    // shown, because setTooltip pushes its own window and IsItemClicked() after
    // it refers to the tooltip rather than to the button.
    const auto footerHit = [&](const char* id, const char* tooltip) {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(pos);
        ImGui::InvisibleButton(id, ImVec2(std::max(1.0f, footerRight - pos.x), lineHeight));
        const bool hovered = ImGui::IsItemHovered();
        const bool clicked = hovered && ImGui::IsItemClicked();
        if (hovered && tooltip != nullptr) {
            setTooltip(tooltip);
        }
        ImGui::SetCursorScreenPos(ImVec2(pos.x, pos.y + lineHeight));
        return std::pair<bool, bool>{clicked, hovered};
    };

    ImGui::SetCursorScreenPos(ImVec2(left, footerBottom - footerHeight));

    // A subtle rule above the footer block, so the brand/rows/footer read as
    // three groups rather than one undifferentiated list (PRD §6.2).
    {
        const float ruleY = footerBottom - footerHeight - kNavRowGap;
        draw->AddLine(ImVec2(left + kNavIndent, ruleY), ImVec2(footerRight - kNavIndent, ruleY),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.border)));
    }

    // Version and channel are drawn as two tokens on one line: the version in
    // full, the channel in its status colour after it. Drawing them as one
    // ellipsised string is what produced "v0.1.0 · developm..." — the channel
    // is the part that may clip, and it is preceded by a stable version, so a
    // narrow rail never hides the version (PRD §6.2).
    {
        const float verY = ImGui::GetCursorScreenPos().y;
        const std::string version = footer.version;
        const size_t sep = version.find(" · ");
        const std::string versionPart = sep == std::string::npos ? version : version.substr(0, sep);
        const std::string channelPart = sep == std::string::npos ? std::string()
                                                                 : version.substr(sep + 3);
        ImFont* font = rowFont(true);
        const float vx = left + kNavIndent;
        draw->AddText(font, ImGui::GetFontSize(), ImVec2(vx, verY),
                      ImGui::ColorConvertFloat4ToU32(rgba(p.text)), versionPart.c_str());
        if (!channelPart.empty()) {
            const float cw = ImGui::CalcTextSize(versionPart.c_str()).x + 6.0f;
            footerRow(std::max(0.0f, ImGui::GetContentRegionAvail().x));
            const float cx = vx + cw;
            if (cx + ImGui::CalcTextSize(channelPart.c_str()).x <= footerRight - kNavIndent) {
                draw->AddText(font, ImGui::GetFontSize(), ImVec2(cx, verY),
                              ImGui::ColorConvertFloat4ToU32(statusColor(footer.channelKind)),
                              channelPart.c_str());
            }
            if (ImGui::IsItemHovered()) {
                setTooltip(version);
            }
        } else {
            footerRow(0.0f);
        }
    }
    if (!footer.updateText.empty() && footer.updateClickable) {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const auto [clicked, hovered] = footerHit("##update", "Click to check for a newer release");
        result.openUpdate = result.openUpdate || clicked;
        draw->AddText(rowFont(hovered), ImGui::GetFontSize(), ImVec2(left + kNavIndent, pos.y),
                      ImGui::ColorConvertFloat4ToU32(hovered ? rgba(p.text)
                                                           : statusColor(footer.updateKind)),
                      footer.updateText.c_str());
    } else {
        footerText(footer.updateText, statusColor(footer.updateKind), false);
    }
    if (!footer.licenseText.empty()) {
        if (footer.licenseClickable) {
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const auto [clicked, hovered] = footerHit("##license", "License details");
            result.openLicense = result.openLicense || clicked;
            draw->AddText(rowFont(hovered), ImGui::GetFontSize(), ImVec2(left + kNavIndent, pos.y),
                          ImGui::ColorConvertFloat4ToU32(
                              hovered ? rgba(p.text) : statusColor(footer.licenseKind)),
                          footer.licenseText.c_str());
        } else {
            footerText(footer.licenseText, statusColor(footer.licenseKind), false);
        }
        if (footer.showSignOut) {
            const ImVec2 pos = ImGui::GetCursorScreenPos();
            const float buttonWidth = ImGui::CalcTextSize(icon::SignOut).x + 8.0f;
            const auto [clicked, hovered] = footerHit("##signout", "Sign out of this license");
            result.signOut = result.signOut || clicked;
            draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(left + kNavIndent, pos.y),
                          ImGui::ColorConvertFloat4ToU32(hovered ? rgba(p.text) : rgba(p.textMuted)),
                          icon::SignOut);
            draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                          ImVec2(left + kNavIndent + buttonWidth, pos.y),
                          ImGui::ColorConvertFloat4ToU32(hovered ? rgba(p.text) : rgba(p.textMuted)),
                          "Sign out");
        }
    }

    // Community links, then the shortcut hint. The URL full form goes in the
    // tooltip (PRD V-6): a short link is readable in a 168px rail, the full URL
    // is what a user needs if they are reading it out.
    {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const auto [clicked, hovered] =
            footerHit("##hub", zephyr::core::kHubUrl);
        result.openHub = result.openHub || clicked;
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(left + kNavIndent, pos.y),
                      ImGui::ColorConvertFloat4ToU32(hovered ? rgba(p.accentHover) : rgba(p.accent)),
                      zephyr::core::kHubLabel);
    }
    {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const auto [clicked, hovered] =
            footerHit("##community", zephyr::core::discord::kInviteUrl);
        result.openCommunity = result.openCommunity || clicked;
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(left + kNavIndent, pos.y),
                      ImGui::ColorConvertFloat4ToU32(hovered ? rgba(p.accentHover) : rgba(p.accent)),
                      "Discord");
    }
    ImGui::SetCursorScreenPos(ImVec2(left + kNavIndent, footerBottom - lineHeight));
    if (compact) {
        // The icons-only rail has no room for the footer lines, so one Account
        // row carries all of them in a popup. Without it a 720x480 window loses
        // the license summary, the update check and sign-out entirely.
        ImGui::PushID("rail_account");
        ImGui::InvisibleButton("##account",
                               ImVec2(std::max(1.0f, footerRight - left - kNavIndent * 2.0f),
                                      lineHeight));
        const bool accountHovered = ImGui::IsItemHovered();
        const bool accountClicked = ImGui::IsItemClicked();
        if (accountHovered) {
            setTooltip("Account, license and links");
        }
        const ImVec2 accountPos = ImGui::GetItemRectMin();
        const float accountBaseline =
            accountPos.y + (lineHeight - ImGui::GetFontSize()) * 0.5f;
        draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(accountPos.x + (lineHeight - ImGui::GetFontSize()) * 0.5f,
                             accountBaseline),
                      ImGui::ColorConvertFloat4ToU32(
                          rgba(accountHovered ? p.text : p.textDim)),
                      icon::User);
        if (accountClicked) {
            ImGui::OpenPopup("##account_popup");
        }
        ImGui::SetNextWindowBgAlpha(0.98f);
        if (ImGui::BeginPopup("##account_popup")) {
            ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textMuted));
            ImGui::TextUnformatted(footer.version.c_str());
            ImGui::PopStyleColor();
            if (!footer.updateText.empty() && ImGui::MenuItem(footer.updateText.c_str())) {
                result.openUpdate = true;
            }
            if (!footer.licenseText.empty() &&
                ImGui::MenuItem(footer.licenseText.c_str())) {
                result.openLicense = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Community")) {
                result.openCommunity = true;
            }
            if (ImGui::MenuItem("Hub")) {
                result.openHub = true;
            }
            if (footer.showSignOut) {
                ImGui::Separator();
                if (ImGui::MenuItem("Sign out")) {
                    result.signOut = true;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, rgba(p.textDim));
        ImGui::TextUnformatted("Ctrl+/ for commands");
        ImGui::PopStyleColor();
    }

    // A hairline between rail and page, drawn last so the rows' hover states
    // cannot leave a gap in it.
    const ImVec2 railMin = ImGui::GetWindowPos();
    const ImVec2 railSize = ImGui::GetWindowSize();
    const ImVec2 railMax(railMin.x + railSize.x, railMin.y + railSize.y);
    draw->AddLine(ImVec2(railMax.x - 1.0f, railMin.y), ImVec2(railMax.x - 1.0f, railMax.y),
                  ImGui::ColorConvertFloat4ToU32(rgba(p.border)));

    ImGui::EndChild();
    ImGui::PopID();
    ImGui::SameLine(0.0f, gap);
    result.page = current;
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

bool formCheckbox(const char* label, bool* value, const char* hint) {
    FormRow row;
    labelColumn(label, hint);
    const bool changed = ImGui::Checkbox("##value", value);
    hintTooltip(hint);
    return changed;
}

bool formInputText(const char* label, char* buffer, size_t capacity, const char* hint) {
    FormRow row;
    labelColumn(label, hint);
    const bool changed = ImGui::InputText("##value", buffer, capacity);
    hintTooltip(hint);
    return changed;
}

bool formInputInt(const char* label, int* value, int step, const char* hint) {
    FormRow row;
    labelColumn(label, hint);
    const bool changed = ImGui::InputInt("##value", value, step);
    hintTooltip(hint);
    return changed;
}

bool formSliderFloat(const char* label, float* value, float min, float max, const char* format,
                     const char* hint) {
    FormRow row;
    labelColumn(label, hint);
    ImGui::SetNextItemWidth(-1.0f);
    const bool changed = ImGui::SliderFloat("##value", value, min, max, format);
    hintTooltip(hint);
    return changed;
}

bool formCombo(const char* label, int* current, const char* const items[], int count,
               const char* hint) {
    FormRow row;
    labelColumn(label, hint);
    ImGui::SetNextItemWidth(-1.0f);
    const bool changed = ImGui::Combo("##value", current, items, count);
    hintTooltip(hint);
    return changed;
}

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
