// формат кадра: [маркер][длина][данные][CRC16], по желанию второй маркер в середине данных
#pragma once

#include <string>
#include <vector>

#include "common.hpp"

namespace sdr {

constexpr size_t MAX_PAYLOAD = 255;

// какой последовательностью помечаем начало кадра
enum class PreambleKind {
    Mseq,    // m-последовательность, 32 символа
    Barker,  // код Баркера длиной 13
};

const char *to_string(PreambleKind k);
bool parse_preamble_kind(const std::string &s, PreambleKind &out);

// известная приёмнику последовательность из +1/-1
const std::vector<int> &preamble_symbols(PreambleKind kind);

// параметры кадра, одинаковые у передатчика и приёмника
struct FrameFormat {
    PreambleKind preamble = PreambleKind::Mseq;
    bool midamble = false;  // второй такой же маркер посередине данных (точнее оценка частоты)

    size_t marker_len() const { return preamble_symbols(preamble).size(); }
};

uint16_t crc16_ccitt(const uint8_t *data, size_t len);

// байты кадра: длина, данные, CRC
std::vector<uint8_t> build_frame_bytes(const std::string &payload);

std::vector<uint8_t> bytes_to_bits(const std::vector<uint8_t> &bytes);
std::vector<uint8_t> bits_to_bytes(const std::vector<uint8_t> &bits);

// биты из текста с символами '0' и '1' (прочие символы пропускаются), добиваются нулями до целого числа байт
std::vector<uint8_t> bits_from_text(const std::string &text);

// число символов данных (длина + текст + CRC), без маркеров
size_t data_symbols_count(size_t payload_len, ModKind mod);

// с какого по счёту символа данных начинается второй маркер
size_t midamble_position(size_t data_symbols);

// сколько символов занимает весь кадр
size_t frame_symbols(size_t payload_len, ModKind mod, const FrameFormat &fmt);

// максимальная длина текста для одного буфера
size_t max_message_len(ModKind mod, size_t mtu, const FrameFormat &fmt);

}  // namespace sdr
