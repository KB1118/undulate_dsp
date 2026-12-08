#pragma once

#include <complex>
#include <cstddef>
#include <vector>

namespace undulate::dsp {

// Dependency-free iterative radix-2 Cooley-Tukey FFT.
// Pre-computes bit-reversal and twiddle factors for zero-allocation real-time execution.
class Fft {
public:
    using Complex = std::complex<double>;

    Fft() = default;
    explicit Fft(size_t size);

    void init(size_t size);
    size_t size() const noexcept { return size_; }
    bool isValid() const noexcept { return size_ >= 2 && (size_ & (size_ - 1)) == 0; }

    // In-place complex FFT / IFFT (IFFT divides by size).
    void forward(std::vector<Complex>& data) const;
    void inverse(std::vector<Complex>& data) const;

    // Convenience wrappers using pre-sized buffers (no heap allocations if sized to size_).
    void forwardReal(const float* input, std::vector<Complex>& spectrum) const;
    void inverseReal(std::vector<Complex>& spectrum, float* output) const;

    static size_t nextPowerOfTwo(size_t value) noexcept;

private:
    size_t size_ = 0;
    std::vector<size_t> bitReversed_;
    std::vector<Complex> twiddles_;
    std::vector<Complex> invTwiddles_;
};

} // namespace undulate::dsp
