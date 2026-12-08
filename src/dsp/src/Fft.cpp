#include "undulate/dsp/Fft.hpp"
#include "undulate/dsp/Types.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <stdexcept>

namespace undulate::dsp {

Fft::Fft(size_t size) {
    init(size);
}

size_t Fft::nextPowerOfTwo(size_t value) noexcept {
    if (value <= 2) {
        return 2;
    }
    size_t p = 1;
    while (p < value) {
        p <<= 1;
    }
    return p;
}

void Fft::init(size_t size) {
    if (size < 2 || (size & (size - 1)) != 0) {
        throw std::invalid_argument("FFT size must be a power of two >= 2");
    }
    size_ = size;

    size_t log2N = 0;
    for (size_t tmp = size; tmp > 1; tmp >>= 1) {
        ++log2N;
    }

    bitReversed_.resize(size_);
    for (size_t i = 0; i < size_; ++i) {
        size_t rev = 0;
        for (size_t b = 0; b < log2N; ++b) {
            if ((i >> b) & 1U) {
                rev |= size_t{1} << (log2N - 1 - b);
            }
        }
        bitReversed_[i] = rev;
    }

    twiddles_.resize(size_ / 2);
    invTwiddles_.resize(size_ / 2);
    for (size_t k = 0; k < size_ / 2; ++k) {
        const double angle = -kTwoPi * static_cast<double>(k) / static_cast<double>(size_);
        twiddles_[k] = Complex(std::cos(angle), std::sin(angle));
        invTwiddles_[k] = Complex(std::cos(-angle), std::sin(-angle));
    }
}

void Fft::forward(std::vector<Complex>& data) const {
    assert(data.size() == size_);
    for (size_t i = 0; i < size_; ++i) {
        const size_t j = bitReversed_[i];
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    for (size_t len = 2; len <= size_; len <<= 1) {
        const size_t half = len >> 1;
        const size_t step = size_ / len;
        for (size_t i = 0; i < size_; i += len) {
            for (size_t k = 0; k < half; ++k) {
                const Complex w = twiddles_[k * step];
                const Complex u = data[i + k];
                const Complex t = w * data[i + k + half];
                data[i + k] = u + t;
                data[i + k + half] = u - t;
            }
        }
    }
}

void Fft::inverse(std::vector<Complex>& data) const {
    assert(data.size() == size_);
    for (size_t i = 0; i < size_; ++i) {
        const size_t j = bitReversed_[i];
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }

    for (size_t len = 2; len <= size_; len <<= 1) {
        const size_t half = len >> 1;
        const size_t step = size_ / len;
        for (size_t i = 0; i < size_; i += len) {
            for (size_t k = 0; k < half; ++k) {
                const Complex w = invTwiddles_[k * step];
                const Complex u = data[i + k];
                const Complex t = w * data[i + k + half];
                data[i + k] = u + t;
                data[i + k + half] = u - t;
            }
        }
    }

    const double invN = 1.0 / static_cast<double>(size_);
    for (size_t i = 0; i < size_; ++i) {
        data[i] *= invN;
    }
}

void Fft::forwardReal(const float* input, std::vector<Complex>& spectrum) const {
    assert(spectrum.size() == size_);
    for (size_t i = 0; i < size_; ++i) {
        spectrum[i] = Complex(static_cast<double>(input[i]), 0.0);
    }
    forward(spectrum);
}

void Fft::inverseReal(std::vector<Complex>& spectrum, float* output) const {
    assert(spectrum.size() == size_);
    inverse(spectrum);
    for (size_t i = 0; i < size_; ++i) {
        output[i] = static_cast<float>(spectrum[i].real());
    }
}

} // namespace undulate::dsp
