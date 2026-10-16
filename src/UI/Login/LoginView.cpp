#include "UI/Login/LoginView.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "Core/Version.hpp"
#include "UI/Login/LoginController.hpp"
#include "UI/Login/LoginTokens.hpp"
#include "UI/UIAnim.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UIIcons.hpp"

namespace sylphie::ui::login {

namespace {

ImVec4 toVec(const float* c, float alpha = 1.0f) {
    return ImVec4(c[0], c[1], c[2], c[3] * alpha);
}

ImVec4 lerpColor(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t,
                  a.w + (b.w - a.w) * t);
}

/// A small outlined button for the error banner's actions. Returns true on click.
/// Kept here rather than in UIWidgets because nothing else draws on a hand-laid
/// card like this one.
bool smallButton(const char* label, float alpha, float scale) {
    const Tokens& t = kTokens;
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, t.radiusSm * scale * 0.75f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(t.spaceSm * scale, t.spaceXs * scale));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, toVec(t.surfaceRaised, alpha));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, toVec(t.surfaceHover, alpha));
    ImGui::PushStyleColor(ImGuiCol_Text, toVec(t.text, alpha));
    const bool pressed = ImGui::Button(label);
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(2);
    const ImVec2 mn = ImGui::GetItemRectMin();
    const ImVec2 sz = ImGui::GetItemRectSize();
    ImGui::GetWindowDrawList()->AddRect(mn, ImVec2(mn.x + sz.x, mn.y + sz.y),
                                        color(t.border, alpha), t.radiusSm * scale * 0.75f, 0,
                                        1.0f * scale);
    return pressed;
}

} // namespace

void LoginView::setScale(float scale) { scale_ = scale > 0.0f ? scale : 1.0f; }

void LoginView::render(const LoginState& state, LoginController& controller) {
    const Tokens& t = kTokens;
    const float s = scale_;
    ImGuiStyle& style = ImGui::GetStyle();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    inputHovered_ = false;
    buttonHovered_ = false;
    bannerActionHovered_ = false;

    const ImVec2 regionMin = ImGui::GetCursorScreenPos();
    const ImVec2 avail = ImGui::GetContentRegionAvail();
    const float regionH = ImGui::GetWindowHeight() - ImGui::GetCursorPosY();

    const float base = ImGui::GetFontSize();
    const float brandRatio = fontMetrics().title / fontMetrics().ui;

    // Card geometry: a fraction of the window, clamped, so it never touches the
    // edges and never grows into a slab on a wide monitor.
    const float cardWidth =
        std::clamp(avail.x * t.cardWidthFraction, t.cardMinWidth * s, t.cardMaxWidth * s);
    const float pad = t.spaceXl * s;
    const float padBottom = t.cardBottomPadding * s;
    const float inner = cardWidth - pad * 2.0f;
    const float accentLine = t.accentLineHeight * s;

    // Fade in, once, the first time the gate is shown.
    // The card eases in from transparent over its first ~150ms. approach() with a
    // member term means frame one is genuinely at 0, which value() would snap
    // past.
    const float appear = anim::approach(appear_, 1.0f, t.fadeSpeed);
    appear_ = appear;

    // Content measures. Kept in one place so the card height and the vertical
    // placement agree exactly. The header is a vertical stack: mark, name,
    // subtitle.
    float titleLineH = 0.0f;
    ImGui::PushFont(titleFont(), style.FontSizeBase * brandRatio);
    titleLineH = ImGui::GetTextLineHeight();
    ImGui::PopFont();
    const char* subtitle = "Enter your license key to continue.";
    const float subtitleH = ImGui::CalcTextSize(subtitle, nullptr, false, inner).y;
    const float brandH =
        t.logoSize * s + t.spaceSm * s + titleLineH + t.spaceXs * s + subtitleH;

    const float labelH = base * t.labelScale;
    const float inputBlockH = labelH + t.spaceSm * s + t.inputHeight * s;
    const float buttonH = t.buttonHeight * s;
    const float footerH = ImGui::GetTextLineHeight();

    const float bannerTarget = state.error ? measureErrorBanner(*state.error, inner) : 0.0f;
    const float bannerH = anim::value("login.banner", bannerTarget, 14.0f);
    const bool showBanner = state.error.has_value() && bannerH > 0.5f;

    // Vertical rhythm, in the order the spec fixes: pad -> brand -> 24 -> input
    // block -> 16 -> button -> 16 -> footer -> 20. Every value is a token.
    const float gapBrand = t.spaceXl * s;
    const float gapButton = t.spaceLg * s;
    const float gapRow = t.spaceLg * s;

    // A lapsed license adds a second, smaller action under Activate. It rides the
    // same gaps, and its height is reserved only when it will actually draw, so
    // the card does not grow for users who are seeing the gate for the first time.
    const float extendH = state.expiredPrior ? buttonH * 0.72f : 0.0f;

    const float cardH = accentLine + pad + brandH + gapBrand + inputBlockH + gapButton +
                        buttonH + (extendH > 0.0f ? gapButton + extendH : 0.0f) + gapRow +
                        (showBanner ? bannerH + gapRow : 0.0f) + footerH + padBottom;
    // Centre horizontally, and vertically against the space under the title bar
    // so the gap above the card equals the gap below it.
    float cardX = regionMin.x + (avail.x - cardWidth) * 0.5f;
    const float cardY = regionMin.y + std::max(0.0f, (regionH - cardH) * 0.5f);

    // A short decaying shake the frame an error arrives. Purely presentational,
    // driven by the real delta so a stalled frame does not make it jump.
    if (state.error && !hadError_) {
        shakeTime_ = 0.0f;
    }
    hadError_ = state.error.has_value();
    float shake = 0.0f;
    if (shakeTime_ >= 0.0f) {
        shakeTime_ += anim::delta();
        if (shakeTime_ >= t.shakeSeconds) {
            shakeTime_ = -1.0f;
        } else {
            const float p = shakeTime_ / t.shakeSeconds;
            shake = std::sin(shakeTime_ * 42.0f) * t.shakeAmplitude * s * (1.0f - p);
        }
    }
    cardX += shake;

    const ImVec2 cardMin(cardX, cardY);
    const ImVec2 cardMax(cardX + cardWidth, cardY + cardH);

    // A soft accent halo behind the card, so it reads as lifted off the window
    // rather than pasted onto it. ImDrawList has no real blur, so a few stacked
    // rects at falling alpha with a growing spread stand in for one; the card
    // then draws over the middle and only the falloff edges show. The glow is
    // keyed to the same `appear` curve, so it arrives with the card.
    for (int pass = 4; pass >= 1; --pass) {
        const float spread = static_cast<float>(pass) * 6.0f * s;
        const float haloAlpha = appear * t.accent[3] * 0.10f / static_cast<float>(pass);
        if (haloAlpha <= 0.001f) {
            continue;
        }
        draw->AddRectFilled(ImVec2(cardMin.x - spread, cardMin.y - spread),
                            ImVec2(cardMax.x + spread, cardMax.y + spread),
                            color(t.accent, haloAlpha), (t.radiusLg + spread * 0.4f) * s);
    }

    draw->AddRectFilled(cardMin, cardMax, color(t.surface, appear), t.radiusLg * s);
    // The accent line is the card's own rounded top edge, clipped to its 2px
    // height. Drawing the full card rect with only the top corners rounded and
    // letting the clip trim it means the line inherits the card radius instead of
    // a short rounded rect clamping its radius and leaving square nubs at the
    // ends.
    draw->PushClipRect(cardMin, ImVec2(cardMax.x, cardMin.y + accentLine), true);
    draw->AddRectFilled(cardMin, cardMax, color(t.accent, appear), t.radiusLg * s,
                        ImDrawFlags_RoundCornersTop);
    draw->PopClipRect();
    draw->AddRect(cardMin, cardMax, color(t.border, appear), t.radiusLg * s, 0, 1.0f * s);

    Layout layout;
    layout.x = cardMin.x + pad;
    layout.y = cardMin.y + accentLine + pad;
    layout.innerWidth = inner;
    layout.alpha = appear;
    layout.scale = s;

    layout.y += drawBrand(layout) + gapBrand;
    layout.y += drawLicenseInput(state, controller, layout) + gapButton;
    layout.y += drawLoginButton(state, controller, layout);
    if (extendH > 0.0f) {
        layout.y += gapButton;
        layout.y += drawExtendButton(state, controller, layout);
    }
    layout.y += gapRow;
    if (showBanner) {
        layout.y += drawErrorBanner(state, controller, layout, bannerH) + gapRow;
    }
    layout.y += drawServerFooter(state, layout);

    // A click on the card's empty space puts the caret back in the box: typing a
    // code is the only thing to do here. It must not fire when the click landed
    // on a child, though. Wanting focus issues SetKeyboardFocusHere next frame,
    // whose nav-move request clears the child's ActiveId when it resolves, so a
    // button that fires on mouse release would lose its release and never press.
    if (!state.submitting() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
        ImGui::IsMouseHoveringRect(cardMin, cardMax, true) && !inputHovered_ &&
        !buttonHovered_ && !bannerActionHovered_) {
        wantFocus_ = true;
    }
}

namespace {

constexpr float kPi = 3.14159265358979323846f;

// The Sylphie mark: a rounded square carrying the accent gradient with an "S"
// monogram. ImDrawList has no rounded multi-colour fill, so the body is a plain
// gradient rect and each corner is cut back to the card surface. The mark only
// ever sits on the card, so masking with the card colour is exact.
void drawLogo(ImDrawList* draw, const ImVec2& a, const ImVec2& b, float radius, float alpha) {
    const Tokens& t = kTokens;
    draw->AddRectFilledMultiColor(a, b, color(t.accentHover, alpha), color(t.accent, alpha),
                                  color(t.accentActive, alpha), color(t.accent, alpha));

    const ImU32 mask = color(t.surface, alpha);
    draw->PathLineTo(a);
    draw->PathArcTo(ImVec2(a.x + radius, a.y + radius), radius, kPi, kPi * 1.5f, 8);
    draw->PathFillConvex(mask);

    draw->PathLineTo(ImVec2(b.x, a.y));
    draw->PathArcTo(ImVec2(b.x - radius, a.y + radius), radius, kPi * 1.5f, kPi * 2.0f, 8);
    draw->PathFillConvex(mask);

    draw->PathLineTo(b);
    draw->PathArcTo(ImVec2(b.x - radius, b.y - radius), radius, 0.0f, kPi * 0.5f, 8);
    draw->PathFillConvex(mask);

    draw->PathLineTo(ImVec2(a.x, b.y));
    draw->PathArcTo(ImVec2(a.x + radius, b.y - radius), radius, kPi * 0.5f, kPi, 8);
    draw->PathFillConvex(mask);

    ImGuiStyle& style = ImGui::GetStyle();
    const float factor = (t.logoSize * t.logoMonogramRatio) / style.FontSizeBase;
    ImGui::PushFont(titleFont(), style.FontSizeBase * factor);
    const char* monogram = "S";
    const ImVec2 size = ImGui::CalcTextSize(monogram);
    draw->AddText(ImVec2(a.x + (b.x - a.x - size.x) * 0.5f,
                         a.y + (b.y - a.y - ImGui::GetFontSize()) * 0.5f),
                  color(t.bg, alpha), monogram);
    ImGui::PopFont();
}

} // namespace

float LoginView::drawBrand(const Layout& L) const {
    const Tokens& t = kTokens;
    const float s = L.scale;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImGuiStyle& style = ImGui::GetStyle();
    const float brandRatio = fontMetrics().title / fontMetrics().ui;

    // 1. The mark, centred on the card.
    const float logo = t.logoSize * s;
    const float logoX = L.x + (L.innerWidth - logo) * 0.5f;
    drawLogo(draw, ImVec2(logoX, L.y), ImVec2(logoX + logo, L.y + logo), t.logoRadius * s,
             L.alpha);

    // 2. Product name. Centred on its own width so it lands dead centre of the
    //    card, independent of the mark above it.
    ImGui::PushFont(titleFont(), style.FontSizeBase * brandRatio);
    const float titleLineH = ImGui::GetTextLineHeight();
    const ImVec2 nameSize = ImGui::CalcTextSize(SYLPHIE_DISPLAY_NAME);
    const float nameY = L.y + logo + t.spaceSm * s;
    draw->AddText(ImVec2(L.x + (L.innerWidth - nameSize.x) * 0.5f, nameY),
                  color(t.text, L.alpha), SYLPHIE_DISPLAY_NAME);
    ImGui::PopFont();

    // 3. Subtitle, one centred line when it fits, wrapped and centred when it
    //    does not.
    const char* subtitle = "Enter your license key to continue.";
    const float subY = nameY + titleLineH + t.spaceXs * s;
    const ImVec2 oneLine = ImGui::CalcTextSize(subtitle);
    if (oneLine.x <= L.innerWidth) {
        draw->AddText(ImVec2(L.x + (L.innerWidth - oneLine.x) * 0.5f, subY),
                      color(t.textMuted, L.alpha), subtitle);
    } else {
        ImGui::SetCursorScreenPos(ImVec2(L.x, subY));
        ImGui::PushTextWrapPos(L.x + L.innerWidth);
        ImGui::PushStyleColor(ImGuiCol_Text, toVec(t.textMuted, L.alpha));
        ImGui::TextUnformatted(subtitle);
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
    }

    const float subtitleH = ImGui::CalcTextSize(subtitle, nullptr, false, L.innerWidth).y;
    return logo + t.spaceSm * s + titleLineH + t.spaceXs * s + subtitleH;
}

float LoginView::drawLicenseInput(const LoginState& state, LoginController& controller,
                                  const Layout& L) {
    const Tokens& t = kTokens;
    const float s = L.scale;
    const float base = ImGui::GetFontSize();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImGuiStyle& style = ImGui::GetStyle();

    ImGui::PushFont(uiFont(), style.FontSizeBase * t.labelScale);
    const float labelH = ImGui::GetFontSize();
    draw->AddText(ImVec2(L.x, L.y), color(t.textMuted, L.alpha), "License key");
    ImGui::PopFont();

    const float inputY = L.y + labelH + t.spaceSm * s;
    const float inputH = t.inputHeight * s;

    // Border colour transitions between idle, focused and error.
    const bool hasError = state.error.has_value();
    const float focusT = anim::value("lg.focus", inputFocused_ ? 1.0f : 0.0f, t.borderTransition);
    const float errT = anim::value("lg.error", hasError ? 1.0f : 0.0f, t.borderTransition);
    ImVec4 border = toVec(t.border, L.alpha);
    border = lerpColor(border, toVec(t.borderFocus, L.alpha), focusT);
    border = lerpColor(border, toVec(t.borderError, L.alpha), errT);

    ImGui::SetCursorScreenPos(ImVec2(L.x, inputY));
    ImGui::SetNextItemWidth(L.innerWidth);
    // One hairline border and no outer ring. FrameBorderSize is set here, not
    // inherited, so the field can never pick up a second ring from the theme; the
    // horizontal padding is the spec's 12px.
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, t.radiusSm * s);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f * s);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,
                        ImVec2(t.spaceMd * s, std::max(0.0f, (inputH - base) * 0.5f)));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, toVec(t.surfaceRaised, L.alpha));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, toVec(t.surfaceRaised, L.alpha));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, toVec(t.surfaceRaised, L.alpha));
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleColor(ImGuiCol_Text, toVec(t.text, L.alpha));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, toVec(t.textMuted, L.alpha));
    ImGui::PushStyleColor(ImGuiCol_InputTextCursor, toVec(t.accent, L.alpha));

    if (wantFocus_) {
        ImGui::SetKeyboardFocusHere();
        wantFocus_ = false;
    }
    char* buffer = controller.inputBuffer();
    bool submitted = false;
    bool hasNonSpace=false;{const char*b=buffer;if(b){for(size_t k=0;b[k]&&b[k]!=0;++k){unsigned char c=(unsigned char)b[k];if(c>32){hasNonSpace=true;break;}}}}
    if (buffer != nullptr) {
        submitted = ImGui::InputTextWithHint(
            "##license_code", "XXXX-XXXX-XXXX", buffer, sizeof(LoginState::licenseCode),
            ImGuiInputTextFlags_AutoSelectAll | ImGuiInputTextFlags_EnterReturnsTrue);
    }

    inputFocused_ = ImGui::IsItemActive();
    inputHovered_ = ImGui::IsItemHovered();
    ImGui::PopStyleColor(7);
    ImGui::PopStyleVar(3);
    if (inputFocused_) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
    }
    if (submitted && !controller.running() && hasNonSpace) {
        controller.submit();
    }
    return labelH + t.spaceSm * s + inputH;
}

float LoginView::drawLoginButton(const LoginState& state, LoginController& controller,
                                 const Layout& L) {
    const Tokens& t = kTokens;
    const float s = L.scale;
    const float height = t.buttonHeight * s;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImGuiStyle& style = ImGui::GetStyle();
    (void)state;

    const bool running = controller.running();
    bool hasNonSpace=false;{const char*b=controller.inputBuffer();if(b){for(size_t k=0;b[k]&&b[k]!=0;++k){unsigned char c=(unsigned char)b[k];if(c>32){hasNonSpace=true;break;}}}} const bool disabled = running || (!hasNonSpace && controller.inputEmpty());
    // Three visually distinct states, painted explicitly rather than left to
    // BeginDisabled: idle is the solid light accent with a near-black label,
    // busy keeps that fill under the spinner, and empty is a faint accent wash
    // with muted text. The label follows the fill -- near-black clears ~13:1 on
    // the light fill, where a white label would clear ~1.4:1.
    ImVec4 fill;
    ImVec4 hover;
    ImVec4 active;
    ImVec4 label;
    if (running) {
        fill = toVec(t.buttonFillActive, L.alpha);
        hover = fill;
        active = fill;
        label = toVec(t.buttonText, L.alpha);
    } else if (disabled) {
        fill = toVec(t.accent, L.alpha * 0.25f);
        hover = fill;
        active = fill;
        label = toVec(t.textMuted, L.alpha);
    } else {
        fill = toVec(t.buttonFill, L.alpha);
        hover = toVec(t.buttonFillHover, L.alpha);
        active = toVec(t.buttonFillActive, L.alpha);
        label = toVec(t.buttonText, L.alpha);
    }

    const char* text = running ? "Activating..." : "Activate";
    ImGui::SetCursorScreenPos(ImVec2(L.x, L.y));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, t.radiusSm * s);
    ImGui::PushStyleColor(ImGuiCol_Button, fill);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hover);
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, active);
    ImGui::PushStyleColor(ImGuiCol_Text, label);
    ImGui::PushFont(boldFont(), style.FontSizeBase);
    const bool pressed = ImGui::Button(text, ImVec2(L.innerWidth, height));
    buttonHovered_ = ImGui::IsItemHovered();
    {
        const ImVec2 rmin = ImGui::GetItemRectMin();
        const ImVec2 rmax = ImGui::GetItemRectMax();
        loginButtonRect_ = ImVec4(rmin.x, rmin.y, rmax.x, rmax.y);
    }
    const float labelWidth = ImGui::CalcTextSize(text).x;
    ImGui::PopFont();
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();

    if (running) {
        const ImVec2 rmin = ImGui::GetItemRectMin();
        const float cy = rmin.y + height * 0.5f;
        const float r = 6.0f * s;
        const float spinnerX =
            rmin.x + (L.innerWidth - (labelWidth + t.spaceSm * s + r * 2.0f)) * 0.5f + r;
        const float phase = anim::clock() * 6.0f;
        draw->PathArcTo(ImVec2(spinnerX, cy), r, phase, phase + 4.7f, 24);
        draw->PathStroke(color(t.buttonText, L.alpha), 0, 2.0f * s);
    }
    if (pressed && !running && hasNonSpace) {
        controller.submit();
    }
    return height;
}

float LoginView::drawExtendButton(const LoginState& state, LoginController& controller,
                                 const Layout& L) {
    const Tokens& t = kTokens;
    const float s = L.scale;
    const float height = t.buttonHeight * s * 0.72f;
    ImGuiStyle& style = ImGui::GetStyle();
    (void)state;

    const bool running = controller.running();
    bool hasNonSpace = false;
    {
        const char* b = controller.inputBuffer();
        if (b != nullptr) {
            for (size_t k = 0; b[k] != 0; ++k) {
                if (static_cast<unsigned char>(b[k]) > 32) {
                    hasNonSpace = true;
                    break;
                }
            }
        }
    }

    // An outlined secondary button: the accent as a thin border with a
    // transparent fill, so it reads as the lesser of the two actions and never
    // competes with Activate's solid fill.
    const ImVec4 border = lerpColor(toVec(t.border, L.alpha), toVec(t.accent, L.alpha), 0.5f);

    ImGui::SetCursorScreenPos(ImVec2(L.x, L.y));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, t.radiusSm * s);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f * s);
    ImGui::PushStyleColor(ImGuiCol_Button, toVec(t.surfaceRaised, L.alpha));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, toVec(t.surfaceHover, L.alpha));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, toVec(t.accent, L.alpha * 0.22f));
    ImGui::PushStyleColor(ImGuiCol_Border, border);
    ImGui::PushStyleColor(ImGuiCol_Text, toVec(t.accentHover, L.alpha));
    const bool pressed = ImGui::Button("Extend with a key", ImVec2(L.innerWidth, height));
    buttonHovered_ = buttonHovered_ || ImGui::IsItemHovered();
    if (ImGui::IsItemHovered()) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(2);

    if (pressed && !running && hasNonSpace) {
        controller.extend();
    }
    return height;
}

float LoginView::measureErrorBanner(const LoginError& error, float innerWidth) const {    const Tokens& t = kTokens;
    const float s = scale_;
    ImGuiStyle& style = ImGui::GetStyle();
    const float base = ImGui::GetFontSize();
    const float pad = t.spaceMd * s;
    const float iconW = base;
    const float textW = innerWidth - (pad * 2.0f + iconW + t.spaceSm * s);

    const float titleH = ImGui::CalcTextSize(error.title.c_str(), nullptr, false, textW).y;
    const bool row = error.network || error.hasDetail;
    const float actionH = row ? base + t.spaceXs * s * 2.0f : 0.0f;

    float detailsH = 0.0f;
    if (detailsOpen_ && error.hasDetail) {
        ImGui::PushFont(monoFont(), style.FontSizeBase * t.detailScale);
        const float detailH =
            ImGui::CalcTextSize(error.detail.c_str(), nullptr, false,
                                textW - t.spaceSm * s * 2.0f)
                .y;
        ImGui::PopFont();
        const float blockH = detailH + t.spaceSm * s * 2.0f;
        detailsH = t.spaceSm * s + blockH + t.spaceSm * s + actionH;
    }

    return pad + titleH + (row ? t.spaceSm * s + actionH : 0.0f) + detailsH + pad;
}

float LoginView::drawErrorBanner(const LoginState& state, LoginController& controller,
                                 const Layout& L, float visibleHeight) {
    if (!state.error.has_value() || visibleHeight <= 1.0f) {
        return visibleHeight;
    }
    const LoginError& error = *state.error;
    const Tokens& t = kTokens;
    const float s = L.scale;
    const float base = ImGui::GetFontSize();
    ImGuiStyle& style = ImGui::GetStyle();
    ImDrawList* draw = ImGui::GetWindowDrawList();

    const float x = L.x;
    const float y = L.y;
    const float w = L.innerWidth;
    const float h = visibleHeight;
    const float radius = t.radiusSm * s;
    const float pad = t.spaceMd * s;
    const float iconW = base;
    const float textX = x + pad + iconW + t.spaceSm * s;
    const float textW = w - (pad * 2.0f + iconW + t.spaceSm * s);

    draw->PushClipRect(ImVec2(x, y), ImVec2(x + w, y + h), true);
    draw->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), color(t.dangerFill, L.alpha), radius);
    draw->AddRectFilled(ImVec2(x, y), ImVec2(x + t.errorBarWidth * s, y + h),
                        color(t.danger, L.alpha), radius, ImDrawFlags_RoundCornersLeft);
    draw->AddRect(ImVec2(x, y), ImVec2(x + w, y + h),
                  color(t.danger, L.alpha * 0.55f), radius, 0, 1.0f * s);

    // Warning icon, aligned to the first line of the title.
    draw->AddText(ImVec2(x + pad, y + pad), color(t.danger, L.alpha), icon::Warning);

    // Title, wrapped.
    ImGui::SetCursorScreenPos(ImVec2(textX, y + pad));
    ImGui::PushTextWrapPos(textX + textW);
    ImGui::PushStyleColor(ImGuiCol_Text, toVec(t.text, L.alpha));
    ImGui::TextUnformatted(error.title.c_str());
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    float ty = y + pad + ImGui::GetItemRectSize().y + t.spaceSm * s;

    const float actionH = base + t.spaceXs * s * 2.0f;
    float bx = textX;
    if (error.network) {
        ImGui::SetCursorScreenPos(ImVec2(bx, ty));
        if (smallButton("Try again", L.alpha, s)) {
            controller.retry();
        }
        bannerActionHovered_ = bannerActionHovered_ || ImGui::IsItemHovered();
        bx += ImGui::GetItemRectSize().x + t.spaceSm * s;
    }
    if (error.hasDetail) {
        ImGui::SetCursorScreenPos(ImVec2(bx, ty));
        if (smallButton(detailsOpen_ ? "Hide details" : "Details", L.alpha, s)) {
            detailsOpen_ = !detailsOpen_;
        }
        bannerActionHovered_ = bannerActionHovered_ || ImGui::IsItemHovered();
    }
    if (error.network || error.hasDetail) {
        ty += actionH + t.spaceSm * s;
    }

    if (detailsOpen_ && error.hasDetail) {
        ImGui::PushFont(monoFont(), style.FontSizeBase * t.detailScale);
        const float innerText = textW - t.spaceSm * s * 2.0f;
        const float detailH =
            ImGui::CalcTextSize(error.detail.c_str(), nullptr, false, innerText).y;
        const float blockH = detailH + t.spaceSm * s * 2.0f;
        draw->AddRectFilled(ImVec2(textX, ty), ImVec2(textX + textW, ty + blockH),
                            color(t.bg, L.alpha * 0.65f), radius * 0.75f);
        draw->PushClipRect(ImVec2(textX, ty), ImVec2(textX + textW, ty + blockH), true);
        ImGui::SetCursorScreenPos(ImVec2(textX + t.spaceSm * s, ty + t.spaceSm * s));
        ImGui::PushTextWrapPos(textX + textW - t.spaceSm * s);
        ImGui::PushStyleColor(ImGuiCol_Text, toVec(t.textMuted, L.alpha));
        ImGui::TextUnformatted(error.detail.c_str());
        ImGui::PopStyleColor();
        ImGui::PopTextWrapPos();
        draw->PopClipRect();
        ImGui::PopFont();
        ty += blockH + t.spaceSm * s;

        ImGui::SetCursorScreenPos(ImVec2(textX, ty));
        if (smallButton(icon::label(icon::Copy, "Copy"), L.alpha, s)) {
            ImGui::SetClipboardText(error.detail.c_str());
        }
        bannerActionHovered_ = bannerActionHovered_ || ImGui::IsItemHovered();
    }

    draw->PopClipRect();
    return visibleHeight;
}

float LoginView::drawServerFooter(const LoginState& state, const Layout& L) const {
    const Tokens& t = kTokens;
    const float s = L.scale;
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float lineH = ImGui::GetTextLineHeight();
    const float dotR = t.footerDotRadius * s;

    const float* dotColor = t.unknown;
    const char* status = "";
    switch (state.server) {
    case ServerStatus::Online:
        dotColor = t.online;
        status = "Connected";
        break;
    case ServerStatus::Offline:
        dotColor = t.offline;
        status = "Unreachable";
        break;
    case ServerStatus::Checking:
        dotColor = t.unknown;
        status = "Checking...";
        break;
    case ServerStatus::Unknown:
        break;
    }

    // The footer reports reachability only. The activation host is never shown:
    // it is the same endpoint every copy of the app talks to, and printing it on
    // the gate hands it to anyone who opens the program.
    const ImVec2 textSize = ImGui::CalcTextSize(status);
    const float totalW = dotR * 2.0f + t.spaceSm * s + textSize.x;
    const float startX = L.x + (L.innerWidth - totalW) * 0.5f;
    const float cy = L.y + lineH * 0.5f;
    draw->AddCircleFilled(ImVec2(startX + dotR, cy), dotR, color(dotColor, L.alpha));
    draw->AddText(ImVec2(startX + dotR * 2.0f + t.spaceSm * s, L.y),
                  color(t.textMuted, L.alpha), status);
    return lineH;
}

} // namespace sylphie::ui::login

