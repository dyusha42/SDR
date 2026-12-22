// лаба 4: приёмник (согласованный фильтр, поиск кадра, коррекция, демодуляция)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <chrono>
#include <thread>

#include "cli.hpp"
#include "common.hpp"
#include "iq_io.hpp"
#include "live_data.hpp"
#include "rx_dsp.hpp"
#include "rx_sync.hpp"
#include "runtime.hpp"

#ifdef HAVE_SDR
#include "sdr_device.hpp"
#endif

#ifdef HAVE_GUI
#include "gui.hpp"
#endif

using namespace sdr;

static void usage() {
    std::printf(
        "Использование: lab4_rx [параметры]\n"
        "  --mod bpsk|qpsk   модуляция передатчика                      (qpsk)\n"
        "  --file F.pcm      обработать запись вместо приёма с Pluto\n"
        "  --out F.pcm       куда сохранять приём с Pluto               (rxdata.pcm)\n"
        "  --symbols F.csv   точки созвездия                            (symbols.csv)\n"
        "  --frames F.csv    позиции найденных кадров                   (frames.csv)\n"
        "  --timing-csv F    смещение отсчёта и ошибка Мюллера и Мюллера по символам (timing.csv)\n"
        "  --corr-out F      сохранить кривую корреляции с маркером (float32, пары raw/detector)\n"
        "  --bits-file F     эталонные биты (0 и 1) для подсчёта числа ошибок\n"
        "  --preamble mseq|barker  маркер начала кадра, как у передатчика (mseq)\n"
        "  --midamble        второй маркер в середине данных, как у передатчика\n"
        "  --timing mm|off   символьная синхронизация Мюллера и Мюллера или отсчёты через 10 (mm)\n"
        "  --timing-init X   начальное смещение отсчёта в петле M&M, отсчётов (0): демонстрация сходимости\n"
        "  --threshold X     порог корреляции с маркером                (0.70 для mseq, 0.85 для barker)\n"
        "  --filtered F.pcm  сигнал после согласованного фильтра (сумма 10 отсчётов) (mf_out.pcm)\n"
        "  --gui             живое окно с графиками (работает и с Pluto, и с --file)\n"
        "  --expect ТЕКСТ    проверить принятый текст (код возврата 0 = успех)\n"
        "  --rate Гц         частота дискретизации                      (1e6)\n"
        "  --uri URI         адрес Pluto, например usb:1.4.5            (usb:)\n"
        "  --rx-freq Гц      частота приёма                             (800e6)\n"
        "  --rx-gain дБ      усиление приёмника                         (30)\n"
        "  --agc             включить автоусиление приёмника (по умолчанию выключено)\n"
        "  --buffers N       сколько буферов принять, 0 = до Ctrl+C     (1000)\n"
        "  --band MHz        полоса приёмника Pluto (по умолчанию не задавать)\n"
        "  --delay мс        пауза между буферами при воспроизведении файла с окном (0)\n"
        "  --verbose         подробный вывод\n");
}

static std::string printable(const std::string &s) {
    std::string r;
    for (unsigned char c : s) r += (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    return r;
}

struct Stats {
    size_t ok = 0, wrong = 0;
    double cfo_sum = 0, cfo_marker_sum = 0, snr_sum = 0, amp_sum = 0;
    int csv_frames = 0;
};

// сигнал после согласованного фильтра в int16 (сумма 10 отсчётов, без деления)
static void save_filtered(const std::vector<int16_t> &iq, const std::string &path) {
    const std::vector<cf> y = boxcar_mf(to_complex(iq.data(), iq.size() / 2));
    std::vector<int16_t> out(2 * y.size());
    for (size_t i = 0; i < y.size(); ++i) {
        out[2 * i] = static_cast<int16_t>(std::lround(std::fmax(-32768.0f, std::fmin(32767.0f, y[i].real() * SYM_LEN))));
        out[2 * i + 1] = static_cast<int16_t>(std::lround(std::fmax(-32768.0f, std::fmin(32767.0f, y[i].imag() * SYM_LEN))));
    }
    write_pcm(path, out);
}

// кривая корреляции по всей записи в бинарный файл float32: на каждый отсчёт пара (raw, detector)
static void save_corr_curve(const std::vector<int16_t> &iq, const FrameFormat &fmt, float min_power, const std::string &path) {
    const std::vector<cf> x = to_complex(iq.data(), iq.size() / 2);
    const std::vector<float> curve = correlation_curve(x, preamble_symbols(fmt.preamble), min_power);
    FILE *f = std::fopen(path.c_str(), "wb");
    if (!f) throw std::runtime_error("не удалось открыть " + path + " для записи");
    std::fwrite(curve.data(), sizeof(float), curve.size(), f);
    std::fclose(f);
}

// вывод кадра и запись в csv
static void report(const Frame &f, size_t idx, const std::string &expect, bool has_expect, Stats &st, std::ofstream &sym_csv,
                   std::ofstream &frm_csv, std::ofstream &tim_csv) {
    const bool match = !has_expect || f.text == expect;
    std::printf("[кадр %zu] отсчёт %llu | CFO = %+8.1f Гц | SNR = %5.1f дБ | EVM = %5.1f%% | корреляция = %.2f | CRC OK | \"%s\"%s\n", idx,
                static_cast<unsigned long long>(f.start_sample), f.cfo_hz, f.snr_db, f.evm_pct, f.sync_metric, printable(f.text).c_str(),
                match ? "" : "   <-- НЕ СОВПАДАЕТ с ожидаемым");
    if (match) ++st.ok; else ++st.wrong;
    st.cfo_sum += f.cfo_hz;
    st.cfo_marker_sum += f.cfo_marker_hz;
    st.snr_sum += f.snr_db;
    st.amp_sum += f.amplitude;
    frm_csv << idx << "," << f.start_sample << "," << f.end_sample << "," << f.cfo_hz << "," << f.snr_db << "," << f.evm_pct << "," << f.marker_len << "," << f.cfo_marker_hz << "\n";
    if (st.csv_frames < 20) {
        // роль символа: m - маркер, d - данные
        auto role = [&f](size_t k) {
            const bool in_mid = f.midamble_start > 0 && k >= f.midamble_start && k < f.midamble_start + f.marker_len;
            return (k < f.marker_len || in_mid) ? 'm' : 'd';
        };
        for (size_t k = 0; k < f.raw_symbols.size(); ++k) sym_csv << "raw," << idx << "," << k << "," << f.raw_symbols[k].real() << "," << f.raw_symbols[k].imag() << "," << role(k) << "\n";
        for (size_t k = 0; k < f.corr_symbols.size(); ++k) sym_csv << "corr," << idx << "," << k << "," << f.corr_symbols[k].real() << "," << f.corr_symbols[k].imag() << "," << role(k) << "\n";
        for (size_t k = 0; k < f.tau_trace.size(); ++k) tim_csv << idx << "," << k << "," << f.tau_trace[k] << "," << f.ted_trace[k] << "\n";
        ++st.csv_frames;
    }
}

int main(int argc, char **argv) {
    Args args(argc, argv, {"help", "verbose", "gui", "agc", "midamble"});
    if (!args.ok()) {
        std::printf("Ошибка: %s\n", args.error().c_str());
        return 1;
    }
    std::string bad = args.first_unknown({"band", "delay", "mod", "file", "out", "symbols", "frames", "timing-csv", "corr-out", "bits-file", "preamble", "midamble", "timing", "timing-init", "mm-kp", "mm-ki", "threshold", "filtered", "gui", "expect", "rate", "uri", "rx-freq", "rx-gain", "buffers", "verbose", "agc", "help"});
    if (args.has("help") || !bad.empty()) {
        if (!bad.empty()) std::printf("Неизвестный параметр --%s\n\n", bad.c_str());
        usage();
        return bad.empty() ? 0 : 1;
    }

    ModKind mod;
    if (!parse_mod_kind(args.get("mod", "qpsk"), mod)) {
        std::printf("Ошибка: --mod должен быть bpsk или qpsk\n");
        return 1;
    }
    const double rate = args.get_double("rate", DEFAULT_RATE);
    const bool has_expect = args.has("expect");
    const std::string expect = args.get("expect");
    [[maybe_unused]] const bool verbose = args.has("verbose");
    const std::string sym_name = args.get("symbols", "symbols.csv");
    const std::string frm_name = args.get("frames", "frames.csv");
    const std::string flt_name = args.get("filtered", "mf_out.pcm");
    const std::string tim_name = args.get("timing-csv", "timing.csv");

    FrameFormat fmt;
    if (!parse_preamble_kind(args.get("preamble", "mseq"), fmt.preamble)) {
        std::printf("Ошибка: --preamble должен быть mseq или barker\n");
        return 1;
    }
    fmt.midamble = args.has("midamble");
    TimingMode timing;
    if (!parse_timing_mode(args.get("timing", "mm"), timing)) {
        std::printf("Ошибка: --timing должен быть mm или off\n");
        return 1;
    }

    try {
        StreamDecoder dec(mod, rate, fmt);
        dec.timing = timing;
        dec.mm_tau0 = args.get_double("timing-init", 0.0);
        dec.mm_kp = args.get_double("mm-kp", dec.mm_kp);
        dec.mm_ki = args.get_double("mm-ki", dec.mm_ki);
        // у короткого маркера Баркера выше риск ложных срабатываний, поэтому порог строже
        dec.sync_threshold = static_cast<float>(args.get_double("threshold", fmt.preamble == PreambleKind::Barker ? 0.85 : 0.70));
        if (args.has("bits-file")) {
            std::ifstream bf(args.get("bits-file"));
            if (!bf) throw std::runtime_error("не удалось открыть " + args.get("bits-file"));
            dec.set_reference_bits(bits_from_text(std::string((std::istreambuf_iterator<char>(bf)), std::istreambuf_iterator<char>())));
        }
        Stats st;
        std::ofstream sym_csv(sym_name), frm_csv(frm_name), tim_csv(tim_name);
        sym_csv << "kind,frame,k,I,Q,role\n";
        frm_csv << "frame,start_sample,end_sample,cfo_hz,snr_db,evm_pct,preamble_len,cfo_marker_hz\n";
        tim_csv << "frame,k,tau,ted\n";
        size_t frame_idx = 0;
        size_t n_samples = 0;

        if (args.has("file")) {
            // обработка записи из файла, буфер за буфером
            std::vector<int16_t> iq = read_pcm(args.get("file"));
            const size_t n = iq.size() / 2;
            std::printf("Файл %s: %zu отсчётов (%.2f мс при %.3f МГц), модуляция %s\n", args.get("file").c_str(), n,
                        1e3 * static_cast<double>(n) / rate, rate / 1e6, to_string(mod));
            // воспроизведение буфер за буфером; с --gui данные идут в окно, --delay - пауза между буферами
            LiveData live;
            const bool use_file_gui = args.has("gui");
            const long delay_ms = std::max(0L, args.get_long("delay", 0));
            auto playback = [&]() {
                for (size_t pos = 0; pos < n && !g_stop; pos += DEFAULT_MTU) {
                    const size_t len = std::min(DEFAULT_MTU, n - pos);
                    if (use_file_gui) live.push_samples(iq.data() + 2 * pos, len);
                    for (const Frame &f : dec.feed(iq.data() + 2 * pos, len)) {
                        report(f, ++frame_idx, expect, has_expect, st, sym_csv, frm_csv, tim_csv);
                        if (use_file_gui) live.push_frame(f);
                    }
                    if (use_file_gui) live.set_counts(dec.frames_ok(), dec.frames_bad());
                    if (delay_ms > 0) std::this_thread::sleep_for(std::chrono::milliseconds(delay_ms));
                }
            };
#ifdef HAVE_GUI
            if (use_file_gui) {
                install_sigint_handler();
                std::thread worker(playback);
                GuiOptions opt;  // файл: управления устройством нет
                opt.rate_mhz = rate / 1e6;
                opt.mod = mod;
                const int rc = run_gui(live, "FILE  |  " + args.get("file"), opt);
                // окно закрыто - останавливаем воспроизведение; если окно не открылось, файл дообрабатываем
                if (rc == 0) g_stop = 1;
                else std::printf("окно не открылось, файл обрабатывается без него\n");
                worker.join();
            } else {
                playback();
            }
#else
            if (use_file_gui) std::printf("Сборка без окна ImGui: --gui недоступен, воспроизведение без окна.\n");
            playback();
#endif
            n_samples = n;
            save_filtered(iq, flt_name);
            if (args.has("corr-out")) save_corr_curve(iq, fmt, dec.min_power, args.get("corr-out"));
        } else {
#ifndef HAVE_SDR
            std::printf("Сборка без SoapySDR. Используйте --file или установите SoapySDR и пересоберите проект.\n");
            return 1;
#else
            install_sigint_handler();

            // настройка устройства
            SdrConfig cfg;
            cfg.uri = args.get("uri", "usb:");
            cfg.rate = rate;
            cfg.rx_hz = args.get_double("rx-freq", 800e6);
            cfg.rx_db = args.get_double("rx-gain", 30.0);
            cfg.agc = args.has("agc");
            cfg.band_hz = args.get_double("band", 0.0) * 1e6;
            cfg.tx_db = 0.0;
            const long max_buffers = args.get_long("buffers", 1000);
            const std::string out_name = args.get("out", "rxdata.pcm");

            SdrDevice dev(cfg);
            std::printf("Pluto %s: RX %.3f МГц, rate %.3f МГц, MTU = %zu. Модуляция %s. Остановка - Ctrl+C.\n", cfg.uri.c_str(),
                        cfg.rx_hz / 1e6, cfg.rate / 1e6, dev.rx_len(), to_string(mod));

            FILE *rec = std::fopen(out_name.c_str(), "wb");
            if (!rec) throw std::runtime_error("не удалось открыть " + out_name + " для записи");

            // данные для окна (только с --gui)
            LiveData live;
            RfState rf_state = dev.read_rf_state();
            live.set_rf_state(rf_state.rx_hz, rf_state.rx_db, rf_state.band_hz, rf_state.agc, "OK", true);
            const bool use_gui = args.has("gui");
#ifndef HAVE_GUI
            if (use_gui) {
                std::printf("Сборка без окна ImGui. Установите SDL2 и скачайте third_party/imgui, third_party/implot (см. README), затем пересоберите.\n");
                std::fclose(rec);
                return 1;
            }
#endif

            // основной цикл: читаем буфер, пишем в файл, ищем кадры
            std::vector<int16_t> buf(2 * dev.rx_len());
            long long prev_ts = 0;
            long blocks_done = 0, errors = 0;
            auto capture = [&]() {
                while (!g_stop && (max_buffers == 0 || blocks_done < max_buffers)) {
                    // перестройка по запросу из окна, между буферами
                    RetuneRequest rq;
                    if (use_gui && live.take_retune(rq)) {
                        try {
                            const double prev_hz = rf_state.rx_hz;
                            rf_state = dev.retune(rq.rx_hz, rq.rx_db, rq.band_hz, rq.agc,
                                                  rq.set_freq, rq.set_gain, rq.set_band, rq.set_agc);
                            if (rq.set_freq && std::fabs(rf_state.rx_hz - prev_hz) > 250e3) dec.reset_state();
                            char msg[128];
                            std::snprintf(msg, sizeof msg, "Applied: %.6f MHz | %.1f dB | %.2f MHz",
                                          rf_state.rx_hz / 1e6, rf_state.rx_db, rf_state.band_hz / 1e6);
                            live.set_rf_state(rf_state.rx_hz, rf_state.rx_db, rf_state.band_hz, rf_state.agc, msg, true);
                            std::printf("перестройка: RX %.6f МГц, усиление %.1f дБ, полоса %.2f МГц, AGC=%s\n",
                                        rf_state.rx_hz / 1e6, rf_state.rx_db, rf_state.band_hz / 1e6, rf_state.agc ? "ON" : "OFF");
                        } catch (const std::exception &e) {
                            live.set_rf_state(rf_state.rx_hz, rf_state.rx_db, rf_state.band_hz, rf_state.agc,
                                              std::string("Error: ") + e.what(), false);
                            std::printf("перестройка не удалась: %s\n", e.what());
                        }
                    }
                    long long time_ns = prev_ts;
                    int flags = 0;
                    int sr = dev.read(buf.data(), time_ns, flags);
                    if (sr < 0) {
                        if (verbose) std::printf("readStream: код %d\n", sr);
                        if (++errors > 200) {
                            std::printf("Слишком много ошибок чтения. Остановка.\n");
                            break;
                        }
                        continue;
                    }
                    prev_ts = time_ns;
                    ++blocks_done;
                    std::fwrite(buf.data(), 2 * sizeof(int16_t), static_cast<size_t>(sr), rec);
                    n_samples += static_cast<size_t>(sr);
                    if (use_gui) live.push_samples(buf.data(), static_cast<size_t>(sr));
                    for (const Frame &f : dec.feed(buf.data(), static_cast<size_t>(sr))) {
                        report(f, ++frame_idx, expect, has_expect, st, sym_csv, frm_csv, tim_csv);
                        if (use_gui) live.push_frame(f);
                    }
                    if (use_gui) live.set_counts(dec.frames_ok(), dec.frames_bad());
                    if (verbose && blocks_done % 100 == 0) std::printf("... буферов: %ld, кадров: %zu\n", blocks_done, dec.frames_ok());
                }
            };

#ifdef HAVE_GUI
            if (use_gui) {
                // приём в отдельном потоке, окно в главном
                std::thread worker(capture);
                std::string kind = to_string(mod);
                for (char &ch : kind) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
                char info[160];
                std::snprintf(info, sizeof info, "%s  |  %.3f MHz  |  %.3f Msps  |  %s", kind.c_str(), cfg.rx_hz / 1e6, cfg.rate / 1e6, cfg.uri.c_str());
                GuiOptions opt;
                opt.can_retune = true;
                opt.rx_mhz = rf_state.rx_hz / 1e6;
                opt.rate_mhz = cfg.rate / 1e6;
                opt.rx_db = static_cast<float>(rf_state.rx_db);
                opt.band_mhz = rf_state.band_hz > 0.0 ? static_cast<float>(rf_state.band_hz / 1e6) : 1.f;
                opt.has_band = cfg.band_hz > 0.0;
                opt.agc = rf_state.agc;
                opt.mod = mod;
                opt.uri = cfg.uri;
                run_gui(live, info, opt);
                g_stop = 1;
                worker.join();
            } else {
                capture();
            }
#else
            capture();
#endif
            std::fclose(rec);
            std::printf("Принято %ld буферов, запись сохранена в %s\n", blocks_done, out_name.c_str());
            const std::vector<int16_t> recorded = read_pcm(out_name);
            save_filtered(recorded, flt_name);
            if (args.has("corr-out")) save_corr_curve(recorded, fmt, dec.min_power, args.get("corr-out"));
#endif
        }

        // итоги
        std::printf("---\nОтсчётов обработано: %zu. Кадров принято верно: %zu, ошибок CRC / ложных срабатываний: %zu\n", n_samples,
                    dec.frames_ok(), dec.frames_bad());
        const size_t found = st.ok + st.wrong;
        if (found > 0) {
            const double amp = st.amp_sum / static_cast<double>(found);
            std::printf("Средняя расстройка частоты: %+.1f Гц, средний SNR: %.1f дБ, амплитуда сигнала: %.1f (предел АЦП 2047)\n",
                        st.cfo_sum / static_cast<double>(found), st.snr_sum / static_cast<double>(found), amp);
            std::printf("Маркер: %s%s, символьная синхронизация: %s. Файлы: %s, %s, %s, %s\n", to_string(fmt.preamble), fmt.midamble ? " + второй в середине" : "",
                        to_string(timing), sym_name.c_str(), frm_name.c_str(), tim_name.c_str(), flt_name.c_str());
            if (fmt.midamble)
                std::printf("Расстройка частоты только по первому маркеру: %+.1f Гц, с учётом второго: %+.1f Гц\n", st.cfo_marker_sum / static_cast<double>(found),
                            st.cfo_sum / static_cast<double>(found));
            if (amp > 1000) std::printf("ВНИМАНИЕ: сигнал близок к перегрузке АЦП, уменьшите --tx-gain.\n");
            if (amp < 5) std::printf("ВНИМАНИЕ: сигнал очень слабый, увеличьте --tx-gain или сблизьте платы.\n");
        } else {
            std::printf("Кадры не найдены. Проверьте --mod, частоты, усиление и что передатчик запущен.\n");
        }

        if (dec.bits_compared() > 0)
            std::printf("Сравнение с %s: проверено бит %zu, ошибок %zu, BER = %.2e\n", args.get("bits-file").c_str(), dec.bits_compared(), dec.bit_errors(),
                        static_cast<double>(dec.bit_errors()) / static_cast<double>(dec.bits_compared()));
        else if (args.has("bits-file"))
            std::printf("Сравнение с %s: ни один кадр не подошёл по длине.\n", args.get("bits-file").c_str());

        if (st.ok == 0) return 1;
        if (has_expect && st.wrong > 0) return 1;
        return 0;
    } catch (const std::exception &e) {
        std::printf("Ошибка: %s\n", e.what());
        return 1;
    }
}
