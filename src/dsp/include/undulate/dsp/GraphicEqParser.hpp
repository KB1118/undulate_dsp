#pragma once

#include "undulate/dsp/Types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace undulate::dsp {

struct GraphicEqParseResult {
    bool success = false;
    std::string errorMessage;
    std::vector<FrequencyGainPoint> rawPoints;
    std::vector<FrequencyGainPoint> normalizedPoints;
    double meanOffsetDb = 0.0;
};

// Parses and normalizes GraphicEQ files exported from squig.link / autoeq.app:
// Example: "GraphicEQ: 20 -14.7; 21 -15.0; ...; 19871 -5.3"
class GraphicEqParser {
public:
    static GraphicEqParseResult parse(std::string_view text, bool requireStandard127Bands = false);

    // Evaluates log-frequency interpolated gain in dB at any frequency.
    static double evaluateInterpolatedDb(const std::vector<FrequencyGainPoint>& points, double freqHz) noexcept;

    // Standard 127 log-spaced frequencies expected in 127-band AutoEq exports (20 .. 19871 Hz).
    static const std::array<double, kAutoEqStandardBandCount>& standardFrequencies() noexcept;
};

} // namespace undulate::dsp
