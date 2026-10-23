#include "Game/Text/ColorCodes.hpp"

namespace sylphie::game {
namespace {

/// The client's palette, keyed by the character that follows the backtick.
///
/// A switch rather than a map: 27 fixed entries, no allocation, and the
/// compiler checks the whole thing at once. The grouping is the client's own
/// (digits, punctuation, letters) so a value can be diffed against the wiki
/// table by eye.
std::optional<std::uint32_t> lookup(char code) {
    switch (code) {
    case '0': return 0xFFFFFF; // default / white
    case '1': return 0xADF4FF; // light cyan
    case '2': return 0x49FC00; // green
    case '3': return 0xBFDAFF; // light blue
    case '4': return 0xFF271D; // crazy red
    case '5': return 0xEBB7FF; // pinky purple
    case '6': return 0xFFCA6F; // brown
    case '7': return 0xE6E6E6; // light gray
    case '8': return 0xFF9445; // crazy orange
    case '9': return 0xFFEE7D; // yellow
    case '!': return 0xD1FFF9; // bright cyan
    case '@': return 0xFFCDC9; // bright red/pink
    case '#': return 0xFF8FF3; // bright purple
    case '$': return 0xFFFCC5; // pale yellow
    case '^': return 0xB5FF97; // light green
    case '&': return 0xFEEBFF; // very pale pink
    case 'w': return 0xFFFFFF; // white
    case 'o': return 0xFCE6BA; // dreamsicle
    case 'p': return 0xFFDFF1; // pink
    case 'b': return 0x000000; // black
    case 'q': return 0x0C60A4; // dark blue
    case 'e': return 0x19B9FF; // medium blue
    case 'r': return 0x6FD357; // pale green
    case 't': return 0x2F830D; // medium green
    case 'a': return 0x515151; // dark grey
    case 's': return 0x9E9E9E; // medium grey
    case 'c': return 0x50FFFF; // vibrant cyan
    default: return std::nullopt;
    }
}

} // namespace

std::optional<std::uint32_t> colorCodeRgb(char code) { return lookup(code); }

std::string_view colorCodeAlphabet() { return "0123456789!@#$^&wopbqertasc"; }

std::vector<ColorRun> colorRuns(std::string_view text) {
    std::vector<ColorRun> runs;
    runs.push_back(ColorRun{});

    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (c != '`') {
            runs.back().text.push_back(c);
            continue;
        }

        // A backtick with nothing after it is a literal backtick, which is what
        // the game does with a trailing one rather than dropping it.
        if (i + 1 >= text.size()) {
            runs.back().text.push_back(c);
            continue;
        }

        const char code = text[i + 1];
        if (code == '`') {
            // An escaped backtick: one literal, both consumed.
            runs.back().text.push_back('`');
            ++i;
            continue;
        }

        if (const std::optional<std::uint32_t> rgb = lookup(code); rgb.has_value()) {
            if (runs.back().text.empty() && !runs.back().colored) {
                // The string opened with a code, or a code directly follows
                // another: reuse the still-empty run instead of emitting a
                // zero-length one.
                runs.back().colored = true;
                runs.back().rgb = *rgb;
            } else {
                ColorRun run;
                run.colored = true;
                run.rgb = *rgb;
                runs.push_back(std::move(run));
            }
            ++i;
            continue;
        }

        // Not a code this build knows: the backtick is text, and the character
        // after it gets its own chance to be a code on the next round.
        runs.back().text.push_back(c);
    }

    return runs;
}

std::string colorStripped(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const ColorRun& run : colorRuns(text)) {
        out += run.text;
    }
    return out;
}

} // namespace sylphie::game
