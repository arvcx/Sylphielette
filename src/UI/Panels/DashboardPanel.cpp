#include "UI/Panels/DashboardPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIFonts.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <vector>
#include <deque>

#include <imgui.h>

#include "Bot/BotManager.hpp"
#include "Core/Application.hpp"
#include "Core/Logger.hpp"
#include "Proxy/ProxyManager.hpp"
#include "Scripting/LuaManager.hpp"

namespace sylphie::ui {

namespace {

/// Rolling traffic history for the dashboard plot.
struct TrafficHistory {
    std::deque<float> packets;
    std::deque<float> bytes;
    static constexpr size_t kCapacity = 120;

    void push(float packetsPerSecond, uint64_t totalBytes) {
        packets.push_back(packetsPerSecond);
        bytes.push_back(static_cast<float>(totalBytes));
        while (packets.size() > kCapacity) {
            packets.pop_front();
            bytes.pop_front();
        }
    }
};

} // namespace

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
    const float lineHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().FramePadding.y * 1.4f;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float startX = ImGui::GetCursorScreenPos().x;
    const float rightEdge = ImGui::GetWindowPos().x + ImGui::GetContentRegionMax().x;

    float cursorX = startX;
    for (size_t i = 0; i < stats.size(); ++i) {
        const auto& [label, value] = stats[i];
        const float labelWidth = ImGui::CalcTextSize(label.c_str()).x;
        const float valueWidth = ImGui::CalcTextSize(value.c_str()).x;
        const float chipWidth = labelWidth + valueWidth + gap * 2.0f + 6.0f;

        // Wrap before drawing when this chip would run past the right edge, so a
        // narrow window stacks chips instead of clipping the last one.
        if (cursorX > startX && cursorX + chipWidth > rightEdge) {
            cursorX = startX;
        } else if (i > 0) {
            ImGui::SameLine(0.0f, gap);
        }

        const ImVec2 pos = ImGui::GetCursorScreenPos();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        ImGui::Dummy(ImVec2(chipWidth, lineHeight));
        draw->AddRectFilled(ImVec2(pos.x, pos.y), ImVec2(pos.x + chipWidth, pos.y + lineHeight),
                            ImGui::ColorConvertFloat4ToU32(
                                ImVec4(p.surfaceRaised[0], p.surfaceRaised[1], p.surfaceRaised[2], 1.0f)),
                            activeTheme().rounding * 0.6f);
        const float ty = pos.y + (lineHeight - ImGui::GetFontSize()) * 0.5f;
        draw->AddText(ImVec2(pos.x + gap, ty),
                      ImGui::ColorConvertFloat4ToU32(
                          ImVec4(p.textMuted[0], p.textMuted[1], p.textMuted[2], 1.0f)),
                      label.c_str());
        draw->AddText(boldFont() != nullptr ? boldFont() : ImGui::GetFont(), ImGui::GetFontSize(),
                      ImVec2(pos.x + gap + labelWidth + gap, ty),
                      ImGui::ColorConvertFloat4ToU32(ImVec4(p.text[0], p.text[1], p.text[2], 1.0f)),
                      value.c_str());
        cursorX = pos.x + chipWidth + gap;
    }
    ImGui::NewLine();
    ImGui::PopID();
    ImGui::Separator();
}

void DashboardPanel::draw(PanelContext& context) {
    beginPanelPage("dashboard");
    core::AppContext& app = *context.app;
    static TrafficHistory history;
    core::Application* application_ = context.application;

    const bot::ManagerStats botStats =
        app.bots != nullptr ? app.bots->stats() : bot::ManagerStats{};
    const proxy::ProxyRuntimeStatus proxyStatus =
        app.proxy != nullptr ? app.proxy->status() : proxy::ProxyRuntimeStatus{};
    const size_t scriptCount = app.scripts != nullptr ? app.scripts->count() : 0;
    const size_t scriptsRunning = app.scripts != nullptr ? app.scripts->runningCount() : 0;

    if (app.proxy != nullptr) {
        history.push(static_cast<float>(proxyStatus.packetsPerSecond),
                     proxyStatus.activeConnections);
    }

    sectionHeader("Overview", "what is running right now");
    drawTiles(context);

    sectionHeader("Live traffic", "packets per second");

    if (ImGui::BeginChild("##traffic", ImVec2(0.0f, 180.0f), ImGuiChildFlags_Borders)) {
        if (!history.packets.empty()) {
            const float maximum = *std::max_element(history.packets.begin(), history.packets.end());
            static std::vector<float> plot;
            plot.assign(history.packets.begin(), history.packets.end());
            ImGui::PlotLines("##plot", plot.data(), static_cast<int>(plot.size()), 0, nullptr,
                             0.0f, maximum > 0.0f ? maximum : 1.0f, ImVec2(-1.0f, 90.0f));
        } else {
            mutedText("no traffic yet");
        }
    }
    ImGui::EndChild();

    sectionHeader("System status", "connection and automation health");

    // Proxy and bot summary side by side.
    if (ImGui::BeginChild("##summary", ImVec2(0.0f, 220.0f), ImGuiChildFlags_None)) {
        const bool summaryVisible =
            ImGui::BeginTable("##summarytable", 2, ImGuiTableFlags_SizingStretchProp);
        if (summaryVisible) {
            ImGui::TableSetupColumn("Subsystem");
            ImGui::TableSetupColumn("State", ImGuiTableColumnFlags_WidthFixed, 220.0f);
            ImGui::TableHeadersRow();

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("HTTP proxy");
            ImGui::TableNextColumn();
            statusDot(proxyStatus.httpRunning ? StatusKind::Running : StatusKind::Idle,
                      proxyStatus.httpRunning ? "listening on port " +
                                                   std::to_string(proxyStatus.httpPort)
                                                 : "stopped");
            ImGui::SameLine();
            mutedText(proxyStatus.httpRunning ? "port " + std::to_string(proxyStatus.httpPort) : "");

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("TCP proxy");
            ImGui::TableNextColumn();
            statusDot(proxyStatus.tcpRunning ? StatusKind::Running : StatusKind::Idle,
                      proxyStatus.tcpRunning ? "running" : "stopped");

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("HTTPS proxy");
            ImGui::TableNextColumn();
            statusDot(proxyStatus.httpsRunning ? StatusKind::Running : StatusKind::Idle,
                      proxyStatus.httpsRunning ? "running" : "stopped");
            ImGui::SameLine();
            if (proxyStatus.mitmEnabled) {
                badge("interception", StatusKind::Warning);
            }

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("Bots");
            ImGui::TableNextColumn();
            ImGui::Text("%zu total, %zu online, %zu in world", botStats.total, botStats.online,
                        botStats.inWorld);

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("Scripts");
            ImGui::TableNextColumn();
            ImGui::Text("%zu running of %zu", scriptsRunning, scriptCount);

            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("Errors");
            ImGui::TableNextColumn();
            ImGui::Text("%llu dropped log records",
                        static_cast<unsigned long long>(core::Logger::instance().stats().dropped));
            // Only when BeginTable() returned true; see DataTable::begin().
            ImGui::EndTable();
        }

        ImGui::Separator();
        mutedText(application_ != nullptr ? application_->statusLine() : std::string("Sylphie"));
    }
    ImGui::EndChild();

    endPanelPage();
}

} // namespace sylphie::ui
