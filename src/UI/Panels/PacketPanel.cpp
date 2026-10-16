#include "UI/Panels/PacketPanel.hpp"
#include "UI/UIChrome.hpp"
#include "UI/UIWidgets.hpp"

#include <algorithm>
#include <cstdio>

#include <imgui.h>

#include "Core/Application.hpp"
#include "Proxy/ProxyManager.hpp"

namespace sylphie::ui {

void PacketPanel::draw(PanelContext& context) {
    core::AppContext& app = *context.app;
    if (app.proxy == nullptr) {
        beginPanelPage("packets");
        emptyState("proxy unavailable");
        endPanelPage();
        return;
    }
    sylphie::proxy::ProxyManager& proxy = *app.proxy;
    sylphie::proxy::PacketInterceptor& capture = proxy.capture();

    beginPanelPage("packets");

    if (beginToolbarRow("packets_toolbar")) {
        if (ImGui::Button(paused_ ? "Resume" : "Pause", ImVec2(80.0f, 0.0f))) {
            paused_ = !paused_;
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear", ImVec2(70.0f, 0.0f))) {
            capture.clear();
        }
        ImGui::SameLine();
        ImGui::Checkbox("Auto scroll", &autoScroll_);
        ImGui::SameLine();
        searchInput("packets_filter", filterText_, "Filter by type, message or summary");
    }
    endToolbarRow();

    const proxy::CaptureLimits limits = capture.limits();
    ImGui::Text("%llu captured, %llu filtered, %zu buffered, retention %s",
                static_cast<unsigned long long>(capture.totalCaptured()),
                static_cast<unsigned long long>(capture.totalDropped()), capture.buffered(),
                limits.retention == 0 ? "unlimited" : (std::to_string(limits.retention)).c_str());
    ImGui::Separator();

    // Split: table left, detail right.
    const bool PacketsplitVisible = ImGui::BeginTable("##packetsplit", 2, ImGuiTableFlags_SizingStretchProp);
    if (PacketsplitVisible) {
        ImGui::TableSetupColumn("##table", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("##detail", ImGuiTableColumnFlags_WidthFixed, 420.0f);
        ImGui::TableNextColumn();
        drawTable(capture, context);
        ImGui::TableNextColumn();
        PacketDetailView detail;
        const std::optional<proxy::CapturedPacket> selected = capture.find(context.selectedPacketId);
        if (selected.has_value()) {
            detail.draw(selected.value(), context.packetDetailMode);
        } else {
            const bool emptyStateVisible =
                ImGui::BeginChild("##packetdetail", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
            if (emptyStateVisible) {
                mutedText("select a packet");
            }
            ImGui::EndChild();
        }
        // Only when BeginTable() returned true; see DataTable::begin().
        ImGui::EndTable();
    }

    endPanelPage();
}

void PacketPanel::drawTable(sylphie::proxy::PacketInterceptor& capture, PanelContext& context) {
    const std::vector<proxy::CapturedPacket> packets = capture.snapshot(500);

    const bool PackettableVisible = ImGui::BeginTable("##packettable", 7,
                          ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                              ImGuiTableFlags_ScrollY | ImGuiTableFlags_Resizable,
                          ImVec2(0.0f, 0.0f));
    if (PackettableVisible) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, 80.0f);
        ImGui::TableSetupColumn("Dir", ImGuiTableColumnFlags_WidthFixed, 40.0f);
        ImGui::TableSetupColumn("Connection", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("Type", ImGuiTableColumnFlags_WidthFixed, 90.0f);
        ImGui::TableSetupColumn("Message", ImGuiTableColumnFlags_WidthFixed, 130.0f);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 60.0f);
        ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 80.0f);
        ImGui::TableHeadersRow();

        for (const proxy::CapturedPacket& packet : packets) {
            if (!filterText_.empty()) {
                const std::string haystack = packet.typeName + ' ' + packet.messageType + ' ' +
                                             packet.summary;
                if (haystack.find(filterText_) == std::string::npos) {
                    continue;
                }
            }
            ImGui::PushID(static_cast<int>(packet.id));
            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(packet.timestampText().c_str());

            ImGui::TableNextColumn();
            coloredText(packet.direction == proxy::Direction::ClientToServer ? "C→S" : "S→C",
                        packet.direction == proxy::Direction::ClientToServer ? StatusKind::Neutral
                                                                            : StatusKind::Neutral);

            ImGui::TableNextColumn();
            ImGui::Text("#%llu", static_cast<unsigned long long>(packet.connectionId));

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(packet.typeName.c_str());

            ImGui::TableNextColumn();
            ImGui::TextUnformatted(packet.messageType.c_str());

            ImGui::TableNextColumn();
            ImGui::Text("%s", formatBytes(packet.size).c_str());

            ImGui::TableNextColumn();
            if (packet.droppedByFilter) {
                badge("filtered", StatusKind::Warning);
            } else if (packet.status != "ok") {
                badge(packet.status.c_str(), StatusKind::Error);
            } else {
                ImGui::TextDisabled("ok");
            }

            if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                context.selectedPacketId = packet.id;
            }
            ImGui::PopID();
        }
        // Only when BeginTable() returned true; see DataTable::begin().
        ImGui::EndTable();
    }
}

void PacketPanel::drawFilters(sylphie::proxy::PacketFilter& filter) {
    ImGui::Separator();
    sectionHeader("Active filters");
    for (const proxy::FilterRule& rule : filter.rules()) {
        ImGui::Text("%s: %s %s %s -> %s (%lld hits)", rule.name.c_str(),
                    proxy::toString(rule.field), proxy::toString(rule.op), rule.value.c_str(),
                    proxy::toString(rule.action), static_cast<long long>(rule.hitCount));
    }
}

} // namespace sylphie::ui
