// Pcap.h -- экспорт захваченных кадров в формат pcap (libpcap, RFC-подобный
// стандарт де-факто): открывается в Wireshark. Пишется в реальном времени
// по мере прохождения кадров — как зеркалирование порта (SPAN).
#pragma once
#include "Types.h"
#include "Frame.h"
#include <fstream>
#include <string>
#include <vector>

namespace net {

inline void le32(uint8_t* p, uint32_t v) {
    p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
}

// заголовок файла pcap (little-endian, microsecond timestamps)
inline void pcapWriteHeader(std::ostream& os) {
    uint8_t hdr[24];
    le32(hdr, 0xa1b2c3d4);
    hdr[4] = 2; hdr[5] = 0;   // version major
    hdr[6] = 0; hdr[7] = 0;   // version minor
    for (int i = 8; i < 16; i++) hdr[i] = 0; // thiszone + sigfigs
    uint8_t snap[4] = {0xff, 0xff, 0, 0};
    std::copy_n(snap, 4, hdr + 16);
    uint8_t net[4] = {1, 0, 0, 0};  // LINKTYPE_ETHERNET
    std::copy_n(net, 4, hdr + 20);
    os.write((char*)hdr, 24);
}
// одна запись-кадр
inline void pcapWriteFrame(std::ostream& os, Ns timeNs, const uint8_t* data, size_t len) {
    uint8_t hdr[16];
    uint32_t sec = uint32_t(timeNs / 1'000'000'000ull);
    uint32_t usec = uint32_t((timeNs / 1'000ull) % 1'000'000ull);
    le32(hdr, sec); le32(hdr + 4, usec);
    le32(hdr + 8, uint32_t(len));
    le32(hdr + 12, uint32_t(len));
    os.write((char*)hdr, 16);
    os.write((char*)data, len);
}

// захват: подписывается на FrameSight, дублирует кадры в файл
class PcapWriter {
public:
    std::ofstream file;
    bool open(const std::string& path) {
        file.open(path, std::ios::binary | std::ios::trunc);
        if (!file) return false;
        pcapWriteHeader(file);
        return true;
    }
    void writeFrame(Ns t, const Frame& f) {
        if (file) pcapWriteFrame(file, t, f.data(), f.size());
    }
    void close() { if (file) file.close(); }
};

} // namespace net
