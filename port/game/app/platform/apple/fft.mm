// The Mac's FFT: Accelerate's vDSP (platform/platform.h).
#include <Accelerate/Accelerate.h>

#include "platform/platform.h"

namespace plat {

namespace {
struct VdspFft final : Fft {
    const int log2n;
    const vDSP_Length half;
    FFTSetup setup;
    explicit VdspFft(int l) : log2n(l), half((vDSP_Length)1 << (l - 1)), setup(vDSP_create_fftsetup(l, kFFTRadix2)) {}
    ~VdspFft() override { vDSP_destroy_fftsetup(setup); }
    void forward(const float *time, float *re, float *im) override {
        DSPSplitComplex z{re, im};
        vDSP_ctoz(reinterpret_cast<const DSPComplex *>(time), 2, &z, 1, half);
        vDSP_fft_zrip(setup, &z, 1, log2n, kFFTDirection_Forward);
    }
    void inverse(float *re, float *im, float *time) override {
        DSPSplitComplex y{re, im};
        vDSP_fft_zrip(setup, &y, 1, log2n, kFFTDirection_Inverse);
        vDSP_ztoc(&y, 1, reinterpret_cast<DSPComplex *>(time), 2, half);
    }
    void mul_add(const float *ar, const float *ai, const float *br, const float *bi, float *yr, float *yi, size_t n) override {
        DSPSplitComplex a{const_cast<float *>(ar), const_cast<float *>(ai)}, b{const_cast<float *>(br), const_cast<float *>(bi)}, y{yr, yi};
        vDSP_zvma(&a, 1, &b, 1, &y, 1, &y, 1, n);
    }
};
}  // namespace

std::unique_ptr<Fft> make_fft(int log2n) { return std::make_unique<VdspFft>(log2n); }

}  // namespace plat
