#pragma once

#include "undulate/dsp/GraphicEqParser.hpp"

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace undulate::tray {

struct AutoEqIndexEntry {
    std::string id;          // Deterministic key (e.g., "crinacle/711 in-ear/...")
    std::string name;        // Headphone display name
    std::string source;      // Measurement author / rig
    std::string relativeUrl; // Relative URL under AutoEq results/
    bool isBundled = false;
};

// Loads the 6,290-model AutoEq index and 18 bundled offline profiles.
// Non-bundled models are fetched on-demand via WinHTTP and cached locally.
class AutoEqDatabase {
public:
    bool load(const std::filesystem::path& assetsDir, const std::filesystem::path& cacheDir);

    size_t entryCount() const noexcept { return entries_.size(); }
    size_t bundledCount() const noexcept { return bundledCurves_.size(); }

    std::vector<AutoEqIndexEntry> search(const std::string& query, size_t limit = 40) const;
    const AutoEqIndexEntry* findById(const std::string& id) const;

    // Returns parsed GraphicEQ curve (from bundled, cache, or remote download).
    bool resolveCurve(const std::string& id,
                      std::string& outGraphicEqText,
                      undulate::dsp::GraphicEqParseResult& outParsed,
                      std::string& outError);

private:
    static std::string sanitizeCacheFilename(const std::string& id);
    static std::string urlEncodePathSegment(const std::string& segment);
    static bool httpGetText(const std::string& host, const std::string& path, std::string& outBody, std::string& outErr);

    std::filesystem::path cacheDir_;
    std::vector<AutoEqIndexEntry> entries_;
    std::unordered_map<std::string, size_t> idToIndex_;
    std::unordered_map<std::string, std::string> bundledCurves_;
};

} // namespace undulate::tray
