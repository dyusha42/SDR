#include "rx_dsp.hpp"

#include <algorithm>
#include <cmath>

#include "rx_sync.hpp"
#include "rx_timing.hpp"

namespace sdr {

namespace {

constexpr float kPi = 3.14159265358979f;

enum class Status { Ok, Incomplete, Bad };

// параметры одного разбора кадра
struct Context {
    ModKind mod;
    FrameFormat fmt;
    double fs;
    size_t max_frame_samples;
    float min_power;
    TimingMode timing;
    double mm_kp, mm_ki, mm_tau0;
};

struct Decoded {
    Status status = Status::Bad;
    bool complete = false;        // принят весь кадр (даже если CRC не сошёлся)
    Frame frame;
    std::vector<uint8_t> bits;    // биты после маркера: длина, данные, CRC
    size_t end_y = 0;
};

enum class Fetch { Ok, Wait, Invalid };

// отсчёт фильтра в дробной позиции; Wait - данных ещё нет
Fetch fetch(const std::vector<cf> &y, double pos, cf &out) {
    if (pos < 0.0) return Fetch::Invalid;
    const size_t i = static_cast<size_t>(std::floor(pos));
    const bool fractional = pos - static_cast<double>(i) > 1e-6;
    if (i >= y.size() || (fractional && i + 1 >= y.size())) return Fetch::Wait;
    out = interpolate(y, pos);
    return Fetch::Ok;
}

// ближайшая точка созвездия
cf decide(ModKind mod, cf w) {
    if (mod == ModKind::BPSK) return cf(w.real() < 0 ? -1.f : 1.f, 0.f);
    return cf(w.real() < 0 ? -1.f : 1.f, w.imag() < 0 ? -1.f : 1.f);
}

float wrap_pi(float a) {
    while (a > kPi) a -= 2.f * kPi;
    while (a < -kPi) a += 2.f * kPi;
    return a;
}

Decoded decode_frame(const std::vector<cf> &y, size_t t, const Context &c) {
    Decoded out;
    const std::vector<int> &marker = preamble_symbols(c.fmt.preamble);
    const size_t P = marker.size();
    const size_t n = y.size();
    if (t + (P - 1) * SYM_LEN >= n) {
        out.status = Status::Incomplete;
        return out;
    }

    // оценки по первому маркеру
    const MarkerEstimate est = estimate_marker(y, t, marker);
    const float A = est.amplitude;
    if (!(A * A > c.min_power * 0.25f)) return out;

    Frame &f = out.frame;
    const double symbol_rate = c.fs / SYM_LEN;
    f.amplitude = A;
    f.theta_rad = est.theta;
    f.phase_rad = est.phase;
    f.marker_len = P;
    f.sync_metric = est.energy > 0.f ? std::abs(est.diff_sum) / est.energy : 0.0;
    f.cfo_marker_hz = static_cast<double>(est.theta) / (2.0 * kPi) * symbol_rate;
    f.cfo_hz = f.cfo_marker_hz;

    // фазовая модель: символ k повёрнут на theta * k + phi0
    float theta = est.theta, phi0 = est.phase;
    auto corrected = [&](cf z, size_t k, float extra) { return z * std::polar(1.0f / A, -(theta * static_cast<float>(k) + phi0 + extra)); };
    for (size_t k = 0; k < P; ++k) {
        const cf z = y[t + k * SYM_LEN];
        f.raw_symbols.push_back(z / A);
        f.corr_symbols.push_back(corrected(z, k, 0.f));
    }

    // петля Костаса и тактовая синхронизация
    const float alpha = 0.05f, beta = alpha * alpha / 4.0f;
    float ph = 0.f, fr = 0.f;
    const bool use_mm = c.timing == TimingMode::MuellerMuller;
    MuellerMuller mm(c.mm_kp, c.mm_ki, c.mm_tau0);

    const int bps = (c.mod == ModKind::BPSK) ? 1 : 2;
    size_t need_bits = 0, mid_at = static_cast<size_t>(-1), k = P, d_idx = 0;
    bool mid_done = !c.fmt.midamble;
    double pe = 0.0, ps = 0.0;

    while (true) {
        // после первого байта известна длина кадра
        if (need_bits == 0 && out.bits.size() >= 8) {
            size_t len = 0;
            for (int j = 0; j < 8; ++j) len = (len << 1) | out.bits[j];
            need_bits = (len + 3) * 8;
            if (frame_symbols(len, c.mod, c.fmt) * SYM_LEN > c.max_frame_samples) return out;
            if (c.fmt.midamble) mid_at = midamble_position(need_bits / bps);
        }
        if (need_bits != 0 && out.bits.size() >= need_bits) break;

        const double tau = use_mm ? mm.offset() : 0.0;

        // второй маркер: по набегу фазы между маркерами уточняем частоту
        if (!mid_done && d_idx == mid_at) {
            cf csum(0.f, 0.f);
            cf zs[64];
            for (size_t m = 0; m < P; ++m) {
                const Fetch r = fetch(y, static_cast<double>(t + (k + m) * SYM_LEN) + tau, zs[m]);
                if (r == Fetch::Wait) {
                    out.status = Status::Incomplete;
                    return out;
                }
                if (r == Fetch::Invalid) return out;
                csum += zs[m] * std::polar(1.0f, -theta * static_cast<float>(k + m)) * static_cast<float>(marker[m]);
            }
            const float eps = wrap_pi(std::arg(csum) - est.phase) / static_cast<float>(k);
            theta += eps;
            phi0 = est.phase - eps * static_cast<float>(P - 1) / 2.f;
            ph = 0.f;
            fr = 0.f;
            f.cfo_hz = static_cast<double>(theta) / (2.0 * kPi) * symbol_rate;
            for (size_t m = 0; m < P; ++m) {
                f.raw_symbols.push_back(zs[m] / A);
                f.corr_symbols.push_back(corrected(zs[m], k + m, 0.f));
            }
            f.midamble_start = k;
            k += P;
            mid_done = true;
            continue;
        }

        cf z;
        const Fetch r = fetch(y, static_cast<double>(t + k * SYM_LEN) + tau, z);
        if (r == Fetch::Wait) {
            out.status = Status::Incomplete;
            return out;
        }
        if (r == Fetch::Invalid) return out;

        f.raw_symbols.push_back(z / A);
        const cf w = corrected(z, k, ph);
        const cf d = decide(c.mod, w);
        out.bits.push_back(w.real() > 0 ? 1 : 0);
        if (c.mod == ModKind::QPSK) out.bits.push_back(w.imag() > 0 ? 1 : 0);

        const float err = std::arg(w * std::conj(d));
        fr += beta * err;
        ph += fr + alpha * err;
        if (use_mm) mm.update(w, d);

        f.tau_trace.push_back(static_cast<float>(tau));
        f.ted_trace.push_back(static_cast<float>(mm.last_error()));
        f.corr_symbols.push_back(w);
        pe += std::norm(w - d);
        ps += std::norm(d);
        ++k;
        ++d_idx;
    }
    out.complete = true;

    // проверка CRC
    const std::vector<uint8_t> bytes = bits_to_bytes(out.bits);
    const size_t len = bytes[0];
    const uint16_t crc_rx = static_cast<uint16_t>((bytes[len + 1] << 8) | bytes[len + 2]);
    out.end_y = t + (frame_symbols(len, c.mod, c.fmt) - 1) * SYM_LEN;
    if (crc16_ccitt(bytes.data(), len + 1) != crc_rx) return out;

    f.text.assign(bytes.begin() + 1, bytes.begin() + 1 + static_cast<long>(len));
    f.snr_db = 10.0 * std::log10(ps / std::max(pe, 1e-9));
    f.evm_pct = 100.0 * std::sqrt(pe / std::max(ps, 1e-9));

    // моменты |E[s^2]| и |E[s^4]| по данным (BPSK: m2~1, m4~1; QPSK: m2~0, m4~1)
    cf s2(0.f, 0.f), s4(0.f, 0.f);
    size_t n_data = 0;
    for (size_t i = P; i < f.corr_symbols.size(); ++i) {
        if (f.midamble_start > 0 && i >= f.midamble_start && i < f.midamble_start + P) continue;
        const cf w = f.corr_symbols[i];
        const float mag = std::abs(w);
        if (mag < 1e-5f) continue;
        const cf u = w / mag;
        const cf u2 = u * u;
        s2 += u2;
        s4 += u2 * u2;
        ++n_data;
    }
    if (n_data > 0) {
        f.m2 = std::abs(s2) / static_cast<double>(n_data);
        f.m4 = std::abs(s4) / static_cast<double>(n_data);
    }
    out.status = Status::Ok;
    return out;
}

}  // namespace

std::vector<cf> to_complex(const int16_t *iq, size_t n_complex) {
    std::vector<cf> x(n_complex);
    for (size_t i = 0; i < n_complex; ++i) x[i] = cf(static_cast<float>(iq[2 * i]), static_cast<float>(iq[2 * i + 1]));
    return x;
}

std::vector<cf> boxcar_mf(const std::vector<cf> &x) {
    std::vector<cf> y(x.size());
    std::complex<double> acc(0.0, 0.0);
    for (size_t n = 0; n < x.size(); ++n) {
        acc += std::complex<double>(x[n]);
        if (n >= static_cast<size_t>(SYM_LEN)) acc -= std::complex<double>(x[n - SYM_LEN]);
        y[n] = cf(static_cast<float>(acc.real() / SYM_LEN), static_cast<float>(acc.imag() / SYM_LEN));
    }
    return y;
}

StreamDecoder::StreamDecoder(ModKind mod, double sample_rate_hz, FrameFormat fmt, size_t max_frame_samples)
    : mod_(mod), fmt_(fmt), fs_(sample_rate_hz), max_frame_samples_(max_frame_samples) {}

std::vector<Frame> StreamDecoder::feed(const int16_t *iq, size_t n_complex) {
    std::vector<Frame> out;
    for (size_t i = 0; i < n_complex; ++i) buf_.emplace_back(static_cast<float>(iq[2 * i]), static_cast<float>(iq[2 * i + 1]));

    const std::vector<int> &marker = preamble_symbols(fmt_.preamble);
    const size_t span = (marker.size() - 1) * SYM_LEN;
    const std::vector<cf> y = boxcar_mf(buf_);
    const size_t n = y.size();
    const Context ctx{mod_, fmt_, fs_, max_frame_samples_, min_power, timing, mm_kp, mm_ki, mm_tau0};

    size_t t = std::max<size_t>(scan_pos_, SYM_LEN - 1);
    while (true) {
        // первое положение, где корреляция выше порога
        size_t tc = 0;
        bool found = false;
        for (; t + span < n; ++t) {
            if (detector_metric(y, t, marker, min_power) >= sync_threshold) {
                tc = t;
                found = true;
                break;
            }
        }
        if (!found) {
            scan_pos_ = t;
            break;
        }
        // не хватает отсчётов для поиска вершины пика
        if (tc + 2 * SYM_LEN + span >= n) {
            scan_pos_ = tc;
            break;
        }
        // вершина пика = точное начало кадра
        size_t best = tc;
        float best_m = -1.f;
        for (size_t u = tc; u <= tc + 2 * SYM_LEN; ++u) {
            const float m = detector_metric(y, u, marker, min_power);
            if (m > best_m) {
                best_m = m;
                best = u;
            }
        }

        Decoded dec = decode_frame(y, best, ctx);
        // кадр пришёл не целиком, ждём следующий буфер
        if (dec.status == Status::Incomplete) {
            scan_pos_ = tc;
            break;
        }

        // сравнение с эталонными битами: длина в заголовке должна совпасть с эталоном
        if (!ref_bits_.empty() && dec.complete) {
            size_t len = 0;
            for (int j = 0; j < 8; ++j) len = (len << 1) | dec.bits[j];
            if (len * 8 == ref_bits_.size()) {
                for (size_t j = 0; j < ref_bits_.size(); ++j) bit_errors_ += (dec.bits[8 + j] != ref_bits_[j]) ? 1 : 0;
                bits_compared_ += ref_bits_.size();
            }
        }

        if (dec.status == Status::Ok) {
            Frame f = std::move(dec.frame);
            f.start_sample = base_ + best - (SYM_LEN - 1);
            f.end_sample = base_ + dec.end_y + 1;
            out.push_back(std::move(f));
            ++ok_;
            t = dec.end_y + 1;
        } else {
            ++bad_;
            t = best + span + 1;
        }
    }

    // выбрасываем из буфера лишнее
    const size_t keep_from = scan_pos_ >= static_cast<size_t>(SYM_LEN) ? scan_pos_ - SYM_LEN : 0;
    if (keep_from > 0) {
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<long>(keep_from));
        base_ += keep_from;
        scan_pos_ -= keep_from;
    }
    return out;
}

void StreamDecoder::reset_state() {
    base_ += buf_.size();
    buf_.clear();
    scan_pos_ = 0;
}

}  // namespace sdr
