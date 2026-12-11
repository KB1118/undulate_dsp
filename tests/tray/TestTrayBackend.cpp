#include "TestFramework.hpp"
#include "undulate/ipc/SharedMemoryTransport.hpp"
#include "undulate/tray/AutoEqDatabase.hpp"
#include "undulate/tray/HttpWsServer.hpp"
#include "undulate/tray/Json.hpp"
#include "undulate/tray/ProfileManager.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <winhttp.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

using namespace undulate::tray;

namespace {

struct HttpReply {
    DWORD status = 0;
    std::string body;
};

HttpReply localHttpRequest(uint16_t port, const std::wstring& method, const std::wstring& path, const std::string& body = {}) {
    HttpReply reply;
    HINTERNET hSess = WinHttpOpen(L"UndulateTest/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return reply;

    HINTERNET hConn = WinHttpConnect(hSess, L"127.0.0.1", port, 0);
    if (!hConn) {
        WinHttpCloseHandle(hSess);
        return reply;
    }

    HINTERNET hReq = WinHttpOpenRequest(hConn, method.c_str(), path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (!hReq) {
        WinHttpCloseHandle(hConn);
        WinHttpCloseHandle(hSess);
        return reply;
    }

    const wchar_t* hdrs = body.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : L"Content-Type: application/json\r\n";
    BOOL ok = WinHttpSendRequest(
        hReq, hdrs, body.empty() ? 0 : static_cast<DWORD>(-1),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()), 0);
    if (ok && WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD sz = sizeof(reply.status);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &reply.status, &sz, WINHTTP_NO_HEADER_INDEX);
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD readBytes = 0;
            if (WinHttpReadData(hReq, chunk.data(), avail, &readBytes) && readBytes > 0) {
                reply.body.append(chunk.data(), readBytes);
            }
        }
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return reply;
}

} // namespace

UNDULATE_TEST(JsonParseAndSerializeRoundTrip) {
    json::Object obj;
    obj["name"] = "Undulate \"Test\"\nLine2";
    obj["enabled"] = true;
    obj["cutoff"] = 60.5;
    json::Array arr;
    arr.emplace_back(1.0);
    arr.emplace_back(-2.5);
    obj["bands"] = arr;

    const std::string text = json::Value(obj).dump(true);
    json::Value parsed;
    std::string err;
    EXPECT_TRUE(json::parse(text, parsed, &err));
    EXPECT_TRUE(parsed.getBool("enabled", false));
    EXPECT_NEAR(parsed.getNumber("cutoff", 0.0), 60.5, 1e-6);
    EXPECT_TRUE(parsed.getString("name") == "Undulate \"Test\"\nLine2");
    EXPECT_TRUE(parsed.get("bands")->asArray().size() == 2);

    json::Value bad;
    EXPECT_FALSE(json::parse("{unclosed", bad));
}

UNDULATE_TEST(AutoEqDatabaseLoadsIndexAndBundledOffline) {
    const auto tempCache = std::filesystem::temp_directory_path() / "undulate_test_autoeq_cache";
    std::error_code ec;
    std::filesystem::remove_all(tempCache, ec);

    AutoEqDatabase db;
    EXPECT_TRUE(db.load("assets", tempCache));
    EXPECT_TRUE(db.entryCount() >= 6000);
    EXPECT_TRUE(db.bundledCount() >= 15);

    const auto hits = db.search("Sennheiser HD 650", 10);
    EXPECT_FALSE(hits.empty());

    // Find bundled HD 650 and resolve offline without network
    std::string bundledId;
    for (const auto& h : hits) {
        if (h.isBundled) {
            bundledId = h.id;
            break;
        }
    }
    EXPECT_FALSE(bundledId.empty());

    std::string eqText;
    undulate::dsp::GraphicEqParseResult parsed;
    std::string err;
    EXPECT_TRUE(db.resolveCurve(bundledId, eqText, parsed, err));
    EXPECT_TRUE(parsed.success);
    EXPECT_TRUE(parsed.normalizedPoints.size() == 127);
}

UNDULATE_TEST(ProfileManagerPerDevicePersistenceAndSharedMem) {
    const auto testDir = std::filesystem::temp_directory_path() / "undulate_test_profile_mgr";
    std::error_code ec;
    std::filesystem::remove_all(testDir, ec);

    std::ifstream squigFile("squig link example.txt");
    EXPECT_TRUE(squigFile.is_open());
    std::ostringstream ss;
    ss << squigFile.rdbuf();
    const std::string squigText = ss.str();

    {
        ProfileManager pm;
        EXPECT_TRUE(pm.initialize(testDir, "assets", L"Local\\UndulateTrayTestSharedMem"));

        pm.onActiveDeviceChanged("dev_headphones", "Headphones");
        EqProfile prof;
        std::string err;
        EXPECT_TRUE(pm.importGraphicEqProfile("squig link example.txt", squigText, prof, err));
        EXPECT_TRUE(prof.name == "squig link example");
        EXPECT_TRUE(pm.activateProfile(prof.id));
        EXPECT_TRUE(pm.activeConfig().autoEq.enabled);

        // Switch to Speakers and verify independent state
        pm.onActiveDeviceChanged("dev_speakers", "Speakers");
        EXPECT_FALSE(pm.activeConfig().autoEq.enabled);
        auto spkCfg = pm.activeConfig();
        spkCfg.bassTuner.enabled = true;
        spkCfg.bassTuner.postGainDb = 4.0f;
        pm.updateActiveConfig(spkCfg);

        // Switch back to Headphones: AutoEq should still be active, BassTuner off
        pm.onActiveDeviceChanged("dev_headphones", "Headphones");
        EXPECT_TRUE(pm.activeConfig().autoEq.enabled);
        EXPECT_FALSE(pm.activeConfig().bassTuner.enabled);

        // Self-heal device friendly name even when device ID stays the same
        pm.onActiveDeviceChanged("dev_headphones", "Headphones Updated");
        EXPECT_TRUE(pm.activeDeviceState().deviceName == "Headphones Updated");

        // Custom GEQ preset
        pm.saveCustomGeqPreset({"My Warm Curve", {2.0f, 1.5f, 1.0f, 0.0f, 0.0f, -0.5f, -1.0f, -1.5f, -2.0f}});
        EXPECT_TRUE(pm.listCustomGeqPresets().size() == 1);
    }

    // Re-load from disk and verify persistence + shared memory sync
    ProfileManager reloaded;
    EXPECT_TRUE(reloaded.initialize(testDir, "assets", L"Local\\UndulateTrayTestSharedMem"));
    reloaded.onActiveDeviceChanged("dev_headphones", "Headphones");
    EXPECT_TRUE(reloaded.listProfiles().size() == 1);
    EXPECT_TRUE(reloaded.listCustomGeqPresets().size() == 1);
    EXPECT_TRUE(reloaded.activeConfig().autoEq.enabled);

    undulate::ipc::SharedMemoryTransport reader;
    EXPECT_TRUE(reader.openOrCreate(L"Local\\UndulateTrayTestSharedMem", false));
    undulate::ipc::SharedDspConfig sCfg{};
    EXPECT_TRUE(reader.readConfig(sCfg));
    EXPECT_TRUE(sCfg.autoEqEnabled == 1);
    EXPECT_TRUE(sCfg.autoEqPointCount == 127);

    std::filesystem::remove_all(testDir, ec);
}

UNDULATE_TEST(HttpWsServerApiAndConfigUpdate) {
    const auto testDir = std::filesystem::temp_directory_path() / "undulate_test_http_srv";
    std::error_code ec;
    std::filesystem::remove_all(testDir, ec);

    ProfileManager pm;
    EXPECT_TRUE(pm.initialize(testDir, "assets", L"Local\\UndulateHttpTestSharedMem"));

    HttpWsServer srv(pm, "web");
    EXPECT_TRUE(srv.start(0));
    const uint16_t port = srv.boundPort();
    EXPECT_TRUE(port != 0);

    // 0. GET / serves compiled Material 3 Web UI
    const auto rRoot = localHttpRequest(port, L"GET", L"/");
    EXPECT_TRUE(rRoot.status == 200);
    EXPECT_TRUE(rRoot.body.find("<title>Undulate</title>") != std::string::npos);

    // 1. GET /api/state
    const auto rState = localHttpRequest(port, L"GET", L"/api/state");
    EXPECT_TRUE(rState.status == 200);
    json::Value stateJson;
    EXPECT_TRUE(json::parse(rState.body, stateJson));
    EXPECT_TRUE(stateJson.get("settings")->getString("themeMode") == "dark");

    // 2. GET /api/autoeq/search
    const auto rSearch = localHttpRequest(port, L"GET", L"/api/autoeq/search?q=hd%20650&limit=5");
    EXPECT_TRUE(rSearch.status == 200);
    json::Value searchJson;
    EXPECT_TRUE(json::parse(rSearch.body, searchJson));
    EXPECT_FALSE(searchJson.get("results")->asArray().empty());

    // 3. POST /api/profiles/import
    std::ifstream squigFile("squig link example.txt");
    std::ostringstream ss;
    ss << squigFile.rdbuf();
    json::Object importBody;
    importBody["name"] = "squig link example.txt";
    importBody["text"] = ss.str();
    const auto rImport = localHttpRequest(port, L"POST", L"/api/profiles/import", json::Value(importBody).dump());
    EXPECT_TRUE(rImport.status == 200);
    EXPECT_TRUE(pm.activeConfig().autoEq.enabled);

    // 4. POST /api/config + /api/settings
    const auto rCfg = localHttpRequest(
        port, L"POST", L"/api/config",
        "{\"virtualizer\":{\"enabled\":true,\"strength\":0.45},\"reverberation\":{\"enabled\":true,\"preset\":\"large_hall\"}}");
    EXPECT_TRUE(rCfg.status == 200);
    EXPECT_TRUE(pm.activeConfig().virtualizer.enabled);
    EXPECT_NEAR(pm.activeConfig().virtualizer.strength, 0.45f, 1e-4);
    EXPECT_TRUE(pm.activeConfig().reverberation.preset == undulate::dsp::ReverbPreset::LargeHall);

    const auto rSet = localHttpRequest(port, L"POST", L"/api/settings", "{\"themeMode\":\"light\"}");
    EXPECT_TRUE(rSet.status == 200);
    EXPECT_TRUE(pm.settings().themeMode == "light");

    // 5. GET /api/curve-preview & /api/devices
    const auto rCurve = localHttpRequest(port, L"GET", L"/api/curve-preview");
    EXPECT_TRUE(rCurve.status == 200);
    json::Value curveJson;
    EXPECT_TRUE(json::parse(rCurve.body, curveJson));
    EXPECT_TRUE(curveJson.get("frequencies")->asArray().size() == 97);

    const auto rDevices = localHttpRequest(port, L"GET", L"/api/devices");
    EXPECT_TRUE(rDevices.status == 200);
    json::Value devJson;
    EXPECT_TRUE(json::parse(rDevices.body, devJson));
    EXPECT_TRUE(devJson.get("devices")->isArray());

    srv.stop();
    std::filesystem::remove_all(testDir, ec);
}

UNDULATE_TEST(ProfileManagerBypassForExitPreservesSavedState) {
    const auto testDir = std::filesystem::temp_directory_path() / "undulate_test_exit_bypass";
    std::error_code ec;
    std::filesystem::remove_all(testDir, ec);

    {
        ProfileManager pm;
        EXPECT_TRUE(pm.initialize(testDir, "assets", L"Local\\UndulateExitBypassTestMem"));
        auto cfg = pm.activeConfig();
        cfg.masterEnabled = true;
        pm.updateActiveConfig(cfg);

        pm.bypassSharedMemoryForExit();

        undulate::ipc::SharedMemoryTransport reader;
        EXPECT_TRUE(reader.openOrCreate(L"Local\\UndulateExitBypassTestMem", false));
        undulate::ipc::SharedDspConfig sCfg{};
        EXPECT_TRUE(reader.readConfig(sCfg));
        EXPECT_TRUE(sCfg.masterEnabled == 0);
        EXPECT_TRUE(pm.activeConfig().masterEnabled);

        // Also verify autoSwitchPerDevice == false keeps updated deviceName
        auto settings = pm.settings();
        settings.autoSwitchPerDevice = false;
        pm.updateSettings(settings, false);
        pm.onActiveDeviceChanged("dev_usb_dac", "USB DAC");
        EXPECT_TRUE(pm.activeDeviceState().deviceName == "USB DAC");
    }

    ProfileManager reloaded;
    EXPECT_TRUE(reloaded.initialize(testDir, "assets", L"Local\\UndulateExitBypassTestMem"));
    EXPECT_TRUE(reloaded.activeConfig().masterEnabled);
    EXPECT_TRUE(reloaded.activeDeviceState().deviceName == "USB DAC");

    std::filesystem::remove_all(testDir, ec);
}

UNDULATE_TEST(HttpWsServerStopUnblocksKeepAliveSockets) {
    const auto testDir = std::filesystem::temp_directory_path() / "undulate_test_http_stop";
    std::error_code ec;
    std::filesystem::remove_all(testDir, ec);

    ProfileManager pm;
    EXPECT_TRUE(pm.initialize(testDir, "assets", L"Local\\UndulateHttpStopTestMem"));

    HttpWsServer srv(pm, "web");
    EXPECT_TRUE(srv.start(0));
    const uint16_t port = srv.boundPort();
    EXPECT_TRUE(port != 0);

    // Open a raw keep-alive TCP socket and send a GET without Connection: close
    SOCKET sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    EXPECT_TRUE(sock != INVALID_SOCKET);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    EXPECT_TRUE(connect(sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);

    const std::string req = "GET /api/state HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n";
    send(sock, req.data(), static_cast<int>(req.size()), 0);
    char buf[256]{};
    recv(sock, buf, sizeof(buf), 0);

    // stop() should unblock the keep-alive client thread promptly (<< 15s SO_RCVTIMEO)
    const auto t0 = std::chrono::steady_clock::now();
    srv.stop();
    const auto elapsedMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    EXPECT_TRUE(elapsedMs < 2000);

    closesocket(sock);
    std::filesystem::remove_all(testDir, ec);
}

UNDULATE_TEST(ProfileManagerPopulatesPerEndpointConfigTableAndBypassClearsAll) {
    const auto testDir = std::filesystem::temp_directory_path() / "undulate_test_ep_table";
    std::error_code ec;
    std::filesystem::remove_all(testDir, ec);

    ProfileManager pm;
    EXPECT_TRUE(pm.initialize(testDir, "assets", L"Local\\UndulateEpTableTestMem"));

    const std::string ep1 = "{0.0.0.00000000}.{11111111-2222-3333-4444-555566667777}";
    const std::string ep2 = "{0.0.0.00000000}.{aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee}";

    pm.onActiveDeviceChanged(ep1, "Speakers");
    auto cfg1 = pm.activeConfig();
    cfg1.bassTuner.enabled = true;
    pm.updateActiveConfig(cfg1);

    pm.onActiveDeviceChanged(ep2, "Headphones");
    auto cfg2 = pm.activeConfig();
    cfg2.virtualizer.enabled = true;
    pm.updateActiveConfig(cfg2);

    undulate::ipc::SharedMemoryTransport reader;
    EXPECT_TRUE(reader.openOrCreate(L"Local\\UndulateEpTableTestMem", false));
    auto table = std::make_unique<undulate::ipc::SharedConfigTable>();
    EXPECT_TRUE(reader.readConfigTable(*table));
    EXPECT_TRUE(table->slotCount == 2);

    auto scratch = std::make_unique<undulate::ipc::SharedConfigTable>();
    uint64_t s1 = 0, s2 = 0;
    undulate::ipc::SharedDspConfig out1{}, out2{};
    EXPECT_TRUE(reader.readConfigForEndpoint(s1, ep1.c_str(), out1, *scratch));
    EXPECT_TRUE(reader.readConfigForEndpoint(s2, ep2.c_str(), out2, *scratch));
    EXPECT_TRUE(out1.bassTunerEnabled == 1 && out1.virtualizerEnabled == 0);
    EXPECT_TRUE(out2.virtualizerEnabled == 1 && out2.bassTunerEnabled == 0);

    pm.bypassSharedMemoryForExit();
    EXPECT_TRUE(reader.readConfigTable(*table));
    EXPECT_TRUE(table->fallbackConfig.masterEnabled == 0);
    for (uint32_t i = 0; i < table->slotCount; ++i) {
        EXPECT_TRUE(table->slots[i].config.masterEnabled == 0);
    }

    std::filesystem::remove_all(testDir, ec);
}
