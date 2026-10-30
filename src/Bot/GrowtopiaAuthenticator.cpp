#include "Bot/GrowtopiaAuthenticator.hpp"

#include <cctype>
#include <chrono>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Core/Json.hpp"
#include "Core/Logger.hpp"
#include "Protocol/Crypto.hpp"

namespace sylphie::bot {

namespace {

using game::growtopiaConstants;

constexpr const char* kSubsystem = "bot.auth";
constexpr uint32_t kHttpTimeoutMs = 20000;

/// Never logged, even at trace level. The login errors are the only place a
/// credential could leak, so the username is not repeated into the message.
constexpr const char* kRedacted = "(redacted)";

/// What the dashboard means when it answers a JSON body instead of the entry
/// page. Mirrors GTBot-JS `src/net/dashboard.js::classify`: "slow down" is a
/// soft-limit and must be retried with a backoff, while a wrong KLV or meta is
/// a refusal that repeating cannot cure. The same body means both things, so
/// the message is the only signal.
bool isDashboardSoftLimit(const std::string& message) {
    std::string lower = message;
    for (char& ch : lower) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return lower.find("try login again") != std::string::npos ||
           lower.find("login again") != std::string::npos ||
           lower.find("try again") != std::string::npos ||
           lower.find("too many") != std::string::npos;
}

} // namespace

net::HttpClient GrowtopiaAuthenticator::makeClient() const {
    net::HttpClient client;
    if (proxy_.has_value()) {
        client.setProxy(*proxy_);
    }
    return client;
}

std::string GrowtopiaAuthenticator::buildClientData(const std::string& rid, const std::string& hash,
                                                    const std::string& hash2) const {
    // The field set the real client sends on the checktoken call, captured
    // from the retail 5.61 client on 2026-10-30. fz and zf are per-session
    // telemetry (they vary between captures) but the server does not validate
    // them, so the verified pair is sent verbatim rather than invented.
    const auto& c = growtopiaConstants();
    const std::string klv =
        game::computeKlv(c.gameVersion, std::to_string(c.protocol), rid);

    std::string out;
    out += "tankIDName|\n";
    out += "tankIDPass|\n";
    out += "requestedName|\n";
    out += "f|1\n";
    out += "protocol|" + std::to_string(c.protocol) + "\n";
    out += "game_version|" + c.gameVersion + "\n";
    out += "fz|" + std::to_string(c.webFz) + "\n";
    out += "cbits|" + std::to_string(c.webCbits) + "\n";
    out += "player_age|" + std::to_string(c.webPlayerAge) + "\n";
    out += "GDPR|" + std::to_string(c.webGdpr) + "\n";
    out += "FCMToken|\n";
    out += "category|_-5100\n";
    out += "totalPlaytime|0\n";
    out += "klv|" + klv + "\n";
    out += "hash2|" + hash2 + "\n";
    out += "meta|" + meta_ + "\n";
    out += "fhash|" + std::to_string(c.fhash) + "\n";
    out += "rid|" + rid + "\n";
    out += "platformID|" + c.webPlatformIds + "\n";
    out += "deviceVersion|0\n";
    out += "country|" + country_ + "\n";
    out += "hash|" + hash + "\n";
    out += "mac|" + mac_ + "\n";
    out += "wk|" + wk_ + "\n";
    out += "zf|" + std::to_string(c.webZf) + "\n";
    out += "lmode|1\n";
    return out;
}

core::Result<game::ServerData> GrowtopiaAuthenticator::fetchServerData(bool alternate) {
    const auto& c = growtopiaConstants();
    const std::string host = alternate ? "www.growtopia2.com" : "www.growtopia1.com";

    net::HttpClient client = makeClient();
    net::HttpRequest request;
    request.method = net::HttpRequest::Method::Post;
    request.url = "https://" + host + "/growtopia/server_data.php";
    request.timeoutMs = kHttpTimeoutMs;
    request.userAgent = c.servicesUserAgent;
    request.formFields = {
        {"platform", "0"},
        {"protocol", std::to_string(c.protocol)},
        {"version", c.gameVersion},
    };

    core::Result<net::HttpResponse> response = client.perform(request);
    if (response.hasError()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           host + " server_data could not be reached: " +
                               response.error().toString());
    }
    if (!response.value().ok()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           host + " server_data returned HTTP " +
                               std::to_string(response.value().statusCode))
            .with("status", std::to_string(response.value().statusCode))
            .with("host", host);
    }
    return game::parseServerData(response.value().body);
}

std::string GrowtopiaAuthenticator::serverDataFailureReport(const std::string& primaryError,
                                                            const std::string& alternateError,
                                                            const std::string& proxy) {
    std::string text = "server_data failed on both Growtopia hosts (growtopia1: " + primaryError +
                       "; growtopia2: " + alternateError + ")";
    if (!proxy.empty()) {
        // Only a proxy session has an exit IP of its own; a direct session that
        // fails both hosts is this machine's route, not a shadowban.
        text += ". Both hosts refused the proxy's exit IP, which is what a shadowbanned "
                "exit looks like -- try another proxy exit (" + proxy + ")";
    }
    return text;
}

core::Result<game::ServerData> GrowtopiaAuthenticator::fetchServerDataWithFallback() {
    // Which host answered last is remembered process-wide. A proxy whose exit
    // cannot reach growtopia1 (measured 2026-10-30 on the owner's proxy: the
    // primary timed out at 20 s while the alternate answered 200) would
    // otherwise pay that full timeout before every single login. The first
    // login still probes both; from then on the working host goes first and the
    // other stays as the fallback, so a host that recovers wins the preference
    // back on the next failed attempt.
    static std::atomic<int> preferredAlternate{0};
    const bool alternateFirst = preferredAlternate.load() == 1;
    std::optional<core::Result<game::ServerData>> primary;    // growtopia1
    std::optional<core::Result<game::ServerData>> alternate;  // growtopia2
    if (alternateFirst) {
        alternate = fetchServerData(true);
        if (!alternate->hasError()) {
            return std::move(*alternate);
        }
        LUM_DEBUG(kSubsystem, "alternate server_data failed (%s), trying the primary",
                  alternate->error().toString().c_str());
        primary = fetchServerData(false);
        if (!primary->hasError()) {
            preferredAlternate.store(0);
            return std::move(*primary);
        }
    } else {
        primary = fetchServerData(false);
        if (!primary->hasError()) {
            return std::move(*primary);
        }
        // The alternate host is the documented fallback, not a guess: the
        // primary is sometimes unreachable, and its edge also answers an IP
        // that has been bursting with 403 Access Denied while the alternate
        // answers normally.
        LUM_DEBUG(kSubsystem, "primary server_data failed (%s), trying the alternate",
                  primary->error().toString().c_str());
        alternate = fetchServerData(true);
        if (!alternate->hasError()) {
            preferredAlternate.store(1);
            return std::move(*alternate);
        }
    }
    // Both refused. Name both attempts and, when this ran through a proxy, say
    // what that combination means: the exit IP is blocked by Growtopia's edge.
    std::string proxyAddress;
    if (proxy_.has_value()) {
        proxyAddress = proxy_->host + ":" + std::to_string(proxy_->port);
    }
    return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                       serverDataFailureReport(primary->error().toString(),
                                               alternate->error().toString(), proxyAddress))
        .with("proxy", proxyAddress);
}

core::Result<std::string> GrowtopiaAuthenticator::fetchLatestGameVersion() {
    // The App Store lookup is the public listing that answers one compact JSON
    // object; the Play Store page is a heavy document whose shape changes with
    // every redesign. Both describe the same build, so take the cheap one.
    net::HttpClient client = makeClient();
    net::HttpRequest request;
    request.method = net::HttpRequest::Method::Get;
    request.url =
        "https://itunes.apple.com/lookup?bundleId=com.rtsoft.growtopia&country=us";
    request.timeoutMs = kHttpTimeoutMs;
    request.userAgent = growtopiaConstants().browserUserAgent;

    core::Result<net::HttpResponse> response = client.perform(request);
    if (response.hasError()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the store listing could not be reached: " +
                               response.error().toString());
    }
    if (!response.value().ok()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the store listing returned HTTP " +
                               std::to_string(response.value().statusCode));
    }
    return game::parseLatestGameVersion(response.value().body);
}

core::Result<game::DashboardLinks> GrowtopiaAuthenticator::fetchDashboardLinks() {    // The dashboard needs the same session identity the login would send: the
    // server compares rid/mac/wk/hash across the calls of one client session.
    // Values already set with setIdentity() win, so a bot that has one presents
    // it here as well; otherwise one is minted, which is what this always did.
    if (rid_.empty()) {
        rid_ = game::generateRid();
    }
    if (mac_.empty()) {
        mac_ = game::randomMac();
    }
    if (wk_.empty()) {
        wk_ = game::randomHex(32);
    }
    hash_ = game::growtopiaHash(mac_ + "RT");
    hash2_ = game::growtopiaHash(game::randomHex(16) + "RT");

    core::Result<game::ServerData> serverData = fetchServerDataWithFallback();
    if (serverData.hasError()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "no Growtopia server could be discovered: " +
                               serverData.error().toString());
    }
    meta_ = serverData.value().meta;
    const game::ServerData& data = serverData.value();

    game::LoginFailure failure = game::LoginFailure::None;
    core::Result<game::DashboardLinks> links = requestDashboard(data.loginUrl, data.meta, failure);
    if (links.hasError()) {
        return links.error();
    }
    return links;
}

/// The KLV-signed dashboard POST, with the soft-limit retry every caller needs.
///
/// Extracted so the Google sign-in and the password handshake send the identical
/// request and answer a soft block the same way. The sign-in used to POST the
/// dashboard itself, with no retry, so an account that had just been used by a
/// bot got "the dashboard refused the request" and the sign-in failed where the
/// password path would have paused and succeeded.
core::Result<game::DashboardLinks> GrowtopiaAuthenticator::requestDashboard(
    const std::string& loginUrl, const std::string& meta, game::LoginFailure& failure) {
    const auto& c = growtopiaConstants();
    net::HttpClient client = makeClient();
    net::HttpRequest dashboard;
    dashboard.method = net::HttpRequest::Method::Post;
    dashboard.url = "https://" + loginUrl + "/player/login/dashboard?valKey=" + c.valKey;
    dashboard.timeoutMs = kHttpTimeoutMs;
    dashboard.userAgent = c.browserUserAgent;
    dashboard.body = game::buildDashboardBody(rid_, hash_, meta, country_, mac_, wk_);
    dashboard.headers["Origin"] = "https://" + loginUrl;
    dashboard.headers["Referer"] = "https://" + loginUrl;

    constexpr int kMaxDashboardAttempts = 3;
    core::Result<game::DashboardLinks> links = game::parseDashboard({});
    for (int attempt = 1; attempt <= kMaxDashboardAttempts; ++attempt) {
        core::Result<net::HttpResponse> dashboardResponse = client.perform(dashboard);
        if (dashboardResponse.hasError()) {
            failure = game::LoginFailure::Other;
            LUM_ERROR(kSubsystem, "dashboard HTTP failed: %s",
                      dashboardResponse.error().toString().c_str());
            return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                               "the dashboard could not be reached: " +
                                   dashboardResponse.error().toString());
        }
        LUM_DEBUG(kSubsystem, "dashboard response status %d, body length %zu (attempt %d)",
                  dashboardResponse.value().statusCode, dashboardResponse.value().body.length(),
                  attempt);
        links = game::parseDashboard(dashboardResponse.value().body);
        if (!links.hasError()) {
            return links;
        }
        const std::string message(links.error().contextValue("message"));
        if (!isDashboardSoftLimit(message)) {
            failure = game::LoginFailure::Other;
            LUM_ERROR(kSubsystem, "dashboard parse failed: %s, response: %s",
                      links.error().toString().c_str(),
                      dashboardResponse.value().body.substr(0, 500).c_str());
            return links.error();
        }
        if (attempt == kMaxDashboardAttempts) {
            failure = game::LoginFailure::RateLimited;
            LUM_WARN(kSubsystem, "dashboard soft-limited on every of %d attempts (\"%s\")",
                     attempt, message.c_str());
            return links.error();
        }
        const int waitSeconds = attempt == 1 ? 3 : 15;
        LUM_WARN(kSubsystem, "dashboard soft-limited (\"%s\"); retrying in %ds", message.c_str(),
                 waitSeconds);
        std::this_thread::sleep_for(std::chrono::seconds(waitSeconds));
    }
    failure = game::LoginFailure::Other;
    return links;
}

core::Result<game::GameCredentials> GrowtopiaAuthenticator::authenticate(
    const std::string& username, const std::string& password, game::LoginFailure& error) {
    error = game::LoginFailure::None;
    const auto& c = growtopiaConstants();

    if (username.empty() || password.empty()) {
        error = game::LoginFailure::WrongCredentials;
        return core::Error(core::ErrorCode::BOT_CREDENTIALS_MISSING, "username or password is empty");
    }

    // Session identity, generated once so the dashboard and any later
    // checktoken call agree with each other; the server compares them. A value
    // the caller already set with setIdentity() (a bot's persisted identity, or
    // the identity a provider token carries) is kept rather than replaced.
    if (rid_.empty()) {
        rid_ = game::generateRid();
    }
    if (mac_.empty()) {
        mac_ = game::randomMac();
    }
    if (wk_.empty()) {
        wk_ = game::randomHex(32);
    }
    hash_ = game::growtopiaHash(mac_ + "RT");
    hash2_ = game::growtopiaHash(game::randomHex(16) + "RT");

    const auto step = [this](const char* message) {
        if (progress_) {
            progress_(message);
        }
    };

    // --- Step 1: which server, and the meta string it wants echoed back. ----
    step("fetching server data");
    core::Result<game::ServerData> serverData = fetchServerDataWithFallback();
    if (serverData.hasError()) {
        error = game::LoginFailure::Other;
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "no Growtopia server could be discovered: " +
                               serverData.error().toString());
    }
    meta_ = serverData.value().meta;
    const game::ServerData& data = serverData.value();
    LUM_INFO(kSubsystem, "server data: %s:%u via %s", data.server.c_str(),
             static_cast<unsigned>(data.port), data.loginUrl.c_str());

    // --- Step 2: the KLV-signed dashboard, which hides the entry URL. ------
    step("requesting the dashboard");
    net::HttpClient client = makeClient();
    core::Result<game::DashboardLinks> links = requestDashboard(data.loginUrl, data.meta, error);
    if (links.hasError()) {
        return links.error();
    }

    // --- Step 3: the credentials, in exchange for the ltoken. --------------
    step("signing in");
    core::Result<net::HttpResponse> pageResponse =
        client.get(links.value().growtopia, kHttpTimeoutMs);
    if (pageResponse.hasError()) {
        error = game::LoginFailure::Other;
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the login page could not be fetched: " +
                               pageResponse.error().toString());
    }
    core::Result<std::string> csrf = game::extractCsrfToken(pageResponse.value().body);
    if (csrf.hasError()) {
        error = game::LoginFailure::Other;
        return csrf.error();
    }

    net::HttpRequest validate;
    validate.method = net::HttpRequest::Method::Post;
    validate.url = "https://login.growtopiagame.com/player/growid/login/validate";
    validate.timeoutMs = kHttpTimeoutMs;
    validate.userAgent = c.browserUserAgent;
    validate.headers["Origin"] = "https://login.growtopiagame.com";
    validate.headers["Referer"] = links.value().growtopia;
    validate.formFields = {
        {"_token", csrf.value()},
        {"growId", username},
        {"password", password},
    };
    // Redirects are NOT followed here, and that is load-bearing.
    //
    // A successful validate answers 302 with the token in the query string of the
    // Location header. Following it replaces that answer with the destination
    // page, which is an ordinary HTML support page carrying no token at all — so
    // the success case becomes indistinguishable from a refusal and the login
    // reports "unexpected reply" for a login that worked.
    //
    // The dashboard is the opposite: its 302 *is* meant to be followed, which is
    // why request #2 above leaves the default on.
    validate.followRedirects = false;

    core::Result<net::HttpResponse> validateResponse = client.perform(validate);
    if (validateResponse.hasError()) {
        error = game::LoginFailure::Other;
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the login request failed: " + validateResponse.error().toString());
    }

    // A successful validate answers 302 to a page carrying the token in the
    // query string, and the shape of the *redirect* is what identifies it. The
    // body of a successful call is a meta-refresh HTML page, so checking the body
    // for JSON — which is what this used to do — never sees the success case at
    // all and reports "unexpected reply" for a login that worked.
    //
    // The token is percent-encoded in that URL, so it is decoded before use; an
    // undecoded token is the wrong string and the ENet login refuses it later,
    // with nothing pointing back here.
    if (const std::string token = game::tokenFromRedirect(validateResponse.value().header("Location"),
                                      validateResponse.value().body);
        !token.empty()) {
        game::GameCredentials credentials;
        credentials.ltoken = token;
        credentials.meta = data.meta;
        credentials.server = data.server;
        credentials.port = data.port;
        LUM_INFO(kSubsystem, "signed in to %s:%u", data.server.c_str(),
                 static_cast<unsigned>(data.port));
        return credentials;
    }

    const std::string& body = validateResponse.value().body;
    // The success path is JSON on some deployments. The refusal path redirects to
    // an HTML page with the message in it, so the shape of the answer decides.
    const size_t firstNonSpace = body.find_first_not_of(" \t\r\n");
    if (firstNonSpace != std::string::npos && body[firstNonSpace] == '{') {
        core::Result<core::JsonValue> json = core::JsonValue::parse(body);
        if (json.hasError()) {
            error = game::LoginFailure::Other;
            return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                               "the login reply was JSON but could not be read");
        }
        const std::string token = json.value().getString("token", "");
        if (token.empty()) {
            error = game::LoginFailure::Other;
            return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                               "the login reply carried no token");
        }
        game::GameCredentials credentials;
        credentials.ltoken = token;
        credentials.meta = data.meta;
        credentials.server = data.server;
        credentials.port = data.port;
        LUM_INFO(kSubsystem, "signed in to %s:%u", data.server.c_str(),
                 static_cast<unsigned>(data.port));
        return credentials;
    }

    const std::string message = game::extractLoginError(body);
    error = game::classifyLoginError(message);
    LUM_WARN(kSubsystem, "login refused (%s): %s", kRedacted, message.c_str());
    if (error == game::LoginFailure::Exhausted) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the account's login attempts are exhausted; retrying will not help");
    }
    if (error == game::LoginFailure::WrongCredentials) {
        return core::Error(core::ErrorCode::BOT_CREDENTIALS_MISSING,
                           "the username or password did not match");
    }
    return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                       "login refused: " + (message.empty() ? "unexpected reply" : message));
}

void GrowtopiaAuthenticator::setIdentity(std::string rid, std::string mac, std::string wk) {
    rid_ = std::move(rid);
    mac_ = std::move(mac);
    wk_ = std::move(wk);
    hash_ = mac_.empty() ? 0 : game::growtopiaHash(mac_ + "RT");
    hash2_ = game::growtopiaHash(game::randomHex(16) + "RT");
}

core::Result<std::string> GrowtopiaAuthenticator::refreshToken(const std::string& ltoken,
                                                                const std::string& meta) {
    const auto& c = growtopiaConstants();
    if (ltoken.empty()) {
        return core::Error(core::ErrorCode::INVALID_ARGUMENT, "no token to refresh");
    }
    meta_ = meta;
    // Identity precedence: values set by setIdentity() (from the token) win. If
    // none were set, generate a fresh set so the form is still well formed.
    if (rid_.empty()) {
        rid_ = game::generateRid();
    }
    if (mac_.empty()) {
        mac_ = game::randomMac();
    }
    if (wk_.empty()) {
        wk_ = game::randomHex(32);
    }
    // hash is derived from mac, so it is only computed when it was not already
    // set alongside the identity.
    if (hash_ == 0) {
        hash_ = game::growtopiaHash(mac_ + "RT");
    }
    if (hash2_ == 0) {
        hash2_ = game::growtopiaHash(game::randomHex(16) + "RT");
    }

    net::HttpClient client = makeClient();
    net::HttpRequest request;
    request.method = net::HttpRequest::Method::Post;
    request.url =
        "https://login.growtopiagame.com/player/growid/checktoken?valKey=" + c.valKey;
    request.timeoutMs = kHttpTimeoutMs;
    request.userAgent = c.servicesUserAgent;
    request.formFields = {
        {"refreshToken", ltoken},
        {"clientData", buildClientData(rid_, std::to_string(hash_), std::to_string(hash2_))},
    };

    core::Result<net::HttpResponse> response = client.perform(request);
    if (response.hasError()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the token could not be refreshed: " + response.error().toString());
    }
    core::Result<core::JsonValue> json = core::JsonValue::parse(response.value().body);
    if (json.hasError()) {
        // Log what arrived. A parse failure with no body is undiagnosable: the
        // server answers an expired token with an HTML page, and that is the same
        // message as a reply this build cannot read. The body on this path carries
        // no token (it is not the success reply), so nothing secret is logged.
        const std::string& body = response.value().body;
        LUM_WARN(kSubsystem, "token refresh reply was not JSON (status %d, %zu bytes): %.300s",
                 response.value().statusCode, body.size(), body.c_str());
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the token refresh reply could not be read");
    }
    if (json.value().getString("status", "") != "success") {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED, "the server declined to refresh the token");
    }
    const std::string fresh = json.value().getString("token", "");
    if (fresh.empty()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the token refresh reply carried no token");
    }
    return fresh;
}

core::Result<std::string> GrowtopiaAuthenticator::validateProviderToken(
    const BotCredentials::ProviderToken& token, const std::string& meta, std::string& outAid) {
    const auto& c = growtopiaConstants();
    if (token.token.empty()) {
        return core::Error(core::ErrorCode::INVALID_ARGUMENT, "no provider token to validate");
    }
    if (meta.empty()) {
        // The endpoint returns "Token is invalid." for a real token with a blank
        // meta, which is indistinguishable from a dead token. Refuse early with
        // the true reason.
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "a provider token needs a server_data meta and none was fetched");
    }

    // The provider device identity: rid/mac/wk from the record, hash2 == hash,
    // and hash derived from mac. wk ships as "NONE0" on some records and is kept
    // literally.
    //
    // The platform default is the *mobile* triple, not `1`: a provider record is
    // a token minted for an account reached through a Google/Apple sign-in, and
    // those are mobile accounts. Claiming the PC client on one draws
    // `Authentication_error|28` ("UPDATE REQUIRED!") instead of a logon.
    rid_ = token.rid;
    mac_ = token.mac;
    wk_ = token.wk.empty() ? std::string("NONE0") : token.wk;
    hash_ = game::growtopiaHash(mac_ + "RT");
    hash2_ = hash_;
    meta_ = meta;
    country_ = "us";
    const std::string cbits = token.cbits.empty() ? "1024" : token.cbits;
    const std::string playerAge = token.playerAge.empty() ? "20" : token.playerAge;
    // Two different facts that the official export's fifth field conflates. The
    // field is the *platform id* (0/1 desktop, 2 macOS, 4 Android, or a `3,1,1`
    // telemetry triple), never the wire protocol, which is always 227. Passing
    // it as the protocol made the KLV and the `protocol|` line wrong for every
    // record whose platform was not literally a protocol number.
    const std::string platformId =
        token.platform.empty() ? c.mobilePlatformIds : token.platform;
    const std::string protocol = std::to_string(c.protocol);
    const std::string klv =
        game::computeKlv(c.gameVersion, protocol, rid_);

    std::string clientData;
    clientData += "tankIDName|\n";
    clientData += "tankIDPass|\n";
    clientData += "requestedName|\n";
    clientData += "f|1\n";
    clientData += "protocol|" + protocol + "\n";
    clientData += "game_version|" + c.gameVersion + "\n";
    clientData += "cbits|" + cbits + "\n";
    clientData += "player_age|" + playerAge + "\n";
    clientData += "GDPR|1\n";
    clientData += "FCMToken|\n";
    clientData += "category|_-5100\n";
    clientData += "totalPlaytime|0\n";
    clientData += "klv|" + klv + "\n";
    clientData += "hash2|" + std::to_string(hash2_) + "\n";
    clientData += token.vid.empty() ? std::string() : ("vid|" + token.vid + "\n");
    // The official export's first field is the account code (an email or a short
    // name); checktoken echoes it as `aid`. A keyed record may carry it as
    // `name:`. Left empty when the record has neither, which is the old
    // behaviour and is accepted.
    clientData += "aid|" + token.name + "\n";
    clientData += "meta|" + meta + "\n";
    clientData += "fhash|" + std::to_string(c.fhash) + "\n";
    clientData += "rid|" + rid_ + "\n";
    clientData += "platformID|" + platformId + "\n";
    clientData += "deviceVersion|" + c.mobileDeviceVersion + "\n";
    clientData += "country|us\n";
    clientData += "hash|" + std::to_string(hash_) + "\n";
    clientData += "mac|" + mac_ + "\n";
    clientData += "wk|" + wk_ + "\n";

    net::HttpClient client = makeClient();
    net::HttpRequest request;
    request.method = net::HttpRequest::Method::Post;
    request.url = "https://login.growtopiagame.com/player/growid/checktoken?valKey=" + c.valKey;
    request.timeoutMs = kHttpTimeoutMs;
    request.userAgent = c.servicesUserAgent;
    request.formFields = {
        {"refreshToken", token.token},
        {"clientData", clientData},
    };

    core::Result<net::HttpResponse> response = client.perform(request);
    if (response.hasError()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the provider token could not be validated: " +
                               response.error().toString());
    }
    core::Result<core::JsonValue> json = core::JsonValue::parse(response.value().body);
    if (json.hasError()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the provider token reply could not be read");
    }
    if (json.value().getString("status", "") != "success") {
        const std::string message = json.value().getString("message", "the provider token was refused");
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED, message);
    }
    const std::string fresh = json.value().getString("token", "");
    if (fresh.empty()) {
        return core::Error(core::ErrorCode::BOT_LOGIN_FAILED,
                           "the provider token reply carried no session token");
    }
    outAid = token.name;
    LUM_INFO(kSubsystem, "provider token validated for '%s'", token.name.empty() ? "(unnamed)" : token.name.c_str());
    return fresh;
}

} // namespace sylphie::bot
