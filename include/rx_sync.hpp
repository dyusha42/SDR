// поиск маркера: корреляция принятого сигнала с известной последовательностью
#pragma once

#include <vector>

#include "common.hpp"

namespace sdr {

// нормированная корреляция разностей соседних символов с маркером, 0..1, без порогов.
// t - индекс выхода согласованного фильтра в конце первого символа маркера
float raw_correlation(const std::vector<cf> &y, size_t t, const std::vector<int> &marker);

// то, что использует детектор: 0, если сигнал слабый или окно лежит на сигнале не целиком
float detector_metric(const std::vector<cf> &y, size_t t, const std::vector<int> &marker, float min_power);

// оценки по найденному маркеру
struct MarkerEstimate {
    float theta = 0.f;      // поворот фазы за символ (расстройка частоты), рад
    float phase = 0.f;      // фаза в центре маркера после компенсации частоты, рад
    float amplitude = 0.f;  // амплитуда символа в отсчётах АЦП
    float energy = 0.f;
    cf diff_sum;
};

MarkerEstimate estimate_marker(const std::vector<cf> &y, size_t t, const std::vector<int> &marker);

// кривая корреляции по всей записи: на каждый индекс два числа (raw, detector)
std::vector<float> correlation_curve(const std::vector<cf> &x, const std::vector<int> &marker, float min_power);

}  // namespace sdr
