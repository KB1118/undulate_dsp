#include "undulate/dsp/GraphicEqParser.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <string>

namespace undulate::dsp {

namespace {

std::string trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
        --end;
    }
    return std::string(sv.substr(start, end - start));
}

bool startsWithCaseInsensitive(std::string_view text, std::string_view prefix) {
    if (text.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(text[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

bool parseDoubleStrict(const std::string& token, double& out) {
    if (token.empty()) {
        return false;
    }
    char* endPtr = nullptr;
    out = std::strtod(token.c_str(), &endPtr);
    if (endPtr != token.c_str() + token.size() || !std::isfinite(out)) {
        return false;
    }
    return true;
}

} // namespace

const std::array<double, kAutoEqStandardBandCount>& GraphicEqParser::standardFrequencies() noexcept {
    static constexpr std::array<double, kAutoEqStandardBandCount> kFreqs = {
        20, 21, 22, 23, 24, 26, 27, 29, 30, 32, 34, 36, 38, 40, 43, 45, 48, 50, 53, 56,
        59, 63, 66, 70, 74, 78, 83, 87, 92, 97, 103, 109, 115, 121, 128, 136, 143, 151,
        160, 169, 178, 188, 199, 210, 222, 235, 248, 262, 277, 292, 309, 326, 345, 364,
        385, 406, 429, 453, 479, 506, 534, 565, 596, 630, 665, 703, 743, 784, 829, 875,
        924, 977, 1032, 1090, 1151, 1216, 1284, 1357, 1433, 1514, 1599, 1689, 1784, 1885,
        1991, 2103, 2221, 2347, 2479, 2618, 2766, 2921, 3086, 3260, 3443, 3637, 3842,
        4058, 4287, 4528, 4783, 5052, 5337, 5637, 5955, 6290, 6644, 7018, 7414, 7831,
        8272, 8738, 9230, 9749, 10298, 10878, 11490, 12137, 12821, 13543, 14305, 15110,
        15961, 16860, 17809, 18812, 19871
    };
    return kFreqs;
}

GraphicEqParseResult GraphicEqParser::parse(std::string_view text, bool requireStandard127Bands) {
    GraphicEqParseResult result;
    std::string cleaned = trim(text);

    // Strip UTF-8 BOM if present
    if (cleaned.size() >= 3 &&
        static_cast<unsigned char>(cleaned[0]) == 0xEF &&
        static_cast<unsigned char>(cleaned[1]) == 0xBB &&
        static_cast<unsigned char>(cleaned[2]) == 0xBF) {
        cleaned = trim(cleaned.substr(3));
    }

    constexpr std::string_view kPrefix = "GraphicEQ:";
    if (!startsWithCaseInsensitive(cleaned, kPrefix)) {
        result.errorMessage = "Missing 'GraphicEQ:' header";
        return result;
    }

    std::string body = cleaned.substr(kPrefix.size());
    std::stringstream ss(body);
    std::string segment;
    double prevFreq = 0.0;

    while (std::getline(ss, segment, ';')) {
        std::string item = trim(segment);
        if (item.empty()) {
            continue;
        }

        std::istringstream pairStream(item);
        std::string freqToken;
        std::string gainToken;
        std::string extraToken;
        if (!(pairStream >> freqToken >> gainToken) || (pairStream >> extraToken)) {
            result.errorMessage = "Invalid frequency/gain pair: '" + item + "'";
            result.rawPoints.clear();
            return result;
        }

        double freq = 0.0;
        double gain = 0.0;
        if (!parseDoubleStrict(freqToken, freq) || !parseDoubleStrict(gainToken, gain)) {
            result.errorMessage = "Non-numeric frequency or gain in: '" + item + "'";
            result.rawPoints.clear();
            return result;
        }

        if (freq <= 0.0 || freq <= prevFreq) {
            result.errorMessage = "Frequencies must be positive and strictly increasing";
            result.rawPoints.clear();
            return result;
        }

        // Guard against extreme typo boosts (e.g. +55 dB instead of +5.5 dB)
        gain = std::clamp(gain, -40.0, 40.0);

        result.rawPoints.push_back({freq, gain});
        prevFreq = freq;
    }

    if (result.rawPoints.size() < 2) {
        result.errorMessage = "GraphicEQ data must contain at least 2 frequency points";
        result.rawPoints.clear();
        return result;
    }

    if (requireStandard127Bands) {
        const auto& stdFreqs = standardFrequencies();
        if (result.rawPoints.size() != stdFreqs.size()) {
            result.errorMessage = "Expected 127 standard frequencies";
            result.rawPoints.clear();
            return result;
        }
        for (size_t i = 0; i < stdFreqs.size(); ++i) {
            if (std::abs(result.rawPoints[i].frequencyHz - stdFreqs[i]) > 0.5) {
                result.errorMessage = "Frequency table does not match standard 127-band layout";
                result.rawPoints.clear();
                return result;
            }
        }
    }

    // Perceived-loudness normalization: center log-spaced points around 0 dB mean.
    double sum = 0.0;
    for (const auto& pt : result.rawPoints) {
        sum += pt.gainDb;
    }
    result.meanOffsetDb = sum / static_cast<double>(result.rawPoints.size());

    result.normalizedPoints = result.rawPoints;
    for (auto& pt : result.normalizedPoints) {
        pt.gainDb = std::clamp(pt.gainDb - result.meanOffsetDb, -24.0, 24.0);
    }

    result.success = true;
    return result;
}

double GraphicEqParser::evaluateInterpolatedDb(const std::vector<FrequencyGainPoint>& points, double freqHz) noexcept {
    if (points.empty()) {
        return 0.0;
    }
    if (points.size() == 1 || freqHz <= points.front().frequencyHz) {
        return points.front().gainDb;
    }
    if (freqHz >= points.back().frequencyHz) {
        return points.back().gainDb;
    }

    auto it = std::lower_bound(
        points.begin(), points.end(), freqHz,
        [](const FrequencyGainPoint& pt, double f) { return pt.frequencyHz < f; });

    if (it == points.begin()) {
        return points.front().gainDb;
    }
    if (it == points.end()) {
        return points.back().gainDb;
    }

    const auto& p1 = *(it - 1);
    const auto& p2 = *it;
    const double logF = std::log(freqHz);
    const double logF1 = std::log(p1.frequencyHz);
    const double logF2 = std::log(p2.frequencyHz);
    const double denom = std::max(logF2 - logF1, 1e-12);
    const double t = std::clamp((logF - logF1) / denom, 0.0, 1.0);
    return p1.gainDb + t * (p2.gainDb - p1.gainDb);
}

} // namespace undulate::dsp
