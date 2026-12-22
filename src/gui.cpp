#include "gui.hpp"

#include <SDL.h>
#include <SDL_opengl.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "backends/imgui_impl_opengl3.h"
#include "backends/imgui_impl_sdl2.h"
#include "frame.hpp"
#include "imgui.h"
#include "implot.h"
#include "runtime.hpp"
#include "rx_dsp.hpp"
#include "tribal_art.hpp"

namespace sdr {

namespace {

ImVec4 rgb(int r, int g, int b, float a = 1.f) { return ImVec4(r / 255.f, g / 255.f, b / 255.f, a); }
ImU32 pack(const ImVec4 &c) { return ImGui::ColorConvertFloat4ToU32(c); }

const ImVec4 kText = rgb(236, 222, 218);
const ImVec4 kMuted = rgb(158, 122, 122);
const ImVec4 kCrimson = rgb(224, 48, 61);
const ImVec4 kDeep = rgb(110, 20, 30);
const ImVec4 kPanel = rgb(26, 9, 13, 0.82f);
const ImVec4 kLineI = rgb(255, 77, 90);
const ImVec4 kLineQ = rgb(245, 196, 150);
const ImVec4 kDotRaw = rgb(176, 64, 74, 0.85f);
const ImVec4 kDotFix = rgb(255, 92, 102);
const ImVec4 kIdeal = rgb(255, 196, 70);
const ImVec4 kGood = rgb(110, 210, 125);
const ImVec4 kWarn = rgb(255, 150, 60);

void compute_fft_db(const std::vector<float> &in_i, const std::vector<float> &in_q,
                    int fft_size, std::vector<float> &out_db) {
    out_db.assign(static_cast<size_t>(fft_size), -120.0f);
    if (in_i.empty() || in_i.size() != in_q.size() || fft_size <= 1 || (fft_size & (fft_size - 1)) != 0) return;

    std::vector<std::complex<double>> buf(static_cast<size_t>(fft_size), {0.0, 0.0});
    const int total = static_cast<int>(in_i.size());
    const int copy_n = std::min(total, fft_size);
    const int start = total - copy_n;
    const double two_pi = 6.28318530717958647692;
    for (int i = 0; i < copy_n; ++i) {
        const double win = 0.5 * (1.0 - std::cos(two_pi * i / (fft_size - 1)));
        const size_t idx = static_cast<size_t>(start + i);
        buf[static_cast<size_t>(i)] = std::complex<double>(in_i[idx], in_q[idx]) * win;
    }

    for (int i = 1, j = 0; i < fft_size; ++i) {
        int bit = fft_size >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(buf[static_cast<size_t>(i)], buf[static_cast<size_t>(j)]);
    }
    for (int len = 2; len <= fft_size; len <<= 1) {
        const double ang = -two_pi / len;
        const std::complex<double> wlen(std::cos(ang), std::sin(ang));
        for (int i = 0; i < fft_size; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (int j = 0; j < len / 2; ++j) {
                const std::complex<double> u = buf[static_cast<size_t>(i + j)];
                const std::complex<double> v = buf[static_cast<size_t>(i + j + len / 2)] * w;
                buf[static_cast<size_t>(i + j)] = u + v;
                buf[static_cast<size_t>(i + j + len / 2)] = u - v;
                w *= wlen;
            }
        }
    }

    const int half = fft_size / 2;
    const double norm = static_cast<double>(fft_size) * 2048.0 * 0.5;
    for (int k = 0; k < fft_size; ++k) {
        const int shifted = (k + half) % fft_size;
        const double mag = std::abs(buf[static_cast<size_t>(shifted)]) / norm;
        out_db[static_cast<size_t>(k)] = static_cast<float>(20.0 * std::log10(mag + 1e-6));
    }
}

void apply_theme() {
    ImGuiStyle &st = ImGui::GetStyle();
    st.WindowRounding = 0.f;
    st.FrameRounding = 5.f;
    st.ChildRounding = 7.f;
    st.WindowBorderSize = 0.f;
    st.FrameBorderSize = 1.f;
    st.ItemSpacing = ImVec2(10.f, 8.f);
    st.WindowPadding = ImVec2(18.f, 14.f);

    ImVec4 *c = st.Colors;
    c[ImGuiCol_Text] = kText;
    c[ImGuiCol_TextDisabled] = rgb(110, 84, 86);
    c[ImGuiCol_WindowBg] = rgb(11, 5, 7, 0.f);
    c[ImGuiCol_ChildBg] = kPanel;
    c[ImGuiCol_Border] = rgb(120, 22, 32, 0.8f);
    c[ImGuiCol_FrameBg] = rgb(40, 12, 17, 0.85f);
    c[ImGuiCol_FrameBgHovered] = rgb(70, 16, 24, 0.9f);
    c[ImGuiCol_FrameBgActive] = rgb(95, 20, 30, 0.9f);
    c[ImGuiCol_ScrollbarBg] = rgb(14, 6, 8, 0.6f);
    c[ImGuiCol_ScrollbarGrab] = kDeep;
    c[ImGuiCol_Button] = rgb(92, 16, 26, 0.92f);
    c[ImGuiCol_ButtonHovered] = rgb(142, 24, 38, 0.95f);
    c[ImGuiCol_ButtonActive] = rgb(196, 36, 52, 1.f);
    c[ImGuiCol_CheckMark] = rgb(255, 84, 98);
    c[ImGuiCol_SliderGrab] = rgb(200, 40, 55);
    c[ImGuiCol_SliderGrabActive] = rgb(255, 84, 98);

    ImPlotStyle &ps = ImPlot::GetStyle();
    ps.PlotBorderSize = 1.f;
    ps.LineWeight = 1.5f;
    ps.MarkerSize = 3.f;
    ps.PlotPadding = ImVec2(10.f, 10.f);
    ImVec4 *pc = ps.Colors;
    pc[ImPlotCol_FrameBg] = rgb(0, 0, 0, 0.f);
    pc[ImPlotCol_PlotBg] = rgb(10, 4, 6, 0.68f);
    pc[ImPlotCol_PlotBorder] = rgb(130, 24, 34, 0.9f);
    pc[ImPlotCol_LegendBg] = rgb(20, 7, 10, 0.85f);
    pc[ImPlotCol_LegendBorder] = rgb(110, 20, 30, 0.9f);
    pc[ImPlotCol_LegendText] = kText;
    pc[ImPlotCol_TitleText] = rgb(255, 120, 126);
    pc[ImPlotCol_InlayText] = kText;
    pc[ImPlotCol_AxisText] = rgb(200, 160, 158);
    pc[ImPlotCol_AxisGrid] = rgb(150, 40, 50, 0.20f);
    pc[ImPlotCol_AxisTick] = rgb(150, 40, 50, 0.45f);
}

void load_font() {
    const char *candidates[] = {"/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
                                "/usr/share/fonts/truetype/ubuntu/Ubuntu-R.ttf",
                                "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"};
    for (const char *path : candidates) {
        FILE *f = std::fopen(path, "rb");
        if (!f) continue;
        std::fclose(f);
        if (ImFont *font = ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 17.f)) {
            ImGui::GetIO().FontDefault = font;
            return;
        }
    }
}

class Backdrop {
public:
    void draw(ImDrawList *dl, ImVec2 size, double t) {
        const ImU32 top = IM_COL32(36, 8, 13, 255), bottom = IM_COL32(8, 3, 5, 255);
        dl->AddRectFilledMultiColor(ImVec2(0, 0), size, top, top, bottom, bottom);

        if (size.x != w_ || size.y != h_) {
            art_ = build_tribal_art(size.x, size.y);
            w_ = size.x;
            h_ = size.y;
        }
        const float pulse = 0.92f + 0.08f * static_cast<float>(std::sin(t * 0.9));
        std::vector<ImVec2> edge;
        const ImDrawListFlags saved_flags = dl->Flags;
        dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
        for (const Blade &b : art_) {
            const ImU32 fill = pack(rgb(150, 15, 25, 0.34f * b.shade * pulse));
            for (size_t i = 0; i + 1 < b.left.size(); ++i)
                dl->AddQuadFilled(ImVec2(b.left[i].x, b.left[i].y), ImVec2(b.left[i + 1].x, b.left[i + 1].y),
                                  ImVec2(b.right[i + 1].x, b.right[i + 1].y), ImVec2(b.right[i].x, b.right[i].y), fill);
        }
        dl->Flags = saved_flags;

        for (const Blade &b : art_) {
            const ImU32 line = pack(rgb(230, 36, 52, 0.65f * b.shade * pulse));
            for (const std::vector<Pt> *side : {&b.left, &b.right}) {
                edge.clear();
                for (const Pt &p : *side) edge.emplace_back(p.x, p.y);
                dl->AddPolyline(edge.data(), static_cast<int>(edge.size()), line, ImDrawFlags_None, 1.f);
            }
        }
    }

private:
    std::vector<Blade> art_;
    float w_ = 0.f, h_ = 0.f;
};

ImVec2 text_size(float size, const char *s) { return ImGui::GetFont()->CalcTextSizeA(size, FLT_MAX, 0.f, s); }

void header(const std::string &subtitle, bool live, double t) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x;

    ImFont *font = ImGui::GetFont();
    dl->AddText(font, 32.f, ImVec2(p.x, p.y), pack(kCrimson), "PLUTO SDR");
    const float w1 = text_size(32.f, "PLUTO SDR ").x;
    dl->AddText(font, 32.f, ImVec2(p.x + w1, p.y), pack(kMuted), "// RX MONITOR");
    dl->AddText(font, 15.f, ImVec2(p.x + 2.f, p.y + 38.f), pack(kMuted), subtitle.c_str());

    const char *label = live ? "LIVE" : "WAITING";
    const ImVec2 ts = text_size(18.f, label);
    const float bw = ts.x + 52.f, bh = 34.f;
    const ImVec2 b0(p.x + width - bw, p.y + 4.f), b1(b0.x + bw, b0.y + bh);
    dl->AddRectFilled(b0, b1, pack(rgb(30, 8, 12, 0.85f)), 17.f);
    dl->AddRect(b0, b1, pack(live ? kCrimson : kDeep), 17.f, 0, 1.5f);
    const float pulse = live ? 0.55f + 0.45f * static_cast<float>(std::sin(t * 5.0)) : 0.35f;
    dl->AddCircleFilled(ImVec2(b0.x + 20.f, b0.y + bh * 0.5f), 6.f, pack(rgb(255, 60, 72, pulse)));
    dl->AddText(font, 18.f, ImVec2(b0.x + 36.f, b0.y + (bh - ts.y) * 0.5f), pack(kText), label);

    ImGui::Dummy(ImVec2(width, 62.f));
}

struct Card {
    const char *label;
    std::string value;
    ImVec4 color;
};

void stat_cards(const Card *cards, int n) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float gap = 12.f, height = 64.f;
    const float width = (ImGui::GetContentRegionAvail().x - gap * (n - 1)) / n;
    ImFont *font = ImGui::GetFont();
    for (int i = 0; i < n; ++i) {
        const ImVec2 a(p.x + i * (width + gap), p.y), b(a.x + width, a.y + height);
        dl->AddRectFilled(a, b, pack(kPanel), 8.f);
        dl->AddRect(a, b, pack(rgb(120, 22, 32, 0.85f)), 8.f, 0, 1.f);
        dl->AddRectFilled(ImVec2(a.x, a.y + 10.f), ImVec2(a.x + 3.f, b.y - 10.f), pack(kCrimson));
        dl->AddText(font, 12.f, ImVec2(a.x + 14.f, a.y + 8.f), pack(kMuted), cards[i].label);
        dl->AddText(font, 24.f, ImVec2(a.x + 14.f, a.y + 27.f), pack(cards[i].color), cards[i].value.c_str());
    }
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, height));
}

void message_strip(const std::string &text, bool has_frames, double m2, double m4) {
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetCursorScreenPos();
    const float width = ImGui::GetContentRegionAvail().x, height = 38.f;
    const ImVec2 b(p.x + width, p.y + height);
    dl->AddRectFilled(p, b, pack(rgb(18, 6, 9, 0.85f)), 8.f);
    dl->AddRect(p, b, pack(rgb(120, 22, 32, 0.85f)), 8.f, 0, 1.f);
    ImFont *font = ImGui::GetFont();
    dl->AddText(font, 12.f, ImVec2(p.x + 14.f, p.y + 12.f), pack(kMuted), "LAST MESSAGE");
    const std::string shown = has_frames ? "\"" + text + "\"" : "waiting for frames...";
    dl->AddText(font, 20.f, ImVec2(p.x + 140.f, p.y + 8.f), pack(has_frames ? kText : kMuted), shown.c_str());
    if (has_frames) {
        char mbuf[64];
        std::snprintf(mbuf, sizeof mbuf, "M2=%.2f  M4=%.2f", m2, m4);
        const float mw = text_size(14.f, mbuf).x;
        dl->AddText(font, 14.f, ImVec2(b.x - mw - 16.f, p.y + 11.f), pack(kMuted), mbuf);
    }
    ImGui::Dummy(ImVec2(width, height));
}

void line_pair(const char *name_i, const char *name_q, const std::vector<float> &i, const std::vector<float> &q,
               bool show_i, bool show_q, float width) {
    if (i.empty()) return;
    if (show_i) {
        ImPlot::SetNextLineStyle(kLineI, width);
        ImPlot::PlotLine(name_i, i.data(), static_cast<int>(i.size()));
    }
    if (show_q) {
        ImPlot::SetNextLineStyle(ImVec4(kLineQ.x, kLineQ.y, kLineQ.z, 0.85f), width);
        ImPlot::PlotLine(name_q, q.data(), static_cast<int>(q.size()));
    }
}

enum class View { Symbols, Trajectory, Offset, LiveXY, Spectrum };

struct UiState {
    View view = View::Symbols;
    bool lines = false;
    bool spin = false;
    bool autoanim = false;
    int offset = 0;
    bool show_settings = false;
    bool show_ideal = true;
    int points = 8192;
    float half = 1.9f;
    bool autoscale = false;
    bool show_i = true, show_q = true;
    float marker_scale = 1.f;
    float line_w = 1.f;
    bool wf_paused = false;
    float wf_min_db = -90.f;
    float wf_max_db = -10.f;
};

struct Cloud {
    std::vector<float> x, y;
    void add(std::complex<float> v) {
        x.push_back(v.real());
        y.push_back(v.imag());
    }
    void rotate(float ang) {
        const float c = std::cos(ang), s = std::sin(ang);
        for (size_t k = 0; k < x.size(); ++k) {
            const float nx = x[k] * c - y[k] * s, ny = x[k] * s + y[k] * c;
            x[k] = nx;
            y[k] = ny;
        }
    }
};

struct Views {
    Cloud top, bottom;
    std::string title_top, title_bottom;
    float marker = 3.5f;
    bool show_ideal_bottom = false;
};

Cloud offset_cloud(const LiveSnapshot &s, int offset, bool corrected) {
    Cloud c;
    if (s.sym_first < 0) return c;
    const int n = static_cast<int>(s.frame_i.size());
    for (int m = s.pre_len; m < s.sym_count; ++m) {
        if (s.mid_start >= 0 && m >= s.mid_start && m < s.mid_start + s.pre_len) continue;
        const int idx = s.sym_first + m * SYM_LEN + offset;
        if (idx >= n) break;
        std::complex<float> v(s.frame_i[static_cast<size_t>(idx)], s.frame_q[static_cast<size_t>(idx)]);
        v /= s.amp;
        if (corrected) v *= std::polar(1.f, -(s.theta * static_cast<float>(m) + s.phase));
        c.add(v);
    }
    return c;
}

Cloud live_cloud(const LiveSnapshot &s, size_t n, bool filtered) {
    Cloud c;
    const size_t total = s.win_i.size();
    if (total == 0) return c;
    std::vector<cf> x(total);
    for (size_t k = 0; k < total; ++k) x[k] = cf(s.win_i[k], s.win_q[k]);
    if (filtered) x = boxcar_mf(x);
    for (size_t k = total > n ? total - n : 0; k < total; ++k) c.add(x[k] / s.amp);
    return c;
}

Cloud frame_path(const LiveSnapshot &s) {
    Cloud c;
    if (s.sym_first < 0) return c;
    for (size_t k = 0; k < s.frame_i.size(); ++k) {
        const float sym = (static_cast<float>(k) - static_cast<float>(s.sym_first)) / SYM_LEN;
        std::complex<float> v(s.frame_i[k], s.frame_q[k]);
        c.add(v / s.amp * std::polar(1.f, -(s.theta * sym + s.phase)));
    }
    return c;
}

Views build_views(const LiveSnapshot &s, const UiState &ui, double t) {
    Views v;
    const int offset = ui.autoanim ? static_cast<int>(t * 3.0) % SYM_LEN : ui.offset;
    switch (ui.view) {
        case View::Symbols:
            v.top.x = s.raw_x;
            v.top.y = s.raw_y;
            v.bottom.x = s.cor_x;
            v.bottom.y = s.cor_y;
            v.title_top = "CONSTELLATION  |  raw###c1";
            v.title_bottom = "CONSTELLATION  |  corrected###c2";
            v.show_ideal_bottom = ui.show_ideal;
            break;
        case View::Trajectory:
            v.top = live_cloud(s, 4096, true);
            v.bottom = frame_path(s);
            v.title_top = "TRAJECTORY  |  live, after filter###c1";
            v.title_bottom = "TRAJECTORY  |  last frame, corrected###c2";
            v.marker = 1.8f;
            break;
        case View::Offset:
            v.top = offset_cloud(s, offset, false);
            v.bottom = offset_cloud(s, offset, true);
            v.title_top = "OFFSET " + std::to_string(offset) + "  |  raw###c1";
            v.title_bottom = "OFFSET " + std::to_string(offset) + "  |  corrected###c2";
            v.show_ideal_bottom = ui.show_ideal && offset == 0;
            break;
        case View::LiveXY:
            v.top = live_cloud(s, 2048, false);
            v.bottom = live_cloud(s, 2048, true);
            v.title_top = "LIVE XY  |  antenna I/Q###c1";
            v.title_bottom = "LIVE XY  |  after matched filter###c2";
            v.marker = 2.2f;
            break;
        case View::Spectrum:
            break;
    }
    float ang = ui.spin ? static_cast<float>(t) * 1.1f : 0.f;
    if (ui.autoanim) ang += 0.35f * static_cast<float>(std::sin(t * 0.7));
    if (ang != 0.f) {
        v.top.rotate(ang);
        v.bottom.rotate(ang);
    }
    return v;
}

void cloud_plot(const std::string &title, const Cloud &c, const ImVec4 &color, bool lines,
                float marker, const UiState &ui, bool show_ideal, ModKind mod) {
    const ImPlotFlags pflags = ui.autoscale ? ImPlotFlags_None : ImPlotFlags_Equal;
    if (!ImPlot::BeginPlot(title.c_str(), ImVec2(-1, -1), pflags)) return;
    const ImPlotAxisFlags aflags = ui.autoscale ? ImPlotAxisFlags_AutoFit : ImPlotAxisFlags_None;
    ImPlot::SetupAxes("I", "Q", aflags, aflags);
    if (!ui.autoscale) {
        ImPlot::SetupAxisLimits(ImAxis_X1, -ui.half, ui.half, ImPlotCond_Always);
        ImPlot::SetupAxisLimits(ImAxis_Y1, -ui.half, ui.half, ImPlotCond_Always);
    }
    if (!c.x.empty()) {
        const int n = static_cast<int>(c.x.size());
        if (lines) {
            ImPlot::SetNextLineStyle(ImVec4(color.x, color.y, color.z, 0.55f), ui.line_w);
            ImPlot::PlotLine("path##l", c.x.data(), c.y.data(), n);
        }
        ImPlot::SetNextMarkerStyle(ImPlotMarker_Circle, marker * ui.marker_scale, color, IMPLOT_AUTO, color);
        ImPlot::PlotScatter("points", c.x.data(), c.y.data(), n);
    }
    if (show_ideal) {
        if (mod == ModKind::BPSK) {
            const float ix[2] = {-1.f, 1.f}, iy[2] = {0.f, 0.f};
            ImPlot::SetNextMarkerStyle(ImPlotMarker_Cross, 10.f, kIdeal, 2.f, kIdeal);
            ImPlot::PlotScatter("ideal", ix, iy, 2);
        } else {
            const float ix[4] = {-1.f, 1.f, -1.f, 1.f}, iy[4] = {-1.f, -1.f, 1.f, 1.f};
            ImPlot::SetNextMarkerStyle(ImPlotMarker_Cross, 10.f, kIdeal, 2.f, kIdeal);
            ImPlot::PlotScatter("ideal", ix, iy, 4);
        }
    }
    ImPlot::EndPlot();
}

struct SpectrumState {
    static constexpr int kFft = 512;
    static constexpr int kRows = 96;
    std::vector<float> db;
    std::vector<float> freq_mhz;
    std::vector<float> wf;
    size_t last_buf = 0;
    double last_center = -1.0;

    SpectrumState() : db(kFft, -120.f), freq_mhz(kFft, 0.f), wf(kRows * kFft, -120.f) {}

    void clear() { std::fill(wf.begin(), wf.end(), -120.f); }

    void update(const LiveSnapshot &s, double center_mhz, double rate_mhz, bool paused) {
        if (center_mhz != last_center) {
            last_center = center_mhz;
            const double half_bw = rate_mhz * 0.5;
            for (int k = 0; k < kFft; ++k)
                freq_mhz[static_cast<size_t>(k)] = static_cast<float>(center_mhz - half_bw + rate_mhz * k / kFft);
        }
        if (paused || s.buffers == last_buf || s.win_i.empty()) return;
        last_buf = s.buffers;
        compute_fft_db(s.win_i, s.win_q, kFft, db);
        std::memmove(wf.data() + kFft, wf.data(), sizeof(float) * static_cast<size_t>((kRows - 1) * kFft));
        std::memcpy(wf.data(), db.data(), sizeof(float) * static_cast<size_t>(kFft));
    }
};

std::vector<float> tail(const std::vector<float> &v, int n) {
    if (static_cast<int>(v.size()) <= n) return v;
    return std::vector<float>(v.end() - n, v.end());
}

void reset_view(UiState &ui) {
    const bool keep = ui.show_settings;
    ui = UiState();
    ui.show_settings = keep;
}

struct RfPanel {
    double rx_mhz = 800.0;
    float rx_db = 30.f;
    float band_mhz = 1.f;
    bool agc = false;
    double last_rx_mhz = 800.0;
    float last_rx_db = 30.f;
    float last_band_mhz = 1.f;
    bool last_agc = false;
    bool apply_requested = false;
};

void plots(const LiveSnapshot &s, const Views &v, const UiState &ui, SpectrumState &spec,
           double center_mhz, double rate_mhz, ModKind mod) {
    static float col_ratios[2] = {1.5f, 1.1f};
    if (!ImPlot::BeginSubplots("##grid", 2, 2, ImVec2(-1, -215.f), ImPlotSubplotFlags_NoResize, nullptr, col_ratios)) return;

    char rx_title[96];
    std::snprintf(rx_title, sizeof rx_title, "RX STREAM  |  last %d samples###rx", ui.points);
    if (ImPlot::BeginPlot(rx_title)) {
        ImPlot::SetupAxes("sample", "amplitude", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
        line_pair("I", "Q", tail(s.win_i, ui.points), tail(s.win_q, ui.points), ui.show_i, ui.show_q, ui.line_w);
        ImPlot::EndPlot();
    }

    if (ui.view == View::Spectrum) {
        if (ImPlot::BeginPlot("SPECTRUM  |  FFT, dBFS###c1", ImVec2(-1, -1), ImPlotFlags_NoLegend)) {
            ImPlot::SetupAxes("MHz", "dBFS", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_None);
            ImPlot::SetupAxisLimits(ImAxis_Y1, ui.wf_min_db, ui.wf_max_db + 10.f, ImPlotCond_Always);
            ImPlot::SetNextLineStyle(kLineI, ui.line_w);
            ImPlot::PlotLine("PSD", spec.freq_mhz.data(), spec.db.data(), SpectrumState::kFft);
            ImPlot::EndPlot();
        }
    } else {
        cloud_plot(v.title_top, v.top, kDotRaw, ui.lines, v.marker, ui, false, mod);
    }

    if (ImPlot::BeginPlot("LAST FRAME  |  after matched filter")) {
        ImPlot::SetupAxes("sample", "amplitude", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
        line_pair("I", "Q", s.frame_i, s.frame_q, ui.show_i, ui.show_q, ui.line_w);
        ImPlot::EndPlot();
    }

    if (ui.view == View::Spectrum) {
        const double half_bw = rate_mhz * 0.5;
        ImPlot::PushColormap(ImPlotColormap_Plasma);
        if (ImPlot::BeginPlot("WATERFALL  |  spectrogram###c2", ImVec2(-1, -1), ImPlotFlags_NoLegend)) {
            ImPlot::SetupAxes("MHz", "frames", ImPlotAxisFlags_AutoFit, ImPlotAxisFlags_AutoFit);
            ImPlot::SetupAxisFormat(ImAxis_X1, "%.3f");
            ImPlot::PlotHeatmap("##wf", spec.wf.data(), SpectrumState::kRows, SpectrumState::kFft,
                                ui.wf_min_db, ui.wf_max_db, nullptr,
                                ImPlotPoint(center_mhz - half_bw, -static_cast<double>(SpectrumState::kRows)),
                                ImPlotPoint(center_mhz + half_bw, 0.0));
            ImPlot::EndPlot();
        }
        ImPlot::PopColormap();
    } else {
        cloud_plot(v.title_bottom, v.bottom, kDotFix, ui.lines, v.marker, ui, v.show_ideal_bottom, mod);
    }

    ImPlot::EndSubplots();
}

void timing_row(const LiveSnapshot &s) {
    if (s.tau.empty()) {
        ImGui::TextDisabled("timing: waiting for the first frame");
        return;
    }
    const float w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImPlot::BeginPlot("TIMING  |  sample offset, last frame###tau", ImVec2(w, 180.f))) {
        ImPlot::SetupAxes("data symbol", "offset, samples");
        ImPlot::SetNextLineStyle(kLineI, 1.5f);
        ImPlot::PlotLine("tau", s.tau.data(), static_cast<int>(s.tau.size()));
        ImPlot::EndPlot();
    }
    ImGui::SameLine();
    if (ImPlot::BeginPlot("TED  |  Mueller-Muller error###ted", ImVec2(w, 180.f))) {
        ImPlot::SetupAxes("data symbol", "error");
        ImPlot::SetNextLineStyle(kLineQ, 1.5f);
        ImPlot::PlotLine("ted", s.ted.data(), static_cast<int>(s.ted.size()));
        ImPlot::EndPlot();
    }
}

void settings_window(UiState &ui, RfPanel &rf, const GuiOptions &opt, const LiveSnapshot &s, ImVec2 display) {
    ImGui::SetNextWindowSize(ImVec2(500.f, 0.f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos(ImVec2(std::max(10.f, display.x - 520.f), 262.f), ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, rgb(20, 7, 10, 0.97f));
    const bool open = ImGui::Begin("SETTINGS", &ui.show_settings);
    if (!open) {
        ImGui::End();
        ImGui::PopStyleColor();
        return;
    }

    ImGui::PushItemWidth(220.f);
    ImGui::TextDisabled("RF frontend (Pluto)");
    ImGui::BeginDisabled(!opt.can_retune);
    ImGui::InputDouble("RX freq, MHz", &rf.rx_mhz, 0.001, 0.010, "%.6f");
    if (!std::isfinite(rf.rx_mhz)) rf.rx_mhz = opt.rx_mhz;
    rf.rx_mhz = std::clamp(rf.rx_mhz, 70.0, 6000.0);

    const double max_shift = opt.rate_mhz * 0.4;
    if (opt.can_retune && std::fabs(rf.rx_mhz - opt.rx_mhz) > max_shift) {
        ImGui::TextColored(kWarn, "Shift > %.2f MHz: TX (%.3f MHz) may leave RX band", max_shift, opt.rx_mhz);
    }

    ImGui::Checkbox("AGC (slow_attack)", &rf.agc);
    ImGui::BeginDisabled(rf.agc);
    ImGui::SliderFloat("RX gain, dB", &rf.rx_db, 0.f, 73.f, "%.1f dB");
    ImGui::EndDisabled();
    ImGui::SliderFloat("RF bandwidth, MHz", &rf.band_mhz, 0.2f, 20.f, "%.2f MHz");

    const float half_w = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button("Apply to device", ImVec2(half_w, 0))) rf.apply_requested = true;
    ImGui::SameLine();
    if (ImGui::Button("Reset freq", ImVec2(half_w, 0))) {
        rf.rx_mhz = opt.rx_mhz;
        rf.apply_requested = true;
    }
    ImGui::EndDisabled();

    if (!opt.can_retune) {
        ImGui::TextDisabled("playback from file: device settings are not available");
    } else if (s.active_rx_hz > 0.0) {
        ImGui::TextDisabled("Actual: %.6f MHz | %.1f dB | %.2f MHz | AGC=%s",
                            s.active_rx_hz / 1e6, s.active_rx_db, s.active_band_hz / 1e6,
                            s.active_agc ? "ON" : "OFF");
        if (!s.retune_status.empty())
            ImGui::TextColored(s.retune_ok ? kGood : kWarn, "%s", s.retune_status.c_str());
    }

    ImGui::Separator();
    ImGui::TextDisabled("Display");
    ImGui::SliderInt("Points (RX stream)", &ui.points, 256, 8192);
    ImGui::SliderFloat("Constellation range", &ui.half, 1.0f, 4.0f, "+-%.1f");
    ImGui::Checkbox("Auto-scale plots", &ui.autoscale);
    ImGui::SameLine();
    ImGui::Checkbox("I", &ui.show_i);
    ImGui::SameLine();
    ImGui::Checkbox("Q", &ui.show_q);
    ImGui::SameLine();
    ImGui::Checkbox("Ideal pts", &ui.show_ideal);
    ImGui::SliderFloat("Marker size", &ui.marker_scale, 0.5f, 3.f, "x%.1f");
    ImGui::SliderFloat("Line width", &ui.line_w, 0.5f, 4.f, "%.1f px");
    if (ui.view == View::Spectrum) {
        ImGui::DragFloatRange2("Spectrum dB", &ui.wf_min_db, &ui.wf_max_db, 1.f, -140.f, 10.f, "%.0f", "%.0f");
    }
    if (ImGui::Button("Reset view", ImVec2(-1, 0))) reset_view(ui);
    ImGui::PopItemWidth();
    ImGui::End();
    ImGui::PopStyleColor();
}

bool mode_button(const char *label, bool active) {
    if (active) {
        ImGui::PushStyleColor(ImGuiCol_Button, rgb(190, 34, 50));
        ImGui::PushStyleColor(ImGuiCol_Text, rgb(255, 255, 255));
    }
    const bool pressed = ImGui::Button(label, ImVec2(96.f, 28.f));
    if (active) ImGui::PopStyleColor(2);
    return pressed;
}

void control_panel(UiState &ui, SpectrumState &spec) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, rgb(18, 6, 9, 0.85f));
    ImGui::BeginChild("##controls", ImVec2(0.f, 50.f), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
    ImGui::SetCursorPosY(10.f);

    struct Entry {
        const char *label;
        View view;
    };
    const Entry entries[] = {
        {"Symbols", View::Symbols},
        {"Trajectory", View::Trajectory},
        {"Offset", View::Offset},
        {"Live XY", View::LiveXY},
        {"Spectrum", View::Spectrum},
    };
    for (const Entry &e : entries) {
        if (mode_button(e.label, ui.view == e.view)) {
            ui.view = e.view;
            if (e.view == View::Trajectory) ui.lines = true;
        }
        ImGui::SameLine();
    }

    if (ui.view == View::Spectrum) {
        ImGui::SameLine(0.f, 14.f);
        if (ImGui::Button(ui.wf_paused ? "Resume##wf" : "Pause##wf", ImVec2(80.f, 28.f))) ui.wf_paused = !ui.wf_paused;
        ImGui::SameLine();
        if (ImGui::Button("Clear##wf", ImVec2(72.f, 28.f))) spec.clear();
    } else {
        ImGui::SameLine(0.f, 14.f);
        ImGui::Checkbox("Lines", &ui.lines);
        ImGui::SameLine();
        ImGui::Checkbox("Spin", &ui.spin);
        ImGui::SameLine();
        ImGui::Checkbox("Auto", &ui.autoanim);

        ImGui::SameLine(0.f, 14.f);
        ImGui::BeginDisabled(ui.view != View::Offset || ui.autoanim);
        ImGui::SetNextItemWidth(140.f);
        ImGui::SliderInt("Offset##offset_slider", &ui.offset, 0, SYM_LEN - 1);
        ImGui::EndDisabled();
    }

    ImGui::SameLine(0.f, 14.f);
    if (mode_button("Settings", ui.show_settings)) ui.show_settings = !ui.show_settings;
    ImGui::SameLine();
    if (ImGui::Button("Reset", ImVec2(72.f, 28.f))) reset_view(ui);

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

std::string fmt(const char *pattern, double v) {
    char buf[48];
    std::snprintf(buf, sizeof buf, pattern, v);
    return buf;
}

class Window {
public:
    bool open() {
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            std::printf("SDL_Init: %s\n", SDL_GetError());
            return false;
        }
        sdl_ = true;
        win_ = SDL_CreateWindow("PLUTO SDR // RX MONITOR", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1360, 860,
                                SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
        if (!win_) {
            std::printf("SDL_CreateWindow: %s\n", SDL_GetError());
            return false;
        }
        gl_ = SDL_GL_CreateContext(win_);
        if (!gl_) {
            std::printf("SDL_GL_CreateContext: %s\n", SDL_GetError());
            return false;
        }
        SDL_GL_MakeCurrent(win_, gl_);
        SDL_GL_SetSwapInterval(1);

        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        ImPlot::CreateContext();
        load_font();
        apply_theme();
        ImGui_ImplSDL2_InitForOpenGL(win_, gl_);
        ImGui_ImplOpenGL3_Init("#version 330");
        ui_ = true;
        return true;
    }

    bool pump_events() {
        bool alive = true;
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            ImGui_ImplSDL2_ProcessEvent(&ev);
            if (ev.type == SDL_QUIT) alive = false;
            if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_CLOSE) alive = false;
            if (ev.type == SDL_KEYDOWN && ev.key.keysym.sym == SDLK_ESCAPE) alive = false;
        }
        return alive;
    }

    void begin_frame() {
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
    }

    void end_frame() {
        ImGui::Render();
        const ImGuiIO &io = ImGui::GetIO();
        glViewport(0, 0, static_cast<int>(io.DisplaySize.x * io.DisplayFramebufferScale.x),
                   static_cast<int>(io.DisplaySize.y * io.DisplayFramebufferScale.y));
        glClearColor(0.043f, 0.020f, 0.027f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        SDL_GL_SwapWindow(win_);
    }

    ~Window() {
        if (ui_) {
            ImGui_ImplOpenGL3_Shutdown();
            ImGui_ImplSDL2_Shutdown();
            ImPlot::DestroyContext();
            ImGui::DestroyContext();
        }
        if (gl_) SDL_GL_DeleteContext(gl_);
        if (win_) SDL_DestroyWindow(win_);
        if (sdl_) SDL_Quit();
    }

private:
    SDL_Window *win_ = nullptr;
    SDL_GLContext gl_ = nullptr;
    bool sdl_ = false, ui_ = false;
};

}  // namespace

int run_gui(LiveData &live, const std::string &subtitle, const GuiOptions &opt) {
    Window window;
    if (!window.open()) return 1;

    Backdrop backdrop;
    UiState ui;
    SpectrumState spec;
    RfPanel rf;
    rf.rx_mhz = rf.last_rx_mhz = opt.rx_mhz;
    rf.rx_db = rf.last_rx_db = opt.rx_db;
    rf.band_mhz = rf.last_band_mhz = opt.band_mhz;
    rf.agc = rf.last_agc = opt.agc;

    while (!g_stop && window.pump_events()) {
        const LiveSnapshot s = live.snapshot();
        const double t = ImGui::GetTime();
        const double center_mhz = (opt.can_retune && s.active_rx_hz > 0.0) ? s.active_rx_hz / 1e6 : opt.rx_mhz;

        if (ui.view == View::Spectrum) spec.update(s, center_mhz, opt.rate_mhz, ui.wf_paused);

        std::string cur_sub = subtitle;
        if (opt.can_retune && s.active_rx_hz > 0.0) {
            char info[192];
            std::string kind = to_string(opt.mod);
            for (char &ch : kind) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            std::snprintf(info, sizeof info, "%s  |  %.6f MHz  |  %.3f Msps  |  %s",
                          kind.c_str(), center_mhz, opt.rate_mhz, opt.uri.c_str());
            cur_sub = info;
        }

        window.begin_frame();
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        backdrop.draw(ImGui::GetBackgroundDrawList(), size, t);

        ImGui::SetNextWindowPos(ImVec2(0, 0));
        ImGui::SetNextWindowSize(size);
        ImGui::Begin("##root", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoBringToFrontOnFocus);

        header(cur_sub, s.buffers > 0, t);

        const ImVec4 evm_col = (s.frames_ok == 0) ? kMuted : (s.evm_pct < 15.0 ? kGood : (s.evm_pct < 35.0 ? kWarn : kCrimson));
        const Card cards[] = {
            {"BUFFERS", std::to_string(s.buffers), kText},
            {"FRAMES OK", std::to_string(s.frames_ok), kCrimson},
            {"CRC ERRORS", std::to_string(s.frames_bad), s.frames_bad ? kWarn : kText},
            {"CFO, Hz", fmt("%+.1f", s.cfo_hz), kText},
            {"SNR, dB", fmt("%.1f", s.snr_db), kText},
            {"EVM, %", fmt("%.1f", s.evm_pct), evm_col},
            {"AMPLITUDE", fmt("%.1f", s.amplitude), kText},
        };
        stat_cards(cards, 7);
        message_strip(s.last_text, s.frames_ok > 0, s.m2, s.m4);
        control_panel(ui, spec);
        plots(s, build_views(s, ui, t), ui, spec, center_mhz, opt.rate_mhz, opt.mod);
        timing_row(s);

        ImGui::End();
        if (ui.show_settings) settings_window(ui, rf, opt, s, size);
        if (rf.apply_requested) {
            rf.apply_requested = false;
            RetuneRequest rq;
            rq.rx_hz = rf.rx_mhz * 1e6;
            rq.rx_db = rf.rx_db;
            rq.band_hz = rf.band_mhz * 1e6;
            rq.agc = rf.agc;
            rq.set_freq = std::fabs(rf.rx_mhz - rf.last_rx_mhz) > 1e-7;
            rq.set_gain = std::fabs(rf.rx_db - rf.last_rx_db) > 0.05f;
            rq.set_band = std::fabs(rf.band_mhz - rf.last_band_mhz) > 0.005f;
            rq.set_agc = (rf.agc != rf.last_agc);
            if (rq.set_freq || rq.set_gain || rq.set_band || rq.set_agc) {
                live.push_retune(rq);
                rf.last_rx_mhz = rf.rx_mhz;
                rf.last_rx_db = rf.rx_db;
                rf.last_band_mhz = rf.band_mhz;
                rf.last_agc = rf.agc;
            }
        }
        window.end_frame();
    }
    return 0;
}

}  // namespace sdr
