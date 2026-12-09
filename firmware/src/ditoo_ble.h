#pragma once

#include <Arduino.h>
#include <BLEAddress.h>
#include <BLEClient.h>
#include <BLEDevice.h>
#include <BLERemoteCharacteristic.h>
#include <BLERemoteService.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

static const char *DITOO_PRO_MAC = "b1:21:81:5f:34:53";
static const char *DITOO_CLASSIC_MAC = "11:75:58:24:6e:39";
static const char *DITOO_SVC_UUID  = "49535343-fe7d-4ae5-8fa9-9fafd205e455";
static const char *DITOO_RX_UUID   = "49535343-8841-43f4-a8d4-ecbe34729bb3";
static const char *DITOO_TX_UUID   = "49535343-1e4d-4bd9-ba61-23c647249616";

enum DitooButtonEvent : uint8_t {
    BTN_NONE = 0,
    BTN_VOL_UP,
    BTN_VOL_DOWN,
    BTN_SUN,
    BTN_LEVER,
};

inline const char *buttonEventName(DitooButtonEvent ev) {
    switch (ev) {
        case BTN_VOL_UP:   return "VOL_UP (+)";
        case BTN_VOL_DOWN: return "VOL_DOWN (-)";
        case BTN_SUN:      return "SUN";
        case BTN_LEVER:    return "LEVER";
        default:           return "NONE";
    }
}

class DitooButtonParser {
public:
    void reset() {
        len_ = 0;
        lastVol_ = -1;
        qHead_ = 0;
        qTail_ = 0;
        ackCount_ = 0;
    }

    uint32_t ackCount() const {
        return ackCount_;
    }

    void feed(const uint8_t *data, size_t len) {
        for (size_t i = 0; i < len; ++i) {
            if (len_ >= sizeof(buf_)) {
                memmove(buf_, buf_ + 1, sizeof(buf_) - 1);
                len_ = sizeof(buf_) - 1;
            }
            buf_[len_++] = data[i];
        }
        extractPackets();
    }

    DitooButtonEvent popEvent() {
        if (qHead_ == qTail_) return BTN_NONE;
        DitooButtonEvent ev = static_cast<DitooButtonEvent>(queue_[qTail_]);
        qTail_ = (qTail_ + 1) % QUEUE_CAP;
        return ev;
    }

private:
    static constexpr size_t QUEUE_CAP = 16;
    uint8_t buf_[256];
    size_t len_ = 0;
    int lastVol_ = -1;
    volatile uint8_t queue_[QUEUE_CAP];
    volatile size_t qHead_ = 0;
    volatile size_t qTail_ = 0;
    volatile uint32_t ackCount_ = 0;

    void pushEvent(DitooButtonEvent ev) {
        if (ev == BTN_NONE) return;
        size_t next = (qHead_ + 1) % QUEUE_CAP;
        if (next != qTail_) {
            queue_[qHead_] = static_cast<uint8_t>(ev);
            qHead_ = next;
        }
    }

    void extractPackets() {
        while (len_ > 0) {
            size_t start = 0;
            while (start < len_ && buf_[start] != 0x01) {
                ++start;
            }
            if (start > 0) {
                memmove(buf_, buf_ + start, len_ - start);
                len_ -= start;
            }
            if (len_ < 6) break;

            uint16_t pktLen = static_cast<uint16_t>(buf_[1]) | (static_cast<uint16_t>(buf_[2]) << 8);
            size_t total = 1u + 2u + pktLen + 1u;
            if (pktLen < 2 || total > sizeof(buf_)) {
                memmove(buf_, buf_ + 1, len_ - 1);
                --len_;
                continue;
            }
            if (len_ < total) break;

            if (buf_[total - 1] == 0x02) {
                handlePayload(buf_ + 3, pktLen - 2);
                memmove(buf_, buf_ + total, len_ - total);
                len_ -= total;
            } else {
                memmove(buf_, buf_ + 1, len_ - 1);
                --len_;
            }
        }
    }

    void handlePayload(const uint8_t *payload, size_t plen) {
        if (plen < 3 || payload[0] != 0x04 || payload[2] != 0x55) {
            return;
        }
        uint8_t cmd = payload[1];
        const uint8_t *data = payload + 3;
        size_t dlen = plen - 3;

        // Ignore periodic heartbeat (0xF7), brightness echo (0x31); count BLE seq ACK (0x33)
        if (cmd == 0x33) {
            ++ackCount_;
            return;
        }
        if (cmd == 0xF7 || cmd == 0x31) {
            return;
        }

        if (cmd == 0x09 && dlen >= 1) {
            int vol = static_cast<int>(data[0]);
            int prev = lastVol_;
            lastVol_ = vol;
            Serial.printf("[BTN_RAW] 0x09 vol=%d (prev=%d)\n", vol, prev);
            if (prev >= 0) {
                if (vol > prev || (vol == 16 && prev == 16)) {
                    pushEvent(BTN_VOL_UP);
                } else if (vol < prev || (vol == 0 && prev == 0)) {
                    pushEvent(BTN_VOL_DOWN);
                }
            }
            return;
        }

        if (cmd == 0x46) {
            Serial.println("[BTN_RAW] 0x46 (SUN)");
            pushEvent(BTN_SUN);
            return;
        }

        if (cmd == 0xBD && dlen >= 1 && data[0] != 0x17) {
            Serial.printf("[BTN_RAW] 0xBD data0=0x%02x (LEVER)\n", data[0]);
            pushEvent(BTN_LEVER);
            return;
        }

        Serial.printf("[BTN_RAW] 0x04 0x%02x 0x55 (dlen=%u)\n", cmd, static_cast<unsigned>(dlen));
    }
};

// Wrap a Divoom payload into the FE EF AA 55 BLE packet envelope.
inline size_t buildFeefPacket(
    const uint8_t *payload,
    size_t payloadLen,
    uint16_t seq,
    uint8_t *outBuf,
    size_t maxOut
) {
    const size_t totalLen = 4 + 2 + 2 + 3 + payloadLen + 2;
    if (totalLen > maxOut) return 0;

    const uint16_t fieldLen = static_cast<uint16_t>(payloadLen + 7);

    outBuf[0] = 0xFE;
    outBuf[1] = 0xEF;
    outBuf[2] = 0xAA;
    outBuf[3] = 0x55;
    outBuf[4] = static_cast<uint8_t>(fieldLen & 0xFF);
    outBuf[5] = static_cast<uint8_t>((fieldLen >> 8) & 0xFF);
    outBuf[6] = static_cast<uint8_t>((seq >> 8) & 0xFF);
    outBuf[7] = static_cast<uint8_t>(seq & 0xFF);
    outBuf[8] = 0x00;
    outBuf[9] = 0x00;
    outBuf[10] = 0x00;

    if (payloadLen > 0) {
        memcpy(outBuf + 11, payload, payloadLen);
    }

    uint32_t crc = 0;
    for (size_t i = 4; i < 11 + payloadLen; ++i) {
        crc += outBuf[i];
    }
    crc &= 0xFFFF;

    outBuf[11 + payloadLen] = static_cast<uint8_t>(crc & 0xFF);
    outBuf[12 + payloadLen] = static_cast<uint8_t>((crc >> 8) & 0xFF);
    return totalLen;
}

// Encode 256 RGB pixels into a 0x44 live frame payload (max 16 unique palette colors).
inline size_t encode16x16Payload(
    const uint8_t rgb[256][3],
    uint8_t *outBuf,
    size_t maxOut
) {
    uint8_t palette[16][3];
    uint8_t indices[256];
    uint8_t nColors = 0;

    for (int i = 0; i < 256; ++i) {
        uint8_t r = rgb[i][0];
        uint8_t g = rgb[i][1];
        uint8_t b = rgb[i][2];
        int found = -1;
        for (int p = 0; p < nColors; ++p) {
            if (palette[p][0] == r && palette[p][1] == g && palette[p][2] == b) {
                found = p;
                break;
            }
        }
        if (found < 0) {
            if (nColors < 16) {
                found = nColors;
                palette[nColors][0] = r;
                palette[nColors][1] = g;
                palette[nColors][2] = b;
                ++nColors;
            } else {
                int best = 0;
                uint32_t bestDist = 0xFFFFFFFFu;
                for (int p = 0; p < 16; ++p) {
                    int dr = int(r) - int(palette[p][0]);
                    int dg = int(g) - int(palette[p][1]);
                    int db = int(b) - int(palette[p][2]);
                    uint32_t d = uint32_t(dr * dr + dg * dg + db * db);
                    if (d < bestDist) {
                        bestDist = d;
                        best = p;
                    }
                }
                found = best;
            }
        }
        indices[i] = static_cast<uint8_t>(found);
    }

    uint8_t bpp = 1;
    uint8_t cap = 2;
    while (cap < nColors) {
        cap <<= 1;
        ++bpp;
    }

    const size_t palBytes = static_cast<size_t>(nColors) * 3;
    const size_t packedBytes = (256u * bpp + 7u) / 8u;
    const size_t payloadLen = 5 + 7 + palBytes + packedBytes;
    if (payloadLen > maxOut) return 0;

    const uint16_t frameLen = static_cast<uint16_t>(7 + palBytes + packedBytes);

    outBuf[0] = 0x44;
    outBuf[1] = 0x00;
    outBuf[2] = 0x0A;
    outBuf[3] = 0x0A;
    outBuf[4] = 0x04;

    outBuf[5] = 0xAA;
    outBuf[6] = static_cast<uint8_t>(frameLen & 0xFF);
    outBuf[7] = static_cast<uint8_t>((frameLen >> 8) & 0xFF);
    outBuf[8] = 0x00;
    outBuf[9] = 0x00;
    outBuf[10] = 0x00;
    outBuf[11] = nColors;

    size_t pos = 12;
    for (uint8_t p = 0; p < nColors; ++p) {
        outBuf[pos++] = palette[p][0];
        outBuf[pos++] = palette[p][1];
        outBuf[pos++] = palette[p][2];
    }

    uint32_t bitbuf = 0;
    uint8_t bitlen = 0;
    for (int i = 0; i < 256; ++i) {
        bitbuf |= (static_cast<uint32_t>(indices[i]) << bitlen);
        bitlen += bpp;
        while (bitlen >= 8) {
            outBuf[pos++] = static_cast<uint8_t>(bitbuf & 0xFF);
            bitbuf >>= 8;
            bitlen -= 8;
        }
    }
    if (bitlen > 0) {
        outBuf[pos++] = static_cast<uint8_t>(bitbuf & 0xFF);
    }

    return pos;
}
