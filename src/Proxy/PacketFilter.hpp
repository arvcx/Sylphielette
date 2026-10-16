#pragma once

// Extensible packet filtering.
//
// Rules are evaluated in order; the first matching rule decides. A rule can
// allow, drop, tag or rewrite a packet, which is what makes the same engine
// usable for capture, modification and blocking.

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Json.hpp"
#include "Protocol/PacketTypes.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

enum class Direction : uint8_t {
    Any = 0,
    ClientToServer,   ///< upstream traffic (from the local client)
    ServerToClient,   ///< downstream traffic (from the remote host)
};

const char* toString(Direction direction) noexcept;
bool parseDirection(std::string_view text, Direction& out);

enum class FilterAction : uint8_t {
    Allow = 0,   ///< keep the packet, stop evaluating
    Drop,        ///< discard the packet
    Mark,        ///< keep the packet, continue evaluating
};

const char* toString(FilterAction action) noexcept;

enum class MatchField : uint8_t {
    Direction = 0,
    NetId,
    TypeName,
    Connection,
    Size,
    Content,     ///< text search in the decoded payload
};

const char* toString(MatchField field) noexcept;
bool parseMatchField(std::string_view text, MatchField& out);

enum class CompareOp : uint8_t {
    Equals = 0,
    Contains,
    StartsWith,
    EndsWith,
    GreaterThan,
    LessThan,
};

const char* toString(CompareOp op) noexcept;

struct FilterRule {
    int64_t id = 0;
    std::string name;
    bool enabled = true;
    MatchField field = MatchField::Content;
    CompareOp op = CompareOp::Contains;
    std::string value;
    FilterAction action = FilterAction::Allow;
    mutable int64_t hitCount = 0;

    [[nodiscard]] bool matches(Direction direction, const std::string& netIdName, uint64_t connectionId,
                               size_t size, const std::string& text) const;
    [[nodiscard]] core::JsonValue toJson() const;
    static Result<FilterRule> fromJson(const core::JsonValue& value);
};

/// A captured packet, as handed to the filter chain.
struct FilterInput {
    Direction direction = Direction::Any;
    std::string netIdName;
    uint64_t connectionId = 0;
    size_t size = 0;
    std::string text;      ///< decoded summary used for content matching
    protocol::NetId netId = 0;
};

struct FilterDecision {
    bool drop = false;
    bool matched = false;
    int64_t ruleId = 0;
    std::string ruleName;
    std::string reason;
};

class PacketFilter {
public:
    using CustomPredicate = std::function<bool(const FilterInput&)>;

    PacketFilter() = default;

    /// Adds a rule and returns its id.
    int64_t add(FilterRule rule);
    Status update(int64_t ruleId, FilterRule rule);
    bool remove(int64_t ruleId);
    void clear();
    [[nodiscard]] std::vector<FilterRule> rules() const;
    [[nodiscard]] const FilterRule* find(int64_t ruleId) const;
    [[nodiscard]] size_t size() const;

    /// Registers a native predicate evaluated before the rule list.
    void addPredicate(std::string name, CustomPredicate predicate);
    void clearPredicates();

    /// Evaluates the chain. Default decision: allow.
    FilterDecision evaluate(const FilterInput& input) const;

    [[nodiscard]] uint64_t droppedCount() const;
    [[nodiscard]] uint64_t matchedCount() const;

    /// Serialisation for the settings panel.
    [[nodiscard]] core::JsonValue toJson() const;
    Status loadFromJson(const core::JsonValue& value);

    /// Human readable summary list, used by the packet inspector UI.
    [[nodiscard]] std::vector<std::string> describe() const;

private:
    static int64_t compare(const std::string& left, CompareOp op, const std::string& right);

    mutable std::mutex mutex_;
    std::vector<FilterRule> rules_;
    std::vector<std::pair<std::string, CustomPredicate>> predicates_;
    int64_t nextId_ = 1;
    mutable uint64_t dropped_ = 0;
    mutable uint64_t matched_ = 0;
};

} // namespace sylphie::proxy
