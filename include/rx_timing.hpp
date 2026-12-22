// символьная (тактовая) синхронизация по схеме Мюллера и Мюллера
#pragma once

#include <string>
#include <vector>

#include "common.hpp"

namespace sdr {

enum class TimingMode {
    Off,            // берём отсчёты строго через SYM_LEN от найденного маркера
    MuellerMuller,  // подстраиваем положение отсчёта по ошибке M&M
};

const char *to_string(TimingMode m);
bool parse_timing_mode(const std::string &s, TimingMode &out);

// линейная интерполяция выхода фильтра в дробной позиции pos (в отсчётах)
cf interpolate(const std::vector<cf> &y, double pos);

// Детектор ошибки Мюллера и Мюллера по решениям и ПИ-петля.
// Ошибка e = Re(conj(d[k-1]) * w[k] - conj(d[k]) * w[k-1]) / |d|^2:
// e > 0 - отсчёт взят раньше нужного, e < 0 - позже.
class MuellerMuller {
public:
    // kp - пропорциональное усиление, ki - интегральное (в долях символа на единицу ошибки)
    // tau0 - начальное смещение отсчёта (для демонстрации сходимости)
    MuellerMuller(double kp, double ki, double tau0 = 0.0) : kp_(kp), ki_(ki), tau_(tau0) {}

    // w - символ после компенсации частоты и фазы, d - решение для него
    void update(cf w, cf d);

    double offset() const { return tau_; }       // накопленное смещение отсчёта, в отсчётах
    double last_error() const { return err_; }

private:
    double kp_, ki_;
    double tau_, integ_ = 0.0, err_ = 0.0;
    cf prev_w_, prev_d_;
    bool has_prev_ = false;
};

}  // namespace sdr
