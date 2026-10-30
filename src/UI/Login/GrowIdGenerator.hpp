#pragma once

// A GrowID-shaped name for a Google account that has no Growtopia account yet.
//
// Growtopia's web sign-in stops at a "choose your name" form for an account with
// no GrowID behind it, and that form is the only thing standing between a
// finished Google sign-in and an ltoken. Leaving it to the user means the pane
// sits there after a successful Google sign-in with an empty field, so one is
// filled in when the form has not been given a name already.
//
// The shape is deliberately a player's, not a tool's: two ordinary words in
// Pascal case plus a one or two digit suffix ("MellowRaven42", "CozyPanda7").
// That is not decoration. "token_bot3" is what this repository names an unnamed
// token bot, and a name like that is a label a moderator reads as automated.
// Nothing here is a rule the server enforces -- it is a shape that looks like the
// names real players pick, so it says nothing about the account that a human's
// own choice would not.

#include <random>
#include <string>

namespace sylphie::ui {

/// The name for one attempt, drawn from `rng`.
///
/// Separate from the no-argument form so the output can be pinned by a test with
/// a fixed engine: a generator that can only be exercised through
/// std::random_device has nothing a suite can assert.
[[nodiscard]] std::string generateGrowId(std::mt19937& rng);

/// The same, seeded from the system entropy source. One call per sign-in.
[[nodiscard]] std::string generateGrowId();

} // namespace sylphie::ui
