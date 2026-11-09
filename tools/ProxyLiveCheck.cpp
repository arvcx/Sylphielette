#include <winsock2.h>
#include <ws2tcpip.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <thread>

#include "Bot/GrowtopiaAuthenticator.hpp"
#include "Core/Json.hpp"
#include "Core/Storage.hpp"
#include "Network/EnetSocket.hpp"
#include "Network/Socks5UdpRelay.hpp"

int main() {
    using namespace zephyr;
    const core::Storage storage(core::Storage::defaultRoot());
    const auto config = core::JsonValue::parseFile(storage.path("config/zephyr.json"));
    if (config.hasError()) {
        std::cerr << "config: " << config.error().toString() << '\n';
        return 1;
    }
    const auto& entries = config.value()["proxy"]["pool"]["entries"].asArray();
    if (entries.empty()) {
        std::cerr << "no saved proxy\n";
        return 1;
    }
    const auto& entry = entries.front();
    net::Socks5Options proxy;
    proxy.host = entry.getString("host");
    proxy.port = static_cast<uint16_t>(entry.getInt("port"));
    proxy.username = entry.getString("user");
    proxy.timeoutMs = 8000;
    if (proxy.host.empty() || proxy.port == 0) {
        std::cerr << "saved proxy has no usable endpoint\n";
        return 1;
    }
    if (!proxy.username.empty()) {
        const core::SecureStorage secrets(storage.path("config/secrets.json"));
        const auto password = secrets.load(entry.getString("credential_key"));
        if (password.hasError()) {
            std::cerr << "proxy password could not be loaded\n";
            return 1;
        }
        proxy.password = password.value();
    }

    bot::GrowtopiaAuthenticator auth;
    auth.setProxy(proxy);
    std::cout << "fetching server_data through SOCKS5...\n";
    const auto server = auth.fetchServerDataWithFallback();
    if (server.hasError() || !server.value().usable()) {
        std::cerr << "server_data: " << (server.hasError() ? server.error().toString()
                                                       : "no usable game server") << '\n';
        return 2;
    }
    std::cout << "server_data ok; opening ENet UDP association...\n";
    net::EnetSocket game;
    game.setSocks5Proxy(proxy);
    net::SocketOptions options;
    options.connectTimeoutMs = 12000;
    const auto opened = game.connect({server.value().server, server.value().port}, options);
    if (!opened.isOk()) {
        std::cerr << "ENet setup: " << opened.error().toString() << '\n';
        return 3;
    }
    std::array<uint8_t, 2048> bytes{};
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(13);
    bool connected = false;
    while (std::chrono::steady_clock::now() < deadline) {
        game.service();
        connected = connected || game.connected();
        const auto received = game.receive(bytes);
        if (received.hasError()) {
            std::cerr << "ENet receive: " << received.error().toString() << '\n';
            return 4;
        }
        if (received.value() >= 4 && bytes[0] == 1) {
            std::cout << "ServerHello received through SOCKS5 UDP\n";
            return 0;
        }
        if (game.state() == net::SocketState::Failed) {
            std::cerr << "ENet failed: " << game.lastError() << '\n';
            return 5;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::cerr << (connected ? "native ENet connected but no ServerHello"
                            : "no native ENet handshake reply through proxy")
              << "; sent=" << game.transportPacketsSent()
              << " bytes=" << game.transportBytesSent()
              << " received=" << game.transportPacketsReceived() << '\n';

    const auto udpProbe = net::probeProxyUdp(proxy);
    std::cout << "public UDP round-trip: " << net::toString(udpProbe.capability) << '\n';

    net::Socks5UdpRelay dnsAssociation;
    if (dnsAssociation.startAssociation(proxy)) {
        const auto endpoint = dnsAssociation.proxyRelayEndpoint();
        SOCKET udp = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        sockaddr_in relayAddress{};
        relayAddress.sin_family = AF_INET;
        relayAddress.sin_port = htons(endpoint.port);
        const bool addressValid = ::inet_pton(AF_INET, endpoint.host.c_str(),
                                              &relayAddress.sin_addr) == 1;
        const std::array<uint8_t, 39> dnsQuery{
            0, 0, 0, 1, 1, 1, 1, 1, 0, 53,
            0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0,
            7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 3, 'c', 'o', 'm', 0, 0, 1, 0, 1};
        if (udp != INVALID_SOCKET && addressValid) {
            DWORD timeout = 3000;
            ::setsockopt(udp, SOL_SOCKET, SO_RCVTIMEO,
                         reinterpret_cast<const char*>(&timeout), sizeof(timeout));
            const int written = ::sendto(udp, reinterpret_cast<const char*>(dnsQuery.data()),
                                         static_cast<int>(dnsQuery.size()), 0,
                                         reinterpret_cast<sockaddr*>(&relayAddress), sizeof(relayAddress));
            std::array<char, 512> answer{};
            const int received = written > 0
                                     ? ::recv(udp, answer.data(), static_cast<int>(answer.size()), 0)
                                     : SOCKET_ERROR;
            std::cout << "UDP DNS through proxy: "
                      << (received > 10 ? "reply received" : "no reply") << '\n';
        }
        if (udp != INVALID_SOCKET) ::closesocket(udp);
    } else {
        std::cout << "UDP DNS association refused\n";
    }

    net::Socks5UdpRelay relay;
    const net::Endpoint destination{server.value().server, server.value().port};
    if (!relay.start(proxy, destination)) {
        std::cerr << "local UDP relay setup: " << relay.lastError() << '\n';
        return 6;
    }
    net::EnetSocket throughRelay;
    const auto relayOpened = throughRelay.connect(relay.localEndpoint(), options);
    if (!relayOpened.isOk()) {
        std::cerr << "local UDP relay ENet setup: " << relayOpened.error().toString() << '\n';
        return 6;
    }
    const auto relayDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(13);
    while (std::chrono::steady_clock::now() < relayDeadline) {
        throughRelay.service();
        const auto received = throughRelay.receive(bytes);
        if (received.hasValue() && received.value() >= 4 && bytes[0] == 1) {
            std::cout << "ServerHello received through local UDP relay\n";
            return 0;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    std::cerr << "no ServerHello through local UDP relay; enet_sent="
              << throughRelay.transportPacketsSent() << " enet_received="
              << throughRelay.transportPacketsReceived() << " enet_bytes="
              << throughRelay.transportBytesSent() << " relay_sent=" << relay.packetsToProxy()
              << " relay_received=" << relay.packetsFromProxy()
              << " relay_running=" << relay.running() << " relay_error=" << relay.lastError() << '\n';
    return 6;
}
