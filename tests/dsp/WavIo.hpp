#pragma once

#include <cstdint>
#include <cstring>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace undulate::test {

// Minimal IEEE Float 32-bit stereo WAV reader/writer for offline DSP verification.
inline void writeFloatWavStereo(const std::string& path,
                                uint32_t sampleRate,
                                const std::vector<float>& left,
                                const std::vector<float>& right) {
    if (left.size() != right.size()) {
        throw std::invalid_argument("Left and right channel lengths must match");
    }
    const uint16_t numChannels = 2;
    const uint16_t bitsPerSample = 32;
    const uint16_t audioFormat = 3; // IEEE float
    const uint32_t numFrames = static_cast<uint32_t>(left.size());
    const uint32_t dataSize = numFrames * numChannels * (bitsPerSample / 8);
    const uint32_t riffSize = 36 + dataSize;
    const uint32_t byteRate = sampleRate * numChannels * (bitsPerSample / 8);
    const uint16_t blockAlign = numChannels * (bitsPerSample / 8);

    std::ofstream out(path, std::ios::binary);
    if (!out) {
        throw std::runtime_error("Failed to open WAV file for writing: " + path);
    }

    auto writeU32 = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    auto writeU16 = [&](uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };

    out.write("RIFF", 4);
    writeU32(riffSize);
    out.write("WAVE", 4);

    out.write("fmt ", 4);
    writeU32(16);
    writeU16(audioFormat);
    writeU16(numChannels);
    writeU32(sampleRate);
    writeU32(byteRate);
    writeU16(blockAlign);
    writeU16(bitsPerSample);

    out.write("data", 4);
    writeU32(dataSize);
    for (size_t i = 0; i < left.size(); ++i) {
        out.write(reinterpret_cast<const char*>(&left[i]), sizeof(float));
        out.write(reinterpret_cast<const char*>(&right[i]), sizeof(float));
    }
}

struct StereoWav {
    uint32_t sampleRate = 0;
    std::vector<float> left;
    std::vector<float> right;
};

inline StereoWav readFloatWavStereo(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error("Failed to open WAV file for reading: " + path);
    }

    char header[12]{};
    in.read(header, 12);
    if (std::memcmp(header, "RIFF", 4) != 0 || std::memcmp(header + 8, "WAVE", 4) != 0) {
        throw std::runtime_error("Invalid WAV RIFF/WAVE header");
    }

    StereoWav wav;
    uint16_t channels = 0;
    uint16_t format = 0;
    uint16_t bits = 0;

    while (in && !in.eof()) {
        char chunkId[4]{};
        uint32_t chunkSize = 0;
        in.read(chunkId, 4);
        if (!in) break;
        in.read(reinterpret_cast<char*>(&chunkSize), 4);
        if (!in) break;

        if (std::memcmp(chunkId, "fmt ", 4) == 0) {
            in.read(reinterpret_cast<char*>(&format), 2);
            in.read(reinterpret_cast<char*>(&channels), 2);
            in.read(reinterpret_cast<char*>(&wav.sampleRate), 4);
            in.seekg(6, std::ios::cur);
            in.read(reinterpret_cast<char*>(&bits), 2);
            if (chunkSize > 16) {
                in.seekg(chunkSize - 16, std::ios::cur);
            }
        } else if (std::memcmp(chunkId, "data", 4) == 0) {
            if (format != 3 || channels != 2 || bits != 32) {
                throw std::runtime_error("Expected 32-bit float stereo WAV");
            }
            const size_t frames = chunkSize / (2 * sizeof(float));
            wav.left.resize(frames);
            wav.right.resize(frames);
            for (size_t i = 0; i < frames; ++i) {
                in.read(reinterpret_cast<char*>(&wav.left[i]), sizeof(float));
                in.read(reinterpret_cast<char*>(&wav.right[i]), sizeof(float));
            }
            break;
        } else {
            in.seekg(chunkSize, std::ios::cur);
        }
    }
    return wav;
}

} // namespace undulate::test
