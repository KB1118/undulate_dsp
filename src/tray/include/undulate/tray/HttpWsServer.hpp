#pragma once

#include "undulate/tray/ProfileManager.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

namespace undulate::tray {

// Localhost-only HTTP/1.1 + RFC 6455 WebSocket server for the Undulate Web UI.
class HttpWsServer {
public:
    using StateChangedCallback = std::function<void()>;

    HttpWsServer(ProfileManager& profiles, std::filesystem::path webRootDir);
    ~HttpWsServer();

    HttpWsServer(const HttpWsServer&) = delete;
    HttpWsServer& operator=(const HttpWsServer&) = delete;

    // Pass port=0 to bind an ephemeral port (useful in tests).
    bool start(uint16_t port = 48123);
    void stop();

    bool isRunning() const noexcept { return running_.load(std::memory_order_acquire); }
    uint16_t boundPort() const noexcept { return boundPort_; }

    void setOnStateChanged(StateChangedCallback cb) { onStateChanged_ = std::move(cb); }
    void setOnSyncDeviceRequested(StateChangedCallback cb) { onSyncDeviceRequested_ = std::move(cb); }
    void broadcastState();

private:
    struct WsClient {
        uintptr_t socket = ~uintptr_t(0);
    };

    void acceptLoop();
    void handleClient(uintptr_t clientSock);
    void handleHttpRequest(uintptr_t clientSock, const std::string& method,
                           const std::string& target, const std::string& headers,
                           const std::string& body, bool& upgradedToWs);
    void serveStaticFile(uintptr_t clientSock, const std::string& urlPath);

    bool upgradeWebSocket(uintptr_t clientSock, const std::string& headers);
    void webSocketLoop(uintptr_t clientSock);
    void registerClientSocket(uintptr_t clientSock);
    void unregisterClientSocket(uintptr_t clientSock);
    void removeWsClient(uintptr_t clientSock);
    bool sendWsText(uintptr_t clientSock, const std::string& message);

    static void sendHttpResponse(uintptr_t clientSock, int status, const std::string& statusText,
                                 const std::string& contentType, const std::string& body);

    ProfileManager& profiles_;
    std::filesystem::path webRootDir_;
    StateChangedCallback onStateChanged_;
    StateChangedCallback onSyncDeviceRequested_;

    std::atomic<bool> running_{false};
    bool wsaInitialized_ = false;
    uintptr_t listenSock_ = ~uintptr_t(0);
    uint16_t boundPort_ = 0;
    std::thread acceptThread_;

    std::mutex wsMutex_;
    std::vector<uintptr_t> wsClients_;

    std::mutex clientsMutex_;
    std::condition_variable clientsCv_;
    std::unordered_set<uintptr_t> activeSockets_;
    size_t activeClientThreads_ = 0;
};

} // namespace undulate::tray
