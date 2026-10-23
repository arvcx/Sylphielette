#include "UI/Panels/DashboardPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <vector>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"
#include "Core/Logger.hpp"
#include "Scripting/LuaManager.hpp"

namespace sylphie::ui {

void DashboardPanel::drawTiles(PanelContext& context) {
    if (context.application == nullptr) {
        return;
    }
    const std::vector<std::pair<std::string, std::string>> stats =
        context.application->dashboardStats();
    if (stats.empty()) {
        return;
    }

    // A single inline strip of label/value chips rather than a grid of cards.
    // The cards ate a whole row of the Bots page and pushed the Add-bot form off
    // the fold; a strip is one line tall and leaves that room to the form, which
    // is what a user actually came to this tab to fill in. It wraps to a second
    // line only when the window is genuinely too narrow to hold it.
    const Palette p = palette();
    ImGui::PushID("dashboard_tiles");
    const ImGuiStyle& style = ImGui::GetStyle();
    const float lineHeight = ImGui::GetTextLineHeight() + style.FramePadding.y * 1.4f;
    const float gap = style.ItemSpacing.x;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float rightEdge = ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x;
    ImDrawList* draw = ImGui::GetWindowDrawList();

    // Chips are painted, not laid out with widgets. The previous version used a
    // Dummy per chip to reserve space, which made the strip's height depend on
    // where the chips wrapped -- and a wrap that reset only the tracked x put the
    // wrapped chip on top of the row above while the height still counted it. At
    // 720x480 that was a phantom band and a `CPU` chip that disappeared entirely.
    // Painting at absolute positions means the strip is exactly as tall as the
    // rows it actually fills, and the table below keeps the rest.
    float cursorX = origin.x;
    float cursorY = origin.y;
    for (const auto& [label, value] : stats) {
        const float labelWidth = ImGui::CalcTextSize(label.c_str()).x;
        const float valueWidth = ImGui::CalcTextSize(value.c_str()).x;
        const float chipWidth = labelWidth + valueWidth + gap * 2.0f + 6.0f;

        if (cursorX > origin.x && cursorX + chipWidth > rightEdge) {
            cursorX = origin.x;
            cursorY += lineHeight + gap * 0.5f;
        }

        draw->AddRectFilled(ImVec2(cursorX, cursorY), ImVec2(cursorX + chipWidth, cursorY + lineHeight),
                            ImGui::ColorConvertFloat4ToU32(
                                ImVec4(p.surfaceRaised[0], p.surfaceRaised[1], p.surfaceRaised[2], 1.0f)),
                            activeTheme().rounding * 0.6f);
        const float ty = cursorY + (lineHeight - ImGui::GetFontSize()) * 0.5f;
        draw->AddText(ImVec2(cursorX + gap, ty),
                      ImGui::ColorConvertFloat4ToU32(
                          ImVec4(p.textMuted[0], p.textMuted[1], p.textMuted[2], 1.0f)),
                      label.c_str());
        draw->AddText(boldFont() != nullptr ? boldFont() : ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(cursorX + gap + labelWidth + gap, ty),
                      ImGui::ColorConvertFloat4ToU32(ImVec4(p.text[0], p.text[1], p.text[2], 1.0f)),
                      value.c_str());
        cursorX += chipWidth + gap;
    }

    // One item for the whole strip, sized to the rows it drew.
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, cursorY + lineHeight - origin.y));
    ImGui::PopID();
    ImGui::Separator();
}

} // namespace sylphie::ui
