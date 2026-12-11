#include "undulate/tray/HttpWsServer.hpp"
#include "undulate/service/EndpointMonitor.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <bcrypt.h>
#include <objbase.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <sstream>

namespace undulate::tray {

namespace {

std::string toLower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trimStr(std::string s) {
    size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n')) ++b;
    size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n')) --e;
    return s.substr(b, e - b);
}

std::string wideToUtf8Str(const std::wstring& w) {
    if (w.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWideStr(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (len <= 1) return {};
    std::wstring out(static_cast<size_t>(len - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), len);
    return out;
}

std::string urlDecode(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        if (in[i] == '%' && i + 2 < in.size()) {
            const std::string hex = in.substr(i + 1, 2);
            char* endp = nullptr;
            const long v = std::strtol(hex.c_str(), &endp, 16);
            if (endp == hex.c_str() + 2) {
                out.push_back(static_cast<char>(v));
                i += 2;
                continue;
            }
        } else if (in[i] == '+') {
            out.push_back(' ');
            continue;
        }
        out.push_back(in[i]);
    }
    return out;
}

std::string getHeaderValue(const std::string& headers, const std::string& keyLower) {
    std::istringstream iss(headers);
    std::string line;
    while (std::getline(iss, line)) {
        const size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        if (toLower(trimStr(line.substr(0, colon))) == keyLower) {
            return trimStr(line.substr(colon + 1));
        }
    }
    return {};
}

std::string getQueryParam(const std::string& query, const std::string& key) {
    std::istringstream iss(query);
    std::string pair;
    while (std::getline(iss, pair, '&')) {
        const size_t eq = pair.find('=');
        const std::string k = (eq == std::string::npos) ? pair : pair.substr(0, eq);
        if (urlDecode(k) == key) {
            return (eq == std::string::npos) ? "" : urlDecode(pair.substr(eq + 1));
        }
    }
    return {};
}

std::string base64Encode(const unsigned char* data, size_t len) {
    static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        const uint32_t b0 = data[i];
        const uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0;
        const uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0;
        const uint32_t triple = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTable[(triple >> 18) & 0x3F]);
        out.push_back(kTable[(triple >> 12) & 0x3F]);
        out.push_back((i + 1 < len) ? kTable[(triple >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < len) ? kTable[triple & 0x3F] : '=');
    }
    return out;
}

bool computeSha1(const std::string& input, std::array<unsigned char, 20>& digest) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA1_ALGORITHM, nullptr, 0) != 0) return false;
    bool ok = false;
    if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
        if (BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char*>(input.data())),
                           static_cast<ULONG>(input.size()), 0) == 0 &&
            BCryptFinishHash(hHash, digest.data(), static_cast<ULONG>(digest.size()), 0) == 0) {
            ok = true;
        }
        BCryptDestroyHash(hHash);
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

bool sendAll(SOCKET sock, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const int n = send(sock, data + sent, static_cast<int>(len - sent), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

std::string mimeTypeForExt(const std::string& extLower) {
    if (extLower == ".html") return "text/html; charset=utf-8";
    if (extLower == ".js" || extLower == ".mjs") return "application/javascript; charset=utf-8";
    if (extLower == ".css") return "text/css; charset=utf-8";
    if (extLower == ".json") return "application/json; charset=utf-8";
    if (extLower == ".svg") return "image/svg+xml";
    if (extLower == ".png") return "image/png";
    if (extLower == ".ico") return "image/x-icon";
    if (extLower == ".woff2") return "font/woff2";
    return "application/octet-stream";
}

} // namespace

HttpWsServer::HttpWsServer(ProfileManager& profiles, std::filesystem::path webRootDir)
    : profiles_(profiles), webRootDir_(std::move(webRootDir)) {}

HttpWsServer::~HttpWsServer() {
    stop();
}

bool HttpWsServer::start(uint16_t port) {
    if (running_.load()) return true;

    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        return false;
    }
    wsaInitialized_ = true;

    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        WSACleanup();
        wsaInitialized_ = false;
        return false;
    }

    BOOL reuse = TRUE;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&reuse), sizeof(reuse));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);

    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
        if (port != 0) {
            // Fall back to any available localhost port if configured port is busy
            addr.sin_port = 0;
            if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR) {
                closesocket(s);
                WSACleanup();
                wsaInitialized_ = false;
                return false;
            }
        } else {
            closesocket(s);
            WSACleanup();
            wsaInitialized_ = false;
            return false;
        }
    }

    sockaddr_in boundAddr{};
    int addrLen = sizeof(boundAddr);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&boundAddr), &addrLen) == 0) {
        boundPort_ = ntohs(boundAddr.sin_port);
    }

    if (listen(s, SOMAXCONN) == SOCKET_ERROR) {
        closesocket(s);
        WSACleanup();
        wsaInitialized_ = false;
        return false;
    }

    listenSock_ = static_cast<uintptr_t>(s);
    running_.store(true, std::memory_order_release);
    acceptThread_ = std::thread(&HttpWsServer::acceptLoop, this);
    return true;
}

void HttpWsServer::stop() {
    if (!running_.exchange(false, std::memory_order_acq_rel)) {
        return;
    }
    if (listenSock_ != ~uintptr_t(0)) {
        closesocket(static_cast<SOCKET>(listenSock_));
        listenSock_ = ~uintptr_t(0);
    }
    {
        std::lock_guard<std::mutex> lock(wsMutex_);
        wsClients_.clear();
    }
    {
        std::lock_guard<std::mutex> lock(clientsMutex_);
        for (uintptr_t sock : activeSockets_) {
            shutdown(static_cast<SOCKET>(sock), SD_BOTH);
            closesocket(static_cast<SOCKET>(sock));
        }
        activeSockets_.clear();
    }
    if (acceptThread_.joinable()) {
        acceptThread_.join();
    }
    {
        std::unique_lock<std::mutex> lock(clientsMutex_);
        clientsCv_.wait_for(lock, std::chrono::seconds(3), [this]() {
            return activeClientThreads_ == 0;
        });
    }
    if (wsaInitialized_) {
        std::lock_guard<std::mutex> lock(clientsMutex_);
        if (activeClientThreads_ == 0) {
            WSACleanup();
            wsaInitialized_ = false;
        }
    }
}

void HttpWsServer::registerClientSocket(uintptr_t clientSock) {
    std::lock_guard<std::mutex> lock(clientsMutex_);
    activeSockets_.insert(clientSock);
    ++activeClientThreads_;
}

void HttpWsServer::unregisterClientSocket(uintptr_t clientSock) {
    bool shouldClose = false;
    {
        std::lock_guard<std::mutex> lock(clientsMutex_);
        shouldClose = (activeSockets_.erase(clientSock) > 0);
        if (activeClientThreads_ > 0) {
            --activeClientThreads_;
        }
    }
    if (shouldClose) {
        closesocket(static_cast<SOCKET>(clientSock));
    }
    clientsCv_.notify_all();
}

void HttpWsServer::acceptLoop() {
    while (running_.load(std::memory_order_acquire)) {
        SOCKET client = accept(static_cast<SOCKET>(listenSock_), nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            break;
        }
        if (!running_.load(std::memory_order_acquire)) {
            closesocket(client);
            break;
        }
        const uintptr_t clientSock = static_cast<uintptr_t>(client);
        registerClientSocket(clientSock);
        std::thread(&HttpWsServer::handleClient, this, clientSock).detach();
    }
}

void HttpWsServer::handleClient(uintptr_t clientSock) {
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    struct ClientCleanup {
        HttpWsServer* self;
        uintptr_t sock;
        HRESULT hrCo;
        ~ClientCleanup() {
            self->unregisterClientSocket(sock);
            if (SUCCEEDED(hrCo)) {
                CoUninitialize();
            }
        }
    } cleanup{this, clientSock, hrCo};

    SOCKET sock = static_cast<SOCKET>(clientSock);
    DWORD timeoutMs = 15000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));

    std::string buffer;
    char chunk[4096];
    bool keepReading = true;
    while (keepReading && running_.load(std::memory_order_acquire)) {
        size_t headerEnd = buffer.find("\r\n\r\n");
        while (headerEnd == std::string::npos) {
            const int n = recv(sock, chunk, sizeof(chunk), 0);
            if (n <= 0) {
                keepReading = false;
                break;
            }
            buffer.append(chunk, n);
            if (buffer.size() > 1024 * 1024) {
                keepReading = false;
                break;
            }
            headerEnd = buffer.find("\r\n\r\n");
        }
        if (!keepReading) break;

        const std::string headerBlock = buffer.substr(0, headerEnd);
        const size_t firstLineEnd = headerBlock.find("\r\n");
        const std::string requestLine = (firstLineEnd == std::string::npos) ? headerBlock : headerBlock.substr(0, firstLineEnd);
        const std::string headers = (firstLineEnd == std::string::npos) ? "" : headerBlock.substr(firstLineEnd + 2);

        std::istringstream rls(requestLine);
        std::string method, target, version;
        rls >> method >> target >> version;

        size_t contentLength = 0;
        const std::string clHeader = getHeaderValue(headers, "content-length");
        if (!clHeader.empty()) {
            contentLength = static_cast<size_t>(std::strtoull(clHeader.c_str(), nullptr, 10));
            contentLength = std::min<size_t>(contentLength, 4 * 1024 * 1024);
        }

        const size_t bodyStart = headerEnd + 4;
        while (buffer.size() < bodyStart + contentLength) {
            const int n = recv(sock, chunk, sizeof(chunk), 0);
            if (n <= 0) {
                keepReading = false;
                break;
            }
            buffer.append(chunk, n);
        }
        if (!keepReading) break;

        const std::string body = buffer.substr(bodyStart, contentLength);
        buffer.erase(0, bodyStart + contentLength);

        bool upgraded = false;
        handleHttpRequest(clientSock, method, target, headers, body, upgraded);
        if (upgraded) {
            webSocketLoop(clientSock);
            return;
        }
        if (toLower(getHeaderValue(headers, "connection")) == "close") {
            break;
        }
    }
}

void HttpWsServer::sendHttpResponse(
    uintptr_t clientSock, int status, const std::string& statusText,
    const std::string& contentType, const std::string& body) {
    std::ostringstream oss;
    oss << "HTTP/1.1 " << status << " " << statusText << "\r\n"
        << "Content-Type: " << contentType << "\r\n"
        << "Content-Length: " << body.size() << "\r\n"
        << "Access-Control-Allow-Origin: *\r\n"
        << "Access-Control-Allow-Methods: GET, POST, DELETE, OPTIONS\r\n"
        << "Access-Control-Allow-Headers: Content-Type\r\n"
        << "Cache-Control: no-store\r\n"
        << "\r\n";
    const std::string head = oss.str();
    SOCKET sock = static_cast<SOCKET>(clientSock);
    sendAll(sock, head.data(), head.size());
    if (!body.empty()) {
        sendAll(sock, body.data(), body.size());
    }
}

void HttpWsServer::handleHttpRequest(
    uintptr_t clientSock, const std::string& method,
    const std::string& target, const std::string& headers,
    const std::string& body, bool& upgradedToWs) {

    upgradedToWs = false;
    if (method == "OPTIONS") {
        sendHttpResponse(clientSock, 204, "No Content", "text/plain", "");
        return;
    }

    const size_t qPos = target.find('?');
    const std::string path = (qPos == std::string::npos) ? target : target.substr(0, qPos);
    const std::string query = (qPos == std::string::npos) ? "" : target.substr(qPos + 1);

    if (path == "/ws" && toLower(getHeaderValue(headers, "upgrade")) == "websocket") {
        if (upgradeWebSocket(clientSock, headers)) {
            upgradedToWs = true;
            return;
        }
        sendHttpResponse(clientSock, 400, "Bad Request", "text/plain", "WebSocket handshake failed");
        return;
    }

    auto notifyUpdate = [&]() {
        broadcastState();
        if (onStateChanged_) onStateChanged_();
    };

    if (method == "GET" && path == "/api/state") {
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "GET" && path == "/api/curve-preview") {
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildCurvePreviewJson().dump(false));
        return;
    }

    if (method == "GET" && path == "/api/devices") {
        auto* mon = new undulate::service::EndpointMonitor(false, false);
        const auto list = mon->listActiveEndpoints();
        mon->Release();
        json::Array arr;
        for (const auto& ep : list) {
            json::Object o;
            o["id"] = wideToUtf8Str(ep.id);
            o["name"] = wideToUtf8Str(ep.friendlyName);
            o["isDefault"] = ep.isDefault;
            o["isHooked"] = ep.isHooked;
            o["volumeDb"] = static_cast<double>(ep.volumeDb);
            arr.emplace_back(std::move(o));
        }
        json::Object resp;
        resp["devices"] = std::move(arr);
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8", json::Value(resp).dump());
        return;
    }

    if (method == "POST" && path == "/api/device/set-default") {
        json::Value req;
        if (!json::parse(body, req) || !req.isObject()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Invalid JSON\"}");
            return;
        }
        const std::string devId = req.getString("deviceId");
        const std::string devName = req.getString("deviceName");
        if (!undulate::service::EndpointMonitor::setDefaultEndpoint(utf8ToWideStr(devId))) {
            sendHttpResponse(clientSock, 500, "Internal Server Error", "application/json",
                             "{\"error\":\"Failed to switch Windows default audio device\"}");
            return;
        }
        if (!devId.empty()) {
            profiles_.onActiveDeviceChanged(devId, devName);
        }
        if (onSyncDeviceRequested_) onSyncDeviceRequested_();
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "POST" && path == "/api/config") {
        json::Value req;
        if (!json::parse(body, req) || !req.isObject()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Invalid JSON\"}");
            return;
        }
        auto cfg = profiles_.activeConfig();
        ProfileManager::applyJsonToDspConfig(req, cfg);
        profiles_.updateActiveConfig(cfg);
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "POST" && path == "/api/device/select-profile") {
        json::Value req;
        if (!json::parse(body, req) || !req.isObject()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Invalid JSON\"}");
            return;
        }
        const std::string profId = req.getString("profileId");
        if (!profiles_.activateProfile(profId)) {
            sendHttpResponse(clientSock, 404, "Not Found", "application/json", "{\"error\":\"Profile not found\"}");
            return;
        }
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "POST" && path == "/api/profiles/import") {
        json::Value req;
        if (!json::parse(body, req) || !req.isObject()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Invalid JSON\"}");
            return;
        }
        const std::string name = req.getString("name", "Imported Profile");
        const std::string text = req.getString("text");
        EqProfile prof;
        std::string err;
        if (!profiles_.importGraphicEqProfile(name, text, prof, err)) {
            json::Object errObj;
            errObj["error"] = err;
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", json::Value(errObj).dump());
            return;
        }
        profiles_.activateProfile(prof.id);
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "DELETE" && path.rfind("/api/profiles/", 0) == 0) {
        const std::string id = urlDecode(path.substr(std::strlen("/api/profiles/")));
        if (!profiles_.removeProfile(id)) {
            sendHttpResponse(clientSock, 404, "Not Found", "application/json", "{\"error\":\"Profile not found\"}");
            return;
        }
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "GET" && path == "/api/autoeq/search") {
        const std::string q = getQueryParam(query, "q");
        const std::string limStr = getQueryParam(query, "limit");
        size_t limit = limStr.empty() ? 40 : static_cast<size_t>(std::strtoull(limStr.c_str(), nullptr, 10));
        limit = std::clamp<size_t>(limit, 1, 100);

        const auto results = profiles_.autoEqDb().search(q, limit);
        json::Array arr;
        for (const auto& r : results) {
            json::Object o;
            o["id"] = r.id;
            o["name"] = r.name;
            o["source"] = r.source;
            o["bundled"] = r.isBundled;
            arr.emplace_back(std::move(o));
        }
        json::Object resp;
        resp["totalIndexed"] = static_cast<double>(profiles_.autoEqDb().entryCount());
        resp["results"] = std::move(arr);
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8", json::Value(resp).dump());
        return;
    }

    if (method == "POST" && path == "/api/autoeq/select") {
        json::Value req;
        if (!json::parse(body, req) || !req.isObject()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Invalid JSON\"}");
            return;
        }
        const std::string id = req.getString("id");
        EqProfile prof;
        std::string err;
        if (!profiles_.selectAutoEqModel(id, prof, err)) {
            json::Object errObj;
            errObj["error"] = err;
            sendHttpResponse(clientSock, 502, "Bad Gateway", "application/json", json::Value(errObj).dump());
            return;
        }
        profiles_.activateProfile(prof.id);
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "POST" && path == "/api/geq-presets") {
        json::Value req;
        if (!json::parse(body, req) || !req.isObject()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Invalid JSON\"}");
            return;
        }
        CustomGeqPreset preset;
        preset.name = trimStr(req.getString("name"));
        if (preset.name.empty()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Preset name required\"}");
            return;
        }
        if (const auto* bands = req.get("bandsDb"); bands && bands->isArray()) {
            const auto& arr = bands->asArray();
            for (size_t i = 0; i < std::min(arr.size(), preset.bandsDb.size()); ++i) {
                preset.bandsDb[i] = static_cast<float>(arr[i].asNumber(0.0));
            }
        }
        profiles_.saveCustomGeqPreset(preset);
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "DELETE" && path.rfind("/api/geq-presets/", 0) == 0) {
        const std::string name = urlDecode(path.substr(std::strlen("/api/geq-presets/")));
        if (!profiles_.deleteCustomGeqPreset(name)) {
            sendHttpResponse(clientSock, 404, "Not Found", "application/json", "{\"error\":\"Preset not found\"}");
            return;
        }
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "POST" && path == "/api/settings") {
        json::Value req;
        if (!json::parse(body, req) || !req.isObject()) {
            sendHttpResponse(clientSock, 400, "Bad Request", "application/json", "{\"error\":\"Invalid JSON\"}");
            return;
        }
        auto s = profiles_.settings();
        if (req.get("launchAtStartup")) s.launchAtStartup = req.getBool("launchAtStartup", s.launchAtStartup);
        if (req.get("themeMode")) s.themeMode = req.getString("themeMode", s.themeMode);
        if (req.get("openMode")) s.openMode = req.getString("openMode", s.openMode);
        if (req.get("autoSwitchPerDevice")) s.autoSwitchPerDevice = req.getBool("autoSwitchPerDevice", s.autoSwitchPerDevice);
        if (req.get("bufferSize")) s.bufferSize = static_cast<uint32_t>(req.getNumber("bufferSize", s.bufferSize));
        profiles_.updateSettings(s);
        notifyUpdate();
        sendHttpResponse(clientSock, 200, "OK", "application/json; charset=utf-8",
                         profiles_.buildStateJson().dump(false));
        return;
    }

    if (method == "GET") {
        serveStaticFile(clientSock, path);
        return;
    }

    sendHttpResponse(clientSock, 404, "Not Found", "text/plain", "Not Found");
}

void HttpWsServer::serveStaticFile(uintptr_t clientSock, const std::string& urlPath) {
    std::string rel = urlPath;
    if (rel == "/" || rel.empty()) rel = "/index.html";
    if (rel.find("..") != std::string::npos) {
        sendHttpResponse(clientSock, 403, "Forbidden", "text/plain", "Forbidden");
        return;
    }
    if (rel.front() == '/') rel.erase(0, 1);

    std::error_code ec;
    auto targetPath = webRootDir_ / rel;
    if (!std::filesystem::exists(targetPath, ec) || std::filesystem::is_directory(targetPath, ec)) {
        targetPath = webRootDir_ / "index.html";
    }

    if (!std::filesystem::exists(targetPath, ec)) {
        const std::string fallbackHtml =
            "<!doctype html><html><head><meta charset='utf-8'><title>Undulate</title>"
            "<style>body{font-family:system-ui;background:#121316;color:#e6e6e6;padding:32px;max-width:520px;margin:auto}"
            "code{background:#22242a;padding:2px 6px;border-radius:4px}</style></head><body>"
            "<h2>Undulate Backend Active</h2>"
            "<p>HTTP/WebSocket API is running on <code>127.0.0.1:" + std::to_string(boundPort_) + "</code>.</p>"
            "<p>Web UI bundle (<code>web/index.html</code>) will be added in Milestone 4.</p>"
            "</body></html>";
        sendHttpResponse(clientSock, 200, "OK", "text/html; charset=utf-8", fallbackHtml);
        return;
    }

    std::ifstream in(targetPath, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    const std::string ext = toLower(targetPath.extension().string());
    sendHttpResponse(clientSock, 200, "OK", mimeTypeForExt(ext), ss.str());
}

bool HttpWsServer::upgradeWebSocket(uintptr_t clientSock, const std::string& headers) {
    const std::string key = getHeaderValue(headers, "sec-websocket-key");
    if (key.empty()) return false;

    const std::string concat = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::array<unsigned char, 20> sha1{};
    if (!computeSha1(concat, sha1)) return false;

    const std::string acceptKey = base64Encode(sha1.data(), sha1.size());
    std::ostringstream oss;
    oss << "HTTP/1.1 101 Switching Protocols\r\n"
        << "Upgrade: websocket\r\n"
        << "Connection: Upgrade\r\n"
        << "Sec-WebSocket-Accept: " << acceptKey << "\r\n\r\n";

    const std::string resp = oss.str();
    if (!sendAll(static_cast<SOCKET>(clientSock), resp.data(), resp.size())) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(wsMutex_);
        wsClients_.push_back(clientSock);
    }

    // Immediately send initial state snapshot
    json::Object msg;
    msg["type"] = "state";
    msg["payload"] = profiles_.buildStateJson();
    sendWsText(clientSock, json::Value(msg).dump());
    return true;
}

bool HttpWsServer::sendWsText(uintptr_t clientSock, const std::string& message) {
    std::vector<unsigned char> frame;
    frame.reserve(message.size() + 10);
    frame.push_back(0x81); // FIN + Text
    if (message.size() < 126) {
        frame.push_back(static_cast<unsigned char>(message.size()));
    } else if (message.size() <= 65535) {
        frame.push_back(126);
        frame.push_back(static_cast<unsigned char>((message.size() >> 8) & 0xFF));
        frame.push_back(static_cast<unsigned char>(message.size() & 0xFF));
    } else {
        frame.push_back(127);
        uint64_t len = message.size();
        for (int shift = 56; shift >= 0; shift -= 8) {
            frame.push_back(static_cast<unsigned char>((len >> shift) & 0xFF));
        }
    }
    frame.insert(frame.end(), message.begin(), message.end());
    return sendAll(static_cast<SOCKET>(clientSock), reinterpret_cast<const char*>(frame.data()), frame.size());
}

void HttpWsServer::removeWsClient(uintptr_t clientSock) {
    std::lock_guard<std::mutex> lock(wsMutex_);
    wsClients_.erase(std::remove(wsClients_.begin(), wsClients_.end(), clientSock), wsClients_.end());
}

void HttpWsServer::webSocketLoop(uintptr_t clientSock) {
    SOCKET sock = static_cast<SOCKET>(clientSock);
    DWORD infiniteTimeout = 0;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&infiniteTimeout), sizeof(infiniteTimeout));

    unsigned char hdr[2]{};
    while (running_.load(std::memory_order_acquire)) {
        const int n = recv(sock, reinterpret_cast<char*>(hdr), 2, MSG_WAITALL);
        if (n <= 0) break;

        const unsigned char opcode = hdr[0] & 0x0F;
        const bool masked = (hdr[1] & 0x80) != 0;
        uint64_t payloadLen = hdr[1] & 0x7F;

        if (payloadLen == 126) {
            unsigned char ext[2]{};
            if (recv(sock, reinterpret_cast<char*>(ext), 2, MSG_WAITALL) <= 0) break;
            payloadLen = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        } else if (payloadLen == 127) {
            unsigned char ext[8]{};
            if (recv(sock, reinterpret_cast<char*>(ext), 8, MSG_WAITALL) <= 0) break;
            payloadLen = 0;
            for (int i = 0; i < 8; ++i) payloadLen = (payloadLen << 8) | ext[i];
        }

        unsigned char mask[4]{};
        if (masked && recv(sock, reinterpret_cast<char*>(mask), 4, MSG_WAITALL) <= 0) break;

        if (payloadLen > 2 * 1024 * 1024) break;
        std::string payload(static_cast<size_t>(payloadLen), '\0');
        if (payloadLen > 0) {
            if (recv(sock, payload.data(), static_cast<int>(payloadLen), MSG_WAITALL) <= 0) break;
            if (masked) {
                for (size_t i = 0; i < payload.size(); ++i) {
                    payload[i] = static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i % 4]);
                }
            }
        }

        if (opcode == 0x8) { // Close
            break;
        }
        if (opcode == 0x9) { // Ping -> Pong
            unsigned char pong[2] = {0x8A, 0x00};
            sendAll(sock, reinterpret_cast<const char*>(pong), 2);
        }
    }

    removeWsClient(clientSock);
}

void HttpWsServer::broadcastState() {
    json::Object msg;
    msg["type"] = "state";
    msg["payload"] = profiles_.buildStateJson();
    const std::string text = json::Value(msg).dump();

    std::lock_guard<std::mutex> lock(wsMutex_);
    std::vector<uintptr_t> dead;
    for (uintptr_t ws : wsClients_) {
        if (!sendWsText(ws, text)) {
            dead.push_back(ws);
        }
    }
    for (uintptr_t d : dead) {
        wsClients_.erase(std::remove(wsClients_.begin(), wsClients_.end(), d), wsClients_.end());
        shutdown(static_cast<SOCKET>(d), SD_BOTH);
    }
}

} // namespace undulate::tray
