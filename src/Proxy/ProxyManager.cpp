#include "Proxy/ProxyManager.hpp"

#include "Core/Logger.hpp"
#include "Core/Storage.hpp"
#include "Network/NetworkUtils.hpp"

namespace sylphie::proxy {

using core::Error;
using core::ErrorCode;
using core::Status;

namespace {
constexpr const char* kSubsystem = "proxy";
}

ProxyManager::ProxyManager(core::EventBus* bus, core::Config* config,
                           const std::string& certificateDirectory)
    : bus_(bus), config_(config) {
    capture_ = std::make_unique<PacketInterceptor>();
    filter_ = std::make_unique<PacketFilter>();
    redirects_ = std::make_unique<HostRedirector>();
    connections_ = std::make_unique<ConnectionManager>();
    mitm_ = std::make_unique<MitmManager>(certificateDirectory);
    tcp_ = std::make_unique<TcpProxy>(capture_.get(), filter_.get(), redirects_.get(),
                                      connections_.get(), bus);
    http_ = std::make_unique<HttpProxy>(capture_.get(), filter_.get(), redirects_.get(),
                                        connections_.get(), bus);
    https_ = std::make_unique<HttpsProxy>(capture_.get(), filter_.get(), redirects_.get(),
                                          connections_.get(), mitm_.get(), bus);

    capture_->setFilter(filter_.get());
    if (config != nullptr) {
        applyConfig(*config);
    }
}

ProxyManager::~ProxyManager() { stopAll(); }

void ProxyManager::applyConfig(const core::Config& config) {
    CaptureLimits limits;
    limits.retention = static_cast<size_t>(config.getInt("proxy.packet_retention", 10000));
    limits.captureRaw = config.getBool("advanced.packet_capture_raw", true);
    limits.captureDecoded = config.getBool("proxy.capture_packets", true);
    capture_->setLimits(limits);
    capture_->setEnabled(config.getBool("proxy.capture_packets", true));

    tcpSettings_.bindAddress = config.getString("proxy.http_host", "127.0.0.1");
    tcpSettings_.port = static_cast<uint16_t>(config.getInt("proxy.tcp_port", 18081));
    tcpSettings_.upstreamHost = config.getString("proxy.tcp_upstream_host", "");
    tcpSettings_.upstreamPort = static_cast<uint16_t>(config.getInt("proxy.tcp_upstream_port", 1701));
    tcpSettings_.enabled = config.getBool("proxy.tcp_enabled", false);
    tcp_->setSettings(tcpSettings_);

    httpSettings_.bindAddress = config.getString("proxy.http_host", "127.0.0.1");
    httpSettings_.port = static_cast<uint16_t>(config.getInt("proxy.http_port", 18080));
    httpSettings_.enabled = config.getBool("proxy.http_enabled", true);
    http_->setSettings(httpSettings_);

    httpsSettings_.bindAddress = config.getString("proxy.http_host", "127.0.0.1");
    httpsSettings_.port = static_cast<uint16_t>(config.getInt("proxy.https_port", 18443));
    httpsSettings_.enabled = config.getBool("proxy.https_enabled", false);
    https_->setSettings(httpsSettings_);

    const std::vector<std::string> hosts = net::splitList(config.getString("proxy.mitm_hosts", ""));
    if (config.getBool("proxy.mitm_enabled", false)) {
        const Status status = mitm_->ensureAuthority();
        if (status.isOk()) {
            mitm_->setEnabled(true, hosts);
        } else {
            LUM_ERROR(kSubsystem, "cannot prepare TLS interception: %s",
                      status.error().toString().c_str());
        }
    } else {
        mitm_->setEnabled(false, hosts);
    }
    mitmEnabled_.store(mitm_->enabled());
}

Status ProxyManager::start() {
    Status result = Status::ok();
    if (httpSettings_.enabled) {
        const Status status = startHttp();
        if (!status.isOk()) {
            result = status;
        }
    }
    if (tcpSettings_.enabled) {
        const Status status = startTcp();
        if (!status.isOk()) {
            result = status;
        }
    }
    if (httpsSettings_.enabled) {
        const Status status = startHttps();
        if (!status.isOk()) {
            result = status;
        }
    }
    return result;
}

Status ProxyManager::startTcp() {
    const Status status = tcp_->start();
    if (status.isOk()) {
        tcpSettings_.port = tcp_->boundPort();
    }
    return status;
}

Status ProxyManager::startHttp() {
    const Status status = http_->start();
    if (status.isOk()) {
        httpSettings_.port = http_->boundPort();
    }
    return status;
}

Status ProxyManager::startHttps() {
    if (mitmEnabled_.load()) {
        const Status authority = mitm_->ensureAuthority();
        if (!authority.isOk()) {
            return authority;
        }
    }
    const Status status = https_->start();
    if (status.isOk()) {
        httpsSettings_.port = https_->boundPort();
    }
    return status;
}

void ProxyManager::stop() { stopAll(); }

void ProxyManager::stopAll() {
    tcp_->stop();
    http_->stop();
    https_->stop();
    connections_->closeAll();
    if (bus_ != nullptr) {
        bus_->publish(std::make_shared<core::StatusEvent>("proxy", "stopped"));
    }
}

bool ProxyManager::running() const {
    return tcp_->running() || http_->running() || https_->running();
}

ProxyRuntimeStatus ProxyManager::status() const {
    ProxyRuntimeStatus status;
    status.tcpRunning = tcp_->running();
    status.httpRunning = http_->running();
    status.httpsRunning = https_->running();
    status.tcpPort = tcp_->boundPort();
    status.httpPort = http_->boundPort();
    status.httpsPort = https_->boundPort();
    status.activeConnections = connections_->activeCount();
    status.packetsCaptured = capture_->totalCaptured();
    status.packetsDropped = capture_->totalDropped();
    status.packetsPerSecond = capture_->packetsPerSecond();

    const MitmStatus mitmStatus = mitm_->status();
    status.mitmEnabled = mitmStatus.enabled;
    status.caReady = mitmStatus.caReady;
    status.issuedCertificates = mitmStatus.issuedCertificates;
    return status;
}

Status ProxyManager::saveTo(core::Config& config) const {
    config.setBool("proxy.http_enabled", http_->running());
    config.setInt("proxy.http_port", http_->boundPort() != 0 ? http_->boundPort()
                                                             : static_cast<int64_t>(httpSettings_.port));
    config.setBool("proxy.https_enabled", https_->running());
    config.setInt("proxy.https_port", https_->boundPort() != 0 ? https_->boundPort()
                                                               : static_cast<int64_t>(httpsSettings_.port));
    config.setBool("proxy.tcp_enabled", tcp_->running());
    config.setInt("proxy.tcp_port", tcp_->boundPort() != 0 ? tcp_->boundPort()
                                                           : static_cast<int64_t>(tcpSettings_.port));
    config.setString("proxy.tcp_upstream_host", tcpSettings_.upstreamHost);
    config.setInt("proxy.tcp_upstream_port", tcpSettings_.upstreamPort);
    config.setInt("proxy.packet_retention", static_cast<int64_t>(capture_->limits().retention));
    config.setBool("proxy.mitm_enabled", mitm_->enabled());
    return Status::ok();
}

void ProxyManager::tick() { capture_->updateRate(); }

core::JsonValue ProxyManager::toJson() const {
    const ProxyRuntimeStatus status = this->status();
    core::JsonValue root = core::JsonValue::object();
    root.set("tcp", status.tcpRunning);
    root.set("http", status.httpRunning);
    root.set("https", status.httpsRunning);
    root.set("packets", static_cast<int64_t>(status.packetsCaptured));
    root.set("dropped", static_cast<int64_t>(status.packetsDropped));
    root.set("connections", connections_->toJson());
    root.set("capture", capture_->statsJson());
    root.set("filters", filter_->toJson());
    root.set("redirects", redirects_->toJson());
    return root;
}

} // namespace sylphie::proxy
