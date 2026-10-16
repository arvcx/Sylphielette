#include "UI/Components/PacketDetail.hpp"

#include <cstdio>
#include <sstream>

#include <imgui.h>

#include "Core/Encoding.hpp"
#include "Protocol/GameUpdatePacket.hpp"
#include "UI/UITheme.hpp"
#include "UI/UIWidgets.hpp"

namespace sylphie::ui {

const char* toString(PacketDetailMode mode) noexcept {
    switch (mode) {
    case PacketDetailMode::Overview: return "Overview";
    case PacketDetailMode::Hex: return "Hex";
    case PacketDetailMode::Raw: return "Raw";
    case PacketDetailMode::GameUpdate: return "GameUpdatePacket";
    case PacketDetailMode::Variant: return "Variant";
    case PacketDetailMode::Count: break;
    }
    return "Overview";
}

bool parsePacketDetailMode(std::string_view text, PacketDetailMode& out) {
    for (size_t i = 0; i < static_cast<size_t>(PacketDetailMode::Count); ++i) {
        const auto candidate = static_cast<PacketDetailMode>(i);
        if (text == toString(candidate)) {
            out = candidate;
            return true;
        }
    }
    return false;
}

bool PacketDetailView::decodePacket(const std::vector<uint8_t>& raw,
                                    sylphie::protocol::GamePacket& out, std::string& note) {
    if (raw.size() < 7) {
        note = "buffer is smaller than a packet header";
        return false;
    }
    sylphie::protocol::GamePacket::Deframer deframer;
    deframer.append(std::span<const uint8_t>(raw.data(), raw.size()));
    if (!deframer.next(out)) {
        note = "no complete frame in the captured buffer";
        return false;
    }
    note = out.describe();
    return true;
}

void PacketDetailView::draw(const sylphie::proxy::CapturedPacket& packet, PacketDetailMode mode) {
    if (!ImGui::BeginChild("##packetdetail", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders)) {
        ImGui::EndChild();
        return;
    }

    sectionHeader("Packet detail", "#" + std::to_string(packet.id));
    propertyRow("timestamp", packet.timestampText());
    propertyRow("connection", "#" + std::to_string(packet.connectionId) + " " + packet.peer);
    propertyRow("direction", sylphie::proxy::toString(packet.direction));
    propertyRow("type", packet.typeName);
    propertyRow("message", packet.messageType);
    propertyRow("net id", std::to_string(packet.netId));
    propertyRow("size", formatBytes(packet.size));
    propertyRow("status", packet.status);
    if (!packet.summary.empty()) {
        propertyRow("summary", packet.summary);
    }
    ImGui::Separator();

    switch (mode) {
    case PacketDetailMode::Overview: {
        mutedText("switch to Hex, Raw or Variant for the payload");
        break;
    }
    case PacketDetailMode::Hex: {
        drawHexDump(packet.raw);
        break;
    }
    case PacketDetailMode::Raw: {
        std::string text;
        text.reserve(packet.raw.size());
        for (const uint8_t byte : packet.raw) {
            if (byte >= 32 && byte < 127) {
                text.push_back(static_cast<char>(byte));
            } else {
                text.push_back('.');
            }
        }
        codeBlock(text.empty() ? "no payload captured" : text);
        break;
    }
    case PacketDetailMode::GameUpdate: {
        sylphie::protocol::GamePacket frame;
        std::string note;
        if (!decodePacket(packet.raw, frame, note)) {
            mutedText(note);
            break;
        }
        propertyRow("message type", sylphie::protocol::netIdName(frame.netId()));
        propertyRow("type", std::to_string(frame.netId()));
        propertyRow("payload", formatBytes(frame.payload().size()));

        if (frame.netId() == sylphie::protocol::netid::GameUpdatePacket) {
            sylphie::core::Result<sylphie::protocol::GameUpdatePacket> update =
                sylphie::protocol::GameUpdatePacket::fromPacket(frame);
            if (update.hasError()) {
                coloredText(update.error().toString(), StatusKind::Error);
            } else {
                const auto& value = update.value();
                propertyRow("type",
                            std::to_string(value.packetType()) + " (" +
                                sylphie::protocol::packetType::name(value.packetType()) + ")");
                propertyRow("object type", std::to_string(value.objectType()));
                propertyRow("action id", std::to_string(value.animationType()));
                propertyRow("net id", std::to_string(value.innerNetId()));
                propertyRow("target net id", std::to_string(value.targetNetId()));
                static const char* kHexDigits = "0123456789ABCDEF";
                std::string flagsHex;
                for (int shift = 28; shift >= 0; shift -= 4) {
                    flagsHex.push_back(kHexDigits[(value.flags() >> shift) & 0xF]);
                }
                propertyRow("flags", "0x" + flagsHex);
                propertyRow("value", std::to_string(value.value()));
                char position[64];
                std::snprintf(position, sizeof(position), "%.1f, %.1f", static_cast<double>(value.vectorX()),
                              static_cast<double>(value.vectorY()));
                propertyRow("position", position);
                propertyRow("tile", std::to_string(value.intX()) + ", " + std::to_string(value.intY()));
                propertyRow("extra data", formatBytes(value.extraData().size()));
                if (value.packetType() == sylphie::protocol::packetType::kCallFunction) {
                    propertyRow("function", value.functionName());
                }
                ImGui::Separator();
                drawVariant(value.objectData());
            }
        }
        break;
    }
    case PacketDetailMode::Variant: {
        sylphie::protocol::GamePacket frame;
        std::string note;
        if (!decodePacket(packet.raw, frame, note)) {
            mutedText(note);
            break;
        }
        sylphie::core::Result<sylphie::protocol::VariantList> list = frame.asVariantList();
        if (list.hasError()) {
            coloredText(list.error().toString(), StatusKind::Warning);
            break;
        }
        drawVariant(list.value());
        break;
    }
    case PacketDetailMode::Count:
        break;
    }

    ImGui::EndChild();
}

void PacketDetailView::drawVariant(const sylphie::protocol::VariantList& list, int depth) {
    const Palette p = palette();
    ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, ImVec2(14.0f, 0.0f));
    for (size_t i = 0; i < list.size(); ++i) {
        const sylphie::protocol::Variant& value = list.at(i);
        if (value.isString() && i + 1 < list.size()) {
            // Key/value pair rendering.
            const std::string key = value.asString();
            const sylphie::protocol::Variant& payload = list.at(i + 1);
            ImGui::TextColored(ImVec4(p.textMuted[0], p.textMuted[1], p.textMuted[2], 1.0f), "%s",
                               key.c_str());
            ImGui::SameLine(160.0f);
            if (payload.isList()) {
                ImGui::TextUnformatted("{ ... }");
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    drawVariant(payload.asList(), depth + 1);
                }
            } else {
                ImGui::TextColored(ImVec4(p.text[0], p.text[1], p.text[2], 1.0f), "%s",
                                   payload.asString().c_str());
            }
            ++i;
        } else if (value.isList()) {
            ImGui::TextUnformatted("[");
            drawVariant(value.asList(), depth + 1);
            ImGui::TextUnformatted("]");
        } else {
            ImGui::TextColored(ImVec4(p.text[0], p.text[1], p.text[2], 1.0f), "%s",
                               value.asString().c_str());
        }
    }
    ImGui::PopStyleVar();
}

void PacketDetailView::drawHexDump(const std::vector<uint8_t>& bytes) {
    if (bytes.empty()) {
        mutedText("no payload captured");
        return;
    }
    std::string text;
    text.reserve(bytes.size() * 4);
    for (size_t i = 0; i < bytes.size(); ++i) {
        char cell[8];
        std::snprintf(cell, sizeof(cell), "%02X ", bytes[i]);
        text += cell;
        if ((i + 1) % 16 == 0) {
            text += '\n';
        } else if ((i + 1) % 4 == 0) {
            text += ' ';
        }
    }
    codeBlock(text);
}

} // namespace sylphie::ui
