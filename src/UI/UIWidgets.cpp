#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstdio>
#include <cstring>

#include <imgui.h>

#if defined(_WIN32)
// windows.h defines min/max macros that collide with std::min/max and with the
// ImGui headers, and it must come after them; NOMINMAX and WIN32_LEAN_AND_MEAN
// keep it to what the folder picker needs. shobjidl_core.h carries
// IFileOpenDialog.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shobjidl.h>
#endif

#include "UI/UIAnim.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UIIcons.hpp"

namespace sylphie::ui {

namespace {

/// Returns by value: handing out a pointer into a local palette would leave the
/// caller with a dangling reference.
std::array<float, 4> colorFor(StatusKind kind) {
    const Palette p = palette();
    const float* color = p.text;
    switch (kind) {
    case StatusKind::Running:
    case StatusKind::Success:
        color = p.success;
        break;
    case StatusKind::Warning:
        color = p.warning;
        break;
    case StatusKind::Error:
        color = p.error;
        break;
    case StatusKind::Idle:
        color = p.textMuted;
        break;
    case StatusKind::Neutral:
        break;
    }
    return std::array<float, 4>{color[0], color[1], color[2], color[3]};
}

} // namespace

std::string formatBytes(uint64_t bytes) {
    static const char* kUnits[] = {"B", "KB", "MB", "GB", "TB"};
    double value = static_cast<double>(bytes);
    int unit = 0;
    while (value >= 1024.0 && unit < 4) {
        value /= 1024.0;
        ++unit;
    }
    char buffer[48];
    if (unit == 0) {
        std::snprintf(buffer, sizeof(buffer), "%llu B", static_cast<unsigned long long>(bytes));
    } else {
        std::snprintf(buffer, sizeof(buffer), "%.1f %s", value, kUnits[unit]);
    }
    return buffer;
}

std::string formatDuration(uint64_t milliseconds) {
    if (milliseconds < 1000) {
        return std::to_string(milliseconds) + " ms";
    }
    if (milliseconds < 60000) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.1f s", static_cast<double>(milliseconds) / 1000.0);
        return buffer;
    }
    const uint64_t totalSeconds = milliseconds / 1000;
    const uint64_t hours = totalSeconds / 3600;
    const uint64_t minutes = (totalSeconds % 3600) / 60;
    const uint64_t seconds = totalSeconds % 60;
    char buffer[48];
    std::snprintf(buffer, sizeof(buffer), "%lluh %llum %llus", static_cast<unsigned long long>(hours),
                  static_cast<unsigned long long>(minutes), static_cast<unsigned long long>(seconds));
    return buffer;
}

std::string formatCount(uint64_t value) {
    if (value < 1000) {
        return std::to_string(value);
    }
    if (value < 1000000) {
        char buffer[32];
        std::snprintf(buffer, sizeof(buffer), "%.1fk", static_cast<double>(value) / 1000.0);
        return buffer;
    }
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.2fM", static_cast<double>(value) / 1000000.0);
    return buffer;
}

void statusDotSmall(StatusKind kind, const std::string& tooltip) {
    // A live dot breathes. It is the one thing on a page that says "this is
    // happening right now" without a word, and a static dot reads as a label
    // instead of a state. Only the running state pulses: idle and error do not
    // need to be animated to be noticed, and an error dot that throbs would be
    // actively annoying.
    if (kind == StatusKind::Running) {
        const float pulse = anim::pulse("status.running", 1.9f, 0.45f, 1.0f);
        const std::array<float, 4> colour = colorFor(kind);
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float centreY = pos.y + ImGui::GetTextLineHeight() * 0.5f;
        const float radius = 2.5f * pulse;
        draw->AddCircleFilled(ImVec2(pos.x + radius, centreY), radius,
                              ImGui::ColorConvertFloat4ToU32(
                                  ImVec4(colour[0], colour[1], colour[2], 0.35f + 0.5f * pulse)),
                              12);
        ImGui::Dummy(ImVec2(radius * 2.0f, ImGui::GetTextLineHeight()));
    } else {
        ImGui::TextColored(ImVec4(colorFor(kind)[0], colorFor(kind)[1], colorFor(kind)[2], 1.0f),
                           "\xe2\x97\x8f");
    }
    if (!tooltip.empty()) {
        setTooltip(tooltip);
    }
}

bool statusDot(StatusKind kind, const std::string& label, bool interactive) {
    ImGui::PushID(label.c_str());
    const bool clicked = interactive && ImGui::SmallButton("##dot");
    ImGui::SameLine(0.0f, 4.0f);
    statusDotSmall(kind, label);
    ImGui::PopID();
    return clicked;
}

void statCard(const std::string& label, const std::string& value, const std::string& hint,
              StatusKind kind) {
    const Palette p = palette();
    const ImVec4 background(p.surfaceRaised[0], p.surfaceRaised[1], p.surfaceRaised[2], 1.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, background);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, activeTheme().rounding);
    // Every card needs its own id: a shared id would make ImGui hand the same
    // child window to two cards in one frame and corrupt the window stack.
    ImGui::PushID(label.c_str());
    ImGui::BeginChild("##card", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);

    // A left accent rail in the card's status colour. It gives the value a
    // family at a glance (all the healthy cards share one stripe) and makes a
    // row of tiles read as a dashboard rather than a grid of plain boxes.
    {
        const ImVec2 winMin = ImGui::GetWindowPos();
        const ImVec2 winSize = ImGui::GetWindowSize();
        const std::array<float, 4> bar = colorFor(kind);
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(winMin.x + 2.0f, winMin.y + activeTheme().rounding * 0.5f),
            ImVec2(winMin.x + 2.0f + 3.0f, winMin.y + winSize.y - activeTheme().rounding * 0.5f),
            ImGui::ColorConvertFloat4ToU32(ImVec4(bar[0], bar[1], bar[2], 0.9f)), 1.5f);
        ImGui::Dummy(ImVec2(6.0f, 0.0f));
        ImGui::SameLine(0.0f, 0.0f);
    }

    coloredText(label, StatusKind::Neutral);
    // The value is drawn a size up from the label so the number is what the eye
    // lands on first. The zoom is a per-call PushFont size, so it does not touch
    // any other text in the frame.
    ImFont* bold = boldFont();
    ImFont* valueFont = bold != nullptr ? bold : ImGui::GetFont();
    const float valueSize = ImGui::GetFontSize() * 1.15f;
    ImGui::PushStyleColor(ImGuiCol_Text, statusColor(kind));
    ImGui::PushFont(valueFont, valueSize);
    ImGui::TextUnformatted(value.c_str());
    ImGui::PopFont();
    ImGui::PopStyleColor();
    if (!hint.empty()) {
        mutedText(hint);
    }
    if (!ImGui::IsItemHovered()) {
        ImGui::Dummy(ImVec2(0.0f, 0.0f));
    }

    // A hairline of accent along the foot of the card, growing from the middle
    // on hover. It is the only part of a card that moves, which is what makes a
    // row of six of them feel like six things rather than a table of numbers.
    const ImVec2 cardMin = ImGui::GetWindowPos();
    const ImVec2 cardSize = ImGui::GetWindowSize();
    const ImVec2 cardMax(cardMin.x + cardSize.x, cardMin.y + cardSize.y);
    const float grow = anim::value("card." + label, ImGui::IsWindowHovered() ? 1.0f : 0.0f, 14.0f);
    if (grow > 0.01f) {
        const float eased = anim::ease(grow);
        const float halfWidth = (cardMax.x - cardMin.x) * 0.5f * eased;
        const float centre = (cardMin.x + cardMax.x) * 0.5f;
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(centre - halfWidth, cardMax.y - 1.5f), ImVec2(centre + halfWidth, cardMax.y),
            ImGui::ColorConvertFloat4ToU32(ImVec4(p.accent[0], p.accent[1], p.accent[2], eased)),
            1.0f);
    }

    ImGui::EndChild();
    ImGui::PopID();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void sectionHeader(const std::string& title, const std::string& hint) {
    const Palette p = palette();
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(p.text[0], p.text[1], p.text[2], 1.0f));
    ImGui::TextUnformatted(title.c_str());
    ImGui::PopStyleColor();
    if (!hint.empty()) {
        ImGui::SameLine();
        mutedText(hint);
    }
    ImGui::Separator();
}

void keyValue(const std::string& key, const std::string& value, StatusKind kind) {
    ImGui::TextUnformatted(key.c_str());
    ImGui::SameLine(140.0f);
    coloredText(value, kind);
}

void propertyRow(const std::string& key, const std::string& value) {
    const float width = ImGui::GetContentRegionAvail().x;
    const Palette p = palette();
    ImGui::TextUnformatted(key.c_str());
    const float textWidth = ImGui::CalcTextSize(value.c_str()).x;
    if (textWidth < width - 160.0f) {
        ImGui::SameLine(width - textWidth);
        ImGui::TextColored(ImVec4(p.text[0], p.text[1], p.text[2], 1.0f), "%s", value.c_str());
    } else {
        ImGui::SameLine(140.0f);
        ImGui::TextColored(ImVec4(p.text[0], p.text[1], p.text[2], 1.0f), "%s", value.c_str());
    }
}

void badge(const std::string& text, StatusKind kind) {
    const std::array<float, 4> color = colorFor(kind);
    const Palette p = palette();
    static_cast<void>(p);
    // A badge is a compact pill: rounded, but not with the full control radius,
    // which on a two-pixel-tall chip reads as a lozenge. It derives from the one
    // theme value rather than a second hardcoded number, so a theme change still
    // moves every badge with it (PRD §6.1: rounding lives in one place).
    const float badgeRounding = std::max(2.0f, activeTheme().rounding * 0.5f);
    // Height follows the font so a scaled or DPI-changed font cannot clip the
    // glyphs out of the pill (PRD §6.2).
    const float padY = std::max(2.0f, ImGui::GetFontSize() * 0.18f);
    const float padX = std::max(6.0f, ImGui::GetFontSize() * 0.45f);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(color[0], color[1], color[2], 0.18f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color[0], color[1], color[2], 0.28f));
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(color[0], color[1], color[2], 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, padY));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, badgeRounding);
    ImGui::PushID(text.c_str());
    ImGui::Button(text.c_str(), ImVec2(0.0f, 0.0f));
    ImGui::PopID();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(3);
}

bool searchInput(const std::string& id, std::string& query, const std::string& placeholder) {
    ImGui::PushID(id.c_str());
    const std::string before = query;

    // As wide as the row allows, up to the 240 it has always been. A fixed 240
    // overflows a narrow toolbar and the box is then clipped by the window edge,
    // which reads as a broken control rather than as a small window.
    const float clearWidth = 60.0f + ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetNextItemWidth(
        std::clamp(ImGui::GetContentRegionAvail().x - clearWidth, 80.0f, 240.0f));
    char buffer[256];
    const size_t length = std::min(query.size(), sizeof(buffer) - 1);
    std::memcpy(buffer, query.c_str(), length);
    buffer[length] = '\0';

    // Live: the query updates on every keystroke, not only on Enter. Enter still
    // works (the field is not a form), but a search box that needs a key press to
    // filter is the thing users keep reporting as "it doesn't search as I type".
    // The hint is drawn inside the field, not only offered as a tooltip: a search
    // box with no visible hint is an empty box, and the hint is the only thing
    // that says what it searches. This is what every textField here does; the
    // search box was the one control that kept its hint to itself.
    ImGui::InputTextWithHint("##search", placeholder.c_str(), buffer, sizeof(buffer));
    query = buffer;
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(0)) {
        ImGui::SetKeyboardFocusHere(-1);
    }
    // The hint has to hang off the field itself. Attaching it after the Clear
    // button is what used to leave a stray "Search messages" tooltip floating
    // over the wrong widget.
    if (!placeholder.empty()) {
        setTooltip(query.empty() ? placeholder : query);
    }
    ImGui::SameLine();
    if (ImGui::Button("Clear", ImVec2(60.0f, 0.0f))) {
        query.clear();
    }
    ImGui::PopID();
    return before != query;
}

namespace {

/// Buffer size for a text field. 256 covers every field in the app: a Grow ID,
/// a proxy host, a URL, a script name.
constexpr size_t kFieldBuffer = 256;

} // namespace

template <size_t N>
static char* seedBuffer(const std::string& value, char (&buffer)[N]) {
    // Copies the string into a real buffer ImGui can own.
    //
    // Two things are deliberately not done. The buffer is not the string's own
    // memory, so ImGui can neither write past the string's size nor reallocate
    // it underneath itself. And the string is never resized by having bytes
    // written into it, which is precisely what went wrong before: writing into
    // a std::string's buffer without changing its size produces a string that
    // still reads as empty, so a form could show typed text and still refuse to
    // accept it.
    const size_t length = std::min(value.size(), N - 1);
    std::memcpy(buffer, value.data(), length);
    buffer[length] = '\0';
    return buffer;
}

bool textField(const std::string& id, std::string& value, const std::string& placeholder,
               ImGuiInputTextFlags flags, float width) {
    ImGui::PushID(id.c_str());
    if (width >= 0.0f) {
        ImGui::SetNextItemWidth(width);
    }
    char buffer[kFieldBuffer];
    seedBuffer(value, buffer);
    // The hint overload only exists without flags, and there is exactly one hint
    // in this app that needs flags (the password), so the two paths are spelled
    // out rather than unified behind a sentinel that would have to be documented.
    const bool edited =
        placeholder.empty()
            ? ImGui::InputText("##field", buffer, sizeof(buffer), flags)
            : ImGui::InputTextWithHint("##field", placeholder.c_str(), buffer, sizeof(buffer), flags);
    if (edited) {
        // Assigning is what makes the value visible to everything downstream. Not
        // writing into value's own buffer.
        value.assign(buffer);
    }
    ImGui::PopID();
    return edited;
}

bool passwordField(const std::string& id, std::string& value, const std::string& placeholder,
                   float width) {
    return textField(id, value, placeholder, ImGuiInputTextFlags_Password, width);
}

bool textArea(const std::string& id, std::string& value, const ImVec2& size,
              ImGuiInputTextFlags flags) {
    ImGui::PushID(id.c_str());
    // Four times a line: enough for a licence envelope, a URL and a script's
    // first lines without the field growing to fill the window.
    char buffer[kFieldBuffer * 4];
    seedBuffer(value, buffer);
    const bool edited = ImGui::InputTextMultiline("##area", buffer, sizeof(buffer), size, flags);
    if (edited) {
        value.assign(buffer);
    }
    ImGui::PopID();
    return edited;
}

bool combo(const std::string& id, std::string& selected, const std::vector<std::string>& options) {
    ImGui::PushID(id.c_str());
    bool changed = false;
    const bool ComboVisible = ImGui::BeginCombo("##combo", selected.c_str());
    if (ComboVisible) {
        for (const std::string& option : options) {
            const bool isSelected = option == selected;
            if (ImGui::Selectable(option.c_str(), isSelected)) {
                selected = option;
                changed = true;
            }
            if (isSelected) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

std::string ellipsize(std::string_view text, float maxWidth, ImFont* font) {
    std::string out(text);
    if (out.empty() || maxWidth <= 0.0f) {
        return out;
    }
    ImFont* face = font != nullptr ? font : ImGui::GetFont();
    const float size = ImGui::GetFontSize();
    // CalcTextSize's fourth argument is a font *size*, not a font, so measuring
    // in another face goes through the font itself. This is what lets the nav
    // rail ellipsise in the bold face it actually draws with.
    const auto measure = [face, size](const std::string& value) {
        return face->CalcTextSizeA(size, FLT_MAX, 0.0f, value.c_str());
    };
    // Measuring the ellipsis itself is enough to know there is no room for
    // anything. If it does not fit, an empty cell is better than a row of dots.
    const std::string dots = "...";
    if (measure(dots).x > maxWidth) {
        return {};
    }
    if (measure(out).x <= maxWidth) {
        return out;
    }
    // Cut from the end. Binary search would be tidier, but strings here are short
    // (a world name, a file name) and this runs once per visible cell, not once
    // per row in the model.
    while (out.size() > 1 && measure(out + dots).x > maxWidth) {
        out.pop_back();
    }
    out += dots;
    return out;
}

void textEllipsized(std::string_view text, float maxWidth, StatusKind kind) {
    const std::string shown = ellipsize(text, maxWidth);
    if (shown.empty() && !text.empty()) {
        // No room for even an ellipsis. Draw nothing rather than a row of dots,
        // and keep the tooltip so the value is still reachable.
        ImGui::Dummy(ImVec2(0.0f, ImGui::GetTextLineHeight()));
        if (ImGui::IsItemHovered()) {
            setTooltip(std::string(text));
        }
        return;
    }
    coloredText(shown, kind);
    // The tooltip is the other half of G-6: the ellipsis says "there is more",
    // and this is the "more".
    if (shown != text && ImGui::IsItemHovered()) {
        setTooltip(std::string(text));
    }
}

void textEllipsizedCurrent(std::string_view text, StatusKind kind) {
    textEllipsized(text, ImGui::GetContentRegionAvail().x, kind);
}

void coloredText(const std::string& text, StatusKind kind) {
    const ImVec4 color = statusColor(kind);
    ImGui::TextColored(color, "%s", text.c_str());
    if (ImGui::IsItemHovered()) {
        setTooltip(text);
    }
}

ImVec4 statusColor(StatusKind kind) {
    const std::array<float, 4> color = colorFor(kind);
    return ImVec4(color[0], color[1], color[2], 1.0f);
}

void mutedText(const std::string& text) {
    const Palette p = palette();
    ImGui::TextColored(ImVec4(p.textMuted[0], p.textMuted[1], p.textMuted[2], 1.0f), "%s", text.c_str());
}

void codeBlock(const std::string& text) {
    const Palette p = palette();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(p.editorBg[0], p.editorBg[1], p.editorBg[2], 1.0f));
    // Half the control radius: this is an inline block nested inside a panel,
    // and the full radius on a small inner box reads as a button. Derived from
    // the one theme value, not a second constant.
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, activeTheme().rounding * 0.5f);
    ImGui::BeginChild("##code", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    sylphie::ui::pushMono();
    ImGui::TextUnformatted(text.c_str());
    sylphie::ui::popFont();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void monoText(const std::string& text) {
    sylphie::ui::pushMono();
    ImGui::TextUnformatted(text.c_str());
    sylphie::ui::popFont();
}

void monoColoredText(const std::string& text, StatusKind kind) {
    const std::array<float, 4> color = colorFor(kind);
    sylphie::ui::pushMono();
    ImGui::TextColored(ImVec4(color[0], color[1], color[2], 1.0f), "%s", text.c_str());
    sylphie::ui::popFont();
}

bool beginCard(const std::string& id, const std::string& title, ImVec2 size) {
    ImGui::PushID(id.c_str());
    if (!title.empty()) {
        sectionHeader(title);
    }
    // endCard() has to be called whatever this returns, so the child window is
    // always opened here and the caller only uses the result to skip content.
    return ImGui::BeginChild("##card", size, ImGuiChildFlags_Borders);
}

void endCard() {
    ImGui::EndChild();
    ImGui::PopID();
}

void setTooltip(const std::string& text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32.0f);
        ImGui::TextUnformatted(text.c_str());
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}

void emptyState(const std::string& title, const std::string& hint, const char* glyph) {
    // An empty state appearing is the one moment a page has nothing to say, so
    // it is the one moment worth moving: it lifts and fades in over a fifth of
    // a second. Keyed on the title, so switching from one reason to another
    // restarts it — the two states are genuinely different events.
    static std::string shownTitle;
    static float progress = 1.0f;
    if (shownTitle != title) {
        shownTitle = title;
        progress = 0.0f;
    }
    progress = anim::approach(progress, 1.0f, 10.0f);
    const float eased = anim::ease(progress);
    ImGui::PushStyleVar(ImGuiStyleVar_Alpha, 0.2f + 0.8f * eased);

    const ImVec2 available = ImGui::GetContentRegionAvail();
    // The block is sized as a fraction of the space available, but never more
    // than a fixed height, so it stays centred in a short panel and does not
    // drift to the bottom of a tall one.
    const float block = std::clamp(available.y * 0.3f, 0.0f, 120.0f);
    ImGui::Dummy(ImVec2(0.0f, block * 0.5f + 6.0f * (1.0f - eased)));

    const Palette p = palette();
    const float width = ImGui::GetContentRegionAvail().x;
    // A faint disc behind the glyph, so the icon reads as a deliberate mark
    // rather than a stray character floating above the text.
    if (glyph == nullptr) {
        glyph = icon::Info;
    }
    {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const float size = ImGui::GetFontSize() * 2.0f;
        const float centreX = pos.x + (width - size) * 0.5f;
        const ImVec2 centre(centreX + size * 0.5f, pos.y + size * 0.5f);
        ImGui::GetWindowDrawList()->AddCircleFilled(
            centre, size * 0.5f, ImGui::ColorConvertFloat4ToU32(ImVec4(p.textDim[0], p.textDim[1],
                                                                     p.textDim[2], 0.12f)),
            24);
        const ImVec2 textSize = ImGui::CalcTextSize(glyph);
        ImGui::GetWindowDrawList()->AddText(
            ImVec2(centreX + (size - textSize.x) * 0.5f, pos.y + (size - textSize.y) * 0.5f),
            ImGui::ColorConvertFloat4ToU32(ImVec4(p.textMuted[0], p.textMuted[1], p.textMuted[2],
                                                  1.0f)),
            glyph);
        // Advance past the disc. Without this the title lands inside it, because
        // the disc is drawn at the cursor's y but only advances the layout by the
        // item spacing -- a glyph sitting on top of the words it is meant to
        // introduce.
        ImGui::Dummy(ImVec2(0.0f, size + ImGui::GetStyle().ItemSpacing.y));
    }

    ImGui::SetCursorPosX((width - ImGui::CalcTextSize(title.c_str()).x) * 0.5f);
    coloredText(title, StatusKind::Idle);
    if (!hint.empty()) {
        // A hint can be long and the panel narrow, so it is wrapped and centred
        // rather than run off the edge.
        const float wrapWidth = std::max(120.0f, width - 24.0f);
        // "Centred" in the sentence above was only true of the title; the hint
        // reset to the window's left edge, so it sat under the disc's left half
        // while the words it explains were centred. A hint that fits on one line
        // is centred to match; one that has to wrap keeps the full width so its
        // lines stay flush with each other.
        const float hintWidth = ImGui::CalcTextSize(hint.c_str()).x;
        if (hintWidth <= wrapWidth) {
            ImGui::SetCursorPosX((width - hintWidth) * 0.5f);
        }
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrapWidth);
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(p.textMuted[0], p.textMuted[1], p.textMuted[2],
                                                     1.0f));
        ImGui::TextUnformatted(hint.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }
    ImGui::PopStyleVar();
}

std::string pickFolder() {
#if defined(_WIN32)
    // The modern common-item dialog (Vista+) is the folder picker; the old
    // SHBrowseForFolder has a different, tree-style UI and no way to set the
    // starting directory cleanly. COM is initialised with COINIT_APARTMENTTHREADED
    // because this runs on the UI thread, which ImGui owns. A failure to
    // initialise COM means no picker, not a crash: the caller falls back to the
    // text field.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool ownCom = SUCCEEDED(com);
    // RPC_E_CHANGED_MODE means another component already initialised COM in a
    // different apartment; the dialog can still be created, so that is not fatal.
    const bool comUsable = ownCom || com == RPC_E_CHANGED_MODE;
    if (!comUsable) {
        return {};
    }

    std::string result;
    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                   IID_PPV_ARGS(&dialog)))
        && dialog != nullptr) {
        DWORD options = 0;
        if (SUCCEEDED(dialog->GetOptions(&options))) {
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }

        // The picker opens at the shell's default location. Seeding it with a
        // starting directory needs SHCreateItemFromParsingName, which the SDK
        // headers gate behind a newer NTDDI_VERSION than this project targets;
        // that is not worth raising project-wide for one convenience.

        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item)) && item != nullptr) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) && path != nullptr) {
                    // The path is UTF-16 from the shell; narrow it for the
                    // std::string the config and the rest of the panel use. The
                    // narrow conversion is lossy for non-ANSI characters, which
                    // is acceptable here because the picker's own bytes are what
                    // the Win32 file APIs consume and the loss is limited to the
                    // display copy.
                    const int need = WideCharToMultiByte(CP_UTF8, 0, path, -1, nullptr, 0, nullptr,
                                                         nullptr);
                    if (need > 1) {
                        std::string utf8(static_cast<size_t>(need - 1), '\0');
                        WideCharToMultiByte(CP_UTF8, 0, path, -1, utf8.data(), need, nullptr,
                                            nullptr);
                        result = utf8;
                    }
                    CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (ownCom) {
        CoUninitialize();
    }
    return result;
#else
    // No picker on other platforms; the caller falls back to a text field.
    return {};
#endif
}

} // namespace sylphie::ui
