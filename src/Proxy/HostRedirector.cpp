#include "Proxy/HostRedirector.hpp"

#include <algorithm>

#include "Core/Logger.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Status;

bool RedirectRule::matches(const std::string& host) const {
    if (!enabled || pattern.empty()) {
        return false;
    }
    if (pattern[0] == '*') {
        const std::string suffix = pattern.substr(1);
        if (host.size() < suffix.size()) {
            return false;
        }
        return host.compare(host.size() - suffix.size(), suffix.size(), suffix) == 0;
    }
    return host == pattern;
}

core::JsonValue RedirectRule::toJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("pattern", pattern);
    root.set("host", target.host);
    root.set("port", static_cast<int64_t>(target.port));
    root.set("original_port", static_cast<int64_t>(originalPort));
    root.set("enabled", enabled);
    root.set("note", note);
    return root;
}

void HostRedirector::add(RedirectRule rule) {
    std::lock_guard lock(mutex_);
    const auto it = std::find_if(rules_.begin(), rules_.end(), [&rule](const RedirectRule& existing) {
        return existing.pattern == rule.pattern;
    });
    if (it != rules_.end()) {
        *it = std::move(rule);
        return;
    }
    rules_.push_back(std::move(rule));
}

bool HostRedirector::remove(std::string_view pattern) {
    std::lock_guard lock(mutex_);
    const auto it = std::find_if(rules_.begin(), rules_.end(), [pattern](const RedirectRule& rule) {
        return rule.pattern == pattern;
    });
    if (it == rules_.end()) {
        return false;
    }
    rules_.erase(it);
    return true;
}

void HostRedirector::clear() {
    std::lock_guard lock(mutex_);
    rules_.clear();
}

std::vector<RedirectRule> HostRedirector::rules() const {
    std::lock_guard lock(mutex_);
    return rules_;
}

size_t HostRedirector::size() const {
    std::lock_guard lock(mutex_);
    return rules_.size();
}

std::optional<net::Endpoint> HostRedirector::resolve(const std::string& host, uint16_t port) const {
    std::lock_guard lock(mutex_);
    for (const RedirectRule& rule : rules_) {
        if (!rule.matches(host)) {
            continue;
        }
        net::Endpoint target = rule.target;
        // A wildcard rule usually only overrides the host; keep the port unless
        // the rule explicitly set one.
        if (rule.target.port == 0) {
            target.port = port;
        }
        return target;
    }
    return std::nullopt;
}

net::Endpoint HostRedirector::effectiveTarget(const net::Endpoint& endpoint) const {
    std::optional<net::Endpoint> redirected = resolve(endpoint.host, endpoint.port);
    return redirected.has_value() ? redirected.value() : endpoint;
}

bool HostRedirector::isRedirected(const std::string& host) const {
    std::lock_guard lock(mutex_);
    for (const RedirectRule& rule : rules_) {
        if (rule.matches(host)) {
            return true;
        }
    }
    return false;
}

Status HostRedirector::addFromText(std::string_view pattern, std::string_view target,
                                   uint16_t defaultPort, std::string_view note) {
    if (pattern.empty()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "redirect pattern is empty");
    }
    Result<net::Endpoint> endpoint = net::parseEndpoint(target, defaultPort);
    if (endpoint.hasError()) {
        return endpoint.error();
    }
    RedirectRule rule;
    rule.pattern = std::string(pattern);
    rule.target = endpoint.value();
    rule.originalPort = defaultPort;
    rule.note = std::string(note);
    add(std::move(rule));
    return Status::ok();
}

core::JsonValue HostRedirector::toJson() const {
    core::JsonArray entries;
    for (const RedirectRule& rule : rules()) {
        entries.push_back(rule.toJson());
    }
    core::JsonValue root = core::JsonValue::object();
    root.set("redirects", core::JsonValue::array(std::move(entries)));
    return root;
}

Status HostRedirector::loadFromJson(const core::JsonValue& value) {
    const core::JsonValue& entries = value["redirects"];
    if (!entries.isArray()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "redirect document has no 'redirects' array");
    }
    std::vector<RedirectRule> parsed;
    for (const core::JsonValue& entry : entries.asArray()) {
        RedirectRule rule;
        rule.pattern = entry.getString("pattern", "");
        rule.target.host = entry.getString("host", "");
        rule.target.port = static_cast<uint16_t>(entry.getInt("port", 0));
        rule.originalPort = static_cast<uint16_t>(entry.getInt("original_port", 0));
        rule.enabled = entry.getBool("enabled", true);
        rule.note = entry.getString("note", "");
        if (rule.pattern.empty() || rule.target.host.empty()) {
            return Error(ErrorCode::INVALID_ARGUMENT, "redirect rule is incomplete");
        }
        parsed.push_back(std::move(rule));
    }
    std::lock_guard lock(mutex_);
    rules_ = std::move(parsed);
    return Status::ok();
}

} // namespace sylphie::proxy
