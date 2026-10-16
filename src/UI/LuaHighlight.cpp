#include "UI/LuaHighlight.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>

#include "UI/UITheme.hpp"

namespace sylphie::ui {

namespace {

constexpr std::array<std::string_view, 22> kKeywords = {
    "and", "break", "do", "else", "elseif", "end",  "false", "for",  "function", "goto",
    "if",   "in",    "local", "nil", "not", "or", "repeat", "return", "then", "true",
    "until", "while"};

constexpr std::string_view kLongCommentOpen = "--[[";
constexpr std::string_view kLongCommentClose = "]]";

bool isKeyword(std::string_view word) {
    return std::find(kKeywords.begin(), kKeywords.end(), word) != kKeywords.end();
}

bool isWordStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool isWordChar(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

void push(std::vector<LuaSpan>& spans, int start, int length, LuaToken token) {
    if (length <= 0) {
        return;
    }
    // Merge with the previous run when the class matches, so a line of keywords
    // becomes one span instead of twenty.
    if (!spans.empty() && spans.back().token == token &&
        spans.back().start + spans.back().length == start) {
        spans.back().length += length;
        return;
    }
    spans.push_back(LuaSpan{start, length, token});
}

} // namespace

const LuaPalette& luaPalette() {
    static const LuaPalette palette = [] {
        LuaPalette p{};
        // Tuned to the Sylphie editor well (#0D0D10) on the graphite theme.
        // Syntax is content, not chrome, so it keeps real hues; the one rule is
        // that the UI's status colours are not reused here. Functions were violet
        // because they sat beside the old violet accent, and that accent is gone:
        // green is the one hue that neither the other token classes nor the
        // status family uses, so a function name cannot be read as "this line
        // succeeded". The comment stays dimmer than code on purpose, but does not
        // fade into the background.
        colorFromHex("#8CBEFF", p.keyword);
        colorFromHex("#F0B76A", p.number);
        colorFromHex("#5FD3E0", p.string);
        colorFromHex("#8A93A6", p.comment);
        colorFromHex("#8CD6A6", p.function);
        colorFromHex("#A9B4C6", p.operator_);
        return p;
    }();
    return palette;
}

ImVec4 luaTokenColor(LuaToken token) {
    const LuaPalette& p = luaPalette();
    const float* color = p.operator_;
    switch (token) {
    case LuaToken::Keyword:
        color = p.keyword;
        break;
    case LuaToken::Number:
        color = p.number;
        break;
    case LuaToken::String:
        color = p.string;
        break;
    case LuaToken::Comment:
        color = p.comment;
        break;
    case LuaToken::Function:
        color = p.function;
        break;
    case LuaToken::Operator:
        color = p.operator_;
        break;
    case LuaToken::Plain:
        break;
    }
    return ImVec4(color[0], color[1], color[2], 1.0f);
}

std::vector<LuaSpan> tokenizeLua(std::string_view line, bool& inBlockComment, bool& inString) {
    std::vector<LuaSpan> spans;
    const int length = static_cast<int>(line.size());
    int index = 0;

    // Continuation of a multi-line construct covers the head of the line, then
    // normal scanning resumes at the closing delimiter.
    if (inBlockComment) {
        const size_t close = line.find(kLongCommentClose);
        if (close == std::string_view::npos) {
            push(spans, 0, length, LuaToken::Comment);
            return spans;
        }
        push(spans, 0, static_cast<int>(close + kLongCommentClose.size()),
             LuaToken::Comment);
        index = static_cast<int>(close) + static_cast<int>(kLongCommentClose.size());
        inBlockComment = false;
    }
    if (inString) {
        const size_t end = line.find('"');
        if (end == std::string_view::npos) {
            push(spans, 0, length, LuaToken::String);
            return spans;
        }
        push(spans, 0, static_cast<int>(end) + 1, LuaToken::String);
        index = static_cast<int>(end) + 1;
        inString = false;
    }

    while (index < length) {
        const char c = line[static_cast<size_t>(index)];

        if (c == '-' && index + 1 < length && line[static_cast<size_t>(index + 1)] == '-') {
            if (line.substr(static_cast<size_t>(index), kLongCommentOpen.size()) == kLongCommentOpen) {
                const size_t close = line.find(kLongCommentClose,
                                       static_cast<size_t>(index) + kLongCommentOpen.size());
                if (close == std::string_view::npos) {
                    push(spans, index, length - index, LuaToken::Comment);
                    inBlockComment = true;
                    return spans;
                }
                const auto end = static_cast<int>(close + kLongCommentClose.size());
                push(spans, index, end - index, LuaToken::Comment);
                index = end;
                continue;
            }
            // Line comment: runs to the end of the line.
            push(spans, index, length - index, LuaToken::Comment);
            return spans;
        }

        if (c == '"' || c == '\'') {
            const char quote = c;
            int cursor = index + 1;
            while (cursor < length) {
                if (line[static_cast<size_t>(cursor)] == '\\') {
                    cursor += 2;
                    continue;
                }
                if (line[static_cast<size_t>(cursor)] == quote) {
                    ++cursor;
                    break;
                }
                ++cursor;
            }
            const int consumed = cursor - index;
            push(spans, index, consumed, LuaToken::String);
            inString = cursor >= length;
            index = cursor;
            continue;
        }

        if (std::isdigit(static_cast<unsigned char>(c)) != 0) {
            int cursor = index;
            while (cursor < length) {
                const char d = line[static_cast<size_t>(cursor)];
                const bool numeric = std::isalnum(static_cast<unsigned char>(d)) != 0 || d == '.' ||
                                     d == 'x' || d == 'X';
                if (!numeric) {
                    break;
                }
                ++cursor;
            }
            push(spans, index, cursor - index, LuaToken::Number);
            index = cursor;
            continue;
        }

        if (isWordStart(c)) {
            int cursor = index;
            while (cursor < length && isWordChar(line[static_cast<size_t>(cursor)])) {
                ++cursor;
            }
            const std::string_view word = line.substr(static_cast<size_t>(index),
                                                      static_cast<size_t>(cursor - index));
            if (isKeyword(word)) {
                push(spans, index, cursor - index, LuaToken::Keyword);
            } else if (cursor < length && line[static_cast<size_t>(cursor)] == '(') {
                push(spans, index, cursor - index, LuaToken::Function);
            } else {
                push(spans, index, cursor - index, LuaToken::Plain);
            }
            index = cursor;
            continue;
        }

        const bool isOperator = std::strchr("+-*/%^#=<>~:;&|.,(){}[]", c) != nullptr;
        push(spans, index, 1, isOperator ? LuaToken::Operator : LuaToken::Plain);
        ++index;
    }

    return spans;
}

} // namespace sylphie::ui
