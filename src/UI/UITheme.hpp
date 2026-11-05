#pragma once

// Zephyr visual theme.
//
// Graphite: near-black surfaces with a grey ramp. The accent is a light neutral
// grey rather than a hue, so the whole interface stays monochrome and colour on
// screen continues to mean status rather than decoration.
//
// Two things this deliberately does not do. It is not pure black: #000000
// makes a panel read as a hole and a 1px border on it invisible, so the darkest
// surface still has somewhere to go. And the status family keeps its hues
// (cyan / amber / red) instead of being greyed out: they carry meaning, and a
// grey "failed" is not worth the tidier ramp.
//
// Colours are plain floats so a theme switch only touches this file. The hex
// comment on each is the token it came from, which is what makes a mismatch
// against the palette a one line diff rather than a guess.

#include <cstdint>
#include <string>

struct ImVec4;

namespace zephyr::ui {

struct Theme {
    // Surfaces. The steps between them are what carries hierarchy now that the
    // hue is gone: each is at least ~8% lighter than the one below it, so a
    // frame on a panel on the window is readable without a border.
    float background[4] = {0.043f, 0.043f, 0.051f, 1.0f};     // bg      #0B0B0D window
    float surface[4] = {0.067f, 0.067f, 0.078f, 1.0f};        // surface #111114 child
    float surfaceRaised[4] = {0.090f, 0.090f, 0.106f, 1.0f};  // panel   #17171B
    float surfaceOverlay[4] = {0.125f, 0.125f, 0.153f, 1.0f}; // frame   #202027
    float surfaceHover[4] = {0.153f, 0.153f, 0.184f, 1.0f};   // hover   #27272F
    float surfaceActive[4] = {0.192f, 0.192f, 0.227f, 1.0f};  // selected #31313A

    // Lines
    float border[4] = {0.169f, 0.169f, 0.200f, 1.0f};         // border #2B2B33
    float borderStrong[4] = {0.557f, 0.557f, 0.604f, 0.50f};  // focus ring

    /// Drop shadow for a raised surface (popup, card border, floating menu).
    /// Pure black rather than a step of `background`: the point of a shadow is
    /// that it reads as *absence of light*, not as another surface colour, and
    /// a near-black background (#0B0B0D) at low alpha would have just looked
    /// like a second, blurrier border in the same hue. Kept low alpha (0.35) so
    /// it stays a one-pixel depth cue -- ImGui offsets BorderShadow by a single
    /// pixel down-right -- rather than a halo competing with the real border.
    float shadow[4] = {0.0f, 0.0f, 0.0f, 0.35f};

    // Text
    float text[4] = {0.929f, 0.929f, 0.945f, 1.0f};           // text     #EDEDF1
    float textMuted[4] = {0.690f, 0.690f, 0.729f, 1.0f};      // muted    #B0B0BA
    float textDim[4] = {0.525f, 0.525f, 0.565f, 1.0f};        // disabled #868690

    // Neutral interaction accent: selection, focus and primary actions.
    float accent[4] = {0.831f, 0.831f, 0.855f, 1.0f};         // #D4D4DA
    float accentHover[4] = {0.914f, 0.914f, 0.933f, 1.0f};    // #E9E9EE
    float accentActive[4] = {0.702f, 0.702f, 0.737f, 1.0f};   // #B3B3BC
    float accentSoft[4] = {0.831f, 0.831f, 0.855f, 0.18f};

    /// The glow colour for the active sidebar indicator and focus halos.
    /// Kept separate from `accent` because its alpha is meaningful: at full
    /// strength it would be a solid bar.
    float glow[4] = {1.000f, 1.000f, 1.000f, 0.16f};          // white glow

    // Status hues never substitute for labels or icons.
    float success[4] = {0.290f, 0.827f, 0.937f, 1.0f};       // positive cyan #4AD3EF
    float warning[4] = {0.984f, 0.749f, 0.141f, 1.0f};       // warn    #FBBF24
    float error[4] = {0.957f, 0.247f, 0.369f, 1.0f};         // danger  #F43F5E
    float checkOk[4] = {0.259f, 0.820f, 0.396f, 1.0f};       // green   #42D165
    /// Text that is not a state: another player's name label on the world
    /// canvas. That is drawn over game art rather than over this theme, so it
    /// has to stay legible on any sprite, and it has to stay distinguishable
    /// from the local player's label, which uses the accent.
    float info[4] = {0.682f, 0.722f, 0.776f, 1.0f};          // #AEB8C6 cool grey
    /// Live/connected state, kept separate from the neutral interaction accent.
    float live[4] = {0.290f, 0.827f, 0.937f, 1.0f};           // positive cyan
    float liveSoft[4] = {0.290f, 0.827f, 0.937f, 0.20f};

    // Code surfaces
    float editorBg[4] = {0.051f, 0.051f, 0.063f, 1.0f};       // #0D0D10 recessed well
    float editorGutter[4] = {0.459f, 0.459f, 0.498f, 1.0f};   // #75757F
    float editorCurrentLine[4] = {0.114f, 0.114f, 0.133f, 1.0f}; // #1D1D22
    float editorSelection[4] = {0.831f, 0.831f, 0.855f, 0.20f};
    float editorCaret[4] = {0.925f, 0.925f, 0.945f, 1.0f};

    // Metrics
    //
    // These are designed, not ImGui's defaults. The stock 10/10/12 spacing
    // makes a tool feel like a form, because every row eats a third of its
    // height in padding. The numbers here fit a table-driven tool: enough
    // separation to scan, not enough to scroll past a dozen rows.
    // Metrics: an 8px rounding and an 8px grid. Held at 8 rather than 10: a
    // 10px radius on a 28px control reads as a lozenge, and the design system
    // derives badge/control/card radii from this one value.
    float rounding = 8.0f;
    float itemSpacing = 9.0f;
    float framePadding = 9.0f;
    float windowPadding = 8.0f;
    float scrollbarSize = 9.0f;
    float fontScale = 1.0f;
    float dpiScale = 1.0f;
    bool compactRows = true;
};

/// The type scale. The UI is a dense tool, but a tool still needs hierarchy:
/// a page title, a card title, body text and captions are four different jobs,
/// and drawing all of them at 13.5px (the state before 2026-10-31n) made every
/// page read as one flat wall of labels.
enum class TextStyle : uint8_t {
    Caption,
    Body,
    H2,
    H1,
    Display,
};

/// Pixel size for a style at the current font scale and DPI.
float textSize(TextStyle style);

/// Pushes the face and size for a style; pops in the destructor, so a caller
/// cannot leave a font on the stack. Bold faces are used for H1/H2 when loaded.
struct TextStyleScope {
    explicit TextStyleScope(TextStyle style);
    ~TextStyleScope();
    TextStyleScope(const TextStyleScope&) = delete;
    TextStyleScope& operator=(const TextStyleScope&) = delete;
};

/// Layout tokens, in pixels at the current DPI.
float rowHeightToken();
float toolbarRowHeight();
float headerHeight();
float statusBarHeight();
/// One spacing step (4 px grid) at the current DPI.
float space(int steps);

/// Applies the theme to ImGui. Call once after context creation and whenever the
/// appearance settings change. Safe to call repeatedly: the style is rebuilt from
/// the theme, so dpiScale never compounds.
void applyTheme(const Theme& theme);

/// The active theme (mutable so Settings can tweak it live).
Theme& activeTheme();

/// Default UI font size in pixels at 1.0 scale.
float baseFontSize();

/// Parses "#RRGGBB" into an ImGui colour.
void colorFromHex(const std::string& hex, float out[4]);

/// Named colours used across the panels.
struct Palette {
    float background[4];
    float surface[4];
    float accent[4];
    float success[4];
    float checkOk[4];
    float warning[4];
    float error[4];
    float info[4];
    float textMuted[4];
    float border[4];
    float surfaceRaised[4];
    float surfaceOverlay[4];
    float text[4];
    float surfaceHover[4];
    float surfaceActive[4];
    float editorBg[4];
    float editorGutter[4];
    float editorCurrentLine[4];
    float editorSelection[4];
    float editorCaret[4];
    float textDim[4];
    float accentHover[4];
    float accentActive[4];
    float accentSoft[4];
    float live[4];
    float liveSoft[4];
    /// Glow colour, for the active sidebar indicator and focus halos.
    float glow[4];
    /// Drop shadow for a raised surface. See Theme::shadow.
    float shadow[4];
};

Palette palette();

} // namespace zephyr::ui
