#pragma once

// Offline license verification.
//
// A license is a JSON envelope:
//
//   { "payload": "<base64 payload bytes>", "signature": "<base64 RSA signature>" }
//
// The payload is itself JSON (licensee, edition, issue/expiry, machine id,
// enabled features). Only a public key is compiled into Sylphie; signing is
// performed out of band by the `sylphie-license` tool. No secret ever lives in
// the executable, so a cracked build cannot mint licenses.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "Core/Error.hpp"
#include "Core/Features.hpp"
#include "Core/Json.hpp"

namespace sylphie::core {

struct LicenseData {
    std::string licensee;
    Edition edition = Edition::Free;
    int64_t issuedAt = 0;    ///< unix seconds
    int64_t expiresAt = 0;   ///< unix seconds, 0 = perpetual
    std::string machineId;   ///< empty = portable license
    std::vector<Feature> features;
    int schemaVersion = 1;

    /// How many bots this license may run at once. 0 means unlimited, which is
    /// what a payload without the field decodes to, so every license issued
    /// before the field existed keeps working unchanged.
    int maxBots = 0;

    [[nodiscard]] std::string toJson() const;
    static Result<LicenseData> fromJson(std::string_view json);
};

enum class LicenseStatus : uint8_t {
    NotActivated = 0,
    Active = 1,
    Expired = 2,
    Invalid = 3,
    MachineMismatch = 4,
};

const char* toString(LicenseStatus status) noexcept;

class LicenseManager {
public:
    LicenseManager();

    /// Replaces the verification key. Used by the key rotation path and by the
    /// test suite (which generates a throwaway key pair at runtime).
    void setVerificationKey(std::string_view publicKeyPem);

    /// Default key compiled into the build.
    [[nodiscard]] static std::string defaultVerificationKey();

    /// Accepts a license envelope, verifies it and activates the edition.
    Status activate(std::string_view envelope);
    Status activateFromFile(const std::string& path);
    void deactivate();

    [[nodiscard]] LicenseStatus status() const noexcept { return status_; }
    [[nodiscard]] bool isActive() const noexcept { return status_ == LicenseStatus::Active; }
    [[nodiscard]] const Error& lastError() const noexcept { return lastError_; }
    [[nodiscard]] const LicenseData& data() const noexcept { return data_; }
    [[nodiscard]] bool hasData() const noexcept { return hasData_; }
    [[nodiscard]] Edition edition() const noexcept;
    [[nodiscard]] const std::string& licensee() const noexcept;

    [[nodiscard]] bool hasFeature(Feature feature) const;
    [[nodiscard]] int64_t secondsUntilExpiry() const;

    /// Bot allowance carried by the payload. 0 = unlimited.
    [[nodiscard]] int maxBots() const noexcept;

    /// True when the license permits running `botCount` bots. Unlimited
    /// licenses (maxBots == 0) always pass.
    [[nodiscard]] bool allowsBotCount(size_t botCount) const;

    /// Stable, non identifying machine fingerprint used to bind licenses.
    [[nodiscard]] static std::string machineId();

    /// Re-evaluates expiry after the clock advanced.
    void refresh();

private:
    Status verify(const LicenseData& candidate, std::string_view payloadBytes,
                  std::span<const uint8_t> signature);

    LicenseStatus status_ = LicenseStatus::NotActivated;
    LicenseData data_{};
    bool hasData_ = false;
    Error lastError_;
    std::string publicKeyPem_;

    /// Absolute deadline on the monotonic clock, in milliseconds from the epoch
    /// of `steady_clock`. 0 means "no expiry" (perpetual licence or none yet).
    /// Pinned at activation from `expiresAt - nowUnix()`, so the expiry check
    /// does not depend on the (user-settable) wall clock. See R13.
    int64_t expiryMonotonicMs_ = 0;
};

} // namespace sylphie::core
