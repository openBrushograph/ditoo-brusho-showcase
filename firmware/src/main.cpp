#include <Arduino.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <esp32s3/rom/ets_sys.h>
#include <stdlib.h>
#include <string.h>
#include "ditoo_ble.h"
#include "fluidnc_client.h"
#include "visuals.h"

#define AUTO_LOOP_ON_BOOT false

struct ShowcasePainting {
    const char *path;
    const char *label;
    uint8_t iconId;
};

static constexpr uint8_t PLAYLIST_COUNT = 3;
static const ShowcasePainting PLAYLIST[PLAYLIST_COUNT] = {
    {"/RandenTree_mikro.gcode", "RandenTree", 0},
    {"/ebuka.gcode",            "Ebuka",      1},
    {"/flower.gcode",           "Flower",     2},
};

namespace {

enum ShowcaseState : uint8_t {
    ST_BOOT_SPLASH = 0,
    ST_CONNECTING,
    ST_READY,
    ST_SELECTING,
    ST_STOPPING,
    ST_HOMING,
    ST_STARTING_RUN,
    ST_PAINTING,
    ST_DONE_PAUSE,
    ST_ALARM,
};

const char *showcaseStateName(ShowcaseState st) {
    switch (st) {
        case ST_BOOT_SPLASH:  return "BOOT";
        case ST_CONNECTING:   return "CONNECT";
        case ST_READY:        return "READY";
        case ST_SELECTING:    return "SELECT";
        case ST_STOPPING:     return "STOPPING";
        case ST_HOMING:       return "HOMING";
        case ST_STARTING_RUN: return "START_RUN";
        case ST_PAINTING:     return "PAINTING";
        case ST_DONE_PAUSE:   return "DONE";
        case ST_ALARM:        return "ALARM";
        default:              return "UNKNOWN";
    }
}

static constexpr uint32_t BOOT_SPLASH_MS  = 4000;
static constexpr uint32_t SELECT_HOLD_MS  = 5000;
static constexpr uint32_t STOP_CONFIRM_MS = 5000;

BLEClient *gClient = nullptr;
BLERemoteCharacteristic *gRxChar = nullptr;
BLERemoteCharacteristic *gTxChar = nullptr;
DitooButtonParser gBtnParser;
FluidNCClient gFluidNC;

volatile bool gConnected = false;
volatile const char *gBleState = "BOOT";
volatile uint32_t gConnectStartMs = 0;
uint8_t gSeqLo = 0x04;

uint32_t gLastFrameMs = 0;
uint32_t gLastAnimTickMs = 0;
uint32_t gBurstUntilMs = 0;
uint32_t gUnlockDoneMs = 0;
uint32_t gLastBriSendMs = 0;
uint32_t gLastBtnHandleMs = 0;
uint32_t gPendingBriAtMs = 0;
volatile uint32_t gAnimStep = 0;
volatile uint32_t gFramesSent = 0;

// Showcase state machine
ShowcaseState gShowState = ST_BOOT_SPLASH;
bool gBootSplashDone = false;
uint32_t gBootSplashStartMs = 0;
uint32_t gSelectLastChangeMs = 0;
uint8_t gNextIdx = 0;
uint8_t gActiveIdx = 0;
bool gHomeOnly = false;
bool gClearTrail = true;
uint32_t gStateEnteredMs = 0;
uint32_t gReadySinceMs = 0;
uint32_t gNotRunningSinceMs = 0;
uint32_t gStopConfirmUntilMs = 0;

// Optional unattended cooldown auto-loop (OFF on boot for safety)
bool gLoopEnabled = AUTO_LOOP_ON_BOOT;
uint32_t gLoopCooldownMs = 25000;

// Cached 16x16 dark-grey G-code preview masks fetched over HTTP when IDLE
uint8_t gPreviewMasks[PLAYLIST_COUNT][256];
bool gPreviewLoaded[PLAYLIST_COUNT] = {false, false, false};
bool gPreviewAttempted[PLAYLIST_COUNT] = {false, false, false};
int8_t gPreviewLoadingIdx = -1;

char gSerCmdBuf[96];
size_t gSerCmdLen = 0;

void setBleState(const char *st) {
    gBleState = st;
    if (strcmp(st, "CONNECTING") == 0) {
        gConnectStartMs = millis();
    }
}

void setShowState(ShowcaseState st, uint32_t now) {
    if (gShowState != st) {
        Serial.printf("[SHOW] %s -> %s\n", showcaseStateName(gShowState), showcaseStateName(st));
        Serial.flush();
        gShowState = st;
        gStateEnteredMs = now;
        gLastFrameMs = 0;
        if (st == ST_READY) {
            gReadySinceMs = now;
        }
        if (st == ST_PAINTING) {
            gNotRunningSinceMs = 0;
        }
        if (st != ST_PAINTING && st != ST_STARTING_RUN) {
            gStopConfirmUntilMs = 0;
        }
    }
}

uint8_t matchPlaylistIndex(const char *sdFile, uint8_t fallbackIdx) {
    if (!sdFile || !sdFile[0]) return fallbackIdx;
    for (uint8_t i = 0; i < PLAYLIST_COUNT; ++i) {
        const char *p = PLAYLIST[i].path;
        if (strcasecmp(sdFile, p) == 0 || strcasecmp(sdFile, p + 1) == 0) {
            return i;
        }
    }
    return fallbackIdx;
}

void heartbeatTask(void *pvParameters) {
    (void)pvParameters;
    uint32_t tick = 0;
    for (;;) {
        uint32_t now = millis();
        const char *bst = const_cast<const char *>(gBleState);
        const ShowcasePainting &nextP = PLAYLIST[gNextIdx % PLAYLIST_COUNT];
        float sdShow = (gFluidNC.status.sdPct >= 0.0f) ? gFluidNC.status.sdPct : 0.0f;
        Serial.printf(
            "[HB] t=%lus ble=%s(%d) show=%s next=#%u(%s) frames=%lu acks=%lu | wifi=%d cnc=%s pos=(%.1f,%.1f,%.1f) sd=%.0f%% loop=%d\n",
            static_cast<unsigned long>(now / 1000),
            bst,
            gConnected ? 1 : 0,
            showcaseStateName(gShowState),
            static_cast<unsigned>((gNextIdx % PLAYLIST_COUNT) + 1),
            nextP.label,
            static_cast<unsigned long>(gFramesSent),
            static_cast<unsigned long>(gBtnParser.ackCount()),
            gFluidNC.status.wifiConnected ? 1 : 0,
            gFluidNC.status.state,
            gFluidNC.status.x,
            gFluidNC.status.y,
            gFluidNC.status.z,
            sdShow,
            gLoopEnabled ? 1 : 0
        );
        Serial.flush();

        if (now < 12000 && (tick % 2 == 0)) {
            ets_printf(
                "[ETS] t=%lus ble=%s show=%s\r\n",
                static_cast<unsigned long>(now / 1000),
                bst,
                showcaseStateName(gShowState)
            );
        }

        if (strcmp(bst, "CONNECTING") == 0 && (now - gConnectStartMs) > 12000) {
            Serial.println("[WDT] connect() stuck >12s, restarting ESP32-S3...");
            Serial.flush();
            vTaskDelay(pdMS_TO_TICKS(100));
            ESP.restart();
        }

        ++tick;
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

class DitooClientCallbacks : public BLEClientCallbacks {
    void onConnect(BLEClient *pclient) override {
        (void)pclient;
        Serial.println("[BLE] onConnect");
        Serial.flush();
    }
    void onDisconnect(BLEClient *pclient) override {
        (void)pclient;
        Serial.println("[BLE] onDisconnect");
        Serial.flush();
        gConnected = false;
        gRxChar = nullptr;
        gTxChar = nullptr;
        setBleState("IDLE_WAIT");
    }
};

void notifyCallback(
    BLERemoteCharacteristic *pChar,
    uint8_t *pData,
    size_t length,
    bool isNotify
) {
    (void)pChar;
    (void)isNotify;
    gBtnParser.feed(pData, length);
}

bool sendFeefCommand(const uint8_t *payload, size_t payloadLen, uint16_t seq) {
    if (!gConnected || !gRxChar) return false;

    static uint8_t pktBuf[320];
    size_t pktLen = buildFeefPacket(payload, payloadLen, seq, pktBuf, sizeof(pktBuf));
    if (pktLen == 0) {
        Serial.println("[ERR] Packet build overflow");
        return false;
    }

    const size_t chunkSize = 20;
    for (size_t off = 0; off < pktLen; off += chunkSize) {
        if (!gConnected || !gRxChar) return false;
        size_t n = pktLen - off;
        if (n > chunkSize) n = chunkSize;
        BLERemoteCharacteristic *rx = gRxChar;
        if (!rx) return false;
        rx->writeValue(pktBuf + off, n, false);
        if (off + chunkSize < pktLen) {
            delay(2);
        }
    }
    return true;
}

uint16_t nextSessionSeq() {
    uint16_t seq = static_cast<uint16_t>(0x0100u | gSeqLo);
    if (gSeqLo == 0xFF) {
        gSeqLo = 0x02;
    } else {
        ++gSeqLo;
    }
    return seq;
}

bool scanForDitooPro(BLEAdvertisedDevice &outTarget) {
    setBleState("SCANNING");
    BLEScan *pScan = BLEDevice::getScan();
    pScan->setActiveScan(true);
    pScan->setInterval(100);
    pScan->setWindow(99);
    BLEScanResults results = pScan->start(2, false);

    int total = results.getCount();
    Serial.printf("[SCAN] Found %d BLE devices\n", total);
    Serial.flush();

    bool foundTarget = false;
    for (int i = 0; i < total; ++i) {
        BLEAdvertisedDevice dev = results.getDevice(i);
        String name = dev.haveName() ? String(dev.getName().c_str()) : String("");
        String addr = String(dev.getAddress().toString().c_str());
        String addrLower = addr;
        addrLower.toLowerCase();
        String nameLower = name;
        nameLower.toLowerCase();

        if (nameLower.indexOf("ditoo") >= 0 ||
            addrLower == DITOO_PRO_MAC ||
            addrLower == DITOO_CLASSIC_MAC) {
            Serial.printf(
                "[SCAN] Match %s | name='%s' | rssi=%d | addrType=%d\n",
                addr.c_str(),
                name.c_str(),
                dev.getRSSI(),
                static_cast<int>(dev.getAddressType())
            );
            Serial.flush();

            if (!foundTarget && (addrLower == DITOO_PRO_MAC || nameLower.startsWith("ditoopro"))) {
                outTarget = dev;
                foundTarget = true;
            }
        }
    }
    pScan->clearResults();
    return foundTarget;
}

bool connectAndUnlockDitoo(BLEAdvertisedDevice *pTarget) {
    if (!gClient) {
        gClient = BLEDevice::createClient();
        gClient->setClientCallbacks(new DitooClientCallbacks());
    }

    setBleState("CONNECTING");
    Serial.printf(
        "[BLE] Connecting to %s (addrType=%d)...\n",
        pTarget->getAddress().toString().c_str(),
        static_cast<int>(pTarget->getAddressType())
    );
    Serial.flush();

    if (!gClient->connect(pTarget)) {
        Serial.println("[BLE] connect() failed");
        Serial.flush();
        setBleState("IDLE_WAIT");
        return false;
    }

    bool mtuOk = gClient->setMTU(517);
    Serial.printf("[BLE] Connected! setMTU(517)=%s\n", mtuOk ? "ok" : "err");
    Serial.flush();

    setBleState("SERVICES");
    BLERemoteService *pSvc = gClient->getService(DITOO_SVC_UUID);
    if (!pSvc) {
        Serial.println("[BLE] ISSC service 49535343-fe7d-... not found");
        Serial.flush();
        gClient->disconnect();
        setBleState("IDLE_WAIT");
        return false;
    }

    gRxChar = pSvc->getCharacteristic(DITOO_RX_UUID);
    gTxChar = pSvc->getCharacteristic(DITOO_TX_UUID);
    if (!gRxChar || !gTxChar) {
        Serial.println("[BLE] Missing RX or TX characteristic");
        Serial.flush();
        gClient->disconnect();
        setBleState("IDLE_WAIT");
        return false;
    }

    gBtnParser.reset();
    setBleState("NOTIFY_SUB");
    if (gTxChar->canNotify()) {
        gTxChar->registerForNotify(notifyCallback);
        BLERemoteDescriptor *pCccd = gTxChar->getDescriptor(BLEUUID(static_cast<uint16_t>(0x2902)));
        if (pCccd) {
            uint8_t notifyOn[2] = {0x01, 0x00};
            pCccd->writeValue(notifyOn, 2, true);
        }
        Serial.println("[BLE] Subscribed to TX notifications");
        Serial.flush();
    }

    gConnected = true;
    setBleState("UNLOCKING");
    delay(600);

    const uint8_t dtPayload[9] = {0x18, 26, 20, 12, 8, 16, 5, 0, 0};
    Serial.println("[INIT] 0x18 SetDateTime (seq=0x0001)");
    sendFeefCommand(dtPayload, sizeof(dtPayload), 0x0001);
    delay(450);

    const uint8_t brPayload[2] = {0x74, 100};
    Serial.println("[INIT] 0x74 brightness=100 (seq=0x0102)");
    gLastBriSendMs = millis();
    sendFeefCommand(brPayload, sizeof(brPayload), 0x0102);
    delay(300);

    const uint8_t volQueryPayload[1] = {0x09};
    sendFeefCommand(volQueryPayload, sizeof(volQueryPayload), 0x0103);
    delay(250);

    gSeqLo = 0x04;
    gLastFrameMs = 0;
    gLastAnimTickMs = 0;
    gUnlockDoneMs = millis();
    gBurstUntilMs = gUnlockDoneMs + 1200;
    gPendingBriAtMs = 0;
    gAnimStep = 0;
    gFramesSent = 0;
    if (!gBootSplashDone && gBootSplashStartMs == 0) {
        gBootSplashStartMs = gUnlockDoneMs;
        setShowState(ST_BOOT_SPLASH, gBootSplashStartMs);
    }
    setBleState("STREAMING");
    return true;
}

void triggerSunAction(uint32_t now) {
    if (gShowState == ST_READY || gShowState == ST_DONE_PAUSE) {
        if (!gFluidNC.isConnected()) {
            Serial.println("[SHOW] SUN ignored (Mikro offline)");
            Serial.flush();
            return;
        }
        if (gFluidNC.isPreviewLoading() || gPreviewLoadingIdx >= 0) {
            gFluidNC.abortPreviewFetch();
            gPreviewLoadingIdx = -1;
        }
        gActiveIdx = gNextIdx % PLAYLIST_COUNT;
        gHomeOnly = false;
        gSelectLastChangeMs = now;
        Serial.printf(
            "[SHOW] SUN -> Selecting #%u (%s) -- 5s countdown (tap SUN to switch)\n",
            static_cast<unsigned>(gActiveIdx + 1),
            PLAYLIST[gActiveIdx].label
        );
        Serial.flush();
        setShowState(ST_SELECTING, now);
    } else if (gShowState == ST_SELECTING) {
        gActiveIdx = (gActiveIdx + 1) % PLAYLIST_COUNT;
        gNextIdx = gActiveIdx;
        gSelectLastChangeMs = now;
        gLastFrameMs = 0;
        Serial.printf(
            "[SHOW] SUN -> Switched to #%u (%s) -- 5s countdown reset\n",
            static_cast<unsigned>(gActiveIdx + 1),
            PLAYLIST[gActiveIdx].label
        );
        Serial.flush();
    } else if (gShowState == ST_ALARM) {
        Serial.println("[SHOW] SUN in ALARM -> sending $X unlock");
        Serial.flush();
        gFluidNC.sendLine("$X");
    } else if (gShowState == ST_PAINTING || gShowState == ST_STARTING_RUN) {
        if (gStopConfirmUntilMs != 0 && now < gStopConfirmUntilMs) {
            gStopConfirmUntilMs = 0;
            Serial.println("[SHOW] SUN x2 -> Stopping SD run, homing, and returning to menu");
            Serial.flush();
            gFluidNC.stopSdJobSoft();
            gHomeOnly = true;
            setShowState(ST_STOPPING, now);
        } else {
            gStopConfirmUntilMs = now + STOP_CONFIRM_MS;
            gLastFrameMs = 0;
            Serial.println("[SHOW] SUN during painting -> press SUN again within 5s to STOP & HOME");
            Serial.flush();
        }
    } else {
        Serial.printf("[SHOW] SUN ignored in state %s\n", showcaseStateName(gShowState));
        Serial.flush();
    }
}

void processButtons(uint32_t now) {
    DitooButtonEvent ev;
    while ((ev = gBtnParser.popEvent()) != BTN_NONE) {
        if ((now - gLastBtnHandleMs) < 220) {
            continue;
        }
        if (ev == BTN_SUN &&
            ((now - gUnlockDoneMs) < 2500 ||
             (gLastBriSendMs != 0 && (now - gLastBriSendMs) < 1000))) {
            Serial.println("[BTN] Ignoring 0x74/startup 0x46 echo");
            continue;
        }
        gLastBtnHandleMs = now;
        Serial.printf("[BTN] %s\n", buttonEventName(ev));
        Serial.flush();

        if (ev == BTN_SUN) {
            gPendingBriAtMs = now + 1800;
            gBurstUntilMs = now + 1200;
            gLastFrameMs = 0;
            triggerSunAction(now);
        } else if (ev == BTN_VOL_UP) {
            if (gShowState == ST_READY) {
                gNextIdx = (gNextIdx + 1) % PLAYLIST_COUNT;
                gReadySinceMs = now;
                gLastFrameMs = 0;
            } else if (gShowState == ST_SELECTING) {
                gActiveIdx = (gActiveIdx + 1) % PLAYLIST_COUNT;
                gNextIdx = gActiveIdx;
                gSelectLastChangeMs = now;
                gLastFrameMs = 0;
            }
        } else if (ev == BTN_VOL_DOWN) {
            if (gShowState == ST_READY) {
                gNextIdx = (gNextIdx + PLAYLIST_COUNT - 1) % PLAYLIST_COUNT;
                gReadySinceMs = now;
                gLastFrameMs = 0;
            } else if (gShowState == ST_SELECTING) {
                gActiveIdx = (gActiveIdx + PLAYLIST_COUNT - 1) % PLAYLIST_COUNT;
                gNextIdx = gActiveIdx;
                gSelectLastChangeMs = now;
                gLastFrameMs = 0;
            }
        }
    }

    if (gPendingBriAtMs != 0 && now >= gPendingBriAtMs) {
        if (gStopConfirmUntilMs != 0 && now < gStopConfirmUntilMs) {
            gPendingBriAtMs = gStopConfirmUntilMs + 150;
        } else {
            gPendingBriAtMs = 0;
            gLastBriSendMs = now;
            const uint8_t brPayload[2] = {0x74, 100};
            sendFeefCommand(brPayload, sizeof(brPayload), nextSessionSeq());
            gBurstUntilMs = now + 1200;
            gLastFrameMs = 0;
        }
    }
}

void updateShowcase(uint32_t now) {
    if (!gBootSplashDone) {
        if (gBootSplashStartMs != 0 && (now - gBootSplashStartMs) >= BOOT_SPLASH_MS) {
            gBootSplashDone = true;
            if (!gFluidNC.isConnected()) {
                setShowState(ST_CONNECTING, now);
            } else if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
            } else if (gFluidNC.isRunning()) {
                gActiveIdx = matchPlaylistIndex(gFluidNC.status.sdFile, gNextIdx);
                gClearTrail = true;
                setShowState(ST_PAINTING, now);
            } else {
                setShowState(ST_READY, now);
            }
        }
        return;
    }

    if (!gFluidNC.isConnected()) {
        setShowState(ST_CONNECTING, now);
        return;
    }

    if (gShowState == ST_CONNECTING) {
        if (gFluidNC.isAlarm()) {
            setShowState(ST_ALARM, now);
        } else if (gFluidNC.isRunning()) {
            gActiveIdx = matchPlaylistIndex(gFluidNC.status.sdFile, gNextIdx);
            gClearTrail = true;
            setShowState(ST_PAINTING, now);
        } else {
            setShowState(ST_READY, now);
        }
    }

    switch (gShowState) {
        case ST_BOOT_SPLASH:
        case ST_CONNECTING:
            break;

        case ST_ALARM:
            if (!gFluidNC.isAlarm()) {
                setShowState(ST_READY, now);
            }
            break;

        case ST_READY:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
                break;
            }
            if (gFluidNC.isRunning()) {
                gActiveIdx = matchPlaylistIndex(gFluidNC.status.sdFile, gNextIdx);
                gClearTrail = true;
                setShowState(ST_PAINTING, now);
                break;
            }
            if (gLoopEnabled && gFluidNC.isIdle()) {
                if ((now - gReadySinceMs) >= gLoopCooldownMs) {
                    triggerSunAction(now);
                }
            }
            break;

        case ST_SELECTING:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
                break;
            }
            if (gFluidNC.isRunning()) {
                gActiveIdx = matchPlaylistIndex(gFluidNC.status.sdFile, gNextIdx);
                gClearTrail = true;
                setShowState(ST_PAINTING, now);
                break;
            }
            if ((now - gSelectLastChangeMs) >= SELECT_HOLD_MS) {
                gHomeOnly = false;
                Serial.printf(
                    "[SHOW] 5s hold complete -> Homing & Running #%u (%s)\n",
                    static_cast<unsigned>(gActiveIdx + 1),
                    PLAYLIST[gActiveIdx].label
                );
                Serial.flush();
                if (gFluidNC.startMikroHoming()) {
                    setShowState(ST_HOMING, now);
                } else {
                    Serial.println("[SHOW] Failed to start Mikro homing");
                    Serial.flush();
                    setShowState(ST_READY, now);
                }
            }
            break;

        case ST_STOPPING: {
            uint32_t elapsed = now - gStateEnteredMs;
            if ((elapsed >= 800u && !gFluidNC.isRunning()) || elapsed >= 2500u) {
                gHomeOnly = true;
                if (gFluidNC.startMikroHoming()) {
                    setShowState(ST_HOMING, now);
                } else {
                    gHomeOnly = false;
                    setShowState(ST_READY, now);
                }
            }
            break;
        }

        case ST_HOMING: {
            HomingResult hr = gFluidNC.homingResult();
            if (hr == HOME_DONE) {
                gFluidNC.clearHomingResult();
                if (gHomeOnly) {
                    gHomeOnly = false;
                    setShowState(ST_READY, now);
                } else {
                    const char *path = PLAYLIST[gActiveIdx % PLAYLIST_COUNT].path;
                    Serial.printf("[SHOW] Homing done -> launching %s\n", path);
                    Serial.flush();
                    if (gFluidNC.runSdFile(path)) {
                        setShowState(ST_STARTING_RUN, now);
                    } else {
                        Serial.println("[SHOW] Failed to send $SD/Run");
                        Serial.flush();
                        setShowState(ST_READY, now);
                    }
                }
            } else if (hr == HOME_FAILED) {
                gFluidNC.clearHomingResult();
                gHomeOnly = false;
                Serial.println("[SHOW] Homing failed");
                Serial.flush();
                setShowState(gFluidNC.isAlarm() ? ST_ALARM : ST_READY, now);
            }
            break;
        }

        case ST_STARTING_RUN:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
            } else if (gFluidNC.isRunning()) {
                gClearTrail = true;
                setShowState(ST_PAINTING, now);
            } else if ((now - gStateEnteredMs) >= 6000) {
                Serial.println("[SHOW] Timed out waiting for FluidNC RUN state");
                Serial.flush();
                setShowState(ST_READY, now);
            }
            break;

        case ST_PAINTING:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
                break;
            }
            if (!gFluidNC.isRunning()) {
                if (gNotRunningSinceMs == 0) {
                    gNotRunningSinceMs = now;
                } else if ((now - gNotRunningSinceMs) >= 1200) {
                    Serial.printf(
                        "[SHOW] Painting #%u (%s) complete!\n",
                        static_cast<unsigned>(gActiveIdx + 1),
                        PLAYLIST[gActiveIdx].label
                    );
                    Serial.flush();
                    setShowState(ST_DONE_PAUSE, now);
                }
            } else {
                gNotRunningSinceMs = 0;
            }
            break;

        case ST_DONE_PAUSE:
            if (gFluidNC.isRunning()) {
                gActiveIdx = matchPlaylistIndex(gFluidNC.status.sdFile, gNextIdx);
                gClearTrail = true;
                setShowState(ST_PAINTING, now);
                break;
            }
            if ((now - gStateEnteredMs) >= 3500) {
                gNextIdx = (gActiveIdx + 1) % PLAYLIST_COUNT;
                Serial.printf(
                    "[SHOW] Next queued: #%u (%s)\n",
                    static_cast<unsigned>(gNextIdx + 1),
                    PLAYLIST[gNextIdx].label
                );
                Serial.flush();
                setShowState(ST_READY, now);
            }
            break;
    }
}

void handleSerialLine(const char *cmd) {
    uint32_t now = millis();
    if (strcmp(cmd, "sun") == 0 || strcmp(cmd, "next") == 0) {
        triggerSunAction(now);
    } else if (strncmp(cmd, "select ", 7) == 0) {
        int sel = atoi(cmd + 7);
        if (sel >= 1 && sel <= PLAYLIST_COUNT) {
            gNextIdx = static_cast<uint8_t>(sel - 1);
            gReadySinceMs = now;
            gLastFrameMs = 0;
            Serial.printf(
                "[CLI] Queued #%u (%s)\n",
                static_cast<unsigned>(gNextIdx + 1),
                PLAYLIST[gNextIdx].label
            );
        } else {
            Serial.println("[CLI] Usage: select <1|2|3>");
        }
    } else if (strcmp(cmd, "home") == 0) {
        if (gFluidNC.isConnected() && !gFluidNC.isRunning() && !gFluidNC.isHoming()) {
            gHomeOnly = true;
            if (gFluidNC.startMikroHoming()) {
                setShowState(ST_HOMING, now);
            }
        } else {
            Serial.println("[CLI] Cannot home right now");
        }
    } else if (strcmp(cmd, "stop") == 0) {
        Serial.println("[CLI] Emergency stop & reset (! + 0x18 + $X)");
        gFluidNC.abortAndReset();
        gHomeOnly = false;
        setShowState(ST_READY, now);
    } else if (strcmp(cmd, "list") == 0) {
        gFluidNC.requestSdList();
    } else if (strcmp(cmd, "status") == 0) {
        Serial.printf(
            "[STATUS] wifi=%d link=%d show=%s cnc=%s pos=(%.2f,%.2f,%.2f) sdPct=%.1f next=#%u(%s) loop=%d files=%u\n",
            gFluidNC.status.wifiConnected ? 1 : 0,
            gFluidNC.status.linkConnected ? 1 : 0,
            showcaseStateName(gShowState),
            gFluidNC.status.state,
            gFluidNC.status.x,
            gFluidNC.status.y,
            gFluidNC.status.z,
            gFluidNC.status.sdPct,
            static_cast<unsigned>(gNextIdx + 1),
            PLAYLIST[gNextIdx].label,
            gLoopEnabled ? 1 : 0,
            static_cast<unsigned>(gFluidNC.status.sdFileCount)
        );
        for (uint8_t i = 0; i < gFluidNC.status.sdFileCount; ++i) {
            Serial.printf("  [%u] %s\n", static_cast<unsigned>(i), gFluidNC.status.sdFiles[i]);
        }
    } else if (strncmp(cmd, "run ", 4) == 0) {
        const char *arg = cmd + 4;
        if (arg[0] >= '0' && arg[0] <= '9') {
            uint8_t idx = static_cast<uint8_t>(atoi(arg));
            if (idx < gFluidNC.status.sdFileCount) {
                gFluidNC.runSdFile(gFluidNC.status.sdFiles[idx]);
            } else {
                Serial.println("[CLI] Invalid SD file index");
            }
        } else {
            gFluidNC.runSdFile(arg);
        }
    } else if (strcmp(cmd, "loop on") == 0) {
        gLoopEnabled = true;
        gReadySinceMs = now;
        Serial.println("[LOOP] Unattended showcase loop ENABLED");
    } else if (strcmp(cmd, "loop off") == 0) {
        gLoopEnabled = false;
        Serial.println("[LOOP] Unattended showcase loop DISABLED");
    } else if (strcmp(cmd, "hold") == 0) {
        gFluidNC.sendRealtime('!');
    } else if (strcmp(cmd, "resume") == 0) {
        gFluidNC.sendRealtime('~');
    } else if (strcmp(cmd, "unlock") == 0) {
        gFluidNC.sendLine("$X");
    } else if (strcmp(cmd, "preview reload") == 0) {
        gFluidNC.abortPreviewFetch();
        gPreviewLoadingIdx = -1;
        for (uint8_t i = 0; i < PLAYLIST_COUNT; ++i) {
            gPreviewLoaded[i] = false;
            gPreviewAttempted[i] = false;
        }
        Serial.println("[CLI] Preview cache cleared; reloading while IDLE...");
    } else if (strcmp(cmd, "preview") == 0) {
        for (uint8_t i = 0; i < PLAYLIST_COUNT; ++i) {
            Serial.printf(
                "[PREVIEW #%u %s] loaded=%d attempted=%d\n",
                static_cast<unsigned>(i + 1),
                PLAYLIST[i].label,
                gPreviewLoaded[i] ? 1 : 0,
                gPreviewAttempted[i] ? 1 : 0
            );
            if (gPreviewLoaded[i]) {
                for (int y = 0; y < 16; ++y) {
                    char row[17];
                    for (int x = 0; x < 16; ++x) {
                        row[x] = gPreviewMasks[i][y * 16 + x] ? '#' : '.';
                    }
                    row[16] = '\0';
                    Serial.printf("  %s\n", row);
                }
            }
        }
    } else {
        Serial.println("[CLI] Commands: sun | next | select <1|2|3> | home | stop | preview | list | status | run <idx|path> | loop on|off | hold | resume | unlock");
    }
    Serial.flush();
}

void readSerialCommands() {
    while (Serial.available()) {
        int c = Serial.read();
        if (c < 0) break;
        if (c == '\r') continue;
        if (c == '\n') {
            gSerCmdBuf[gSerCmdLen] = '\0';
            if (gSerCmdLen > 0) handleSerialLine(gSerCmdBuf);
            gSerCmdLen = 0;
        } else if (gSerCmdLen < sizeof(gSerCmdBuf) - 1) {
            gSerCmdBuf[gSerCmdLen++] = static_cast<char>(c);
        }
    }
}

void renderAndSendFrame(uint32_t now) {
    ShowcaseScreen scr = SCR_CONNECT;
    uint8_t iconIdx = gNextIdx % PLAYLIST_COUNT;
    float cooldownFrac = 0.0f;
    uint8_t selectSecs = 5;
    float selectFrac = 1.0f;

    switch (gShowState) {
        case ST_BOOT_SPLASH:
            scr = SCR_BOOT;
            break;
        case ST_CONNECTING:
            scr = SCR_CONNECT;
            break;
        case ST_READY:
            scr = SCR_READY;
            iconIdx = gNextIdx % PLAYLIST_COUNT;
            if (gLoopEnabled && gLoopCooldownMs > 0) {
                uint32_t elapsed = now - gReadySinceMs;
                cooldownFrac = constrain(static_cast<float>(elapsed) / gLoopCooldownMs, 0.0f, 1.0f);
            }
            break;
        case ST_SELECTING: {
            scr = SCR_SELECTING;
            iconIdx = gActiveIdx % PLAYLIST_COUNT;
            uint32_t elapsed = now - gSelectLastChangeMs;
            uint32_t remMs = (elapsed < SELECT_HOLD_MS) ? (SELECT_HOLD_MS - elapsed) : 0;
            selectSecs = static_cast<uint8_t>(constrain((remMs + 999u) / 1000u, 1u, 5u));
            selectFrac = static_cast<float>(remMs) / static_cast<float>(SELECT_HOLD_MS);
            break;
        }
        case ST_STOPPING:
            scr = SCR_STOPPING;
            break;
        case ST_HOMING:
            scr = SCR_HOMING;
            iconIdx = gActiveIdx % PLAYLIST_COUNT;
            break;
        case ST_STARTING_RUN:
        case ST_PAINTING:
            scr = SCR_PAINTING;
            iconIdx = gActiveIdx % PLAYLIST_COUNT;
            break;
        case ST_DONE_PAUSE:
            scr = SCR_DONE;
            iconIdx = gActiveIdx % PLAYLIST_COUNT;
            break;
        case ST_ALARM:
            scr = SCR_ALARM;
            break;
    }

    if (gLastAnimTickMs == 0 || (now - gLastAnimTickMs) >= 180) {
        gLastAnimTickMs = now;
        gAnimStep = gAnimStep + 1;
    }

    uint8_t rgb[256][3];
    bool showStopConfirm = ((gShowState == ST_PAINTING || gShowState == ST_STARTING_RUN) &&
                            gStopConfirmUntilMs != 0 && now < gStopConfirmUntilMs);
    uint8_t stopSecs = 1;
    float stopFrac = 0.0f;
    if (showStopConfirm) {
        uint32_t remMs = gStopConfirmUntilMs - now;
        stopSecs = static_cast<uint8_t>(constrain((remMs + 999u) / 1000u, 1u, 5u));
        stopFrac = static_cast<float>(remMs) / static_cast<float>(STOP_CONFIRM_MS);
    }
    bool previewsLoading = (gFluidNC.isPreviewLoading() || gPreviewLoadingIdx >= 0);
    const uint8_t *prevMask = gPreviewLoaded[iconIdx] ? gPreviewMasks[iconIdx] : nullptr;
    visuals::renderShowcaseScreen(
        rgb,
        scr,
        gAnimStep,
        PLAYLIST[iconIdx].iconId,
        gLoopEnabled,
        cooldownFrac,
        gFluidNC.status.wifiConnected,
        gFluidNC.isConnected(),
        previewsLoading,
        selectSecs,
        selectFrac,
        gFluidNC.homingStep(),
        gFluidNC.homingTotal(),
        gFluidNC.status.x,
        gFluidNC.status.y,
        gFluidNC.status.z,
        gFluidNC.isRunning(),
        gFluidNC.status.sdPct,
        gClearTrail,
        showStopConfirm,
        stopSecs,
        stopFrac,
        prevMask
    );
    gClearTrail = false;

    static uint8_t framePayload[280];
    size_t payloadLen = encode16x16Payload(rgb, framePayload, sizeof(framePayload));
    if (payloadLen == 0) return;

    uint16_t seq = nextSessionSeq();
    sendFeefCommand(framePayload, payloadLen, seq);
    gFramesSent = gFramesSent + 1;
}

}  // namespace

void updatePreviewCache() {
    if (gPreviewLoadingIdx >= 0) {
        PreviewState ps = gFluidNC.previewState();
        if (ps == PREV_DONE) {
            gPreviewLoaded[gPreviewLoadingIdx] = (gFluidNC.previewPixelCount() > 0);
            gPreviewAttempted[gPreviewLoadingIdx] = true;
            gPreviewLoadingIdx = -1;
            gFluidNC.clearPreviewState();
        } else if (ps == PREV_FAILED) {
            gPreviewAttempted[gPreviewLoadingIdx] = true;
            gPreviewLoadingIdx = -1;
            gFluidNC.clearPreviewState();
        } else if (ps == PREV_IDLE) {
            gPreviewLoadingIdx = -1;
        }
        return;
    }

    if (gShowState == ST_READY && gFluidNC.isConnected() && gFluidNC.isIdle() && !gFluidNC.isHoming()) {
        for (uint8_t off = 0; off < PLAYLIST_COUNT; ++off) {
            uint8_t i = (gNextIdx + off) % PLAYLIST_COUNT;
            if (!gPreviewAttempted[i]) {
                if (gFluidNC.startPreviewFetch(PLAYLIST[i].path, gPreviewMasks[i])) {
                    gPreviewLoadingIdx = static_cast<int8_t>(i);
                } else {
                    gPreviewAttempted[i] = true;
                }
                break;
            }
        }
    }
}

void setup() {
    setBleState("BOOT");
    Serial.begin(115200);
    randomSeed(esp_random());
    xTaskCreate(heartbeatTask, "hb", 3072, nullptr, 1, nullptr);

    for (int i = 0; i < 4; ++i) {
        Serial.printf("[BOOT] Brushograph x DitooPro Showcase (%d/4)\n", i + 1);
        Serial.flush();
        delay(400);
    }

    gFluidNC.begin();
    setBleState("BLE_INIT");
    BLEDevice::init("BrushoShow");
}

void loop() {
    uint32_t now = millis();
    readSerialCommands();
    gFluidNC.tick(now);
    updatePreviewCache();
    updateShowcase(now);

    if (!gConnected || (gClient && !gClient->isConnected())) {
        gConnected = false;
        BLEAdvertisedDevice target;
        if (scanForDitooPro(target)) {
            connectAndUnlockDitoo(&target);
        } else {
            setBleState("IDLE_WAIT");
            delay(1500);
        }
        return;
    }

    processButtons(now);

    uint32_t frameInterval = (now < gBurstUntilMs) ? 55u : 100u;
    if (gLastFrameMs == 0 || (now - gLastFrameMs) >= frameInterval) {
        gLastFrameMs = now;
        renderAndSendFrame(now);
    }
    delay(5);
}
