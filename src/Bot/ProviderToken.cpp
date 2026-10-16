#include "Bot/ProviderToken.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace sylphie::bot {

namespace {

std::string trim(std::string_view value) {
    size_t begin = 0;
    size_t end = value.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(value[begin]))) {
        ++begin;
    }
    while (end > begin && std::isspace(static_cast<unsigned char>(value[end - 1]))) {
        --end;
    }
    return std::string(value.substr(begin, end - begin));
}

// Lower-cased, with '_' dropped, so `player_age` and `playerage` are one key.
std::string normalizeKey(std::string_view key) {
    std::string out;
    out.reserve(key.size());
    for (const char ch : key) {
        if (ch == '_') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return out;
}

std::vector<std::string> splitPipe(std::string_view text) {
    std::vector<std::string> parts;
    std::string current;
    for (const char ch : text) {
        if (ch == '|') {
            parts.push_back(current);
            current.clear();
        } else if (ch != '\r' && ch != '\n') {
            current.push_back(ch);
        }
    }
    parts.push_back(current);
    return parts;
}

bool validWk(const std::string& wk) {
    std::string lower;
    lower.reserve(wk.size());
    for (const char ch : wk) {
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return wk.size() == 32 || lower == "none0";
}

bool safeText(const std::string& value, size_t maxLen) {
    if (value.size() > maxLen) {
        return false;
    }
    for (const char ch : value) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c < 0x20 || c == 0x7F) {
            return false;
        }
    }
    return true;
}

} // namespace

bool looksLikeProviderToken(std::string_view text) {
    // A keyed record names its fields. The marker is a `key:` at the start of a
    // segment; a positional record never has one, even though its values (a mac,
    // a base64 token) may contain a colon.
    size_t segmentStart = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '|') {
            const std::string_view segment = text.substr(segmentStart, i - segmentStart);
            const size_t colon = segment.find(':');
            if (colon != std::string_view::npos) {
                const std::string key = normalizeKey(segment.substr(0, colon));
                if (key == "token" || key == "refreshtoken" || key == "rid" || key == "mac" ||
                    key == "wk" || key == "vid" || key == "platform" || key == "platformid" ||
                    key == "name" || key == "username" || key == "cbits" || key == "playerage") {
                    return true;
                }
            }
            segmentStart = i + 1;
        }
    }
    // A positional record is exactly four parts.
    size_t pipes = 0;
    for (const char ch : text) {
        if (ch == '|') {
            ++pipes;
        }
    }
    return pipes == 3;
}

bool parseProviderToken(std::string_view text, BotCredentials& out) {
    const std::vector<std::string> parts = splitPipe(text);
    if (parts.empty()) {
        return false;
    }

    BotCredentials::ProviderToken provider;
    provider.platform = "1";

    bool keyed = false;
    for (const std::string& part : parts) {
        const size_t colon = part.find(':');
        if (colon == std::string::npos) {
            continue;
        }
        const std::string key = normalizeKey(std::string_view(part).substr(0, colon));
        if (key == "token" || key == "refreshtoken" || key == "rid" || key == "mac" ||
            key == "wk" || key == "vid" || key == "platform" || key == "platformid" ||
            key == "name" || key == "username" || key == "cbits" || key == "playerage") {
            keyed = true;
            break;
        }
    }

    if (!keyed) {
        if (parts.size() != 4) {
            return false;
        }
        provider.token = trim(parts[0]);
        provider.rid = trim(parts[1]);
        provider.mac = trim(parts[2]);
        provider.wk = trim(parts[3]);
    } else {
        std::unordered_set<std::string> seen;
        for (const std::string& part : parts) {
            const size_t colon = part.find(':');
            if (colon == std::string::npos) {
                continue;
            }
            std::string key = normalizeKey(std::string_view(part).substr(0, colon));
            const std::string value = trim(std::string_view(part).substr(colon + 1));
            if (key == "refreshtoken") {
                key = "token";
            }
            if (key == "platformid") {
                key = "platform";
            }
            if (key == "username") {
                key = "name";
            }
            if (key != "token" && key != "rid" && key != "mac" && key != "wk" && key != "vid" &&
                key != "platform" && key != "name" && key != "cbits" && key != "playerage") {
                continue; // tolerate provider extensions
            }
            if (!seen.insert(key).second) {
                return false; // duplicate key is a malformed record
            }
            if (key == "token") {
                provider.token = value;
            } else if (key == "rid") {
                provider.rid = value;
            } else if (key == "mac") {
                provider.mac = value;
            } else if (key == "wk") {
                provider.wk = value;
            } else if (key == "vid" && safeText(value, 128)) {
                provider.vid = value;
            } else if (key == "platform" && safeText(value, 32)) {
                provider.platform = value.empty() ? "1" : value;
            } else if (key == "name" && safeText(value, 128)) {
                provider.name = value;
            } else if (key == "cbits" && safeText(value, 10)) {
                provider.cbits = value;
            } else if (key == "playerage" && safeText(value, 3)) {
                provider.playerAge = value;
            }
        }
    }

    if (provider.token.empty() || provider.rid.size() != 32 || provider.mac.empty() ||
        !validWk(provider.wk)) {
        return false;
    }

    out.provider = std::move(provider);
    out.ltoken = out.provider.token;
    out.kind = BotCredentials::Kind::ProviderToken;
    return true;
}

} // namespace sylphie::bot
