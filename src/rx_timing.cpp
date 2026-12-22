#include "rx_timing.hpp"

#include <cmath>

namespace sdr {

const char *to_string(TimingMode m) { return m == TimingMode::Off ? "off" : "mm"; }

bool parse_timing_mode(const std::string &s, TimingMode &out) {
    if (s == "off") {
        out = TimingMode::Off;
        return true;
    }
    if (s == "mm") {
        out = TimingMode::MuellerMuller;
        return true;
    }
    return false;
}

cf interpolate(const std::vector<cf> &y, double pos) {
    const long i = static_cast<long>(std::floor(pos));
    const float frac = static_cast<float>(pos - static_cast<double>(i));
    if (frac < 1e-6f || i + 1 >= static_cast<long>(y.size())) return y[static_cast<size_t>(i)];
    return y[static_cast<size_t>(i)] * (1.f - frac) + y[static_cast<size_t>(i) + 1] * frac;
}

void MuellerMuller::update(cf w, cf d) {
    const double dd = std::norm(d);
    if (has_prev_ && dd > 0.0) {
        err_ = static_cast<double>(std::real(std::conj(prev_d_) * w - std::conj(d) * prev_w_)) / dd;
        integ_ += ki_ * err_;
        // раньше (e > 0) - сдвигаемся позже, поэтому смещение растёт
        tau_ += static_cast<double>(SYM_LEN) * (kp_ * err_ + integ_);
        const double limit = static_cast<double>(SYM_LEN);
        if (tau_ > limit) tau_ = limit;
        if (tau_ < -limit) tau_ = -limit;
    }
    prev_w_ = w;
    prev_d_ = d;
    has_prev_ = true;
}

}  // namespace sdr
