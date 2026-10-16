#pragma once

// Parses the token records a seller / provider hands out.
//
// Two shapes are accepted, matching the ones the reference clients document:
//
//   1. Positional four-field:  token|rid|mac|wk
//   2. Keyed:                  token:...|rid:...|mac:...|wk:...|vid:...|...
//      (also `refreshToken:` as the token key, `platformID:`/`platform:`,
//      `name:`/`username:`, `cbits:`, `playerAge:`)
//
// `wk` may be the literal `NONE0` (some providers ship it that way and the
// server keeps it literally), so the wk check accepts 32 chars or NONE0.
//
// The parse is deliberately permissive about unknown keys and ordering, and
// strict about the fields that matter: a record missing the token, or with a
// rid that is not 32 characters, is not a token — returning an error keeps a
// mistyped paste from becoming a bot that silently never logs in.

#include <string>
#include <string_view>
#include <vector>

#include "Bot/BotCredentials.hpp"

namespace sylphie::bot {

/// True when `text` looks like a provider record rather than a bare ltoken: it
/// carries keyed `token:`/`refreshToken:` fields, or exactly four `|`-parts.
[[nodiscard]] bool looksLikeProviderToken(std::string_view text);

/// Parses a provider record into `out.provider` and sets the kind/token fields.
/// Returns false (leaving `out` unchanged) when the text is not a usable record.
[[nodiscard]] bool parseProviderToken(std::string_view text, BotCredentials& out);

} // namespace sylphie::bot
