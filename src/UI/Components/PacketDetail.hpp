#pragma once

// Packet detail renderer with the view modes from the specification:
// overview, hex, raw, GameUpdatePacket and Variant.

#include <cstdint>
#include <string>

#include "Protocol/GamePacket.hpp"
#include "Proxy/PacketInterceptor.hpp"

namespace sylphie::ui {

enum class PacketDetailMode : uint8_t {
    Overview = 0,
    Hex,
    Raw,
    GameUpdate,
    Variant,
    Count,
};

const char* toString(PacketDetailMode mode) noexcept;
bool parsePacketDetailMode(std::string_view text, PacketDetailMode& out);

/// Renders the right hand pane of the packet inspector.
class PacketDetailView {
public:
    /// Draws the detail pane for a captured packet.
    void draw(const sylphie::proxy::CapturedPacket& packet, PacketDetailMode mode);

    /// Attempts to decode the raw bytes as a game packet. Returns false when the
    /// buffer does not contain a complete frame.
    static bool decodePacket(const std::vector<uint8_t>& raw, sylphie::protocol::GamePacket& out,
                             std::string& note);

    /// Renders a variant list as an indented tree.
    void drawVariant(const sylphie::protocol::VariantList& list, int depth = 0);

private:
    void drawHexDump(const std::vector<uint8_t>& bytes);
};

} // namespace sylphie::ui
