#pragma once

// Lua tokenizer used by the script editor.
//
// A tiny hand written lexer: it classifies a source line into coloured runs and
// nothing else. Keeping it out of the editor means the editor stays a layout
// concern and the palette stays a single place to change.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include <imgui.h>

namespace sylphie::ui {

enum class LuaToken : uint8_t {
    Plain = 0,
    Keyword,
    Number,
    String,
    Comment,
    Function,
    Operator,
};

struct LuaSpan {
    int start = 0;
    int length = 0;
    LuaToken token = LuaToken::Plain;
};

/// Muted syntax colours, tuned to sit next to the dark navy editor background
/// without competing with the text itself.
struct LuaPalette {
    float keyword[4];
    float number[4];
    float string[4];
    float comment[4];
    float function[4];
    float operator_[4];
};

const LuaPalette& luaPalette();

/// Tokenises one line. Comments and strings carry over across lines through
/// `inBlockComment` / `inString`, which are updated in place.
std::vector<LuaSpan> tokenizeLua(std::string_view line, bool& inBlockComment, bool& inString);

/// Colour for a token, as an ImVec4.
ImVec4 luaTokenColor(LuaToken token);

} // namespace sylphie::ui
