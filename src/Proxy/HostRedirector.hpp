#pragma once

// Host redirection table.
//
//   growtopia1.com  ->  127.0.0.1:1701
//   *.growtopia.com ->  10.0.0.5:1702
//
// The redirector is consulted by the proxy and by the bot when they resolve an
// upstream target, which makes local testing and split DNS setups possible.

#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Json.hpp"
#include "Network/NetworkUtils.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

struct RedirectRule {
    std::string pattern;      ///< exact host, or "*.suffix" for a wildcard
    net::Endpoint target;
    uint16_t originalPort = 0;
    bool enabled = true;
    std::string note;

    [[nodiscard]] bool matches(const std::string& host) const;
    [[nodiscard]] core::JsonValue toJson() const;
};

class HostRedirector {
public:
    void add(RedirectRule rule);
    bool remove(std::string_view pattern);
    void clear();
    [[nodiscard]] std::vector<RedirectRule> rules() const;
    [[nodiscard]] size_t size() const;

    /// Returns the redirect target for a host, or nullopt when not redirected.
    [[nodiscard]] std::optional<net::Endpoint> resolve(const std::string& host, uint16_t port) const;

    /// Host to connect to (either the original host or the redirect target).
    [[nodiscard]] net::Endpoint effectiveTarget(const net::Endpoint& endpoint) const;
    [[nodiscard]] bool isRedirected(const std::string& host) const;

    /// "host:port" or "host" form, for the settings UI.
    Status addFromText(std::string_view pattern, std::string_view target, uint16_t defaultPort,
                       std::string_view note = {});

    [[nodiscard]] core::JsonValue toJson() const;
    Status loadFromJson(const core::JsonValue& value);

private:
    mutable std::mutex mutex_;
    std::vector<RedirectRule> rules_;
};

} // namespace sylphie::proxy
