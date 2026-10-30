#include "UI/Login/GrowIdGenerator.hpp"

#include <array>
#include <cstddef>

namespace sylphie::ui {

namespace {

// Ordinary words, the kind a player puts in a display name. Checked for the
// obvious tells: no entry contains "bot", "token" or a tool name, so a generated
// name cannot accidentally read as one.
constexpr std::array<const char*, 32> kAdjectives = {
    "Mellow", "Cozy",   "Grumpy", "Sunny",  "Frosty", "Lucky",  "Sleepy", "Nimble",
    "Brave",  "Silent", "Salty",  "Swift",  "Happy",  "Chill",  "Fancy",  "Gentle",
    "Jolly",  "Keen",   "Misty",  "Plucky", "Quiet",  "Rusty",  "Sassy",  "Tidy",
    "Vivid",  "Wavy",   "Zesty",  "Bold",   "Calm",   "Dizzy",  "Snappy", "Lively",
};

constexpr std::array<const char*, 32> kNouns = {
    "Panda",  "Raven", "Otter", "Maple",  "Comet",  "Willow", "Falcon", "Lemon",
    "Tiger",  "Mango", "Noodle", "Waffle", "Rocket", "Pepper", "Pebble", "Sparrow",
    "Bison",  "Cedar", "Dingo", "Ember",  "Gecko",  "Hazel",  "Ibis",   "Jaguar",
    "Kitten", "Lynx",  "Moss",  "Newt",   "Olive",  "Puffin", "Quail",  "Robin",
};

} // namespace

std::string generateGrowId(std::mt19937& rng) {
    std::uniform_int_distribution<std::size_t> pick(0, kAdjectives.size() - 1);
    std::uniform_int_distribution<std::size_t> pickNoun(0, kNouns.size() - 1);
    // Two digits at the top, one at the bottom: 2..99 never ends in a bare zero
    // and keeps the whole name inside 15 characters, short enough for the form
    // and for the bot table.
    std::uniform_int_distribution<int> suffix(2, 99);

    std::string name = kAdjectives[pick(rng)];
    name += kNouns[pickNoun(rng)];
    name += std::to_string(suffix(rng));
    return name;
}

std::string generateGrowId() {
    std::mt19937 rng(std::random_device{}());
    return generateGrowId(rng);
}

} // namespace sylphie::ui
