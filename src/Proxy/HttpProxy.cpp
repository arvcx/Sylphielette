#include "Proxy/HttpProxy.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <sstream>

#if defined(_WIN32)
#define strncasecmp _strnicmp
#else
#include <strings.h>
#endif

#include "Core/Logger.hpp"
#include "Network/NetworkUtils.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Result;
using core::Status;

namespace {

constexpr const char* kSubsystem = "proxy.http";
constexpr size_t kMaxHeadBytes = 64 * 1024;
constexpr size_t kMaxLogEntries = 500;

std::string nowText() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
    std::tm tmValue{};
#if defined(_WIN32)
    localtime_s(&tmValue, &seconds);
#else
    localtime_r(&seconds, &tmValue);
#endif
    char buffer[32] = {};
    std::strftime(buffer, sizeof(buffer), "%H:%M:%S", &tmValue);
    return buffer;
}

} // namespace

HttpProxy::HttpProxy(PacketInterceptor* capture, PacketFilter* filter, HostRedirector* redirects,
                     ConnectionManager* connections, core::EventBus* bus)
    : capture_(capture), filter_(filter), redirects_(redirects), connections_(connections), bus_(bus) {}

HttpProxy::~HttpProxy() { stop(); }

Status HttpProxy::start() {
    if (running_.exchange(true)) {
        return Error(ErrorCode::ALREADY_RUNNING, "HTTP proxy is already running");
    }

    listener_ = std::make_unique<net::TcpSocket>();
    Status status = listener_->listen(settings_.bindAddress, settings_.port);
    if (!status.isOk()) {
        running_.store(false);
        LUM_ERROR(kSubsystem, "cannot bind %s:%u: %s", settings_.bindAddress.c_str(), settings_.port,
                  status.error().toString().c_str());
        if (bus_ != nullptr) {
            bus_->publish(std::make_shared<core::ErrorEvent>(status.error(), "proxy.http"));
        }
        return status;
    }

    boundPort_.store(listener_->localPort());
    if (settings_.port == 0) {
        settings_.port = boundPort_.load();
    }
    LUM_INFO(kSubsystem, "HTTP proxy listening on %s:%u", settings_.bindAddress.c_str(),
             boundPort_.load());

    thread_ = std::thread([this] {
        reactor_.addTimer(10, 10, [this] { onAccept(); });
        reactor_.run();
    });

    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("proxy.http", "running"));
    }
    return Status::ok();
}

void HttpProxy::stop() {
    if (!running_.exchange(false)) {
        return;
    }
    reactor_.stop();
    if (thread_.joinable()) {
        thread_.join();
    }
    reactor_.cancelAll();
    if (listener_) {
        listener_->close();
        listener_.reset();
    }
    // Join the client workers before returning. Each one reads capture_, filter_
    // and connections_ through `this`, so a worker outliving the proxy is a
    // use-after-free, and ProxyManager's destructor deletes this object.
    //
    // The join is bounded rather than guaranteed-immediate: a worker blocked on
    // receiveBlocking returns on its own timeout, and ProxyManager's closeAll
    // closes the sockets first, which is what makes it quick in practice.
    {
        std::vector<std::thread> workers;
        {
            const std::lock_guard lock(workerMutex_);
            workers.swap(workers_);
        }
        for (std::thread& worker : workers) {
            if (worker.joinable()) {
                worker.join();
            }
        }
    }
    boundPort_.store(0);
    LUM_INFO(kSubsystem, "HTTP proxy stopped");
    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("proxy.http", "stopped"));
    }
}

void HttpProxy::onAccept() {
    if (!listener_) {
        return;
    }
    for (;;) {
        Result<net::TcpSocketPtr> accepted = listener_->accept();
        if (accepted.hasError() || !accepted.value()) {
            return;
        }
        auto client = std::move(accepted.value());
        const uint64_t id =
            connections_ != nullptr ? connections_->open(net::Endpoint{client->peerDescription(), 0}, "HTTP")
                                    : 0;
        // Shared, not unique: handleClient hands the socket to the upstream
        // connection thread, and two owners is what lets both close it.
        std::shared_ptr<net::TcpSocket> session(client.release());
        auto worker = std::thread([this, id, session] { handleClient(id, session); });
        // Tracked rather than detached: see workers_ in the header.
        const std::lock_guard lock(workerMutex_);
        workers_.push_back(std::move(worker));
    }
}

void HttpProxy::handleClient(uint64_t connectionId, std::shared_ptr<net::TcpSocket> client) {
    if (!client) {
        return;
    }
    std::string head;
    std::array<uint8_t, 4096> buffer{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);

    while (head.find("\r\n\r\n") == std::string::npos && head.size() < kMaxHeadBytes) {
        if (std::chrono::steady_clock::now() > deadline) {
            if (connections_ != nullptr) {
                connections_->close(connectionId, "header timeout");
            }
            return;
        }
        // The accepted socket inherits the non blocking flag from the
        // listener, so wait for the header instead of treating EAGAIN as EOF.
        Result<size_t> read = client->receiveBlocking(buffer, 1000);
        if (read.hasError()) {
            if (connections_ != nullptr) {
                connections_->close(connectionId, read.error().toString());
            }
            return;
        }
        if (read.value() == 0) {
            if (head.empty()) {
                return;
            }
            break;
        }
        head.append(reinterpret_cast<const char*>(buffer.data()), read.value());
    }

    handleRequest(connectionId, head, client);
}

void HttpProxy::handleRequest(uint64_t connectionId, const std::string& head,
                              std::shared_ptr<net::TcpSocket> client) {
    std::istringstream stream(head);
    std::string requestLine;
    std::getline(stream, requestLine);
    if (!requestLine.empty() && requestLine.back() == '\r') {
        requestLine.pop_back();
    }

    HttpRequestRecord record;
    record.id = nextRequestId_.fetch_add(1);
    record.connectionId = connectionId;
    record.timestamp = nowText();
    record.requestBytes = head.size();

    std::istringstream parts(requestLine);
    std::string method;
    std::string target;
    std::string version;
    parts >> method >> target >> version;
    record.method = method;

    if (target.rfind("http://", 0) == 0 || target.rfind("https://", 0) == 0) {
        Result<net::ParsedUrl> parsed = net::parseUrl(target);
        if (parsed.hasError()) {
            record.failed = true;
            record.error = parsed.error().toString();
        } else {
            record.host = parsed.value().host;
            record.port = parsed.value().port;
            record.url = target;
        }
    } else {
        // Origin form: the Host header carries the target.
        std::string line;
        while (std::getline(stream, line)) {
            if (line.size() > 6 && strncasecmp(line.c_str(), "Host:", 5) == 0) {
                std::string host = line.substr(5);
                while (!host.empty() && std::isspace(static_cast<unsigned char>(host.front()))) {
                    host.erase(host.begin());
                }
                Result<net::Endpoint> endpoint = net::parseEndpoint(host, 80);
                if (!endpoint.hasError()) {
                    record.host = endpoint.value().host;
                    record.port = endpoint.value().port;
                }
                break;
            }
        }
        record.url = target;
    }

    // Upstream servers expect the origin form ("/path"); a client that used the
    // absolute form ("http://host/path") has to be rewritten or the origin
    // answers 404/400.
    std::string path = target;
    if (target.rfind("http://", 0) == 0 || target.rfind("https://", 0) == 0) {
        Result<net::ParsedUrl> parsed = net::parseUrl(target);
        if (!parsed.hasError()) {
            const net::ParsedUrl& url = parsed.value();
            path = url.path.empty() ? "/" : url.path;
            if (!url.query.empty()) {
                path += '?' + url.query;
            }
        }
    }

    const bool secure = target.rfind("https://", 0) == 0;
    if (secure) {
        // TLS requests belong to the HTTPS proxy listener.
        record.failed = true;
        record.error = "https request received on the plain HTTP listener";
    }

    if (capture_ != nullptr && capture_->enabled()) {
        const auto bytes = std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(head.data()), head.size());
        capture_->record(Direction::ClientToServer, connectionId, record.host, 0, "HTTP", method,
                         head.size(), requestLine, bytes);
    }

    if (record.host.empty()) {
        const std::string response =
            "HTTP/1.1 400 Bad Request\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        static_cast<void>(client->sendBlocking(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(response.data()), response.size()), 5000));
        client->close();
        record.failed = true;
        record.error = "no target host";
        ++failureCount_;
    } else {
        net::Endpoint upstream{record.host, record.port};
        if (redirects_ != nullptr) {
            upstream = redirects_->effectiveTarget(upstream);
        }
        if (connections_ != nullptr) {
            static_cast<void>(connections_->setUpstream(connectionId, upstream, false));
        }

        // Forward the request and stream the response back through the socket.
        auto upstreamSocket = std::make_unique<net::TcpSocket>();
        net::SocketOptions options;
        options.connectTimeoutMs = 10000;
        Status status = upstreamSocket->connectBlocking(upstream, options);
        if (!status.isOk()) {
            record.failed = true;
            record.error = status.error().toString();
            ++failureCount_;
        } else {
            std::string request;
            if (method.empty() || version.empty()) {
                requestLine = "GET " + (path.empty() ? std::string("/") : path) + " HTTP/1.1";
            } else {
                requestLine = method + " " + (path.empty() ? std::string("/") : path) + " " + version;
            }
            request = requestLine;
            request += "\r\nConnection: close\r\n";
            std::string line;
            while (std::getline(stream, line)) {
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                if (line.size() > 6 && strncasecmp(line.c_str(), "Proxy-Connection:", 16) == 0) {
                    continue;
                }
                if (line.size() > 6 && strncasecmp(line.c_str(), "Connection:", 11) == 0) {
                    continue;
                }
                if (line.empty()) {
                    break;
                }
                request += line + "\r\n";
            }
            request += "\r\n";

            const auto requestBytes = std::span<const uint8_t>(
                reinterpret_cast<const uint8_t*>(request.data()), request.size());
            Result<size_t> upstreamSent = upstreamSocket->sendBlocking(requestBytes, 10000);
            const size_t written =
                upstreamSent.hasError() ? 0u : upstreamSent.value();
            if (upstreamSent.hasError()) {
                record.failed = true;
                record.error = upstreamSent.error().toString();
            }

            // Read the response with a framing aware loop: honour
            // Content-Length and chunked so a keep-alive upstream does not
            // stall us for the full idle timeout.
            std::string response;
            std::array<uint8_t, 8192> buffer{};
            const auto responseDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            bool headersComplete = false;
            size_t headerEnd = 0;
            size_t expectedBody = 0;
            bool chunked = false;

            while (std::chrono::steady_clock::now() < responseDeadline) {
                if (!headersComplete) {
                    headerEnd = response.find("\r\n\r\n");
                    if (headerEnd != std::string::npos) {
                        headersComplete = true;
                        const std::string headerBlock = response.substr(0, headerEnd);
                        std::istringstream headerStream(headerBlock);
                        std::string headerLine;
                        while (std::getline(headerStream, headerLine)) {
                            if (!headerLine.empty() && headerLine.back() == '\r') {
                                headerLine.pop_back();
                            }
                            if (line.size() > 15 && strncasecmp(line.c_str(), "Content-Length:", 14) == 0) {
                                expectedBody = static_cast<size_t>(std::strtoull(line.c_str() + 14, nullptr, 10));
                            } else if (line.size() > 18 &&
                                       strncasecmp(line.c_str(), "Transfer-Encoding:", 17) == 0) {
                                std::string value = line.substr(17);
                                while (!value.empty() && std::isspace(static_cast<unsigned char>(value.front()))) {
                                    value.erase(value.begin());
                                }
                                chunked = value.find("chunked") != std::string::npos;
                            }
                        }
                    }
                } else {
                    const size_t headerSize = headerEnd + 4;
                    const size_t bodyBytes = response.size() - headerSize;
                    if (!chunked && expectedBody > 0 && bodyBytes >= expectedBody) {
                        break;
                    }
                    if (chunked && response.find("0\r\n\r\n", headerSize) != std::string::npos) {
                        break;
                    }
                }

                Result<size_t> read = upstreamSocket->receiveBlocking(buffer, 5000);
                if (read.hasError()) {
                    if (read.error().code() != ErrorCode::SOCKET_TIMEOUT) {
                        record.failed = true;
                        record.error = read.error().toString();
                    }
                    break;
                }
                if (read.value() == 0) {
                    break;
                }
                response.append(reinterpret_cast<const char*>(buffer.data()), read.value());
                if (response.size() > 64u * 1024u * 1024u) {
                    record.failed = true;
                    record.error = "response exceeded the 64 MiB limit";
                    break;
                }
            }
            record.responseBytes = response.size();
            if (response.rfind("HTTP/1.", 0) == 0) {
                record.statusCode = std::atoi(response.c_str() + 9);
            }

            if (capture_ != nullptr && capture_->enabled() && !response.empty()) {
                capture_->record(Direction::ServerToClient, connectionId, record.host, 0, "HTTP",
                                 "response", response.size(),
                                 "HTTP " + std::to_string(record.statusCode),
                                 std::span<const uint8_t>(
                                     reinterpret_cast<const uint8_t*>(response.data()), response.size()));
            }

            const std::span<const uint8_t> responseBytes(
                reinterpret_cast<const uint8_t*>(response.data()), response.size());
            Result<size_t> pushed = client->sendBlocking(responseBytes, 10000);
            const size_t sent = pushed.hasError() ? 0u : pushed.value();
            if (pushed.hasError()) {
                record.failed = true;
                record.error = pushed.error().toString();
            }
            if (connections_ != nullptr) {
                connections_->count(connectionId, true, sent);
                connections_->count(connectionId, false, written);
            }
        }
        client->close();
    }

    if (connections_ != nullptr) {
        connections_->close(connectionId, record.error);
    }
    ++requestCount_;
    if (record.failed) {
        ++failureCount_;
    }

    {
        std::lock_guard lock(logMutex_);
        log_.push_back(record);
        while (log_.size() > kMaxLogEntries) {
            log_.erase(log_.begin());
        }
    }
}

std::vector<HttpRequestRecord> HttpProxy::log(size_t limit) const {
    std::lock_guard lock(logMutex_);
    std::vector<HttpRequestRecord> out;
    const size_t count = limit == 0 || limit > log_.size() ? log_.size() : limit;
    for (auto it = log_.rbegin(); it != log_.rend() && out.size() < count; ++it) {
        out.push_back(*it);
    }
    return out;
}

void HttpProxy::clearLog() {
    std::lock_guard lock(logMutex_);
    log_.clear();
}

} // namespace sylphie::proxy
