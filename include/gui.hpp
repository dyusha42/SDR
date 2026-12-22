// живое окно с графиками (SDL2 + ImGui + ImPlot), тёмно-красная тема
#pragma once

#include <string>

#include "common.hpp"
#include "live_data.hpp"

namespace sdr {

// начальные значения панели SETTINGS
struct GuiOptions {
    bool can_retune = false;
    double rx_mhz = 800.0;
    double rate_mhz = 1.0;
    float rx_db = 30.f;
    float band_mhz = 1.f;
    bool has_band = false;
    bool agc = false;
    ModKind mod = ModKind::QPSK;
    std::string uri;
};

int run_gui(LiveData &live, const std::string &subtitle, const GuiOptions &opt);

}  // namespace sdr
