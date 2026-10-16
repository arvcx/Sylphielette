#include "UI/UIIcons.hpp"

namespace sylphie::ui::icon {

namespace {

// Exactly the codepoints declared in UIIcons.hpp, as contiguous runs. Handing
// ImGui this list instead of the whole private use block keeps the merged atlas
// to 39 glyphs rather than 254.
const ImWchar kRanges[] = {
    0xF002, 0xF002,
    0xF007, 0xF007,
    0xF00C, 0xF00D,
    0xF011, 0xF011,
    0xF013, 0xF013,
    0xF017, 0xF017,
    0xF01E, 0xF01E,
    0xF021, 0xF021,
    0xF03A, 0xF03A,
    0xF04B, 0xF04B,
    0xF04D, 0xF04D,
    0xF059, 0xF05A,
    0xF071, 0xF071,
    0xF07B, 0xF07B,
    0xF084, 0xF084,
    0xF08B, 0xF08B,
    0xF0AC, 0xF0AE,
    0xF0C1, 0xF0C1,
    0xF0C5, 0xF0C5,
    0xF0C7, 0xF0C7,
    0xF0CA, 0xF0CA,
    0xF0D7, 0xF0D8,
    0xF0E7, 0xF0E7,
    0xF120, 0xF121,
    0xF132, 0xF132,
    0xF15B, 0xF15C,
    0xF1C0, 0xF1C0,
    0xF1F8, 0xF1F8,
    0xF201, 0xF201,
    0xF279, 0xF279,
    0xF2D0, 0xF2D2,
    0xF2DB, 0xF2DB,
    0xF362, 0xF363,
    0xF500, 0xF500,
    0xF544, 0,
};

} // namespace

const ImWchar* glyphRanges() { return kRanges; }

const char* label(const char* glyph, const char* text) {
    static thread_local char slots[8][96];
    static thread_local size_t next = 0;

    char* out = slots[next];
    next = (next + 1) % (sizeof(slots) / sizeof(slots[0]));

    size_t glyphLength = 0;
    while (glyph[glyphLength] != '\0') {
        ++glyphLength;
    }
    size_t textLength = 0;
    while (text[textLength] != '\0') {
        ++textLength;
    }
    // Glyphs are at most three UTF-8 bytes, so the buffer size above has slack
    // for the widest case; clamping keeps a bad caller from running off it.
    if (glyphLength + 1 + textLength >= sizeof(slots[0])) {
        textLength = sizeof(slots[0]) - glyphLength - 2;
    }
    for (size_t i = 0; i < glyphLength; ++i) {
        out[i] = glyph[i];
    }
    out[glyphLength] = ' ';
    for (size_t i = 0; i < textLength; ++i) {
        out[glyphLength + 1 + i] = text[i];
    }
    out[glyphLength + 1 + textLength] = '\0';
    return out;
}

ImVec2 labelSize(const char* glyph, const char* text) {
    const char* combined = label(glyph, text);
    const ImVec2 size = ImGui::CalcTextSize(combined);
    // CalcTextSize cannot see the icon through the UI font fallback chain until
    // the glyph exists in the atlas, so leave one em of room for it.
    return ImVec2(size.x + ImGui::GetStyle().FramePadding.x * 0.5f, size.y);
}

void text(const char* glyph, const char* text_) {
    ImGui::TextUnformatted(label(glyph, text_));
}

void textCentered(const char* glyph, const char* text_) {
    const ImVec2 size = labelSize(glyph, text_);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (ImGui::GetContentRegionAvail().x - size.x) * 0.5f);
    ImGui::TextUnformatted(label(glyph, text_));
}

} // namespace sylphie::ui::icon
