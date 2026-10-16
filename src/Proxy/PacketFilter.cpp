#include "Proxy/PacketFilter.hpp"

#include <algorithm>
#include <cctype>

#include "Core/Logger.hpp"

namespace sylphie::proxy {

namespace {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

std::string toLower(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

std::string toHex64(uint64_t value) {
    return std::to_string(value);
}

} // namespace

const char* toString(Direction direction) noexcept {
    switch (direction) {
    case Direction::Any: return "any";
    case Direction::ClientToServer: return "c2s";
    case Direction::ServerToClient: return "s2c";
    }
    return "any";
}

bool parseDirection(std::string_view text, Direction& out) {
    const std::string value = toLower(text);
    if (value == "any" || value == "both") {
        out = Direction::Any;
        return true;
    }
    if (value == "c2s" || value == "upstream" || value == "client" || value == "client_to_server" ||
        value == "outbound" || value == "request") {
        out = Direction::ClientToServer;
        return true;
    }
    if (value == "s2c" || value == "downstream" || value == "server" || value == "server_to_client" ||
        value == "inbound" || value == "response") {
        out = Direction::ServerToClient;
        return true;
    }
    return false;
}

const char* toString(FilterAction action) noexcept {
    switch (action) {
    case FilterAction::Allow: return "allow";
    case FilterAction::Drop: return "drop";
    case FilterAction::Mark: return "mark";
    }
    return "allow";
}

const char* toString(MatchField field) noexcept {
    switch (field) {
    case MatchField::Direction: return "direction";
    case MatchField::NetId: return "netid";
    case MatchField::TypeName: return "type";
    case MatchField::Connection: return "connection";
    case MatchField::Size: return "size";
    case MatchField::Content: return "content";
    }
    return "content";
}

bool parseMatchField(std::string_view text, MatchField& out) {
    const std::string value = toLower(text);
    if (value == "direction") { out = MatchField::Direction; return true; }
    if (value == "netid" || value == "packet_type") { out = MatchField::NetId; return true; }
    if (value == "type" || value == "message_type") { out = MatchField::TypeName; return true; }
    if (value == "connection" || value == "peer") { out = MatchField::Connection; return true; }
    if (value == "size") { out = MatchField::Size; return true; }
    if (value == "content" || value == "text") { out = MatchField::Content; return true; }
    return false;
}

const char* toString(CompareOp op) noexcept {
    switch (op) {
    case CompareOp::Equals: return "==";
    case CompareOp::Contains: return "contains";
    case CompareOp::StartsWith: return "startswith";
    case CompareOp::EndsWith: return "endswith";
    case CompareOp::GreaterThan: return ">";
    case CompareOp::LessThan: return "<";
    }
    return "==";
}

bool FilterRule::matches(Direction direction, const std::string& packetType, uint64_t connectionId,
                         size_t size, const std::string& text) const {
    std::string subject;
    switch (field) {
    case MatchField::Direction: {
        // Accept every alias the settings UI and the JSON loader know about
        // ("c2s", "upstream", "client", ...), not only the canonical "c2s".
        Direction wanted = Direction::Any;
        if (parseDirection(value, wanted)) {
            if (op == CompareOp::Equals) {
                return direction == wanted;
            }
        }
        subject = toString(direction);
        break;
    }
    case MatchField::NetId:
        subject = value;
        break;
    case MatchField::TypeName:
        subject = packetType;
        break;
    case MatchField::Connection:
        subject = toHex64(connectionId);
        break;
    case MatchField::Size:
        subject = std::to_string(size);
        break;
    case MatchField::Content:
        subject = text;
        break;
    }

    const std::string needle = toLower(value);
    const std::string haystack = toLower(subject);

    switch (op) {
    case CompareOp::Equals:
        return haystack == needle;
    case CompareOp::Contains:
        return haystack.find(needle) != std::string::npos;
    case CompareOp::StartsWith:
        return haystack.rfind(needle, 0) == 0;
    case CompareOp::EndsWith:
        return haystack.size() >= needle.size() &&
               haystack.compare(haystack.size() - needle.size(), needle.size(), needle) == 0;
    case CompareOp::GreaterThan:
    case CompareOp::LessThan: {
        char* end = nullptr;
        const double left = std::strtod(subject.c_str(), &end);
        if (end == subject.c_str()) {
            return false;
        }
        const double right = std::strtod(value.c_str(), nullptr);
        return op == CompareOp::GreaterThan ? left > right : left < right;
    }
    }
    return false;
}

core::JsonValue FilterRule::toJson() const {
    core::JsonValue root = core::JsonValue::object();
    root.set("id", id);
    root.set("name", name);
    root.set("enabled", enabled);
    root.set("field", std::string(toString(field)));
    root.set("op", std::string(toString(op)));
    root.set("value", value);
    root.set("action", std::string(toString(action)));
    root.set("hits", hitCount);
    return root;
}

Result<FilterRule> FilterRule::fromJson(const core::JsonValue& value) {
    if (!value.isObject()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "filter rule must be a JSON object");
    }
    FilterRule rule;
    rule.id = value.getInt("id", 0);
    rule.name = value.getString("name", "rule");
    rule.enabled = value.getBool("enabled", true);
    if (!parseMatchField(value.getString("field", "content"), rule.field)) {
        return Error(ErrorCode::INVALID_ARGUMENT, "unknown filter field")
            .with("field", value.getString("field", ""));
    }
    const std::string opText = value.getString("op", "contains");
    if (opText == "==") {
        rule.op = CompareOp::Equals;
    } else if (opText == "contains") {
        rule.op = CompareOp::Contains;
    } else if (opText == "startswith") {
        rule.op = CompareOp::StartsWith;
    } else if (opText == "endswith") {
        rule.op = CompareOp::EndsWith;
    } else if (opText == ">") {
        rule.op = CompareOp::GreaterThan;
    } else if (opText == "<") {
        rule.op = CompareOp::LessThan;
    } else {
        return Error(ErrorCode::INVALID_ARGUMENT, "unknown comparison operator").with("op", opText);
    }
    rule.value = value.getString("value", "");
    const std::string actionText = value.getString("action", "allow");
    if (actionText == "allow") {
        rule.action = FilterAction::Allow;
    } else if (actionText == "drop") {
        rule.action = FilterAction::Drop;
    } else if (actionText == "mark") {
        rule.action = FilterAction::Mark;
    } else {
        return Error(ErrorCode::INVALID_ARGUMENT, "unknown filter action").with("action", actionText);
    }
    return rule;
}

int64_t PacketFilter::add(FilterRule rule) {
    std::lock_guard lock(mutex_);
    rule.id = nextId_++;
    if (rule.name.empty()) {
        rule.name = std::string(toString(rule.field)) + ' ' + std::string(toString(rule.op)) + ' ' +
                    rule.value;
    }
    rules_.push_back(std::move(rule));
    return rules_.back().id;
}

Status PacketFilter::update(int64_t ruleId, FilterRule rule) {
    std::lock_guard lock(mutex_);
    const auto it = std::find_if(rules_.begin(), rules_.end(),
                                 [ruleId](const FilterRule& candidate) { return candidate.id == ruleId; });
    if (it == rules_.end()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "no such filter rule").with("id", std::to_string(ruleId));
    }
    rule.id = ruleId;
    *it = std::move(rule);
    return Status::ok();
}

bool PacketFilter::remove(int64_t ruleId) {
    std::lock_guard lock(mutex_);
    const auto it = std::find_if(rules_.begin(), rules_.end(),
                                 [ruleId](const FilterRule& candidate) { return candidate.id == ruleId; });
    if (it == rules_.end()) {
        return false;
    }
    rules_.erase(it);
    return true;
}

void PacketFilter::clear() {
    std::lock_guard lock(mutex_);
    rules_.clear();
    dropped_ = 0;
    matched_ = 0;
}

std::vector<FilterRule> PacketFilter::rules() const {
    std::lock_guard lock(mutex_);
    return rules_;
}

const FilterRule* PacketFilter::find(int64_t ruleId) const {
    std::lock_guard lock(mutex_);
    for (const auto& rule : rules_) {
        if (rule.id == ruleId) {
            return &rule;
        }
    }
    return nullptr;
}

size_t PacketFilter::size() const {
    std::lock_guard lock(mutex_);
    return rules_.size();
}

void PacketFilter::addPredicate(std::string name, CustomPredicate predicate) {
    std::lock_guard lock(mutex_);
    predicates_.emplace_back(std::move(name), std::move(predicate));
}

void PacketFilter::clearPredicates() {
    std::lock_guard lock(mutex_);
    predicates_.clear();
}

FilterDecision PacketFilter::evaluate(const FilterInput& input) const {
    std::vector<FilterRule> snapshot;
    std::vector<std::pair<std::string, CustomPredicate>> predicates;
    {
        std::lock_guard lock(mutex_);
        snapshot = rules_;
        predicates = predicates_;
    }

    FilterDecision decision;
    for (const auto& [name, predicate] : predicates) {
        if (predicate && predicate(input)) {
            decision.matched = true;
            decision.ruleName = "native:" + name;
            if (!decision.reason.empty()) {
                decision.reason += "; ";
            }
            decision.reason += "native:" + name;
        }
    }

    for (auto& rule : snapshot) {
        if (!rule.enabled) {
            continue;
        }
        if (!rule.matches(input.direction, input.netIdName, input.connectionId, input.size, input.text)) {
            continue;
        }
        decision.matched = true;
        decision.ruleId = rule.id;
        decision.ruleName = rule.name;
        if (!decision.reason.empty()) {
            decision.reason += "; ";
        }
        decision.reason += rule.name;

        if (rule.action == FilterAction::Drop) {
            decision.drop = true;
            break;
        }
        if (rule.action == FilterAction::Allow) {
            break;
        }
    }

    std::lock_guard lock(mutex_);
    if (decision.matched) {
        ++matched_;
        for (auto& stored : rules_) {
            if (stored.id == decision.ruleId) {
                ++stored.hitCount;
                break;
            }
        }
    }
    if (decision.drop) {
        ++dropped_;
    }
    return decision;
}

uint64_t PacketFilter::droppedCount() const {
    std::lock_guard lock(mutex_);
    return dropped_;
}

uint64_t PacketFilter::matchedCount() const {
    std::lock_guard lock(mutex_);
    return matched_;
}

core::JsonValue PacketFilter::toJson() const {
    core::JsonArray entries;
    for (const FilterRule& rule : rules()) {
        entries.push_back(rule.toJson());
    }
    core::JsonValue root = core::JsonValue::object();
    root.set("rules", core::JsonValue::array(std::move(entries)));
    return root;
}

Status PacketFilter::loadFromJson(const core::JsonValue& value) {
    const core::JsonValue& entries = value["rules"];
    if (!entries.isArray()) {
        return Error(ErrorCode::INVALID_ARGUMENT, "filter document has no 'rules' array");
    }
    std::vector<FilterRule> parsed;
    for (const core::JsonValue& entry : entries.asArray()) {
        Result<FilterRule> rule = FilterRule::fromJson(entry);
        if (rule.hasError()) {
            return rule.error();
        }
        parsed.push_back(rule.value());
    }
    std::lock_guard lock(mutex_);
    rules_ = std::move(parsed);
    if (rules_.empty()) {
        nextId_ = 1;
    } else {
        int64_t highest = 0;
        for (const auto& rule : rules_) {
            highest = std::max(highest, rule.id);
        }
        nextId_ = highest + 1;
    }
    return Status::ok();
}

std::vector<std::string> PacketFilter::describe() const {
    std::vector<std::string> out;
    for (const FilterRule& rule : rules()) {
        out.push_back(rule.name + " [" + toString(rule.field) + ' ' + toString(rule.op) + ' ' +
                      rule.value + " -> " + toString(rule.action) + ']');
    }
    return out;
}

} // namespace sylphie::proxy
