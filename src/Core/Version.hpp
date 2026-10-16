#pragma once

// Sylphie version metadata. Kept in a single header so the engine, the UI and
// the packaging scripts all agree on the same values.

#include <cstdint>

#define SYLPHIE_VERSION_MAJOR 0
#define SYLPHIE_VERSION_MINOR 1
#define SYLPHIE_VERSION_PATCH 0
#define SYLPHIE_VERSION_STRING "0.1.0"
#define SYLPHIE_CHANNEL "development"
#define SYLPHIE_DISPLAY_NAME "Sylphie"
#define SYLPHIE_USER_AGENT "Sylphie/" SYLPHIE_VERSION_STRING

namespace sylphie::core {

/// The community hub, drawn in the navigation rail's footer. The label is what
/// the row shows; the full URL goes in its tooltip (PRD V-6), the same shape the
/// Discord row uses.
inline constexpr const char* kHubLabel = "bit.ly/LuminousHub";
inline constexpr const char* kHubUrl = "https://bit.ly/LuminousHub";

} // namespace sylphie::core
