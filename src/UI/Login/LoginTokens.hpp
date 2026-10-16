#pragma once

// Design tokens for the login screen.
//
// The gate used to be a pile of literals: 400 here, 24 there, 3px for the accent
// bar and 14 for the radius, each one a separate guess. The result was a card
// whose pieces did not line up. Every number the login view draws with now comes
// from this struct, so the spacing is one scale (4/8/12/16/24), the radii are one
// pair (8/12) and the two control heights are named once. Changing the look is a
// diff in this file, not a hunt through the render code.
//
// Colours mirror the app's graphite palette (src/UI/UITheme.hpp) so the gate
// reads as one product with the app behind it: near-black surfaces, a grey ramp
// and a neutral accent, with cyan/amber/red kept for status only. They are
// duplicated rather than read from the theme because the gate is drawn before
// any config is applied and its accent is not the configurable one -- the
// primary button needs a fill and a label that hold contrast together, which is
// a different pairing from the theme's interactive accent. They are plain float4
// so the view converts them with one helper and no magic channels appear in the
// draw calls. If you change a surface here, change it in UITheme.hpp too.

#include <imgui.h>

namespace sylphie::ui::login {

struct Tokens {
    // Spacing scale.
    float spaceXs = 4.0f;
    float spaceSm = 8.0f;
    float spaceMd = 12.0f;
    float spaceLg = 16.0f;
    float spaceXl = 24.0f;

    // Radii.
    float radiusSm = 8.0f;
    float radiusLg = 12.0f;

    // Control and card sizes.
    float inputHeight = 40.0f;
    float buttonHeight = 44.0f;
    float accentLineHeight = 2.0f;
    float errorBarWidth = 3.0f;
    float cardMinWidth = 320.0f;
    float cardMaxWidth = 440.0f;
    float cardWidthFraction = 0.85f;
    /// Space under the footer. A touch tighter than the top padding (24) so the
    /// card closes visually instead of trailing off.
    float cardBottomPadding = 20.0f;
    float footerDotRadius = 4.0f;

    // Brand mark: a 40px rounded square with a gradient and the "S" monogram.
    float logoSize = 40.0f;
    float logoRadius = 10.0f;
    float logoMonogramRatio = 0.62f;

    // Type sizes, as multipliers of the UI font size.
    float brandScale = 1.63f;
    float labelScale = 0.82f;
    float hintScale = 0.82f;
    float detailScale = 0.9f;

    // Motion. borderTransition is an approach() rate: ~120ms to settle, which is
    // the focus/error colour crossfade the spec asks for.
    float fadeSpeed = 15.0f;
    float borderTransition = 8.3f;
    float shakeSeconds = 0.42f;
    float shakeAmplitude = 6.0f;

    // Surfaces.
    float bg[4] = {0.043f, 0.043f, 0.051f, 1.0f};             // #0B0B0D
    float surface[4] = {0.067f, 0.067f, 0.078f, 1.0f};        // #111114
    float surfaceRaised[4] = {0.090f, 0.090f, 0.106f, 1.0f};  // #17171B
    float surfaceHover[4] = {0.153f, 0.153f, 0.184f, 1.0f};   // #27272F, raised + a step

    // Lines.
    float border[4] = {0.169f, 0.169f, 0.200f, 1.0f};         // #2B2B33
    float borderFocus[4] = {0.831f, 0.831f, 0.855f, 1.0f};    // accent, focus
    float borderError[4] = {0.957f, 0.247f, 0.369f, 1.0f};    // danger

    // Text.
    float text[4] = {0.929f, 0.929f, 0.945f, 1.0f};           // #EDEDF1
    float textMuted[4] = {0.608f, 0.608f, 0.651f, 1.0f};      // #9B9BA6

    // Accent (neutral grey) and its states. The login screen is the first thing a
    // user sees, so it wears the same accent as the app behind the gate rather
    // than the violet it used to; selection and focus are expressed by lightness
    // here the same way they are everywhere else.
    float accent[4] = {0.831f, 0.831f, 0.855f, 1.0f};         // #D4D4DA
    float accentHover[4] = {0.914f, 0.914f, 0.933f, 1.0f};    // #E9E9EE
    float accentActive[4] = {0.702f, 0.702f, 0.737f, 1.0f};   // #B3B3BC

    // Primary button. The fill is the light accent and the label is near-black:
    // the dark-fill/white-label pairing the violet used only works while the fill
    // is deep, and a grey deep enough for white text reads as a disabled control.
    // Fill #D4D4DA with #131317 clears ~13:1, hover lightens, active darkens.
    float buttonFill[4] = {0.831f, 0.831f, 0.855f, 1.0f};      // #D4D4DA
    float buttonFillHover[4] = {0.914f, 0.914f, 0.933f, 1.0f}; // #E9E9EE
    float buttonFillActive[4] = {0.702f, 0.702f, 0.737f, 1.0f};// #B3B3BC
    float buttonText[4] = {0.075f, 0.075f, 0.090f, 1.0f};      // near black #131317

    // Status.
    float danger[4] = {0.957f, 0.247f, 0.369f, 1.0f};         // #F43F5E
    float warning[4] = {0.984f, 0.749f, 0.141f, 1.0f};        // #FBBF24
    float online[4] = {0.290f, 0.827f, 0.937f, 1.0f};         // positive cyan
    float offline[4] = {0.957f, 0.247f, 0.369f, 1.0f};
    float unknown[4] = {0.608f, 0.608f, 0.651f, 1.0f};        // textMuted

    /// Danger banner fill, at the low alpha the spec asks for.
    float dangerFill[4] = {0.957f, 0.247f, 0.369f, 0.12f};
};

/// The single token set. Immutable, so it is not global state: nothing writes to
/// it, it is just data with a name.
inline constexpr Tokens kTokens{};

/// Token colour to an ImGui packed colour, with an optional alpha multiplier for
/// the card fade.
inline ImU32 color(const float* c, float alpha = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c[0], c[1], c[2], c[3] * alpha));
}

} // namespace sylphie::ui::login
