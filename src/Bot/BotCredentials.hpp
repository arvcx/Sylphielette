#pragma once

// The credentials a bot is started with, and the session it ends up with.
//
// These live apart from any login implementation on purpose. The game does not
// accept credentials on the game socket: the web handshake in
// `Game/Net/GrowtopiaLogin.hpp` turns a username and password into an ltoken,
// and only the ltoken is ever put on the wire (AGENTS.md 5.9). Keeping the
// types here means the connection layer can be described without naming which
// handshake produced them.

#include <cstdint>
#include <string>
#include <string_view>

namespace sylphie::bot {

struct BotCredentials {
    std::string username;
    std::string password;
    /// Optional "host:port" override for the game server, for the case where
    /// you know better than the server_data handshake. Empty means "ask the
    /// handshake", which is what almost every session should do.
    std::string serverOverride;
    /// A pre-obtained ltoken, when the account was signed in through a browser
    /// (the Google flow) instead of the username/password web handshake. When
    /// this is set the web handshake is skipped entirely and the token goes
    /// straight onto the wire; server_data is still fetched, because the ENet
    /// socket needs a host and port and only the server reports them.
    ///
    /// It is kept apart from `password` on purpose: a browser sign-in produces a
    /// token and never sees the account password, so a bot driven this way has
    /// no password to leak.
    ///
    /// A *provider* record (`token:...|rid:...|mac:...|wk:...`) is stored in the
    /// same field, whole. `providerToken()` reports whether it is one; a provider
    /// token is a refresh token that must be validated through checktoken with
    /// the provider clientData before ENet will accept it (see `kind`).
    std::string ltoken;

    /// The device identity this bot presents, from its own `BotConfig`. Empty
    /// when the bot predates the field; the authenticator then mints one, which
    /// is what every login used to do.
    std::string rid;
    std::string mac;
    std::string wk;

    /// How this session authenticates.
    enum class Kind {
        Credentials,   ///< username + password web handshake
        Ltoken,        ///< a bare ltoken already usable on the wire (Google flow)
        ProviderToken, ///< a provider record; refresh via checktoken first
    };
    Kind kind = Kind::Credentials;

    /// Provider record fields, filled when `kind == ProviderToken`.
    struct ProviderToken {
        std::string token;
        std::string rid;
        std::string mac;
        std::string wk;       ///< may be the literal "NONE0"
        std::string vid;
        std::string name;
        std::string platform; ///< platformID; empty means "use the mobile default"
        std::string cbits;
        std::string playerAge;
    } provider;

    [[nodiscard]] bool valid() const {
        return kind == Kind::ProviderToken
                   ? !provider.token.empty() && !provider.rid.empty()
                   : (!ltoken.empty() || (!username.empty() && !password.empty()));
    }
    /// True when this session should go straight to ENet from a token, with no
    /// password handshake. A provider token still refreshes first, but it never
    /// falls back to a password login, so it counts as token-only here.
    [[nodiscard]] bool tokenOnly() const {
        return kind != Kind::Credentials && !ltoken.empty();
    }
    [[nodiscard]] bool isProvider() const { return kind == Kind::ProviderToken; }

    /// The `platformID` this session must present on the game socket.
    ///
    /// A token that came from a Google/provider sign-in belongs to a *mobile*
    /// account, and the game server tells the clients apart by this field: a
    /// desktop identity against a mobile account draws `action|set_url`
    /// "Download Latest Version" + `action|logon_fail` instead of a logon. The
    /// measured pair lives on `GrowtopiaConstants::mobilePlatformIds`; the
    /// record's own platform wins when it carries one, which is how an exported
    /// token keeps the identity it was issued under.
    [[nodiscard]] std::string platformId(std::string_view mobileDefault,
                                        std::string_view desktopDefault) const {
        if (kind == Kind::ProviderToken && !provider.platform.empty()) {
            return provider.platform;
        }
        return std::string(kind == Kind::Credentials ? desktopDefault : mobileDefault);
    }

    /// The identity the *door* server must be told, in the redirect packet.
    ///
    /// A redirect is the same account arriving at another host, and the door
    /// applies the same account-type check the first host did. Hop 0 already
    /// says the mobile pair for a token session (`platformId()` above), so the
    /// door has to say it too. A live 2026-10-27 run is the evidence: the one
    /// password login (hop 0 `2`, door `0,1,1`) was accepted, and six token
    /// logins (hop 0 `3,1,1`, door `0,1,1`) reached four different door hosts
    /// which answered `OnOverrideGDPRFromServer` + `OnSetRoleSkinsAndTitles` and
    /// then never sent the logon-accepted. `lucifer-linux` presents `3,1,1` at
    /// both hops for a mobile account for the same reason.
    struct DoorIdentity {
        std::string platformId;
        std::string deviceVersion;
    };

    [[nodiscard]] DoorIdentity doorIdentity(std::string_view mobilePlatformIds,
                                            std::string_view mobileDeviceVersion,
                                            std::string_view desktopPlatformIds) const {
        if (kind != Kind::Credentials) {
            return DoorIdentity{platformId(mobilePlatformIds, "2"),
                                std::string(mobileDeviceVersion)};
        }
        return DoorIdentity{std::string(desktopPlatformIds), std::string("0")};
    }
};

/// What the connection ended up with. `token` is the ltoken.
struct Session {
    std::string username;
    std::string token;
    int32_t userId = 0;
    std::string serverHost;
    uint16_t serverPort = 0;
    uint64_t createdAtMs = 0;

    [[nodiscard]] bool valid() const { return !token.empty() && !serverHost.empty(); }
    [[nodiscard]] std::string describe() const;
};

} // namespace sylphie::bot
