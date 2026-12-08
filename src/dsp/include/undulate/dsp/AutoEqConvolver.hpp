#pragma once

#include "undulate/dsp/Fft.hpp"
#include "undulate/dsp/Types.hpp"

#include <cstddef>
#include <vector>

namespace undulate::dsp {

// Minimum-phase FIR convolver using uniform partitioned overlap-add FFT convolution.
// Converts a frequency-gain curve (such as 127-band squig.link GraphicEQ data) into a
// minimum-phase impulse response and filters stereo audio in real time with zero allocations.
class AutoEqConvolver {
public:
    void prepare(double sampleRate, size_t partitionSize = 1024);
    void reset();

    void setConfig(const AutoEqConfig& config);
    const AutoEqConfig& config() const noexcept { return config_; }

    // Evaluates theoretical target curve gain in dB at freqHz (for UI graphing & auto-gain).
    double evaluateTargetDb(double freqHz) const noexcept;
    double maxPositiveGainDb() const noexcept { return maxPositiveGainDb_; }

    size_t latencySamples() const noexcept { return active_ ? partitionSize_ : 0; }

    void process(float* left, float* right, size_t numFrames);

private:
    void rebuildImpulseResponse();
    void processPartitionBlock();

    double sampleRate_ = 48000.0;
    size_t partitionSize_ = 1024;
    size_t fftSize_ = 2048;
    size_t impulseLength_ = 4096;
    size_t numPartitions_ = 4;

    AutoEqConfig config_;
    bool active_ = false;
    double maxPositiveGainDb_ = 0.0;

    Fft fft_;
    Fft cepstralFft_;

    // Partitioned filter spectra: [partition][bin]
    std::vector<std::vector<Fft::Complex>> filterPartitions_;

    // Frequency delay lines (FDL) for L and R: [partition][bin]
    std::vector<std::vector<Fft::Complex>> fdlLeft_;
    std::vector<std::vector<Fft::Complex>> fdlRight_;
    size_t fdlHead_ = 0;

    // Staging & overlap-add ring buffers
    std::vector<float> inStageLeft_;
    std::vector<float> inStageRight_;
    size_t inCount_ = 0;

    std::vector<float> overlapLeft_;
    std::vector<float> overlapRight_;

    std::vector<float> outRingLeft_;
    std::vector<float> outRingRight_;
    size_t outReadPos_ = 0;
    size_t outWritePos_ = 0;
    size_t outAvailable_ = 0;

    // Pre-allocated scratch buffers for audio thread & impulse rebuild
    std::vector<Fft::Complex> fftWork_;
    std::vector<Fft::Complex> accumLeft_;
    std::vector<Fft::Complex> accumRight_;
    std::vector<float> ifftOut_;
    std::vector<Fft::Complex> cepstralSpectrum_;
    std::vector<float> impulseScratch_;
    std::vector<float> partitionPadded_;
};

} // namespace undulate::dsp
