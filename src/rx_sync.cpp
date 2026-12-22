#include "rx_sync.hpp"

#include <cmath>

#include "rx_dsp.hpp"

namespace sdr {

namespace {
constexpr size_t kMaxMarker = 64;
}

float raw_correlation(const std::vector<cf> &y, size_t t, const std::vector<int> &marker) {
    const size_t P = marker.size();
    cf S(0.f, 0.f);
    float E = 0.f;
    for (size_t k = 0; k + 1 < P; ++k) {
        const cf a = y[t + k * SYM_LEN];
        const cf b = y[t + (k + 1) * SYM_LEN];
        S += b * std::conj(a) * static_cast<float>(marker[k] * marker[k + 1]);
        E += 0.5f * (std::norm(a) + std::norm(b));
    }
    return E > 1e-9f ? std::abs(S) / E : 0.f;
}

float detector_metric(const std::vector<cf> &y, size_t t, const std::vector<int> &marker, float min_power) {
    const size_t P = marker.size();
    float pw[kMaxMarker];
    float E = 0.f;
    cf S(0.f, 0.f);
    for (size_t k = 0; k < P; ++k) pw[k] = std::norm(y[t + k * SYM_LEN]);
    for (size_t k = 0; k + 1 < P; ++k) {
        S += y[t + (k + 1) * SYM_LEN] * std::conj(y[t + k * SYM_LEN]) * static_cast<float>(marker[k] * marker[k + 1]);
        E += 0.5f * (pw[k] + pw[k + 1]);
    }
    if (E < min_power * static_cast<float>(P - 1)) return 0.f;

    // у маркера постоянная амплитуда, окно должно целиком лежать на нём
    const float mean = E / static_cast<float>(P - 1);
    size_t strong = 0;
    for (size_t k = 0; k < P; ++k)
        if (pw[k] > 0.25f * mean) ++strong;
    if (strong + 3 < P) return 0.f;
    return std::abs(S) / E;
}

MarkerEstimate estimate_marker(const std::vector<cf> &y, size_t t, const std::vector<int> &marker) {
    const size_t P = marker.size();
    MarkerEstimate est;

    // частота: угол суммы разностей = поворот за символ
    cf S(0.f, 0.f);
    float E = 0.f;
    for (size_t k = 0; k + 1 < P; ++k) {
        const cf a = y[t + k * SYM_LEN];
        const cf b = y[t + (k + 1) * SYM_LEN];
        S += b * std::conj(a) * static_cast<float>(marker[k] * marker[k + 1]);
        E += 0.5f * (std::norm(a) + std::norm(b));
    }
    est.diff_sum = S;
    est.energy = E;
    est.theta = std::arg(S);

    // фаза и амплитуда после компенсации частоты
    cf c(0.f, 0.f);
    for (size_t k = 0; k < P; ++k)
        c += y[t + k * SYM_LEN] * std::polar(1.0f, -est.theta * static_cast<float>(k)) * static_cast<float>(marker[k]);
    est.phase = std::arg(c);
    est.amplitude = std::abs(c) / static_cast<float>(P);
    return est;
}

std::vector<float> correlation_curve(const std::vector<cf> &x, const std::vector<int> &marker, float min_power) {
    const std::vector<cf> y = boxcar_mf(x);
    std::vector<float> out(2 * y.size(), 0.f);
    const size_t span = (marker.size() - 1) * SYM_LEN;
    for (size_t t = SYM_LEN - 1; t + span < y.size(); ++t) {
        out[2 * t] = raw_correlation(y, t, marker);
        out[2 * t + 1] = detector_metric(y, t, marker, min_power);
    }
    return out;
}

}  // namespace sdr
