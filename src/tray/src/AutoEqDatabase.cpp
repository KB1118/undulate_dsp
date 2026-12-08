#include "undulate/tray/AutoEqDatabase.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace undulate::tray {

namespace {

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::vector<std::string> splitTokens(const std::string& text) {
    std::istringstream iss(toLowerAscii(text));
    std::vector<std::string> tokens;
    std::string tok;
    while (iss >> tok) {
        tokens.push_back(std::move(tok));
    }
    return tokens;
}

} // namespace

bool AutoEqDatabase::load(const std::filesystem::path& assetsDir, const std::filesystem::path& cacheDir) {
    cacheDir_ = cacheDir;
    std::error_code ec;
    std::filesystem::create_directories(cacheDir_, ec);

    entries_.clear();
    idToIndex_.clear();
    bundledCurves_.clear();

    // Load bundled offline profiles first
    const auto bundledPath = assetsDir / "autoeq_bundled.tsv";
    if (std::filesystem::exists(bundledPath, ec)) {
        std::ifstream in(bundledPath);
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            std::istringstream ss(line);
            std::string name, source, rel, graphicEq;
            if (std::getline(ss, name, '\t') &&
                std::getline(ss, source, '\t') &&
                std::getline(ss, rel, '\t') &&
                std::getline(ss, graphicEq)) {
                bundledCurves_[rel] = graphicEq;
            }
        }
    }

    const auto indexPath = assetsDir / "autoeq_index.tsv";
    if (!std::filesystem::exists(indexPath, ec)) {
        return !bundledCurves_.empty();
    }

    std::ifstream in(indexPath);
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::istringstream ss(line);
        std::string name, source, rel;
        if (std::getline(ss, name, '\t') &&
            std::getline(ss, source, '\t') &&
            std::getline(ss, rel)) {
            AutoEqIndexEntry entry;
            entry.id = rel;
            entry.name = std::move(name);
            entry.source = std::move(source);
            entry.relativeUrl = std::move(rel);
            entry.isBundled = bundledCurves_.contains(entry.id);
            idToIndex_[entry.id] = entries_.size();
            entries_.push_back(std::move(entry));
        }
    }
    return !entries_.empty();
}

std::vector<AutoEqIndexEntry> AutoEqDatabase::search(const std::string& query, size_t limit) const {
    const auto tokens = splitTokens(query);
    std::vector<AutoEqIndexEntry> matches;
    matches.reserve(limit);

    // If query is empty, return bundled profiles first, then top entries.
    if (tokens.empty()) {
        for (const auto& e : entries_) {
            if (e.isBundled) {
                matches.push_back(e);
                if (matches.size() >= limit) return matches;
            }
        }
        for (const auto& e : entries_) {
            if (!e.isBundled) {
                matches.push_back(e);
                if (matches.size() >= limit) return matches;
            }
        }
        return matches;
    }

    struct Scored {
        size_t idx;
        int score;
    };
    std::vector<Scored> scored;

    for (size_t i = 0; i < entries_.size(); ++i) {
        const auto& e = entries_[i];
        const std::string nameLow = toLowerAscii(e.name);
        const std::string srcLow = toLowerAscii(e.source);
        bool allMatch = true;
        int score = 0;
        for (const auto& tok : tokens) {
            const size_t namePos = nameLow.find(tok);
            const size_t srcPos = srcLow.find(tok);
            if (namePos == std::string::npos && srcPos == std::string::npos) {
                allMatch = false;
                break;
            }
            if (namePos != std::string::npos) {
                score += (namePos == 0) ? 30 : 15;
            } else {
                score += 5;
            }
        }
        if (allMatch) {
            if (e.isBundled) score += 20;
            if (srcLow.find("oratory1990") != std::string::npos) score += 8;
            if (srcLow.find("crinacle") != std::string::npos) score += 5;
            scored.push_back({i, score});
        }
    }

    std::partial_sort(
        scored.begin(),
        scored.begin() + std::min(limit, scored.size()),
        scored.end(),
        [&](const Scored& a, const Scored& b) {
            if (a.score != b.score) return a.score > b.score;
            return entries_[a.idx].name < entries_[b.idx].name;
        });

    const size_t count = std::min(limit, scored.size());
    for (size_t i = 0; i < count; ++i) {
        matches.push_back(entries_[scored[i].idx]);
    }
    return matches;
}

const AutoEqIndexEntry* AutoEqDatabase::findById(const std::string& id) const {
    auto it = idToIndex_.find(id);
    if (it == idToIndex_.end()) return nullptr;
    return &entries_[it->second];
}

std::string AutoEqDatabase::sanitizeCacheFilename(const std::string& id) {
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : id) {
        hash ^= c;
        hash *= 1099511628211ULL;
    }
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%016llx.txt", static_cast<unsigned long long>(hash));
    return std::string(buf);
}

std::string AutoEqDatabase::urlEncodePathSegment(const std::string& segment) {
    std::ostringstream oss;
    for (unsigned char c : segment) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            oss << static_cast<char>(c);
        } else {
            char hex[8]{};
            std::snprintf(hex, sizeof(hex), "%%%02X", static_cast<unsigned int>(c));
            oss << hex;
        }
    }
    return oss.str();
}

bool AutoEqDatabase::httpGetText(const std::string& host, const std::string& path, std::string& outBody, std::string& outErr) {
    auto utf8ToWide = [](const std::string& s) {
        if (s.empty()) return std::wstring{};
        int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        std::wstring w(static_cast<size_t>(std::max(len - 1, 0)), L'\0');
        if (len > 1) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), len);
        return w;
    };

    HINTERNET hSession = WinHttpOpen(L"Undulate/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        outErr = "WinHttpOpen failed";
        return false;
    }

    const std::wstring wHost = utf8ToWide(host);
    const std::wstring wPath = utf8ToWide(path);
    HINTERNET hConnect = WinHttpConnect(hSession, wHost.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outErr = "WinHttpConnect failed";
        return false;
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect, L"GET", wPath.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outErr = "WinHttpOpenRequest failed";
        return false;
    }

    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                                 WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
              WinHttpReceiveResponse(hRequest, nullptr);

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    if (ok) {
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    }

    outBody.clear();
    if (ok && statusCode == 200) {
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD readBytes = 0;
            if (WinHttpReadData(hRequest, chunk.data(), avail, &readBytes) && readBytes > 0) {
                outBody.append(chunk.data(), readBytes);
            }
        }
    } else {
        outErr = "HTTP request failed with status " + std::to_string(statusCode);
        ok = FALSE;
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return ok != FALSE;
}

bool AutoEqDatabase::resolveCurve(
    const std::string& id,
    std::string& outGraphicEqText,
    undulate::dsp::GraphicEqParseResult& outParsed,
    std::string& outError) {

    const auto* entry = findById(id);
    if (!entry) {
        outError = "Model not found in AutoEq index";
        return false;
    }

    // 1. Check bundled offline data
    if (auto it = bundledCurves_.find(id); it != bundledCurves_.end()) {
        outGraphicEqText = it->second;
        outParsed = undulate::dsp::GraphicEqParser::parse(outGraphicEqText);
        if (outParsed.success) return true;
    }

    // 2. Check local disk cache
    const auto cachePath = cacheDir_ / sanitizeCacheFilename(id);
    std::error_code ec;
    if (std::filesystem::exists(cachePath, ec)) {
        std::ifstream in(cachePath);
        std::ostringstream ss;
        ss << in.rdbuf();
        outGraphicEqText = ss.str();
        outParsed = undulate::dsp::GraphicEqParser::parse(outGraphicEqText);
        if (outParsed.success) return true;
    }

    // 3. Fetch from GitHub AutoEq repository
    const std::string filePart = urlEncodePathSegment(entry->name + " GraphicEQ.txt");
    const std::string urlPath = "/jaakkopasanen/AutoEq/master/results/" + entry->relativeUrl + "/" + filePart;

    std::string body;
    if (!httpGetText("raw.githubusercontent.com", urlPath, body, outError)) {
        return false;
    }

    outParsed = undulate::dsp::GraphicEqParser::parse(body);
    if (!outParsed.success) {
        outError = "Downloaded profile failed GraphicEQ parse: " + outParsed.errorMessage;
        return false;
    }

    outGraphicEqText = std::move(body);
    std::ofstream out(cachePath, std::ios::binary);
    out.write(outGraphicEqText.data(), static_cast<std::streamsize>(outGraphicEqText.size()));
    return true;
}

} // namespace undulate::tray
