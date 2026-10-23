#pragma once

// Growtopia's own text colour codes, and the splitter that turns a string that
// carries them into drawable runs.
//
// The game writes colour into chat, console messages, item names and world
// names as a backtick followed by one character: `` `4Sorry, this account is
// currently banned ``. The palette is the client's, not ours — these are the
// exact 27 codes the game ships, with the RGB the client uses. Do not "improve"
// a value here; a colour that disagrees with the game is a lie told in 8-bit.
//
// Typography, not protocol: nothing on the wire changes, so this lives in the
// engine rather than the UI (the scripting layer and any future renderer want
// the same table) and knows nothing about ImGui.

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sylphie::game {

/// One stretch of text in one colour.
struct ColorRun {
    /// The characters, with the codes themselves removed.
    std::string text;
    /// `0xRRGGBB`, meaningful only when `colored` is true.
    std::uint32_t rgb = 0;
    /// False for text no code introduced. A caller draws those in its own
    /// colour, which is what keeps a warning line yellow and a packet line
    /// neutral instead of forcing the palette everywhere.
    bool colored = false;
};

/// The colour the code `code` selects, or `std::nullopt` when `code` is not a
/// colour code at all.
[[nodiscard]] std::optional<std::uint32_t> colorCodeRgb(char code);

/// The palette, for tests and for anything that wants to offer the colours a
/// user can type. Ordered by code, not by colour.
[[nodiscard]] std::string_view colorCodeAlphabet();

/// Splits `text` on colour codes.
///
/// A backtick followed by a palette character starts a new run and is not part
/// of any run's text. A doubled backtick is one literal backtick, and a
/// backtick followed by anything else is literal too — the game's renderer only
/// consumes codes it knows, so swallowing an unknown one would eat a character
/// the player typed.
///
/// Always returns at least one run. A run's text can be empty when `text`
/// starts with a code or when two codes are adjacent, so a painter skips an
/// empty run rather than assuming every one has characters.
[[nodiscard]] std::vector<ColorRun> colorRuns(std::string_view text);

/// `text` with every colour code removed: exactly the characters a painter
/// draws, and therefore what a search box or a copy button has to match. A
/// filter that ran on the raw string would fail on any phrase that spans a code
/// — `` `4Sorry, `9this `` shows as `Sorry, this`, which `find` cannot see.
[[nodiscard]] std::string colorStripped(std::string_view text);

} // namespace sylphie::game
