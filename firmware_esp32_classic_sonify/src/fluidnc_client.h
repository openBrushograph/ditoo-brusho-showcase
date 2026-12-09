#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClient.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <sys/socket.h>
#include <errno.h>
#include <esp_task_wdt.h>
#include "visuals.h"

static const char *FLUIDNC_SSID = "mikro";
static const char *FLUIDNC_PASS = "12345678";

struct FluidNCStatus {
    bool wifiConnected = false;
    bool linkConnected = false;
    char state[16] = "OFFLINE";
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float wcoX = 0.0f;
    float wcoY = 0.0f;
    float wcoZ = 0.0f;
    float sdPct = -1.0f;
    char sdFile[64] = "";

    static constexpr uint8_t MAX_SD_FILES = 24;
    char sdFiles[MAX_SD_FILES][48];
    uint8_t sdFileCount = 0;
};

enum HomingResult : uint8_t {
    HOME_IDLE = 0,
    HOME_RUNNING,
    HOME_DONE,
    HOME_FAILED,
};

enum PreviewState : uint8_t {
    PREV_IDLE = 0,
    PREV_LOADING,
    PREV_DONE,
    PREV_FAILED,
};

class FluidNCClient {
public:
    FluidNCStatus status;

    void begin() {
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(true);  // Required for ESP32 Wi-Fi + Classic BT coexistence
        WiFi.setAutoReconnect(true);
        WiFi.begin(FLUIDNC_SSID, FLUIDNC_PASS);
        uint32_t now = millis();
        lastWifiRetryMs_ = now;
        linkDownSinceMs_ = now;
        connectFailStreak_ = 0;
        wifiRetryStreak_ = 0;
        hasFreshStatus_ = false;
        lastRxMs_ = 0;
        Serial.printf("[WIFI] Connecting to '%s'...\n", FLUIDNC_SSID);
        Serial.flush();
    }

    bool isConnected() {
        return status.wifiConnected && status.linkConnected && client_.connected();
    }

    bool hasFreshStatus() const {
        return hasFreshStatus_;
    }

    uint32_t wifiBounceCount() const {
        return wifiBounceCount_;
    }

    uint32_t zombieBounceCount() const {
        return zombieBounceCount_;
    }

    uint32_t offlineDurationMs(uint32_t now) const {
        if (status.wifiConnected && status.linkConnected) return 0u;
        if (linkDownSinceMs_ == 0) return 0u;
        int32_t diff = static_cast<int32_t>(now - linkDownSinceMs_);
        return (diff > 0) ? static_cast<uint32_t>(diff) : 0u;
    }

    void forceWifiBounce(const char *reason = "manual") {
        hardBounceWifi(reason, false);
    }

    bool isRunning() const {
        return strncmp(status.state, "RUN", 3) == 0;
    }

    bool isIdle() const {
        return strncmp(status.state, "IDLE", 4) == 0;
    }

    bool isAlarm() const {
        return strncmp(status.state, "ALARM", 5) == 0;
    }

    bool isHold() const {
        return strncmp(status.state, "HOLD", 4) == 0;
    }

    static constexpr uint8_t MIKRO_HOME_COUNT = 12;
    static constexpr uint32_t MAX_PREVIEW_BYTES = 400000u;

    bool startMikroHoming() {
        if (!isConnected()) return false;
        homingIdx_ = 0;
        homingWaitingOk_ = false;
        homingSettling_ = false;
        homingState_ = HOME_RUNNING;
        homingStepSentMs_ = 0;
        homingLastOkMs_ = 0;
        homingIdleSinceMs_ = 0;
        Serial.println("[HOME] Starting 12-step Mikro homing sequence");
        Serial.flush();
        return true;
    }

    void cancelHoming() {
        homingState_ = HOME_IDLE;
        homingIdx_ = 0;
        homingWaitingOk_ = false;
        homingSettling_ = false;
        homingIdleSinceMs_ = 0;
    }

    bool isHoming() const {
        return homingState_ == HOME_RUNNING;
    }

    uint8_t homingStep() const {
        return homingIdx_;
    }

    uint8_t homingTotal() const {
        return MIKRO_HOME_COUNT;
    }

    HomingResult homingResult() const {
        return homingState_;
    }

    void clearHomingResult() {
        if (homingState_ == HOME_DONE || homingState_ == HOME_FAILED) {
            homingState_ = HOME_IDLE;
            homingIdx_ = 0;
            homingWaitingOk_ = false;
            homingSettling_ = false;
            homingIdleSinceMs_ = 0;
        }
    }

    void abortAndReset() {
        cancelHoming();
        abortPreviewFetch();
        sendRealtime('!');
        delay(60);
        sendRealtime(0x18);
        delay(150);
        sendLine("$X");
    }

    void stopSdJobSoft() {
        cancelHoming();
        abortPreviewFetch();
        sendRealtime('!');
        delay(120);
        sendRealtime(0x18);
    }

    bool startPreviewFetch(const char *path, uint8_t outMask[256]) {
        if (!isConnected() || !isIdle() || isHoming() || !path || !outMask) return false;
        abortPreviewFetch();
        memset(outMask, 0, 256);
        strlcpy(prevPath_, path, sizeof(prevPath_));
        prevMask_ = outMask;
        pRel_ = false;
        pX_ = 0.0f;
        pY_ = 0.0f;
        pZ_ = 10.0f;
        pModal_ = -1;
        prevPixels_ = 0;
        prevAttempt_ = 0;
        prevState_ = PREV_LOADING;
        if (!startHttpAttempt(0)) {
            if (!startHttpAttempt(1) && !startHttpAttempt(2)) {
                prevState_ = PREV_FAILED;
                return false;
            }
        }
        return true;
    }

    void abortPreviewFetch() {
        if (httpClient_.connected()) {
            httpClient_.stop();
        }
        prevState_ = PREV_IDLE;
        prevHdrLen_ = 0;
        prevHeadersDone_ = false;
        prevLineLen_ = 0;
        lastPreviewEndMs_ = millis();
    }

    bool isPreviewLoading() const {
        return prevState_ == PREV_LOADING;
    }

    PreviewState previewState() const {
        return prevState_;
    }

    void clearPreviewState() {
        if (prevState_ == PREV_DONE || prevState_ == PREV_FAILED) {
            prevState_ = PREV_IDLE;
        }
    }

    uint16_t previewPixelCount() const {
        return prevPixels_;
    }

    uint32_t lastPreviewEndMs() const {
        return lastPreviewEndMs_;
    }

    void tick(uint32_t now) {
        wl_status_t wst = WiFi.status();
        bool wifiUp = (wst == WL_CONNECTED);
        if (wifiUp != status.wifiConnected) {
            status.wifiConnected = wifiUp;
            if (wifiUp) {
                IPAddress ip = WiFi.localIP();
                IPAddress gw = WiFi.gatewayIP();
                Serial.printf("[WIFI] Connected! IP=%s GW=%s\n",
                              ip.toString().c_str(),
                              gw.toString().c_str());
                Serial.flush();
                wifiRetryStreak_ = 0;
                connectFailStreak_ = 0;
                lastConnectAttemptMs_ = 0; // connect right away
            } else {
                Serial.println("[WIFI] Disconnected");
                Serial.flush();
                disconnectLink();
            }
        }

        if (!wifiUp) {
            if ((now - lastWifiRetryMs_) >= 15000u) {
                lastWifiRetryMs_ = now;
                ++wifiRetryStreak_;
                if (wifiRetryStreak_ >= 2) {
                    hardBounceWifi("STA reconnect stalled", false);
                } else {
                    Serial.printf("[WIFI] Reconnecting to '%s'...\n", FLUIDNC_SSID);
                    Serial.flush();
                    WiFi.disconnect(false, false);
                    WiFi.begin(FLUIDNC_SSID, FLUIDNC_PASS);
                }
            }
            return;
        }

        if (status.linkConnected && !client_.connected()) {
            Serial.println("[FLUIDNC] Link dropped");
            disconnectLink();
        }

        if (!status.linkConnected) {
            if (lastConnectAttemptMs_ == 0 || (now - lastConnectAttemptMs_) >= 6000u) {
                lastConnectAttemptMs_ = now;
                if (!connectToController()) {
                    ++connectFailStreak_;
                    if (connectFailStreak_ >= 3) {
                        hardBounceWifi("3x connect fail while wifi=1", true);
                    }
                }
            }
            return;
        }

        pumpIncoming();
        uint32_t rxNow = millis();
        if (status.linkConnected && lastRxMs_ != 0 && static_cast<int32_t>(rxNow - lastRxMs_) >= 12000) {
            Serial.println("[FLUIDNC] RX silence >12s; dropping stale link");
            Serial.flush();
            disconnectLink();
            return;
        }
        tickHoming(now);
        tickPreview(now);

        uint32_t pollInterval = isPreviewLoading() ? 1200u : ((isHoming() || isRunning()) ? 350u : 500u);
        if ((now - lastPollMs_) >= pollInterval) {
            lastPollMs_ = now;
            pollStatus();
        }
    }

    bool sendLine(const char *cmd) {
        if (!isConnected() || !cmd) return false;
        size_t len = strlen(cmd);
        if (len + 2 >= 256) return false;
        char buf[256];
        memcpy(buf, cmd, len);
        buf[len] = '\n';
        buf[len + 1] = '\0';
        return sendRaw(reinterpret_cast<const uint8_t *>(buf), len + 1, true);
    }

    bool sendRealtime(uint8_t b, bool allowBriefRetry = true) {
        if (!isConnected()) return false;
        return sendRaw(&b, 1, allowBriefRetry);
    }

    bool pollStatus() {
        return sendRealtime('?', false);
    }

    bool requestSdList() {
        status.sdFileCount = 0;
        return sendLine("$SD/List");
    }

    bool runSdFile(const char *path) {
        if (!path || !path[0]) return false;
        char cmd[80];
        if (path[0] == '/') {
            snprintf(cmd, sizeof(cmd), "$SD/Run=%s", path);
        } else {
            snprintf(cmd, sizeof(cmd), "$SD/Run=/%s", path);
        }
        Serial.printf("[FLUIDNC] -> %s\n", cmd);
        Serial.flush();
        return sendLine(cmd);
    }

private:
    enum Transport : uint8_t {
        TRANSPORT_NONE = 0,
        TRANSPORT_TELNET,
        TRANSPORT_WS,
    };

    WiFiClient client_;
    Transport transport_ = TRANSPORT_NONE;
    uint32_t lastWifiRetryMs_ = 0;
    uint32_t lastConnectAttemptMs_ = 0;
    uint32_t lastPollMs_ = 0;
    uint8_t writeFailStreak_ = 0;
    uint8_t connectFailStreak_ = 0;
    uint8_t wifiRetryStreak_ = 0;
    uint32_t wifiBounceCount_ = 0;
    uint32_t zombieBounceCount_ = 0;
    uint32_t linkDownSinceMs_ = 0;
    uint32_t lastRxMs_ = 0;
    bool hasFreshStatus_ = false;
    uint32_t lastPreviewEndMs_ = 0;

    char lineBuf_[384];
    size_t lineLen_ = 0;

    uint8_t wsRxBuf_[1024];
    size_t wsRxLen_ = 0;

    uint32_t okCount_ = 0;
    uint32_t errCount_ = 0;

    HomingResult homingState_ = HOME_IDLE;
    uint8_t homingIdx_ = 0;
    bool homingWaitingOk_ = false;
    bool homingSettling_ = false;
    uint32_t homingExpectedOk_ = 0;
    uint32_t homingExpectedErr_ = 0;
    uint32_t homingStepSentMs_ = 0;
    uint32_t homingLastOkMs_ = 0;
    uint32_t homingIdleSinceMs_ = 0;

    // Non-blocking HTTP SD preview state
    WiFiClient httpClient_;
    PreviewState prevState_ = PREV_IDLE;
    char prevPath_[64] = "";
    uint8_t *prevMask_ = nullptr;
    uint8_t prevAttempt_ = 0;
    char prevHdr_[512];
    size_t prevHdrLen_ = 0;
    bool prevHeadersDone_ = false;
    int32_t prevContentLen_ = -1;
    uint32_t prevBodyBytes_ = 0;
    uint32_t prevLastDataMs_ = 0;
    char prevLineBuf_[192];
    size_t prevLineLen_ = 0;
    bool pRel_ = false;
    float pX_ = 0.0f;
    float pY_ = 0.0f;
    float pZ_ = 10.0f;
    int8_t pModal_ = -1;
    uint16_t prevPixels_ = 0;

    bool startHttpAttempt(uint8_t attempt) {
        if (httpClient_.connected()) httpClient_.stop();
        prevAttempt_ = attempt;
        prevHdrLen_ = 0;
        prevHdr_[0] = '\0';
        prevHeadersDone_ = false;
        prevContentLen_ = -1;
        prevBodyBytes_ = 0;
        prevLineLen_ = 0;
        pRel_ = false;
        pX_ = 0.0f;
        pY_ = 0.0f;
        pZ_ = 10.0f;
        pModal_ = -1;

        IPAddress host = targetHost();
        const char *rel = (prevPath_[0] == '/') ? (prevPath_ + 1) : prevPath_;
        char url[96];
        if (attempt == 0) {
            snprintf(url, sizeof(url), "/sd/%s", rel);
        } else if (attempt == 1) {
            snprintf(url, sizeof(url), "/%s", rel);
        } else {
            snprintf(url, sizeof(url), "/SD/%s", rel);
        }

        Serial.printf("[PREVIEW] HTTP GET http://%s%s\n", host.toString().c_str(), url);
        Serial.flush();
        if (!httpClient_.connect(host, 80, 700)) {
            Serial.printf("[PREVIEW] Connect :80 failed (attempt %u)\n", static_cast<unsigned>(attempt));
            Serial.flush();
            return false;
        }
        httpClient_.setTimeout(1);
        httpClient_.setNoDelay(true);
        httpClient_.printf(
            "GET %s HTTP/1.1\r\n"
            "Host: %s\r\n"
            "Connection: close\r\n\r\n",
            url,
            host.toString().c_str()
        );
        prevLastDataMs_ = millis();
        return true;
    }

    static long parseContentLength(const char *hdr) {
        const char *p = hdr;
        while (*p) {
            if (strncasecmp(p, "Content-Length:", 15) == 0) {
                return strtol(p + 15, nullptr, 10);
            }
            const char *nl = strchr(p, '\n');
            if (!nl) break;
            p = nl + 1;
        }
        return -1;
    }

    void advancePreviewAttemptOrFail(const char *reason) {
        Serial.printf("[PREVIEW] Attempt %u failed (%s)\n", static_cast<unsigned>(prevAttempt_), reason);
        Serial.flush();
        if (httpClient_.connected()) httpClient_.stop();
        uint8_t next = prevAttempt_ + 1;
        while (next < 3) {
            if (startHttpAttempt(next)) return;
            ++next;
        }
        prevState_ = PREV_FAILED;
        lastPreviewEndMs_ = millis();
    }

    void feedPreviewByte(uint8_t b) {
        if (b == '\r') return;
        if (b == '\n') {
            prevLineBuf_[prevLineLen_] = '\0';
            if (prevLineLen_ > 0) {
                parsePreviewLine(prevLineBuf_);
            }
            prevLineLen_ = 0;
        } else if (prevLineLen_ < sizeof(prevLineBuf_) - 1) {
            prevLineBuf_[prevLineLen_++] = static_cast<char>(b);
        }
    }

    void parsePreviewLine(const char *line) {
        if (!prevMask_) return;
        float nx = pX_;
        float ny = pY_;
        float nz = pZ_;
        bool hasX = false;
        bool hasY = false;
        bool hasZ = false;

        const char *p = line;
        while (*p) {
            char c = *p;
            if (c == ';' || c == '(') break;
            if (c == ' ' || c == '\t') {
                ++p;
                continue;
            }
            char up = static_cast<char>(toupper(static_cast<unsigned char>(c)));
            if (up == 'G') {
                char *end = nullptr;
                long gv = strtol(p + 1, &end, 10);
                if (end > p + 1) {
                    if (gv == 90) pRel_ = false;
                    else if (gv == 91) pRel_ = true;
                    else if (gv == 0) pModal_ = 0;
                    else if (gv == 1) pModal_ = 1;
                    p = end;
                    continue;
                }
            } else if (up == 'X' || up == 'Y' || up == 'Z') {
                char *end = nullptr;
                float val = strtof(p + 1, &end);
                if (end > p + 1) {
                    if (up == 'X') {
                        nx = pRel_ ? (pX_ + val) : val;
                        hasX = true;
                    } else if (up == 'Y') {
                        ny = pRel_ ? (pY_ + val) : val;
                        hasY = true;
                    } else {
                        nz = pRel_ ? (pZ_ + val) : val;
                        hasZ = true;
                    }
                    p = end;
                    continue;
                }
            } else if (up >= 'A' && up <= 'Z') {
                char *end = nullptr;
                strtof(p + 1, &end);
                if (end > p + 1) {
                    p = end;
                    continue;
                }
            }
            ++p;
        }

        if ((hasX || hasY || hasZ) && nz <= 2.5f && (pModal_ == 1 || pModal_ == 0)) {
            if (ny >= 15.5f || pY_ >= 15.5f) {
                float dx = nx - pX_;
                float dy = ny - pY_;
                float dist = sqrtf(dx * dx + dy * dy);
                int steps = constrain(static_cast<int>(ceilf(dist / 3.0f)), 1, 32);
                for (int s = 0; s <= steps; ++s) {
                    float t = static_cast<float>(s) / static_cast<float>(steps);
                    float sx = pX_ + dx * t;
                    float sy = pY_ + dy * t;
                    if (sy >= 15.5f) {
                        int px = 1, py = 13;
                        visuals::mapMikroToPixel(sx, sy, px, py);
                        if (py >= 1 && py <= 13) {
                            prevMask_[py * 16 + px] = 1;
                        }
                    }
                }
            }
        }

        pX_ = nx;
        pY_ = ny;
        pZ_ = nz;
    }

    void tickPreview(uint32_t now) {
        if (prevState_ != PREV_LOADING) return;

        if (!isConnected() || isRunning() || isHoming()) {
            Serial.println("[PREVIEW] Paused (FluidNC busy)");
            Serial.flush();
            abortPreviewFetch();
            return;
        }

        uint8_t chunk[256];
        for (int iter = 0; iter < 8; ++iter) {
            int avail = httpClient_.available();
            if (avail <= 0) break;
            size_t toRead = static_cast<size_t>(avail);
            if (toRead > sizeof(chunk)) toRead = sizeof(chunk);
            int n = httpClient_.read(chunk, toRead);
            if (n <= 0) break;
            prevLastDataMs_ = now;

            int i = 0;
            if (!prevHeadersDone_) {
                while (i < n && !prevHeadersDone_) {
                    if (prevHdrLen_ < sizeof(prevHdr_) - 1) {
                        prevHdr_[prevHdrLen_++] = static_cast<char>(chunk[i]);
                        prevHdr_[prevHdrLen_] = '\0';
                    } else {
                        advancePreviewAttemptOrFail("header overflow");
                        return;
                    }
                    ++i;
                    char *endHdr = strstr(prevHdr_, "\r\n\r\n");
                    if (endHdr) {
                        *endHdr = '\0';
                        char *firstCr = strchr(prevHdr_, '\r');
                        char statusLine[64];
                        if (firstCr) {
                            size_t sl = static_cast<size_t>(firstCr - prevHdr_);
                            if (sl >= sizeof(statusLine)) sl = sizeof(statusLine) - 1;
                            memcpy(statusLine, prevHdr_, sl);
                            statusLine[sl] = '\0';
                        } else {
                            strlcpy(statusLine, prevHdr_, sizeof(statusLine));
                        }
                        if (!strstr(statusLine, " 200 ")) {
                            advancePreviewAttemptOrFail(statusLine);
                            return;
                        }
                        prevContentLen_ = static_cast<int32_t>(parseContentLength(prevHdr_));
                        prevHeadersDone_ = true;
                        if (prevContentLen_ > static_cast<int32_t>(MAX_PREVIEW_BYTES)) {
                            Serial.printf("[PREVIEW] Skipping %s (%ld B > %lu B cap)\n",
                                          prevPath_,
                                          static_cast<long>(prevContentLen_),
                                          static_cast<unsigned long>(MAX_PREVIEW_BYTES));
                            Serial.flush();
                            httpClient_.stop();
                            prevPixels_ = 0;
                            prevState_ = PREV_FAILED;
                            lastPreviewEndMs_ = now;
                            return;
                        }
                        break;
                    }
                }
            }

            if (prevHeadersDone_) {
                for (; i < n; ++i) {
                    feedPreviewByte(chunk[i]);
                    ++prevBodyBytes_;
                }
            }
        }

        bool eofByLen = (prevHeadersDone_ && prevContentLen_ >= 0 &&
                         prevBodyBytes_ >= static_cast<uint32_t>(prevContentLen_));
        bool eofByClose = (!httpClient_.connected() && !httpClient_.available());

        if (eofByLen || eofByClose) {
            if (!prevHeadersDone_) {
                advancePreviewAttemptOrFail("closed before HTTP 200");
                return;
            }
            if (prevLineLen_ > 0) {
                prevLineBuf_[prevLineLen_] = '\0';
                parsePreviewLine(prevLineBuf_);
                prevLineLen_ = 0;
            }
            uint16_t cnt = 0;
            if (prevMask_) {
                for (int y = 1; y <= 13; ++y) {
                    for (int x = 1; x <= 14; ++x) {
                        if (prevMask_[y * 16 + x] != 0) ++cnt;
                    }
                }
            }
            prevPixels_ = cnt;
            httpClient_.stop();
            Serial.printf("[PREVIEW] Loaded %s (%lu bytes) -> %u px\n",
                          prevPath_,
                          static_cast<unsigned long>(prevBodyBytes_),
                          static_cast<unsigned>(prevPixels_));
            Serial.flush();
            prevState_ = PREV_DONE;
            lastPreviewEndMs_ = now;
        } else if ((now - prevLastDataMs_) > 15000u) {
            advancePreviewAttemptOrFail("timeout");
        }
    }

    static const char *mikroHomeCmd(uint8_t idx) {
        static const char *const MIKRO_HOME_CMDS[MIKRO_HOME_COUNT] = {
            "$X",
            "G10 P0 L20 X0 Y0 Z0",
            "G90",
            "G1 Z10 F800",
            "G1 X74 Y115 Z17 F800",
            "G1 X0 Y0 Z15 F800",
            "G10 P0 L20 X0 Y0 Z10",
            "G1 Z8 F600",
            "G1 Z10 F600",
            "G1 X-4 Y-4 F1000",
            "G1 X-2 Y-2 F1000",
            "G10 P0 L20 X0 Y0 Z10",
        };
        return (idx < MIKRO_HOME_COUNT) ? MIKRO_HOME_CMDS[idx] : "";
    }

    void tickHoming(uint32_t now) {
        if (homingState_ != HOME_RUNNING) return;

        if (!isConnected()) {
            Serial.println("[HOME] Aborted: FluidNC disconnected");
            Serial.flush();
            homingState_ = HOME_FAILED;
            return;
        }
        if (homingIdx_ > 0 && isAlarm()) {
            Serial.println("[HOME] Aborted: FluidNC ALARM");
            Serial.flush();
            homingState_ = HOME_FAILED;
            return;
        }

        if (!homingSettling_) {
            if (!homingWaitingOk_) {
                if (homingIdx_ > 0 && (now - homingLastOkMs_) < 250u) {
                    return;
                }
                const char *cmd = mikroHomeCmd(homingIdx_);
                homingExpectedOk_ = okCount_ + 1;
                homingExpectedErr_ = errCount_;
                homingStepSentMs_ = now;
                homingWaitingOk_ = true;
                Serial.printf("[HOME] (%u/%u) -> %s\n",
                              static_cast<unsigned>(homingIdx_ + 1),
                              static_cast<unsigned>(MIKRO_HOME_COUNT),
                              cmd);
                Serial.flush();
                if (!sendLine(cmd)) {
                    Serial.println("[HOME] Failed to send homing command");
                    Serial.flush();
                    homingState_ = HOME_FAILED;
                    return;
                }
            } else {
                if (errCount_ > homingExpectedErr_) {
                    Serial.printf("[HOME] Step %u failed (FluidNC error)\n",
                                  static_cast<unsigned>(homingIdx_ + 1));
                    Serial.flush();
                    homingState_ = HOME_FAILED;
                    return;
                }
                if (okCount_ >= homingExpectedOk_) {
                    homingWaitingOk_ = false;
                    homingLastOkMs_ = now;
                    ++homingIdx_;
                    if (homingIdx_ >= MIKRO_HOME_COUNT) {
                        homingSettling_ = true;
                        homingStepSentMs_ = now;
                        homingIdleSinceMs_ = 0;
                    }
                } else if ((now - homingStepSentMs_) > 35000u) {
                    Serial.printf("[HOME] Timeout waiting ok on step %u\n",
                                  static_cast<unsigned>(homingIdx_ + 1));
                    Serial.flush();
                    homingState_ = HOME_FAILED;
                    return;
                }
            }
        } else {
            if (isIdle()) {
                if (homingIdleSinceMs_ == 0) {
                    homingIdleSinceMs_ = now;
                } else if ((now - homingIdleSinceMs_) >= 600u) {
                    Serial.println("[HOME] Mikro homing complete!");
                    Serial.flush();
                    homingState_ = HOME_DONE;
                    return;
                }
            } else {
                homingIdleSinceMs_ = 0;
            }
            if ((now - homingStepSentMs_) > 15000u) {
                Serial.println("[HOME] Settle timeout waiting for IDLE");
                Serial.flush();
                homingState_ = HOME_FAILED;
            }
        }
    }

    void hardBounceWifi(const char *reason, bool isZombie) {
        disconnectLink();
        ++wifiBounceCount_;
        if (isZombie) {
            ++zombieBounceCount_;
        }
        connectFailStreak_ = 0;
        wifiRetryStreak_ = 0;
        Serial.printf("[WIFI] Hard bounce #%lu (%s)\n",
                      static_cast<unsigned long>(wifiBounceCount_),
                      reason ? reason : "unknown");
        Serial.flush();

        esp_task_wdt_reset();
        WiFi.disconnect(false, false);
        delay(80);
        WiFi.mode(WIFI_OFF);
        delay(150);
        WiFi.mode(WIFI_STA);
        WiFi.setSleep(true);
        WiFi.setAutoReconnect(true);
        WiFi.begin(FLUIDNC_SSID, FLUIDNC_PASS);
        esp_task_wdt_reset();

        status.wifiConnected = false;
        uint32_t t = millis();
        lastWifiRetryMs_ = t;
        lastConnectAttemptMs_ = t;
    }

    void disconnectLink() {
        client_.stop();
        status.linkConnected = false;
        hasFreshStatus_ = false;
        lastRxMs_ = 0;
        if (linkDownSinceMs_ == 0) {
            linkDownSinceMs_ = millis();
        }
        transport_ = TRANSPORT_NONE;
        writeFailStreak_ = 0;
        strlcpy(status.state, "OFFLINE", sizeof(status.state));
        status.sdPct = -1.0f;
        status.sdFile[0] = '\0';
        lineLen_ = 0;
        wsRxLen_ = 0;
        cancelHoming();
        abortPreviewFetch();
    }

    IPAddress targetHost() const {
        IPAddress gw = WiFi.gatewayIP();
        if (static_cast<uint32_t>(gw) != 0) return gw;
        return IPAddress(192, 168, 4, 1);
    }

    bool connectToController() {
        IPAddress host = targetHost();
        lineLen_ = 0;
        wsRxLen_ = 0;

        // 1) Try Telnet :23 first
        Serial.printf("[FLUIDNC] Trying Telnet %s:23...\n", host.toString().c_str());
        Serial.flush();
        if (client_.connect(host, 23, 600)) {
            client_.setTimeout(1);
            client_.setNoDelay(true);
            int sfd = client_.fd();
            if (sfd >= 0) {
                int keepAlive = 1;
                setsockopt(sfd, SOL_SOCKET, SO_KEEPALIVE, &keepAlive, sizeof(keepAlive));
            }
            transport_ = TRANSPORT_TELNET;
            status.linkConnected = true;
            strlcpy(status.state, "SYNCING", sizeof(status.state));
            Serial.println("[FLUIDNC] Connected via Telnet :23");
            Serial.flush();
            onConnected();
            return true;
        }

        // 2) Fallback: WebSocket :81
        Serial.printf("[FLUIDNC] Trying WebSocket %s:81...\n", host.toString().c_str());
        Serial.flush();
        if (client_.connect(host, 81, 400)) {
            client_.setTimeout(1);
            client_.setNoDelay(true);
            client_.printf(
                "GET / HTTP/1.1\r\n"
                "Host: %s:81\r\n"
                "Upgrade: websocket\r\n"
                "Connection: Upgrade\r\n"
                "Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n"
                "Sec-WebSocket-Version: 13\r\n\r\n",
                host.toString().c_str()
            );

            char hdr[384];
            size_t hlen = 0;
            uint32_t t0 = millis();
            bool got101 = false;
            while ((millis() - t0) < 1200 && hlen < sizeof(hdr) - 1) {
                while (client_.available() && hlen < sizeof(hdr) - 1) {
                    hdr[hlen++] = static_cast<char>(client_.read());
                    hdr[hlen] = '\0';
                    if (strstr(hdr, "\r\n\r\n")) {
                        got101 = (strstr(hdr, "101") != nullptr);
                        break;
                    }
                }
                if (strstr(hdr, "\r\n\r\n")) break;
                delay(10);
            }

            if (got101) {
                transport_ = TRANSPORT_WS;
                status.linkConnected = true;
                strlcpy(status.state, "SYNCING", sizeof(status.state));
                Serial.println("[FLUIDNC] Connected via WebSocket :81");
                Serial.flush();
                onConnected();
                return true;
            }
            Serial.println("[FLUIDNC] WebSocket :81 handshake failed");
            client_.stop();
        } else {
            Serial.println("[FLUIDNC] Connection failed on :23 and :81");
        }
        Serial.flush();
        return false;
    }

    void onConnected() {
        writeFailStreak_ = 0;
        connectFailStreak_ = 0;
        wifiRetryStreak_ = 0;
        zombieBounceCount_ = 0;
        linkDownSinceMs_ = 0;
        hasFreshStatus_ = false;
        uint32_t now = millis();
        lastPollMs_ = now;
        lastRxMs_ = now;
        if (status.sdFileCount == 0) {
            requestSdList();
        }
        pollStatus();
    }

    bool sendRaw(const uint8_t *data, size_t len, bool allowBriefRetry = true) {
        if (!client_.connected() || !data || len == 0) return false;
        if (transport_ == TRANSPORT_TELNET) {
            int sfd = client_.fd();
            if (sfd < 0) return false;
            size_t sent = 0;
            int retries = 0;
            while (sent < len) {
                ssize_t r = ::send(sfd, data + sent, len - sent, MSG_DONTWAIT);
                if (r > 0) {
                    sent += static_cast<size_t>(r);
                    writeFailStreak_ = 0;
                    continue;
                }
                if (r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
                    if (!allowBriefRetry) {
                        ++writeFailStreak_;
                        if (writeFailStreak_ >= 6) {
                            Serial.println("[FLUIDNC] Telnet write stalled; reconnecting...");
                            Serial.flush();
                            disconnectLink();
                        }
                        return false;
                    }
                    if (++retries > 25) {
                        return false;
                    }
                    delay(2);
                    continue;
                }
                int err = errno;
                Serial.printf("[FLUIDNC] Telnet send err=%d; reconnecting...\n", err);
                Serial.flush();
                disconnectLink();
                return false;
            }
            return true;
        }
        if (transport_ == TRANSPORT_WS) {
            return sendWsFrame(0x81, data, len); // FIN + text frame
        }
        return false;
    }

    bool sendWsFrame(uint8_t firstByte, const uint8_t *data, size_t len) {
        if (len > 65535) return false;
        uint8_t hdr[10];
        size_t hlen = 0;
        hdr[hlen++] = firstByte;
        if (len < 126) {
            hdr[hlen++] = static_cast<uint8_t>(0x80u | len);
        } else {
            hdr[hlen++] = static_cast<uint8_t>(0x80u | 126u);
            hdr[hlen++] = static_cast<uint8_t>((len >> 8) & 0xFF);
            hdr[hlen++] = static_cast<uint8_t>(len & 0xFF);
        }
        uint32_t m = esp_random();
        uint8_t mask[4] = {
            static_cast<uint8_t>(m & 0xFF),
            static_cast<uint8_t>((m >> 8) & 0xFF),
            static_cast<uint8_t>((m >> 16) & 0xFF),
            static_cast<uint8_t>((m >> 24) & 0xFF),
        };
        memcpy(hdr + hlen, mask, 4);
        hlen += 4;

        uint8_t out[270];
        if (hlen + len > sizeof(out)) return false;
        memcpy(out, hdr, hlen);
        for (size_t i = 0; i < len; ++i) {
            out[hlen + i] = data[i] ^ mask[i & 3];
        }
        return client_.write(out, hlen + len) == (hlen + len);
    }

    void pumpIncoming() {
        bool gotAny = false;
        if (transport_ == TRANSPORT_TELNET) {
            while (client_.available()) {
                int c = client_.read();
                if (c < 0) break;
                gotAny = true;
                feedTextByte(static_cast<char>(c));
            }
            if (gotAny) {
                lastRxMs_ = millis();
            }
            return;
        }

        if (transport_ == TRANSPORT_WS) {
            while (client_.available() && wsRxLen_ < sizeof(wsRxBuf_)) {
                int c = client_.read();
                if (c < 0) break;
                gotAny = true;
                wsRxBuf_[wsRxLen_++] = static_cast<uint8_t>(c);
            }
            if (gotAny) {
                lastRxMs_ = millis();
            }
            extractWsFrames();
        }
    }

    void extractWsFrames() {
        while (wsRxLen_ >= 2) {
            uint8_t b0 = wsRxBuf_[0];
            uint8_t b1 = wsRxBuf_[1];
            uint8_t opcode = b0 & 0x0F;
            bool masked = (b1 & 0x80) != 0;
            uint64_t plen = b1 & 0x7F;
            size_t hdrLen = 2;

            if (plen == 126) {
                if (wsRxLen_ < 4) break;
                plen = (static_cast<uint64_t>(wsRxBuf_[2]) << 8) | wsRxBuf_[3];
                hdrLen = 4;
            } else if (plen == 127) {
                if (wsRxLen_ < 10) break;
                plen = 0;
                for (int i = 0; i < 8; ++i) plen = (plen << 8) | wsRxBuf_[2 + i];
                hdrLen = 10;
            }
            if (masked) hdrLen += 4;

            if (hdrLen + plen > sizeof(wsRxBuf_)) {
                // Frame too large for buffer; discard
                wsRxLen_ = 0;
                break;
            }
            if (wsRxLen_ < hdrLen + plen) break;

            const uint8_t *maskKey = masked ? (wsRxBuf_ + hdrLen - 4) : nullptr;
            uint8_t *payload = wsRxBuf_ + hdrLen;
            if (masked && maskKey) {
                for (size_t i = 0; i < plen; ++i) payload[i] ^= maskKey[i & 3];
            }

            if (opcode == 0x08) {
                disconnectLink();
                return;
            } else if (opcode == 0x09) {
                sendWsFrame(0x8A, payload, static_cast<size_t>(plen)); // PONG
            } else if (opcode == 0x01 || opcode == 0x02 || opcode == 0x00) {
                for (size_t i = 0; i < plen; ++i) {
                    feedTextByte(static_cast<char>(payload[i]));
                }
            }

            size_t consumed = hdrLen + static_cast<size_t>(plen);
            if (wsRxLen_ > consumed) {
                memmove(wsRxBuf_, wsRxBuf_ + consumed, wsRxLen_ - consumed);
            }
            wsRxLen_ -= consumed;
        }
    }

    void feedTextByte(char c) {
        if (c == '\r') return;
        if (c == '\n') {
            lineBuf_[lineLen_] = '\0';
            if (lineLen_ > 0) processLine(lineBuf_);
            lineLen_ = 0;
        } else if (lineLen_ < sizeof(lineBuf_) - 1) {
            lineBuf_[lineLen_++] = c;
        }
    }

    static bool parseTriplet(const char *p, float &a, float &b, float &c) {
        char *end1 = nullptr;
        a = strtof(p, &end1);
        if (!end1 || *end1 != ',') return false;
        char *end2 = nullptr;
        b = strtof(end1 + 1, &end2);
        if (!end2 || *end2 != ',') return false;
        c = strtof(end2 + 1, nullptr);
        return true;
    }

    static bool isGcodeExt(const char *name) {
        size_t n = strlen(name);
        auto endsWithCI = [&](const char *ext) {
            size_t elen = strlen(ext);
            return n >= elen && strcasecmp(name + n - elen, ext) == 0;
        };
        return endsWithCI(".gcode") || endsWithCI(".nc") || endsWithCI(".gc") || endsWithCI(".g");
    }

    void processLine(const char *line) {
        if (strcmp(line, "ok") == 0) {
            ++okCount_;
            return;
        }
        if (line[0] == '<') {
            parseStatusReport(line);
            return;
        }
        if (strncasecmp(line, "[FILE:", 6) == 0) {
            parseFileEntry(line);
            return;
        }
        if (strncasecmp(line, "[DIR:", 5) == 0) {
            Serial.printf("[SD] %s\n", line);
            return;
        }
        if (strncasecmp(line, "error:", 6) == 0) {
            ++errCount_;
            Serial.printf("[FLUIDNC!] %s\n", line);
            Serial.flush();
            return;
        }
        if (strncasecmp(line, "ALARM:", 6) == 0) {
            Serial.printf("[FLUIDNC!] %s\n", line);
            Serial.flush();
        }
    }

    void parseStatusReport(const char *line) {
        // Format: <Idle|MPos:0.000,0.000,0.000|WCO:...|SD:12.3,/foo.gcode>
        hasFreshStatus_ = true;
        char copy[384];
        strlcpy(copy, line + 1, sizeof(copy));
        char *gt = strrchr(copy, '>');
        if (gt) *gt = '\0';

        bool hasMPos = false;
        bool hasWPos = false;
        float mx = 0.0f, my = 0.0f, mz = 0.0f;
        bool sawSd = false;

        char *saveptr = nullptr;
        char *tok = strtok_r(copy, "|", &saveptr);
        int fieldIdx = 0;
        while (tok) {
            if (fieldIdx == 0) {
                char *colon = strchr(tok, ':');
                if (colon) *colon = '\0';
                for (size_t i = 0; tok[i] && i < sizeof(status.state) - 1; ++i) {
                    status.state[i] = static_cast<char>(toupper(static_cast<unsigned char>(tok[i])));
                    status.state[i + 1] = '\0';
                }
            } else if (strncmp(tok, "WPos:", 5) == 0) {
                hasWPos = parseTriplet(tok + 5, status.x, status.y, status.z);
            } else if (strncmp(tok, "MPos:", 5) == 0) {
                hasMPos = parseTriplet(tok + 5, mx, my, mz);
            } else if (strncmp(tok, "WCO:", 4) == 0) {
                parseTriplet(tok + 4, status.wcoX, status.wcoY, status.wcoZ);
            } else if (strncmp(tok, "SD:", 3) == 0) {
                sawSd = true;
                char *comma = strchr(tok + 3, ',');
                status.sdPct = strtof(tok + 3, nullptr);
                if (comma && *(comma + 1)) {
                    strlcpy(status.sdFile, comma + 1, sizeof(status.sdFile));
                }
            }
            ++fieldIdx;
            tok = strtok_r(nullptr, "|", &saveptr);
        }

        if (!hasWPos && hasMPos) {
            status.x = mx - status.wcoX;
            status.y = my - status.wcoY;
            status.z = mz - status.wcoZ;
        }
        if (!sawSd) {
            status.sdPct = -1.0f;
            status.sdFile[0] = '\0';
        }
    }

    void parseFileEntry(const char *line) {
        Serial.printf("[SD] %s\n", line);
        Serial.flush();

        // Format: [FILE: /foo.gcode|SIZE:12345]
        const char *p = line + 6;
        const char *bar = strchr(p, '|');
        if (!bar) return;

        const char *szTag = strstr(bar + 1, "SIZE:");
        if (szTag) {
            long sz = strtol(szTag + 5, nullptr, 10);
            if (sz <= 0) return;
        }

        char name[48];
        size_t n = static_cast<size_t>(bar - p);
        if (n >= sizeof(name)) n = sizeof(name) - 1;
        memcpy(name, p, n);
        name[n] = '\0';

        // Trim leading and trailing spaces
        char *start = name;
        while (*start == ' ' || *start == '\t') ++start;
        size_t slen = strlen(start);
        while (slen > 0 && (start[slen - 1] == ' ' || start[slen - 1] == '\t')) {
            start[--slen] = '\0';
        }
        if (slen == 0 || !isGcodeExt(start)) return;

        if (status.sdFileCount < FluidNCStatus::MAX_SD_FILES) {
            char *dst = status.sdFiles[status.sdFileCount];
            if (start[0] == '/') {
                strlcpy(dst, start, 48);
            } else {
                snprintf(dst, 48, "/%s", start);
            }
            ++status.sdFileCount;
        }
    }
};
