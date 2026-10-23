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
