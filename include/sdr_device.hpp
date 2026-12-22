// обёртка над SoapySDR для PlutoSDR
#pragma once

#include <string>

#include "common.hpp"

struct SoapySDRDevice;
struct SoapySDRStream;

namespace sdr {

struct SdrConfig {
    std::string uri = "usb:";    // адрес Pluto, см. scripts/find_sdr.sh
    double rate = DEFAULT_RATE;  // Гц
    double rx_hz = 800e6;        // Гц
    double tx_hz = 750e6;        // Гц
    double rx_db = 30.0;         // дБ
    double tx_db = 60.0;         // дБ, 89 = максимум
    bool agc = false;            // автоусиление приёмника (АРУ); по умолчанию выключено
    double band_hz = 0.0;        // полоса приёмника, Гц; 0 = не задавать (остаётся по умолчанию драйвера)
};

// фактические параметры приёмника, прочитанные с устройства
struct RfState {
    double rx_hz = 0.0;
    double rx_db = 0.0;
    double band_hz = 0.0;
    bool agc = false;
};

class SdrDevice {
public:
    explicit SdrDevice(const SdrConfig &cfg);
    ~SdrDevice();
    SdrDevice(const SdrDevice &) = delete;
    SdrDevice &operator=(const SdrDevice &) = delete;

    // перестройка только отмеченных параметров (вызывать из потока приёма, между буферами)
    RfState retune(double rx_hz, double rx_db, double band_hz, bool agc,
                   bool set_freq, bool set_gain, bool set_band, bool set_agc);

    RfState read_rf_state() const;

    size_t rx_len() const { return rx_len_; }
    size_t tx_len() const { return tx_len_; }

    int read(int16_t *buf, long long &time_ns, int &flags, long timeout_us = 400000);
    int write_at(const int16_t *buf, size_t n, long long time_ns, long timeout_us = 400000);

private:
    SoapySDRDevice *dev_ = nullptr;
    SoapySDRStream *rx_ = nullptr;
    SoapySDRStream *tx_ = nullptr;
    size_t rx_len_ = 0, tx_len_ = 0;
};

}  // namespace sdr
