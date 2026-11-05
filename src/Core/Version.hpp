#pragma once

// Zephyr version metadata. Kept in a single header so the engine, the UI and
// the packaging scripts all agree on the same values.

#include <cstdint>

#define ZEPHYR_VERSION_MAJOR 0
#define ZEPHYR_VERSION_MINOR 1
#define ZEPHYR_VERSION_PATCH 0
#define ZEPHYR_VERSION_STRING "0.1.0"
#define ZEPHYR_CHANNEL "development"
#define ZEPHYR_DISPLAY_NAME "Zephyr"
#define ZEPHYR_USER_AGENT "Zephyr/" ZEPHYR_VERSION_STRING

namespace zephyr::core {

/// The community hub, drawn in the navigation rail's footer. The label is what
/// the row shows; the full URL goes in its tooltip (PRD V-6), the same shape the
/// Discord row uses.
inline constexpr const char* kHubLabel = "bit.ly/LuminousHub";
inline constexpr const char* kHubUrl = "https://bit.ly/LuminousHub";

} // namespace zephyr::core
