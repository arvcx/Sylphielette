#pragma once

// Parses the token records a seller / provider hands out.
//
// Three shapes are accepted:
//
//   1. The official export:   CODE|TOKEN|MAC|RID|PLATFORM[|VID]
//      (the platform digits the official client uses: 0/1 = desktop, 2 = macOS,
//      4 = Android, and desktop may carry a `0,1,1` telemetry triple)
//   2. Positional (legacy):   TOKEN|RID|MAC|WK
//   3. Keyed:                 TOKEN:...|RID:...|MAC:...|WK:...|VID:...|...
//      (also `refreshToken:` as the token key, `platformID:`/`platform:`,
//      `name:`/`username:`, `cbits:`, `playerAge:`)
//   4. Compact seller export: [CODE|]MAC:RID:WK:TOKEN
//      (the five colons inside MAC are preserved; TOKEN is standard base64;
//       this seller shape implicitly carries Android platform id 4)
//
// `WK` is absent from the official export, so it defaults to the literal
// `NONE0`, which the server keeps as-is. It may also be `NONE0` in a positional
// record.
//
// The parse is deliberately permissive about unknown keys and ordering, and
// strict about the fields that matter: a record missing the token, or with an
// RID that is not 32 characters, is not a token — returning an error keeps a
// mistyped paste from becoming a bot that silently never logs in.

#include <string>
#include <string_view>
#include <vector>

#include "Bot/BotCredentials.hpp"

namespace zephyr::bot {

/// True when `text` looks unambiguously like a provider record rather than a
/// bare ltoken: it carries keyed fields, an official export, or the compact
/// seller format. The 4-part TOKEN|RID|MAC|WK shape is intentionally ambiguous
/// with a regular bundled ltoken and defaults to the ltoken login path.
[[nodiscard]] bool looksLikeProviderToken(std::string_view text);

/// Parses a provider record into `out.provider` and sets the kind/token fields.
/// Returns false (leaving `out` unchanged) when the text is not a usable record.
[[nodiscard]] bool parseProviderToken(std::string_view text, BotCredentials& out);

/// Builds the provider record a phone's `save.dat` implies.
///
/// The file carries a refresh token and the account's own device identity is not
/// in it, so the record gets a freshly minted `rid`/`mac` and the literal `NONE0`
/// for `wk` — the value the server keeps for an install that has none. The
/// platform is left empty so the caller's default (the mobile triple) applies;
/// hardcoding one here would make every imported account claim the same device.
///
/// Returns an empty string when `blob` holds no refresh token, which is the only
/// failure worth distinguishing: a missing field means "this is not a save.dat",
/// not "the token was refused".
[[nodiscard]] std::string providerRecordFromSaveDat(std::string_view blob);

} // namespace zephyr::bot
