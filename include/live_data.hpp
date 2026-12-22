// данные для живого окна: поток приёма пишет, окно читает
#pragma once

#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "common.hpp"
#include "rx_dsp.hpp"

namespace sdr {

// перестройка Pluto, которую запросило окно; выполняет поток приёма
struct RetuneRequest {
    double rx_hz = 0.0;
    double rx_db = 0.0;
    double band_hz = 0.0;
    bool agc = false;
    bool set_freq = false;
    bool set_gain = false;
    bool set_band = false;
    bool set_agc = false;
};

struct LiveSnapshot {
    std::vector<float> win_i, win_q;
    std::vector<float> frame_i, frame_q;
    std::vector<float> frame_raw_i, frame_raw_q;
    int sym_first = -1;
    int sym_count = 0;
    int pre_len = 0;
    int mid_start = -1;
    float amp = 10.f;
    float theta = 0.f, phase = 0.f;
    std::vector<float> tau, ted;
    std::vector<float> raw_x, raw_y;
    std::vector<float> cor_x, cor_y;
    size_t buffers = 0, frames_ok = 0, frames_bad = 0;
    std::string last_text;
    double cfo_hz = 0, snr_db = 0, evm_pct = 0, amplitude = 0;
    double m2 = 0, m4 = 0;
    double active_rx_hz = 0, active_rx_db = 0, active_band_hz = 0;
    bool active_agc = false;
    std::string retune_status;
    bool retune_ok = true;
};

class LiveData {
public:
    static constexpr size_t WINDOW = 8192;
    static constexpr size_t KEEP_FRAMES = 10;

    void push_samples(const int16_t *iq, size_t n_complex);
    void push_frame(const Frame &f);
    void set_counts(size_t ok, size_t bad);

    void set_rf_state(double rx_hz, double rx_db, double band_hz, bool agc,
                      const std::string &status = "", bool ok = true);
    void push_retune(const RetuneRequest &r);
    bool take_retune(RetuneRequest &out);

    LiveSnapshot snapshot();

private:
    std::mutex m_;
    std::vector<float> win_i_, win_q_;
    uint64_t total_ = 0;
    std::vector<float> frame_i_, frame_q_, frame_raw_i_, frame_raw_q_;
    int sym_first_ = -1, sym_count_ = 0, pre_len_ = 0, mid_start_ = -1;
    float amp_frame_ = 10.f, theta_ = 0.f, phase_ = 0.f;
    std::vector<float> tau_, ted_;
    std::deque<std::vector<cf>> raw_frames_, cor_frames_;
    size_t buffers_ = 0, ok_ = 0, bad_ = 0;
    std::string last_text_;
    double cfo_ = 0, snr_ = 0, evm_ = 0, amp_ = 0;
    double m2_ = 0, m4_ = 0;
    double active_rx_hz_ = 0, active_rx_db_ = 0, active_band_hz_ = 0;
    bool active_agc_ = false;
    std::string retune_status_;
    bool retune_ok_ = true;
    RetuneRequest retune_;
    bool retune_pending_ = false;
};

}  // namespace sdr
