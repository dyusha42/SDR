// цепочка приёмника: согласованный фильтр, поиск маркера, символьная синхронизация, коррекция, демодуляция
#pragma once

#include <string>
#include <vector>

#include "common.hpp"
#include "frame.hpp"
#include "rx_timing.hpp"

namespace sdr {

std::vector<cf> to_complex(const int16_t *iq, size_t n_complex);

// скользящее среднее по длине символа (согласованный фильтр для прямоугольного импульса)
std::vector<cf> boxcar_mf(const std::vector<cf> &x);

struct Frame {
    uint64_t start_sample = 0;     // первый отсчёт кадра в записи
    uint64_t end_sample = 0;       // отсчёт сразу после кадра
    double cfo_hz = 0;             // итоговая расстройка частоты
    double cfo_marker_hz = 0;      // расстройка, оценённая только по первому маркеру
    double snr_db = 0;
    double evm_pct = 0;            // EVM по данным, %
    double m2 = 0, m4 = 0;         // моменты |E[s^2]| и |E[s^4]| для диагностики модуляции
    double sync_metric = 0;        // корреляция с маркером, 0..1
    double amplitude = 0;          // амплитуда сигнала в отсчётах АЦП
    float theta_rad = 0;           // поворот фазы за один символ по первому маркеру
    float phase_rad = 0;           // начальная фаза после компенсации частоты
    size_t marker_len = 0;         // длина маркера в символах
    size_t midamble_start = 0;     // номер символа, с которого начинается второй маркер (0 = его нет)
    std::string text;
    std::vector<cf> raw_symbols;   // до коррекции
    std::vector<cf> corr_symbols;  // после коррекции
    std::vector<float> tau_trace;  // смещение отсчёта (в отсчётах) для каждого символа данных
    std::vector<float> ted_trace;  // ошибка детектора Мюллера и Мюллера
};

// потоковый декодер: кормим буферами, получаем кадры
class StreamDecoder {
public:
    StreamDecoder(ModKind mod, double sample_rate_hz, FrameFormat fmt = FrameFormat(), size_t max_frame_samples = 2 * DEFAULT_MTU);

    std::vector<Frame> feed(const int16_t *iq, size_t n_complex);

    size_t frames_ok() const { return ok_; }
    size_t frames_bad() const { return bad_; }

    // очистить входной буфер после крупной перестройки частоты (нумерация отсчётов сохраняется)
    void reset_state();

    // сравнение с эталонными битами (например, из файла): считаем ошибки по всем кадрам с известной длиной
    void set_reference_bits(std::vector<uint8_t> bits) { ref_bits_ = std::move(bits); }
    size_t bits_compared() const { return bits_compared_; }
    size_t bit_errors() const { return bit_errors_; }

    float sync_threshold = 0.70f;  // порог корреляции с маркером
    float min_power = 4.0f;        // ниже этой мощности считаем шумом
    TimingMode timing = TimingMode::MuellerMuller;
    double mm_kp = 0.1;            // усиления петли Мюллера и Мюллера
    double mm_ki = 0.002;
    double mm_tau0 = 0.0;          // начальное смещение отсчёта в петле (для демонстрации)

private:
    ModKind mod_;
    FrameFormat fmt_;
    double fs_;
    size_t max_frame_samples_;
    std::vector<cf> buf_;
    uint64_t base_ = 0;    // номер первого отсчёта в buf_
    size_t scan_pos_ = 0;  // с какого индекса продолжать поиск
    size_t ok_ = 0, bad_ = 0;
    std::vector<uint8_t> ref_bits_;
    size_t bits_compared_ = 0, bit_errors_ = 0;
};

}  // namespace sdr
