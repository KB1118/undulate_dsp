#include "TestFramework.hpp"
#include "undulate/dsp/GraphicEqParser.hpp"

#include <fstream>
#include <sstream>

using namespace undulate::dsp;

UNDULATE_TEST(ParserParsesSquigLinkExampleFile) {
    std::ifstream file("squig link example.txt");
    EXPECT_TRUE(file.is_open());

    std::ostringstream buffer;
    buffer << file.rdbuf();

    const auto result = GraphicEqParser::parse(buffer.str(), true);
    EXPECT_TRUE(result.success);
    EXPECT_TRUE(result.rawPoints.size() == 127);
    EXPECT_NEAR(result.rawPoints.front().frequencyHz, 20.0, 1e-6);
    EXPECT_NEAR(result.rawPoints.front().gainDb, -14.7, 1e-6);
    EXPECT_NEAR(result.rawPoints.back().frequencyHz, 19871.0, 1e-6);
    EXPECT_NEAR(result.rawPoints.back().gainDb, -5.3, 1e-6);

    // Normalized points must have ~0 dB mean
    double sum = 0.0;
    for (const auto& pt : result.normalizedPoints) {
        sum += pt.gainDb;
    }
    EXPECT_NEAR(sum / static_cast<double>(result.normalizedPoints.size()), 0.0, 1e-6);
}

UNDULATE_TEST(ParserHandlesLogInterpolationAndErrors) {
    const auto res = GraphicEqParser::parse("GraphicEQ: 100 0.0; 1000 6.0; 10000 0.0");
    EXPECT_TRUE(res.success);
    // Log midpoint between 100 and 1000 is ~316.227 Hz -> raw gain = 3.0 dB
    const double mid = GraphicEqParser::evaluateInterpolatedDb(res.rawPoints, 316.227766);
    EXPECT_NEAR(mid, 3.0, 1e-3);

    // Reject missing header
    EXPECT_FALSE(GraphicEqParser::parse("20 0; 40 1").success);
    // Reject non-increasing frequencies
    EXPECT_FALSE(GraphicEqParser::parse("GraphicEQ: 100 0; 100 1").success);
    EXPECT_FALSE(GraphicEqParser::parse("GraphicEQ: 200 0; 100 1").success);
}
