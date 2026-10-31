#include "UI/Panels/AccountFile.hpp"

#include <cctype>
#include <string>

namespace sylphie::ui {

namespace {

std::string_view trim(std::string_view text) {
    size_t first = 0;
    while (first < text.size() && (text[first] == ' ' || text[first] == '\t')) {
        ++first;
    }
    size_t last = text.size();
    while (last > first && (text[last - 1] == ' ' || text[last - 1] == '\t')) {
        --last;
    }
    return text.substr(first, last - first);
}

bool looksLikeLtoken(std::string_view secret) {
    if (secret.size() < kLtokenMinLength) {
        return false;
    }
    for (const char c : secret) {
        if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            return false;
        }
    }
    return true;
}

bool isComment(std::string_view line) {
    if (line.empty()) {
        return false;
    }
    if (line[0] == '#') {
        return true;
    }
    return line.size() >= 2 && line[0] == '/' && line[1] == '/';
}

} // namespace

AccountFile parseAccountFile(std::string_view text) {
    AccountFile out;
    std::size_t lineNumber = 0;
    std::size_t cursor = 0;
    // The `<` rather than `<=` matters: a trailing newline is not an empty last
    // line, and the loop still handles a final line with no newline at all.
    while (cursor < text.size()) {
        const std::size_t newline = text.find('\n', cursor);
        std::string_view line =
            newline == std::string_view::npos ? text.substr(cursor)
                                              : text.substr(cursor, newline - cursor);
        cursor = newline == std::string_view::npos ? text.size() : newline + 1;
        ++lineNumber;

        // A file authored on Windows carries CR before every LF; leaving it on
        // the password makes the stored secret one byte longer than the user's.
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        line = trim(line);
        if (line.empty() || isComment(line)) {
            continue;
        }

        const std::size_t bar = line.find('|');
        if (bar == std::string_view::npos) {
            if (looksLikeLtoken(line)) {
                FileAccount account;
                account.ltoken = std::string(line);
                out.accounts.push_back(std::move(account));
            } else {
                out.rejectedLines.push_back(lineNumber);
            }
            continue;
        }

        const std::string_view name = trim(line.substr(0, bar));
        const std::string_view secret = trim(line.substr(bar + 1));
        if (name.empty() || secret.empty()) {
            out.rejectedLines.push_back(lineNumber);
            continue;
        }

        FileAccount account;
        account.name = std::string(name);
        if (secret.find('|') != std::string_view::npos || looksLikeLtoken(secret)) {
            account.ltoken = std::string(secret);
        } else {
            account.username = std::string(name);
            account.password = std::string(secret);
        }
        out.accounts.push_back(std::move(account));
    }
    return out;
}

} // namespace sylphie::ui
