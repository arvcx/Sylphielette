// BrowserHost: a small CLI helper that Zephyr spawns to run a Google sign-in
// through a bundled Chromium (from gl_server's chrome\ folder) when WebView2
// is not present.
//
// Usage:
//   BrowserHost.exe --url <startUrl> --email <email> [--name <newAccountName>]
//
// It launches chrome.exe beside itself (chrome\chrome.exe, the gl_server
// layout) with --remote-debugging-port on loopback, talks CDP over the
// resulting WebSocket, and prints one JSON object to stdout when the ltoken is
// captured or the run fails:
//
//   {"state":"Success","ltoken":"...","accountName":"..."}
//   {"state":"Failed","detail":"..."}
//
// Exit codes: 0 Success, 1 Failed/timeout, 2 could not start browser.

#include <windows.h>

#include <atomic>
#include <array>
#include <chrono>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "Core/Encoding.hpp"
#include "Core/Error.hpp"
#include "Core/Json.hpp"
#include "Core/Logger.hpp"
#include "Network/HttpClient.hpp"
#include "Network/NetworkUtils.hpp"
#include "Network/TcpSocket.hpp"

using namespace zephyr::core;
using namespace zephyr::net;

namespace fs = std::filesystem;

namespace {

constexpr int kOverallTimeoutMs = 300 * 1000;
constexpr int kHttpTimeoutMs = 5000;
constexpr int kPollIntervalMs = 400;

std::string exeDirectory() {
    wchar_t buf[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return fs::path(buf).parent_path().string();
}

std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), size);
    return out;
}

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), size, nullptr, nullptr);
    return out;
}

// Locate chrome.exe: ZEPHYR_CHROMIUM_PATH (exclusive) else chrome\chrome.exe
// beside this executable (gl_server layout).
fs::path findChrome() {
    if (const char* env = std::getenv("ZEPHYR_CHROMIUM_PATH")) {
        fs::path p(env);
        std::error_code ec;
        if (fs::is_regular_file(p, ec)) return p;
        return {};
    }
    const fs::path beside = fs::path(exeDirectory()) / "chrome" / "chrome.exe";
    std::error_code ec;
    if (fs::is_regular_file(beside, ec)) return beside;
    return {};
}

// Spawn chrome with remote debugging on loopback. Returns process info and the
// pipes we own (caller closes/drains them).
struct ChromeProcess {
    PROCESS_INFORMATION pi{};
    HANDLE outRead = nullptr;
    HANDLE errRead = nullptr;
    bool started = false;
};

bool spawnChrome(const fs::path& chrome, std::string_view startUrl, uint16_t port,
                 fs::path& userDataDir, ChromeProcess& cp) {
    userDataDir = fs::temp_directory_path() / ("zephyr_chrome_" +
        std::to_string(std::hash<std::string>{}(std::string(startUrl))));
    std::error_code ec;
    fs::remove_all(userDataDir, ec);
    fs::create_directories(userDataDir, ec);

    std::wstring args = L"--remote-debugging-address=127.0.0.1 --remote-debugging-port=" +
        std::to_wstring(port) + L" --user-data-dir=\"" + userDataDir.wstring() +
        L"\" --no-first-run --no-default-browser-check --disable-translate " +
        L"--disable-save-password-bubble --disable-single-click-autofill \"" +
        widen(std::string(startUrl)) + L"\"";

    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE oR = nullptr, oW = nullptr, eR = nullptr, eW = nullptr, iR = nullptr, iW = nullptr;
    CreatePipe(&oR, &oW, &sa, 0);
    CreatePipe(&eR, &eW, &sa, 0);
    CreatePipe(&iR, &iW, &sa, 0);

    STARTUPINFOW su = {};
    su.cb = sizeof(su);
    su.dwFlags = STARTF_USESTDHANDLES;
    su.hStdOutput = oW;
    su.hStdError = eW;
    su.hStdInput = iR;

    std::wstring exec = chrome.wstring();
    std::vector<wchar_t> cmd(args.begin(), args.end());
    cmd.push_back(L'\0');

    cp = {};
    const BOOL ok = CreateProcessW(exec.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr, nullptr, &su, &cp.pi);
    CloseHandle(oW);
    CloseHandle(eW);
    CloseHandle(iW);
    CloseHandle(iR);
    if (!ok) {
        CloseHandle(oR);
        CloseHandle(eR);
        return false;
    }
    CloseHandle(cp.pi.hThread);
    cp.outRead = oR;
    cp.errRead = eR;
    cp.started = true;
    return true;
}

void terminateChrome(ChromeProcess& cp) {
    if (cp.pi.hProcess != nullptr) {
        TerminateProcess(cp.pi.hProcess, 1);
        CloseHandle(cp.pi.hProcess);
        cp.pi.hProcess = nullptr;
    }
    if (cp.outRead != nullptr) CloseHandle(cp.outRead);
    if (cp.errRead != nullptr) CloseHandle(cp.errRead);
    cp.started = false;
}

void drainAndIgnore(HANDLE h, std::atomic<bool>& stop) {
    std::vector<uint8_t> buf(4096);
    while (!stop.load()) {
        DWORD avail = 0;
        if (!PeekNamedPipe(h, nullptr, 0, nullptr, &avail, nullptr) || avail == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            if (!GetNamedPipeInfo(h, nullptr, nullptr, nullptr, nullptr)) return;
            continue;
        }
        DWORD read = 0;
        ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr);
    }
}

// One raw HTTP GET to the debug port; returns body (headers stripped).
Result<std::string> httpGetJson(uint16_t port, std::string_view path, int timeoutMs) {
    Result<std::unique_ptr<TcpSocket>> created = TcpSocket::create();
    if (created.hasError()) return created.error();
    SocketOptions options{};
    Status connected = (*created)->connectBlocking(Endpoint{"127.0.0.1", port}, options);
    if (!connected.isOk()) {
        return Error(ErrorCode::SOCKET_CONNECT_FAILED, "debug port refused connection");
    }
    std::string req = "GET " + std::string(path) + " HTTP/1.1\r\nHost: 127.0.0.1:" +
                      std::to_string(port) + "\r\nConnection: close\r\n\r\n";
    Result<size_t> sent = (*created)->sendBlocking(
        std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(req.data()), req.size()), timeoutMs);
    if (sent.hasError() || sent.value() != req.size()) {
        return Error(ErrorCode::SOCKET_CONNECT_FAILED, "debug port did not take request");
    }
    std::string head;
    std::vector<uint8_t> buf(4096);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (head.find("\r\n\r\n") == std::string::npos) {
        if (std::chrono::steady_clock::now() > deadline) {
            return Error(ErrorCode::SOCKET_TIMEOUT, "debug port never answered");
        }
        Result<size_t> read = (*created)->receiveBlocking(buf, timeoutMs);
        if (read.hasError()) return read.error();
        if (read.value() == 0) break;
        head.append(reinterpret_cast<const char*>(buf.data()), read.value());
    }
    size_t headerEnd = head.find("\r\n\r\n");
    if (headerEnd == std::string::npos) {
        return Error(ErrorCode::HTTP_PARSE_ERROR, "debug port did not send headers");
    }
    size_t contentLength = 0;
    size_t clAt = head.find("Content-Length: ");
    if (clAt != std::string::npos) {
        size_t clEnd = head.find("\r\n", clAt);
        contentLength = static_cast<size_t>(std::stoul(head.substr(clAt + 16, clEnd - clAt - 16)));
    }
    std::string body = head.substr(headerEnd + 4);
    while (body.size() < contentLength) {
        if (std::chrono::steady_clock::now() > deadline) break;
        Result<size_t> read = (*created)->receiveBlocking(buf, timeoutMs);
        if (read.hasError() || read.value() == 0) break;
        body.append(reinterpret_cast<const char*>(buf.data()), read.value());
    }
    return body;
}

// ---- Minimal RFC 6455 WebSocket client for CDP over loopback ----

std::vector<uint8_t> makeMask() {
    std::random_device dev;
    return {static_cast<uint8_t>(dev()), static_cast<uint8_t>(dev()),
            static_cast<uint8_t>(dev()), static_cast<uint8_t>(dev())};
}

std::vector<uint8_t> maskFrame(uint8_t opcode, std::string_view payload) {
    std::vector<uint8_t> frame;
    frame.push_back(static_cast<uint8_t>(0x80 | opcode)); // FIN | opcode
    const size_t len = payload.size();
    const std::vector<uint8_t> mask = makeMask();
    if (len <= 125) {
        frame.push_back(static_cast<uint8_t>(0x80 | len));
    } else if (len <= 0xFFFF) {
        frame.push_back(0x80 | 126);
        frame.push_back(static_cast<uint8_t>((len >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(len & 0xFF));
    } else {
        frame.push_back(0x80 | 127);
        for (int sh = 56; sh >= 0; sh -= 8) frame.push_back(static_cast<uint8_t>((len >> sh) & 0xFF));
    }
    frame.insert(frame.end(), mask.begin(), mask.end());
    for (size_t i = 0; i < len; ++i) frame.push_back(static_cast<uint8_t>(payload[i] ^ mask[i % 4]));
    return frame;
}

struct WsFrame {
    bool final = false;
    uint8_t opcode = 0;
    std::string payload;
};

Result<WsFrame> parseFrame(const uint8_t* data, size_t size, size_t* consumed) {
    *consumed = 0;
    if (size < 2) return Error(ErrorCode::PACKET_TRUNCATED, "incomplete frame");
    WsFrame f;
    f.final = (data[0] & 0x80) != 0;
    f.opcode = data[0] & 0x0F;
    const bool masked = (data[1] & 0x80) != 0;
    uint64_t len = data[1] & 0x7F;
    size_t off = 2;
    if (len == 126) {
        if (size < off + 2) return Error(ErrorCode::PACKET_TRUNCATED, "incomplete frame");
        len = (static_cast<uint64_t>(data[off]) << 8) | data[off + 1];
        off += 2;
    } else if (len == 127) {
        if (size < off + 8) return Error(ErrorCode::PACKET_TRUNCATED, "incomplete frame");
        len = 0;
        for (int i = 0; i < 8; ++i) len = (len << 8) | data[off + static_cast<size_t>(i)];
        off += 8;
    }
    if (masked) {
        if (size < off + 4) return Error(ErrorCode::PACKET_TRUNCATED, "incomplete frame");
        off += 4;
    }
    if (size < off + static_cast<size_t>(len)) return Error(ErrorCode::PACKET_TRUNCATED, "incomplete frame");
    f.payload.resize(static_cast<size_t>(len));
    std::array<uint8_t, 4> key = {};
    if (masked) {
        for (int i = 0; i < 4; ++i) key[i] = data[off - 4 + i];
        for (uint64_t i = 0; i < len; ++i) f.payload[static_cast<size_t>(i)] = static_cast<char>(data[off + i] ^ key[i % 4]);
    } else {
        for (uint64_t i = 0; i < len; ++i) f.payload[static_cast<size_t>(i)] = static_cast<char>(data[off + i]);
    }
    *consumed = off + static_cast<size_t>(len);
    return f;
}

class CdpSocket {
public:
    ~CdpSocket() { close(); }
    CdpSocket(const CdpSocket&) = delete;
    CdpSocket& operator=(const CdpSocket&) = delete;

    static Result<std::unique_ptr<CdpSocket>> connect(std::string_view wsUrl, int timeoutMs) {
        Result<ParsedUrl> parsed = parseUrl(std::string(wsUrl), 0);
        if (parsed.hasError()) return parsed.error();
        Endpoint ep{parsed.value().host,
                    static_cast<uint16_t>(parsed.value().port != 0 ? parsed.value().port : 80)};
        Result<std::vector<ResolvedAddress>> addrs = resolve(ep.host, ep.port);
        if (addrs.hasError()) return addrs.error();
        std::unique_ptr<TcpSocket> sock;
        for (const ResolvedAddress& a : addrs.value()) {
            Result<std::unique_ptr<TcpSocket>> c = TcpSocket::create();
            if (c.hasError()) continue;
            Status st = (*c)->connectBlocking(Endpoint{a.address, ep.port});
            if (st.isOk()) { sock = std::move(c.value()); break; }
        }
        if (!sock) return Error(ErrorCode::SOCKET_CONNECT_FAILED, "no debug port address answered");

        std::vector<uint8_t> raw = makeMask();
        std::string key = base64Encode(std::span<const uint8_t>(raw.data(), raw.size()));
        std::string req = "GET " + parsed.value().path + " HTTP/1.1\r\n";
        req += "Host: " + parsed.value().host + "\r\n";
        req += "Upgrade: websocket\r\nConnection: Upgrade\r\n";
        req += "Sec-WebSocket-Key: " + key + "\r\nSec-WebSocket-Version: 13\r\n\r\n";
        Result<size_t> sent = sock->sendBlocking(
            std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(req.data()), req.size()), timeoutMs);
        if (sent.hasError() || sent.value() != req.size()) {
            return Error(ErrorCode::SOCKET_CONNECT_FAILED, "upgrade request not taken");
        }
        std::string reply;
        reply.reserve(256);
        std::vector<uint8_t> buf(4096);
        auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        while (reply.find("\r\n\r\n") == std::string::npos) {
            if (std::chrono::steady_clock::now() > deadline) {
                return Error(ErrorCode::SOCKET_TIMEOUT, "upgrade never answered");
            }
            Result<size_t> read = sock->receiveBlocking(buf, timeoutMs);
            if (read.hasError()) return read.error();
            if (read.value() == 0) return Error(ErrorCode::SOCKET_CLOSED, "closed during upgrade");
            reply.append(reinterpret_cast<const char*>(buf.data()), read.value());
        }
        if (reply.find(" 101 ") == std::string::npos) {
            return Error(ErrorCode::SOCKET_CONNECT_FAILED, "upgrade refused");
        }
        return std::unique_ptr<CdpSocket>(new CdpSocket(std::move(sock)));
    }

    Result<size_t> sendText(std::string_view payload) {
        const std::vector<uint8_t> frame = maskFrame(0x1, payload);
        Result<size_t> sent = socket_->sendBlocking(std::span<const uint8_t>(frame.data(), frame.size()), 10000);
        if (sent.hasError()) return sent.error();
        if (sent.value() != frame.size()) return Error(ErrorCode::SOCKET_CLOSED, "partial frame write");
        return sent.value();
    }

    Result<std::string> receiveText(int timeoutMs) {
        std::string assembled;
        std::vector<uint8_t> buf(4096);
        std::vector<uint8_t> pending;
        for (;;) {
            size_t consumed = 0;
            Result<WsFrame> fr = parseFrame(pending.data(), pending.size(), &consumed);
            if (fr.hasValue()) {
                pending.erase(pending.begin(), pending.begin() + static_cast<ptrdiff_t>(consumed));
                const WsFrame& m = fr.value();
                if (m.opcode == 0x8) { close(); return Error(ErrorCode::SOCKET_CLOSED, "browser closed"); }
                if (m.opcode == 0x9) { sendFrame(0xA, m.payload); continue; }
                if (m.opcode != 0x1 && m.opcode != 0x0) continue;
                assembled += m.payload;
                if (m.final) return assembled;
                continue;
            }
            if (fr.error().code() == ErrorCode::PACKET_TRUNCATED) {
                Result<size_t> read = socket_->receiveBlocking(buf, timeoutMs);
                if (read.hasError()) return read.error();
                if (read.value() == 0) { close(); return Error(ErrorCode::SOCKET_CLOSED, "browser closed"); }
                pending.insert(pending.end(), buf.begin(), buf.begin() + read.value());
                continue;
            }
            return fr.error();
        }
    }

    void close() {
        if (socket_) { socket_->close(); socket_.reset(); }
    }

private:
    explicit CdpSocket(std::unique_ptr<TcpSocket> socket) : socket_(std::move(socket)) {}
    void sendFrame(uint8_t opcode, std::string_view payload) {
        std::vector<uint8_t> f = maskFrame(opcode, payload);
        (void)socket_->sendBlocking(std::span<const uint8_t>(f.data(), f.size()), 5000);
    }
    std::unique_ptr<TcpSocket> socket_;
};

Result<JsonValue> cdpCall(CdpSocket& ws, std::string_view method, std::string_view params,
                          int requestId, int timeoutMs, std::string_view sessionId = {}) {
    std::string payload = "{\"id\":" + std::to_string(requestId) + ",\"method\":\"" + std::string(method) +
                          "\",\"params\":" + std::string(params) + "}";
    if (!sessionId.empty()) {
        payload.insert(payload.size() - 1, ",\"sessionId\":\"" + std::string(sessionId) + "\"");
    }
    Result<size_t> sent = ws.sendText(payload);
    if (sent.hasError()) return sent.error();
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (std::chrono::steady_clock::now() < deadline) {
        Result<std::string> text = ws.receiveText(timeoutMs);
        if (text.hasError()) return text.error();
        Result<JsonValue> parsed = JsonValue::parse(text.value());
        if (parsed.hasError()) continue;
        const JsonValue& reply = parsed.value();
        if (reply.getInt("id") == requestId) {
            if (reply.contains("error")) {
                return Error(ErrorCode::PACKET_PARSE_ERROR,
                             "CDP " + std::string(method) + " failed: " +
                             reply["error"].getString("message"));
            }
            return reply["result"];
        }
    }
    return Error(ErrorCode::SOCKET_TIMEOUT, "no CDP reply for " + std::string(method));
}

Result<std::string> evaluateJs(CdpSocket& ws, std::string_view script, int& nextId, int timeoutMs,
                               std::string_view sessionId = {}) {
    std::string escaped;
    escaped.reserve(script.size());
    for (char c : script) {
        if (c == '"') escaped += "\\\"";
        else if (c == '\\') escaped += "\\\\";
        else if (c == '\n') escaped += "\\n";
        else if (c == '\r') escaped += "\\r";
        else if (c == '\t') escaped += "\\t";
        else escaped.push_back(c);
    }
    std::string params = "{\"expression\":\"" + escaped + "\",\"returnByValue\":true}";
    Result<JsonValue> result = cdpCall(ws, "Runtime.evaluate", params, nextId++, timeoutMs, sessionId);
    if (result.hasError()) return result.error();
    const JsonValue& value = result.value()["result"]["value"];
    return value.asString();
}

std::string jsonEscape(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

std::string narrowString(const std::wstring& w) { return narrow(w); }

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    std::string startUrl, email, newAccountName;
    for (int i = 1; i < argc; ++i) {
        std::string_view a = narrowString(argv[i]);
        if (a == "--url" && i + 1 < argc) startUrl = narrowString(argv[++i]);
        else if (a == "--email" && i + 1 < argc) email = narrowString(argv[++i]);
        else if (a == "--name" && i + 1 < argc) newAccountName = narrowString(argv[++i]);
    }

    fs::path chrome = findChrome();
    if (chrome.empty()) {
        std::cout << "{\"state\":\"Failed\",\"detail\":\"no Chromium or Edge browser was found on this machine\"}\n";
        return 2;
    }

    ChromeProcess cp;
    fs::path userDataDir;
    uint16_t port = 0;
    {
        Result<uint16_t> p = findFreePort("127.0.0.1");
        port = p.hasValue() ? p.value() : 9222;
    }
    if (!spawnChrome(chrome, startUrl, port, userDataDir, cp)) {
        std::cout << "{\"state\":\"Failed\",\"detail\":\"the browser could not be started\"}\n";
        return 2;
    }

    std::atomic<bool> stopDrain{false};
    std::thread outDrain(drainAndIgnore, cp.outRead, std::ref(stopDrain));
    std::thread errDrain(drainAndIgnore, cp.errRead, std::ref(stopDrain));
    outDrain.detach();
    errDrain.detach();

    int resultCode = 1;
    std::string resultJson;

    auto finish = [&](std::string state, std::string ltoken, std::string detail, std::string accountName) {
        std::ostringstream os;
        os << "{\"state\":\"" << jsonEscape(state) << "\"";
        if (!ltoken.empty()) os << ",\"ltoken\":\"" << jsonEscape(ltoken) << "\"";
        if (!accountName.empty()) os << ",\"accountName\":\"" << jsonEscape(accountName) << "\"";
        if (!detail.empty()) os << ",\"detail\":\"" << jsonEscape(detail) << "\"";
        os << "}\n";
        resultJson = os.str();
        resultCode = (state == "Success") ? 0 : 1;
    };

    // Wait for /json/version.
    std::string versionBody;
    bool gotEndpoint = false;
    auto overallDeadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(kOverallTimeoutMs);
    while (std::chrono::steady_clock::now() < overallDeadline) {
        DWORD ec = 0;
        if (cp.pi.hProcess != nullptr &&
            GetExitCodeProcess(cp.pi.hProcess, &ec) && ec != STILL_ACTIVE) {
            finish("Failed", {}, "the browser exited before the debugger opened", {});
            break;
        }
        Result<std::string> body = httpGetJson(port, "/json/version", kHttpTimeoutMs);
        if (body.hasValue()) { versionBody = body.value(); gotEndpoint = true; break; }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
    }
    if (gotEndpoint) {
        Result<JsonValue> version = JsonValue::parse(versionBody);
        if (version.hasValue()) {
            std::string wsUrl = version.value()["webSocketDebuggerUrl"].asString();
            if (!wsUrl.empty()) {
                Result<std::unique_ptr<CdpSocket>> ws = CdpSocket::connect(wsUrl, 10000);
                if (ws.hasValue()) {
                    int nextId = 1;
                    std::this_thread::sleep_for(std::chrono::seconds(2));

                    // Auto-attach to page targets so we get a sessionId for
                    // page-scoped CDP domains (Network, Runtime, …).
                    Result<JsonValue> autoAttach = cdpCall(*ws.value(), "Target.setAutoAttach",
                        "{\"autoAttach\":true,\"waitForDebugger\":false,\"flatten\":true}",
                        nextId++, 10000);
                    if (!autoAttach.hasValue()) {
                        finish("Failed", {}, std::string("could not set auto-attach: ") +
                            std::string(autoAttach.error().message()), {});
                        ws.value()->close();
                        goto done;
                    }

                    // Find the page target and attach to it.
                    std::string sessionId;
                    bool gotSession = false;
                    while (std::chrono::steady_clock::now() < overallDeadline && !gotSession) {
                        Result<JsonValue> targets = cdpCall(*ws.value(), "Target.getTargets", "{}",
                                                            nextId++, 5000);
                        if (targets.hasValue() && targets.value()["targetInfos"].isArray()) {
                            for (const JsonValue& info : targets.value()["targetInfos"].asArray()) {
                                if (info.getString("type") == "page") {
                                    std::string targetId = info.getString("targetId");
                                    if (!targetId.empty()) {
                                        Result<JsonValue> attached = cdpCall(*ws.value(),
                                            "Target.attachToTarget",
                                            "{\"targetId\":\"" + targetId + "\",\"flatten\":true}",
                                            nextId++, 5000);
                                        if (attached.hasValue()) {
                                            sessionId = attached.value()["sessionId"].asString();
                                            if (!sessionId.empty()) {
                                                gotSession = true;
                                                break;
                                            }
                                        }
                                    }
                                }
                            }
                        }
                        if (!gotSession) std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    }
                    if (!gotSession) {
                        finish("Failed", {}, "could not attach to a page target", {});
                        ws.value()->close();
                        goto done;
                    }

                    // Network.enable is optional for cookie reading; proceed even if it fails.
                    cdpCall(*ws.value(), "Network.enable", "{}", nextId++, 10000, sessionId);

                    std::string accountName;
                    bool nameSubmitted = false;
                    while (std::chrono::steady_clock::now() < overallDeadline) {
                        // Read ltoken via document.cookie on the page session.
                        Result<std::string> cookieJs = evaluateJs(*ws.value(),
                            "document.cookie", nextId, 5000, sessionId);
                        if (cookieJs.hasValue()) {
                            std::string cookies = cookieJs.value();
                            size_t pos = 0;
                            while ((pos = cookies.find("ltoken=", pos)) != std::string::npos) {
                                size_t end = cookies.find(';', pos);
                                if (end == std::string::npos) end = cookies.size();
                                std::string token = cookies.substr(pos + 7, end - pos - 7);
                                if (!token.empty()) {
                                    finish("Success", token, {}, accountName);
                                    goto done;
                                }
                                pos = end + 1;
                            }
                        }
                        Result<JsonValue> targets = cdpCall(*ws.value(), "Target.getTargets", "{}",
                                                            nextId++, 5000);
                        std::string pageUrl;
                        if (targets.hasValue() && targets.value()["targetInfos"].isArray()) {
                            for (const JsonValue& info : targets.value()["targetInfos"].asArray()) {
                                if (info.getString("type") == "page") {
                                    pageUrl = info.getString("url");
                                    break;
                                }
                            }
                        }
                        bool emailTyped = false;
                        if (!pageUrl.empty()) {
                            if (pageUrl.find("accounts.google.com") != std::string::npos) {
                                if (!email.empty() && !emailTyped) {
                                    std::string script =
                                        "var SYLPHE_EMAIL=\"" + jsonEscape(email) + "\";\n" +
                                        "(function(){"
                                        "var input=document.querySelector('input[type=email]')"
                                        "||document.querySelector('input[name=identifier]')"
                                        "||document.querySelector('input[type=text]');"
                                        "if(!input){return 'noinput';}"
                                        "if(input.value){return 'filled';}"
                                        "var text=SYLPHE_EMAIL;if(!text){return 'noinput';}"
                                        "input.focus();var i=0;function tick(){"
                                        "if(i>=text.length){return;}"
                                        "var ch=text.charAt(i++);var done=false;"
                                        "try{done=document.execCommand('insertText',false,ch);}catch(e){done=false;}"
                                        "if(!done){input.value+=ch;"
                                        "try{input.dispatchEvent(new Event('input',{bubbles:true}));}catch(e){}}"
                                        "try{input.setSelectionRange(input.value.length,input.value.length);}catch(e){}"
                                        "var delay=35+Math.floor(Math.random()*95);"
                                        "if(ch==='@'||ch==='.'){delay+=120+Math.floor(Math.random()*180);}"
                                        "setTimeout(tick,delay);}"
                                        "setTimeout(tick,250+Math.random()*350);return 'typing';"
                                        "})()";
                                    Result<std::string> out = evaluateJs(*ws.value(), script, nextId,
                                                                           5000, sessionId);
                                    if (out.hasValue() && (out.value() == "typing" || out.value() == "filled")) {
                                        emailTyped = true;
                                    }
                                }
                            } else if (pageUrl.find("growtopiagame.com") != std::string::npos &&
                                       pageUrl.find("/player/growid/logon-name/") != std::string::npos &&
                                       pageUrl.find("/logon-name/validate/") == std::string::npos) {
                                if (!newAccountName.empty() && !nameSubmitted) {
                                    nameSubmitted = true;
                                    std::string script = "(function(){"
                                        "var f=document.getElementById('loginForm')"
                                        "||document.querySelector('form[action*=\"logon-name\"]')"
                                        "||document.getElementsByTagName('form')[0];"
                                        "if(!f){return 'noform';}"
                                        "var e=document.getElementById('login-name')||document.querySelector('input[name=logonName]');"
                                        "if(!e){e=f.querySelector('input[type=text],input:not([type])');}"
                                        "if(!e){return 'noinput';}"
                                        "e.value=\"" + jsonEscape(newAccountName) + "\";"
                                        "f.submit();return 'submitted';"
                                        "})()";
                                    Result<std::string> out = evaluateJs(*ws.value(), script, nextId,
                                                                           5000, sessionId);
                                    if (out.hasValue() && out.value() == "submitted") {
                                        accountName = newAccountName;
                                    }
                                }
                            }
                        }
                        std::this_thread::sleep_for(std::chrono::milliseconds(kPollIntervalMs));
                    }
                    finish("Failed", {}, "the sign-in timed out without a token", accountName);
                    ws.value()->close();
                } else {
                    finish("Failed", {}, std::string("could not attach to the browser's debugger: ") + std::string(ws.error().message()), {});
                }
            } else {
                finish("Failed", {}, "the browser's debugger gave no socket address", {});
            }
        } else {
            finish("Failed", {}, "the browser's debugger reply could not be parsed", {});
        }
    } else {
        finish("Failed", {}, "the browser's debugger did not become reachable", {});
    }

done:
    terminateChrome(cp);
    stopDrain.store(true);
    std::cout << resultJson;
    return resultCode;
}
