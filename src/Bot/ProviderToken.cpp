#include "Bot/ProviderToken.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

#include "Bot/SaveDat.hpp"
#include "Game/Net/GrowtopiaLogin.hpp"

namespace zephyr::bot {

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
    return wk.size() == 32 || lower == "none0" || wk.empty();
}

/// True for a 32-character hex string — what an RID or a WK is.
bool isHex32(std::string_view value) {
    if (value.size() != 32) {
        return false;
    }
    for (const char ch : value) {
        const bool hex = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                         (ch >= 'A' && ch <= 'F');
        if (!hex) {
            return false;
        }
    }
    return true;
}

/// True for a `xx:xx:xx:xx:xx:xx` MAC. The official export always uses this
/// shape, which is what tells a 5-part record apart from a 4-part one.
bool looksLikeMac(std::string_view value) {
    int digits = 0;
    for (const char ch : value) {
        if (ch == ':') {
            continue;
        }
        const bool hex = (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                         (ch >= 'A' && ch <= 'F');
        if (!hex) {
            return false;
        }
        ++digits;
    }
    return digits == 12;
}

/// True for a token: a long, non-hex-32 string. The official export puts the
/// code (an email or a short name) first and the token second, while the legacy
/// positional record puts the token first — this is the discriminator between
/// them.
bool looksLikeToken(std::string_view value) {
    return value.size() > 40 && !isHex32(value);
}

/// True for a platform id: digits and commas, e.g. "1" or "3,1,1". A seller's
/// export sometimes carries a signed number in that slot instead (an account
/// hash), and reading it as a platform put `platformID|-1961471292` on the
/// socket -- a login the server refuses with nothing pointing at the field.
bool looksLikePlatformId(std::string_view value) {
    if (value.empty() || value.size() > 11) {
        return false;
    }
    bool digit = false;
    for (const char ch : value) {
        if (ch >= '0' && ch <= '9') {
            digit = true;
            continue;
        }
        if (ch != ',') {
            return false;
        }
    }
    return digit;
}

/// Seller export used by the token lists this project receives:
///
///   [CODE|]MAC:RID:WK:TOKEN
///
/// The first five colons belong to the MAC. The next three separate the
/// identity fields, and everything after the eighth colon is the token. Using
/// fixed separator positions instead of a generic split keeps the base64 token
/// intact and makes the shape unambiguous.
bool parseCompactColonRecord(std::string_view text, BotCredentials::ProviderToken& provider) {
    std::string_view payload = text;
    const size_t bar = text.find('|');
    if (bar != std::string_view::npos) {
        // This compact format has at most one pipe: the optional account label.
        // More pipes belong to one of the established positional/keyed forms.
        if (text.find('|', bar + 1) != std::string_view::npos) {
            return false;
        }
        provider.name = trim(text.substr(0, bar));
        payload = text.substr(bar + 1);
    }

    size_t separators[8]{};
    size_t count = 0;
    for (size_t i = 0; i < payload.size() && count < 8; ++i) {
        if (payload[i] == ':') {
            separators[count++] = i;
        }
    }
    if (count != 8) {
        return false;
    }

    provider.mac = trim(payload.substr(0, separators[5]));
    provider.rid = trim(payload.substr(separators[5] + 1,
                                       separators[6] - separators[5] - 1));
    provider.wk = trim(payload.substr(separators[6] + 1,
                                      separators[7] - separators[6] - 1));
    provider.token = trim(payload.substr(separators[7] + 1));
    // The compact seller lists are consumed by BotHax-style importers with
    // `platform = 4`. Preserve that identity instead of applying Zephyr's
    // generic provider default (`3,1,1`): the token and its device tuple were
    // minted for the Android platform id the export declares implicitly.
    provider.platform = "4";

    return looksLikeMac(provider.mac) && isHex32(provider.rid) && validWk(provider.wk) &&
           looksLikeToken(provider.token);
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
    BotCredentials::ProviderToken compact;
    if (parseCompactColonRecord(text, compact)) {
        return true;
    }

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
    // A positional record is the official export (CODE|TOKEN|MAC|RID|PLATFORM)
    // or an extended official export. The legacy four-part TOKEN|RID|MAC|WK is
    // ambiguous with a regular ltoken bundle, which has the exact same shape
    // and is accepted by the login path. Treat that shape as an ltoken by
    // default; otherwise a desktop ltoken is sent through the provider/mobile
    // checktoken path and can be refused at login. Callers that know they have a
    // provider record can still use parseProviderToken() explicitly.
    size_t pipes = 0;
    for (const char ch : text) {
        if (ch == '|') {
            ++pipes;
        }
    }
    return pipes == 4 || pipes == 5;
}

bool parseProviderToken(std::string_view text, BotCredentials& out) {
    BotCredentials::ProviderToken compact;
    if (parseCompactColonRecord(text, compact)) {
        out.provider = std::move(compact);
        out.ltoken = out.provider.token;
        out.kind = BotCredentials::Kind::ProviderToken;
        return true;
    }

    const std::vector<std::string> parts = splitPipe(text);
    if (parts.empty()) {
        return false;
    }

    BotCredentials::ProviderToken provider;
    // No platform default on purpose. An empty field means "the caller's
    // default applies", and that default is now the mobile triple in
    // GrowtopiaConstants: a record with no platform is a token from a phone, and
    // pinning `1` here made every such record claim the desktop client. A
    // positional record still carries its own fifth field, which overwrites this.
    provider.platform = "";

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
        // Two positional shapes. The official export leads with a code (an email
        // or a short name) and puts the token second; the legacy record leads
        // with the token itself. A token is long and not 32-hex, so the second
        // part decides which shape this is.
        const bool official = parts.size() >= 5 && !looksLikeToken(parts[0]) &&
                              looksLikeToken(parts[1]);
        if (official) {
            // CODE|TOKEN|MAC|RID|PLATFORM[|VID]
            provider.token = trim(parts[1]);
            provider.mac = trim(parts[2]);
            provider.rid = trim(parts[3]);
            provider.platform = looksLikePlatformId(trim(parts[4])) ? trim(parts[4])
                                                                    : std::string();
            if (parts.size() > 5) {
                provider.vid = trim(parts[5]);
            }
            // The export carries no `wk`; NONE0 is the literal the server holds
            // for an absent one.
            provider.wk = "NONE0";
            // The leading code names the account, which the UI shows and which
            // checktoken echoes back as `aid`.
            provider.name = trim(parts[0]);
        } else if (parts.size() == 4) {
            // TOKEN|RID|MAC|WK
            provider.token = trim(parts[0]);
            provider.rid = trim(parts[1]);
            provider.mac = trim(parts[2]);
            provider.wk = trim(parts[3]);
        } else {
            return false;
        }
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
                // An explicit `platform:` wins; an empty one stays empty so the
                // mobile default applies (see the constructor comment above).
                provider.platform = value;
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

std::string providerRecordFromSaveDat(std::string_view blob) {
    const std::string token = refreshTokenFromSaveDat(blob);
    if (token.empty()) {
        return {};
    }
    // Keyed form rather than positional: a positional record's fifth field is a
    // platform id, and writing one here would pin every imported phone to the
    // same client. Leaving it out lets the mobile default in GrowtopiaConstants
    // apply, which is the identity an Android install really is.
    std::string record = "token:" + token;
    record += "|rid:" + game::generateRid();
    record += "|mac:" + game::randomMac();
    record += "|wk:NONE0";
    return record;
}

} // namespace zephyr::bot
