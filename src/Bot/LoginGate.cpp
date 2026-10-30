#include "Bot/LoginGate.hpp"

#include <thread>

#include "Core/Logger.hpp"

namespace sylphie::bot {

namespace {

constexpr const char* kSubsystem = "bot.logingate";

} // namespace

std::chrono::steady_clock::time_point systemNow() {
    return std::chrono::steady_clock::now();
}

void waitOnCondition(std::unique_lock<std::mutex>& lock, std::chrono::steady_clock::time_point deadline,
                     const std::function<bool()>& done) {
    std::condition_variable_any any;
    // A bounded poll rather than a single wait_until: the predicate is what
    // releases us on reset(), and a condition_variable_any has no native
    // predicate overload, so the wait is cut short by the next tick.
    constexpr auto kTick = std::chrono::milliseconds(50);
    while (std::chrono::steady_clock::now() < deadline) {
        const auto slice = std::min(deadline, std::chrono::steady_clock::now() + kTick);
        any.wait_for(lock, slice - std::chrono::steady_clock::now());
        if (done()) {
            return;
        }
    }
}

const char* toString(LoginGateDecision decision) noexcept {
    switch (decision) {
    case LoginGateDecision::Proceed: return "proceed";
    case LoginGateDecision::ProceedAfterSoftBlock: return "proceed after soft block";
    case LoginGateDecision::RefuseFatal: return "refused: fatal";
    case LoginGateDecision::RefuseExhausted: return "refused: too many failures";
    case LoginGateDecision::RefuseSoftBlocked: return "refused: soft blocked";
    case LoginGateDecision::Cancelled: return "cancelled";
    }
    return "unknown";
}

game::LoginFailure gateFailureFor(game::LoginFailure classified, const game::LoginCooldown& refusal) {
    if (classified != game::LoginFailure::None && classified != game::LoginFailure::Other) {
        return classified;
    }
    if (refusal.kind == "rate_limited" || refusal.kind == "too_many_logins") {
        return game::LoginFailure::RateLimited;
    }
    if (refusal.kind == "wrong_credentials") {
        return game::LoginFailure::WrongCredentials;
    }
    return game::LoginFailure::Other;
}

LoginGate::LoginGate(Policy policy, ClockFn clock, WaitFn wait)
    : policy_(policy),
      clock_(clock ? std::move(clock) : ClockFn(&systemNow)),
      wait_(wait ? std::move(wait) : WaitFn(&waitOnCondition)) {}

std::chrono::milliseconds LoginGate::backoffForAttempt(uint32_t attempt) const {
    // The switch to the long wait happens from the third consecutive failure,
    // matching GTBot-JS: two quick retries clear a genuine blip without making
    // the caller wait on something that was never going to work.
    return attempt >= 3 ? std::chrono::duration_cast<std::chrono::milliseconds>(policy_.escalatedBackoff)
                        : std::chrono::duration_cast<std::chrono::milliseconds>(policy_.transientBackoff);
}

void LoginGate::addWaited(std::chrono::milliseconds duration) {
    totalWaitMs_ += static_cast<uint64_t>(duration.count());
}

void LoginGate::waitUntil(std::unique_lock<std::mutex>& lock,
                          std::chrono::steady_clock::time_point deadline,
                          const std::function<bool()>& cancelled) {
    const auto started = clock_();
    const uint64_t generation = generation_;
    wait_(lock, deadline, [this, generation, &cancelled] {
        return generation_ != generation || (cancelled && cancelled());
    });
    addWaited(std::chrono::duration_cast<std::chrono::milliseconds>(clock_() - started));
}

LoginGateDecision LoginGate::acquire(std::function<bool()> cancelled) {
    std::unique_lock lock(mutex_);
    // The generation this caller queued under. reset() bumps it, which is how a
    // waiter learns it was cancelled rather than merely given its turn.
    const uint64_t queuedAt = generation_;
    const auto cancelledNow = [&cancelled] { return cancelled && cancelled(); };

    // Two things to wait for: the previous attempt must have finished, and any
    // pacing deadline must have passed. Either can change under us, so both are
    // re-checked on every wake. The deadline is clamped to a short poll so a
    // reset() does not have to wait out the rest of a 60 second soft block.
    for (;;) {
        if (cancelledNow()) {
            return LoginGateDecision::Cancelled;
        }
        if (generation_ != queuedAt) {
            // reset() ran while queued; the old cycle is void, so start clean.
            transientFailures_ = 0;
            softBlockStrikes_ = 0;
            notBefore_ = clock_();
            break;
        }
        const auto now = clock_();
        if (!busy_) {
            // Nobody else is logging in, so the only thing left to wait for is
            // the pacing deadline. The whole deadline is handed to the wait: the
            // wait itself is what has to stay responsive to reset(), and having
            // two places that slice the deadline invites them to disagree.
            if (now >= notBefore_) {
                break;
            }
            waitUntil(lock, notBefore_, cancelled);
            continue;
        }
        // An attempt is in flight. There is no deadline to aim at, only the turn,
        // so a short poll is what notices the release.
        waitUntil(lock, now + std::chrono::milliseconds(50), cancelled);
    }

    // Checked once more before the turn is taken: a stop that landed on the same
    // wake as the deadline must not buy an attempt.
    if (cancelledNow()) {
        return LoginGateDecision::Cancelled;
    }

    if (transientFailures_ >= policy_.maxTransientAttempts) {
        LUM_WARN(kSubsystem, "refusing a login: %u consecutive failures (limit %u)",
                 transientFailures_, policy_.maxTransientAttempts);
        return LoginGateDecision::RefuseExhausted;
    }
    if (softBlockStrikes_ >= policy_.maxSoftBlockStrikes) {
        // Deliberately not one more try. The soft block is the server asking for
        // space; a fourth attempt inside it is what escalates to a 24 hour lock.
        LUM_WARN(kSubsystem,
                 "refusing a login: %u soft blocks (limit %u); the account needs time, not retries",
                 softBlockStrikes_, policy_.maxSoftBlockStrikes);
        return LoginGateDecision::RefuseSoftBlocked;
    }

    busy_ = true;
    const bool afterSoftBlock = softBlockStrikes_ > 0;
    ++attempts_;
    LUM_DEBUG(kSubsystem, "login attempt %u granted%s", attempts_,
              afterSoftBlock ? " after a soft block" : "");
    return afterSoftBlock ? LoginGateDecision::ProceedAfterSoftBlock
                          : LoginGateDecision::Proceed;
}

void LoginGate::report(game::LoginFailure failure) {
    std::unique_lock lock(mutex_);
    const auto now = clock_();

    switch (failure) {
    case game::LoginFailure::None:
        transientFailures_ = 0;
        softBlockStrikes_ = 0;
        notBefore_ = now;
        break;
    case game::LoginFailure::RateLimited:
        // A soft block both counts as a failure and imposes its own long wait,
        // which is longer than the ordinary backoff. The deadline is pushed past
        // whatever the backoff would have set, never pulled back to it.
        ++softBlockStrikes_;
        ++transientFailures_;
        notBefore_ = std::max(notBefore_, now + policy_.softBlockBackoff);
        LUM_WARN(kSubsystem,
                 "login soft blocked (strike %u of %u); no login for %lld s",
                 softBlockStrikes_, policy_.maxSoftBlockStrikes,
                 static_cast<long long>(policy_.softBlockBackoff.count()));
        break;
    case game::LoginFailure::Exhausted:
    case game::LoginFailure::WrongCredentials:
        // Terminal for the session: the account answered, and the answer will
        // not change by being asked again.
        ++fatalFailures_;
        transientFailures_ = 0;
        softBlockStrikes_ = 0;
        notBefore_ = now;
        LUM_WARN(kSubsystem, "login refused fatally (%s); not retrying",
                 failure == game::LoginFailure::Exhausted ? "attempts exhausted"
                                                         : "bad credentials");
        break;
    case game::LoginFailure::Other:
        ++transientFailures_;
        notBefore_ = std::max(notBefore_, now + backoffForAttempt(transientFailures_));
        break;
    }

    busy_ = false;
    turn_.notify_all();
    lock.unlock();
}

LoginGateStats LoginGate::stats() const {
    std::lock_guard lock(mutex_);
    LoginGateStats out;
    out.attempts = attempts_;
    out.transientFailures = transientFailures_;
    out.softBlocks = softBlockStrikes_;
    out.fatalFailures = fatalFailures_;
    out.totalWaitMs = totalWaitMs_;
    return out;
}

void LoginGate::reset() {
    {
        std::lock_guard lock(mutex_);
        transientFailures_ = 0;
        softBlockStrikes_ = 0;
        busy_ = false;
        notBefore_ = clock_();
        ++generation_;
    }
    turn_.notify_all();
}

} // namespace sylphie::bot
