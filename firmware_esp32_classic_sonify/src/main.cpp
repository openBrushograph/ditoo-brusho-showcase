#include <Arduino.h>
#include <BluetoothSerial.h>
#include "esp_a2dp_api.h"
#include "esp_avrc_api.h"
#include <esp_task_wdt.h>
#include <stdlib.h>
#include <string.h>
#include "ditoo_spp.h"
#include "fluidnc_client.h"
#include "visuals.h"
#include "audio_synth.h"

#define AUTO_LOOP_ON_BOOT false

struct ShowcasePainting {
    const char *path;
    const char *label;
    uint8_t iconId;
};

static constexpr uint8_t PLAYLIST_COUNT = 8;
static const ShowcasePainting PLAYLIST[PLAYLIST_COUNT] = {
    {"/RandenTree_mikro.gcode",       "RandenTree",  0},
    {"/ebuka.gcode",                  "Ebuka",       1},
    {"/flower.gcode",                 "Flower",      2},
    {"/nam.gcode",                    "Nam",         3},
    {"/dusjagr_quad_processed.gcode", "DusjagrQuad", 4},
    {"/tesla_sig_bl.gcode",           "TeslaSig",    5},
    {"/generative_ribbon.gcode",      "GenRibbon",   6},
    {"/logo_mikro_sd.gcode",          "LogoMikro",   7},
};

namespace {

enum ShowcaseState : uint8_t {
    ST_BOOT_SPLASH = 0,
    ST_CONNECTING,
    ST_MENU,
    ST_LAUNCH_FLASH,
    ST_STOPPING,
    ST_HOMING,
    ST_STARTING_RUN,
    ST_PAINTING,
    ST_PAUSED,
    ST_DONE_PAUSE,
    ST_ALARM,
};

const char *showcaseStateName(ShowcaseState st) {
    switch (st) {
        case ST_BOOT_SPLASH:  return "BOOT";
        case ST_CONNECTING:   return "CONNECT";
        case ST_MENU:         return "MENU";
        case ST_LAUNCH_FLASH: return "LAUNCH";
        case ST_STOPPING:     return "STOPPING";
        case ST_HOMING:       return "HOMING";
        case ST_STARTING_RUN: return "START_RUN";
        case ST_PAINTING:     return "PAINTING";
        case ST_PAUSED:       return "PAUSED";
        case ST_DONE_PAUSE:   return "DONE";
        case ST_ALARM:        return "ALARM";
        default:              return "UNKNOWN";
    }
}

static constexpr uint32_t BOOT_SPLASH_MS  = 4000;
static constexpr uint32_t LAUNCH_FLASH_MS = 1200;
static constexpr uint32_t STOP_CONFIRM_MS = 5000;
static constexpr uint8_t  SLOT_HOME       = PLAYLIST_COUNT;      // 7
static constexpr uint8_t  SLOT_LOOP       = PLAYLIST_COUNT + 1;  // 8
static constexpr uint8_t  SLOT_SONIFY     = PLAYLIST_COUNT + 2;  // 9
static constexpr uint8_t  MENU_COUNT      = PLAYLIST_COUNT + 3;  // 10

BluetoothSerial SerialBT;
DitooSppButtonParser gBtnParser;
FluidNCClient gFluidNC;
AudioSynth gSynth;

volatile bool gBtConnected = false;
volatile bool gA2dConnected = false;
volatile bool gA2dAudioStarted = false;
volatile uint32_t gA2dCbCount = 0;
volatile uint32_t gPendingBootChimeAtMs = 0;
volatile uint32_t gPendingBootVoiceAtMs = 0;
bool gBootAudioQueued = false;
uint32_t gLastA2dKickMs = 0;
uint32_t gLastA2dCbSeen = 0;
uint32_t gLastA2dCbMoveMs = 0;
uint8_t gA2dStallStage = 0;
uint32_t gPendingA2dReconnectAtMs = 0;
uint32_t gLastA2dReconnectAttemptMs = 0;
volatile bool gAvrcConnected = false;
volatile uint32_t gAvrcEvents = 0;
int gLastAvrcVol = -1;
bool gDryRun = false;
bool gWifiStarted = false;
volatile const char *gBtState = "BOOT";
uint32_t gLastBtRetryMs = 0;
uint32_t gAckWatchLastAckCount = 0;
uint32_t gAckWatchFramesAtLastAck = 0;
bool gEverConnectedToMikro = false;
bool gWasPaintingBeforeDrop = false;
uint8_t gLastPaintingIdx = 0;
uint32_t gPaintingDropMs = 0;
bool gWdtInitialized = false;

inline bool timeBefore(uint32_t now, uint32_t deadline) {
    return static_cast<int32_t>(deadline - now) > 0;
}

inline bool timeReached(uint32_t now, uint32_t target) {
    return static_cast<int32_t>(now - target) >= 0;
}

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
uint8_t gMenuIdx = 0;
bool gMenuBlueprint = false;
uint8_t gBrightness = 100;
uint8_t gOverlayPct = 100;
uint32_t gBriOverlayUntilMs = 0;
uint32_t gInfoPeekUntilMs = 0;
uint32_t gPauseIdleSinceMs = 0;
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

// Live Brushograph Sonification telemetry & virtual demo state
visuals::MikroPot gSonifyPot = visuals::POT_C1;
visuals::MikroPot gLastDippedPot = visuals::POT_NONE;
uint8_t gLastHomingPulseStep = 0;
float gPrevWx = 0.0f;
float gPrevWy = 0.0f;
uint32_t gPrevPosMs = 0;
float gSmoothSpeed = 0.0f;
uint32_t gLastSonifyTickMs = 0;
bool gSonifyDemoActive = false;
uint32_t gSonifyDemoStartMs = 0;
uint8_t gSonifyDemoPhase = 255;
uint32_t gLastDipVoiceMs = 0;
static constexpr uint32_t VOICE_DIP_COOLDOWN_MS = 28000u;

// Cached 16x16 dark-grey G-code preview masks fetched over HTTP when IDLE
uint8_t gPreviewMasks[PLAYLIST_COUNT][256];
bool gPreviewLoaded[PLAYLIST_COUNT] = {};
bool gPreviewAttempted[PLAYLIST_COUNT] = {};
int8_t gPreviewLoadingIdx = -1;

char gSerCmdBuf[96];
size_t gSerCmdLen = 0;

void setBtState(const char *st) {
    gBtState = st;
}

void playSfx(SfxId id) {
    if (id == SFX_NONE) return;
    gSynth.play(id);
    Serial.printf("[SFX] %s\n", sfxName(id));
    Serial.flush();
}

void logVoicePlayed(int8_t idx) {
    if (idx < 0 || idx >= VOICE_CLIP_COUNT) return;
    const VoiceClipMeta &m = VOICE_CLIPS[idx];
    float dur = static_cast<float>(m.sampleCount) / static_cast<float>(VOICE_SAMPLE_RATE);
    Serial.printf("[VOICE] #%d [%s] (%.2fs) %s\n",
                  static_cast<int>(idx),
                  m.lang,
                  dur,
                  m.label);
    Serial.flush();
}

void sayGroup(VoiceGroup grp) {
    if (!gSynth.isVoiceEnabled()) return;
    logVoicePlayed(gSynth.playRandomVoiceFromGroup(grp));
}

void sayClip(uint8_t idx) {
    if (idx >= VOICE_CLIP_COUNT) return;
    gSynth.playVoiceClip(idx);
    logVoicePlayed(static_cast<int8_t>(idx));
}

void sayRandom() {
    if (!gSynth.isVoiceEnabled()) return;
    logVoicePlayed(gSynth.playRandomVoiceAny());
}

void setShowState(ShowcaseState st, uint32_t now) {
    if (gShowState != st) {
        Serial.printf("[SHOW] %s -> %s\n", showcaseStateName(gShowState), showcaseStateName(st));
        Serial.flush();
        gShowState = st;
        gStateEnteredMs = now;
        gLastFrameMs = 0;
        if (st == ST_MENU) {
            gReadySinceMs = now;
        }
        if (st == ST_PAINTING) {
            gNotRunningSinceMs = 0;
        }
        if (st == ST_PAUSED) {
            gPauseIdleSinceMs = 0;
        }
        if (st == ST_DONE_PAUSE) {
            playSfx(SFX_DONE);
            sayGroup(VGRP_DONE);
        } else if (st == ST_ALARM) {
            playSfx(SFX_ALARM);
        }
        if (st != ST_PAINTING && st != ST_STARTING_RUN && st != ST_PAUSED) {
            gStopConfirmUntilMs = 0;
            gInfoPeekUntilMs = 0;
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
    for (;;) {
        uint32_t now = millis();
        const char *btst = const_cast<const char *>(gBtState);
        const ShowcasePainting &nextP = PLAYLIST[gNextIdx % PLAYLIST_COUNT];
        float sdShow = (gFluidNC.status.sdPct >= 0.0f) ? gFluidNC.status.sdPct : 0.0f;
        Serial.printf(
            "[HB] t=%lus bt=%s(%d) a2d=%d/%d cb=%lu avrc=%d sonify=%s voice=%d show=%s next=#%u(%s) frames=%lu acks=%lu | wifi=%d cnc=%s pos=(%.1f,%.1f,%.1f) sd=%.0f%% loop=%d wBounce=%lu heap=%lu\n",
            static_cast<unsigned long>(now / 1000),
            btst,
            gBtConnected ? 1 : 0,
            gA2dConnected ? 1 : 0,
            gA2dAudioStarted ? 1 : 0,
            static_cast<unsigned long>(gA2dCbCount),
            gAvrcConnected ? 1 : 0,
            sonifyShortName(gSynth.sonifyMode()),
            gSynth.isVoiceEnabled() ? 1 : 0,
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
            gLoopEnabled ? 1 : 0,
            static_cast<unsigned long>(gFluidNC.wifiBounceCount()),
            static_cast<unsigned long>(ESP.getFreeHeap())
        );
        Serial.flush();
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}

bool sendClassicCommand(const uint8_t *payload, size_t payloadLen) {
    if (!gBtConnected || !SerialBT.connected()) return false;

    static uint8_t pktBuf[320];
    size_t pktLen = buildClassicPacket(payload, payloadLen, pktBuf, sizeof(pktBuf));
    if (pktLen == 0) {
        Serial.println("[ERR] Classic packet build overflow");
        return false;
    }

    size_t written = SerialBT.write(pktBuf, pktLen);
    return written == pktLen;
}

void pumpBtIncoming() {
    while (SerialBT.available()) {
        int c = SerialBT.read();
        if (c < 0) break;
        uint8_t b = static_cast<uint8_t>(c);
        gBtnParser.feed(&b, 1);
    }
}

const char *avrcKeyName(uint8_t code) {
    switch (code) {
        case ESP_AVRC_PT_CMD_PLAY:         return "PLAY";
        case ESP_AVRC_PT_CMD_STOP:         return "STOP";
        case ESP_AVRC_PT_CMD_PAUSE:        return "PAUSE";
        case ESP_AVRC_PT_CMD_FORWARD:      return "FORWARD";
        case ESP_AVRC_PT_CMD_BACKWARD:     return "BACKWARD";
        case ESP_AVRC_PT_CMD_REWIND:       return "REWIND";
        case ESP_AVRC_PT_CMD_FAST_FORWARD: return "FF";
        case ESP_AVRC_PT_CMD_VOL_UP:       return "VOL_UP";
        case ESP_AVRC_PT_CMD_VOL_DOWN:     return "VOL_DOWN";
        case ESP_AVRC_PT_CMD_MUTE:         return "MUTE";
        default:                           return "OTHER";
    }
}

int32_t a2dAudioDataCb(uint8_t *buf, int32_t len) {
    if (len <= 0 || !buf) {
        return 0;
    }
    gA2dCbCount = gA2dCbCount + 1;
    return gSynth.render(buf, len);
}

void a2dSourceCallback(esp_a2d_cb_event_t event, esp_a2d_cb_param_t *param) {
    switch (event) {
        case ESP_A2D_CONNECTION_STATE_EVT: {
            gA2dConnected = (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_CONNECTED);
            Serial.printf("[A2DP] state=%d connected=%d\n",
                          static_cast<int>(param->conn_stat.state),
                          gA2dConnected ? 1 : 0);
            if (gA2dConnected) {
                gLastA2dKickMs = millis();
                esp_err_t rc = esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
                Serial.printf("[A2DP] check_src_rdy() -> %d\n", static_cast<int>(rc));
            } else if (param->conn_stat.state == ESP_A2D_CONNECTION_STATE_DISCONNECTED) {
                gA2dAudioStarted = false;
            }
            Serial.flush();
            break;
        }

        case ESP_A2D_MEDIA_CTRL_ACK_EVT: {
            Serial.printf("[A2DP] media_ctrl cmd=%d status=%d\n",
                          static_cast<int>(param->media_ctrl_stat.cmd),
                          static_cast<int>(param->media_ctrl_stat.status));
            if (param->media_ctrl_stat.cmd == ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY &&
                param->media_ctrl_stat.status == ESP_A2D_MEDIA_CTRL_ACK_SUCCESS) {
                esp_err_t rc = esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START);
                Serial.printf("[A2DP] media_ctrl_start() -> %d\n", static_cast<int>(rc));
            }
            Serial.flush();
            break;
        }

        case ESP_A2D_AUDIO_STATE_EVT: {
            bool started = (param->audio_stat.state == ESP_A2D_AUDIO_STATE_STARTED);
            if (started && !gA2dAudioStarted && !gBootAudioQueued) {
                uint32_t nowMs = millis();
                gBootAudioQueued = true;
                gPendingBootChimeAtMs = nowMs + 350u;
                gPendingBootVoiceAtMs = nowMs + 950u;
            }
            gA2dAudioStarted = started;
            Serial.printf("[A2DP] audio_state=%d started=%d\n",
                          static_cast<int>(param->audio_stat.state),
                          started ? 1 : 0);
            Serial.flush();
            break;
        }

        default:
            break;
    }
}

void avrcTgCallback(esp_avrc_tg_cb_event_t event, esp_avrc_tg_cb_param_t *param) {
    switch (event) {
        case ESP_AVRC_TG_CONNECTION_STATE_EVT:
            gAvrcConnected = param->conn_stat.connected;
            Serial.printf("[AVRCP] connected=%d\n", gAvrcConnected ? 1 : 0);
            Serial.flush();
            break;

        case ESP_AVRC_TG_REMOTE_FEATURES_EVT:
            Serial.printf("[AVRCP] remote features=0x%08lx ct=0x%04x\n",
                          static_cast<unsigned long>(param->rmt_feats.feat_mask),
                          static_cast<unsigned>(param->rmt_feats.ct_feat_flag));
            Serial.flush();
            break;

        case ESP_AVRC_TG_PASSTHROUGH_CMD_EVT: {
            uint8_t code = param->psth_cmd.key_code;
            uint8_t state = param->psth_cmd.key_state;
            Serial.printf("[AVRCP] key=0x%02x (%s) %s\n",
                          code,
                          avrcKeyName(code),
                          state == ESP_AVRC_PT_CMD_STATE_PRESSED ? "PRESSED" : "RELEASED");
            Serial.flush();
            if (state == ESP_AVRC_PT_CMD_STATE_PRESSED) {
                gAvrcEvents = gAvrcEvents + 1;
                if (code == ESP_AVRC_PT_CMD_BACKWARD || code == ESP_AVRC_PT_CMD_REWIND) {
                    gBtnParser.pushExternalEvent(BTN_PREV);
                } else if (code == ESP_AVRC_PT_CMD_FORWARD || code == ESP_AVRC_PT_CMD_FAST_FORWARD) {
                    gBtnParser.pushExternalEvent(BTN_NEXT);
                } else if (code == ESP_AVRC_PT_CMD_PLAY || code == ESP_AVRC_PT_CMD_PAUSE || code == ESP_AVRC_PT_CMD_STOP) {
                    gBtnParser.pushExternalEvent(BTN_LEVER);
                } else if (code == ESP_AVRC_PT_CMD_VOL_UP) {
                    gBtnParser.pushExternalEvent(BTN_VOL_UP);
                } else if (code == ESP_AVRC_PT_CMD_VOL_DOWN) {
                    gBtnParser.pushExternalEvent(BTN_VOL_DOWN);
                }
            }
            break;
        }

        case ESP_AVRC_TG_SET_ABSOLUTE_VOLUME_CMD_EVT: {
            int vol = static_cast<int>(param->set_abs_vol.volume);
            Serial.printf("[AVRCP] abs_vol=%d (prev=%d)\n", vol, gLastAvrcVol);
            Serial.flush();
            if (gLastAvrcVol >= 0) {
                if (vol > gLastAvrcVol) gBtnParser.pushExternalEvent(BTN_VOL_UP);
                else if (vol < gLastAvrcVol) gBtnParser.pushExternalEvent(BTN_VOL_DOWN);
            }
            gLastAvrcVol = vol;
            break;
        }

        default:
            break;
    }
}

bool connectClassicDitoo() {
    setBtState("CONNECTING");
    Serial.println("[BT] Connecting to Classic Ditoo (11:75:58:24:6E:39) RFCOMM Ch.1...");
    Serial.flush();

    if (gWdtInitialized) esp_task_wdt_reset();
    bool ok = SerialBT.connect(DITOO_CLASSIC_ADDR, 1, ESP_SPP_SEC_NONE, ESP_SPP_ROLE_MASTER);
    if (!ok) {
        if (gWdtInitialized) esp_task_wdt_reset();
        Serial.println("[BT] Direct Ch.1 unencrypted failed; trying default SDP connect...");
        Serial.flush();
        ok = SerialBT.connect(DITOO_CLASSIC_ADDR);
    }
    if (gWdtInitialized) esp_task_wdt_reset();

    if (!ok || !SerialBT.connected()) {
        Serial.println("[BT] Connect failed");
        Serial.flush();
        gBtConnected = false;
        setBtState("IDLE_WAIT");
        return false;
    }

    Serial.println("[BT] Connected to Classic Ditoo 11:75:58:24:6E:39!");
    Serial.flush();
    gBtConnected = true;
    gBtnParser.reset();

    while (SerialBT.available()) {
        SerialBT.read();
    }
    delay(200);

    const uint8_t brPayload[2] = {0x74, 100};
    Serial.println("[INIT] 0x74 brightness=100");
    gLastBriSendMs = millis();
    sendClassicCommand(brPayload, sizeof(brPayload));
    delay(150);

    const uint8_t volQueryPayload[1] = {0x09};
    Serial.println("[INIT] 0x09 query volume baseline");
    sendClassicCommand(volQueryPayload, sizeof(volQueryPayload));
    delay(150);

    pumpBtIncoming();

    gLastAvrcVol = -1;
    esp_err_t a2dErr = esp_a2d_source_connect(DITOO_CLASSIC_ADDR);
    Serial.printf("[A2DP] connect() -> %d\n", static_cast<int>(a2dErr));
    Serial.flush();

    gLastFrameMs = 0;
    gLastAnimTickMs = 0;
    gUnlockDoneMs = millis();
    gBurstUntilMs = gUnlockDoneMs + 1200;
    gPendingBriAtMs = 0;
    gAnimStep = 0;
    gFramesSent = 0;
    gAckWatchLastAckCount = 0;
    gAckWatchFramesAtLastAck = 0;
    gLastA2dReconnectAttemptMs = gUnlockDoneMs;
    gA2dStallStage = 0;
    gPendingA2dReconnectAtMs = 0;
    if (!gBootSplashDone && gBootSplashStartMs == 0) {
        gBootSplashStartMs = gUnlockDoneMs;
        setShowState(ST_BOOT_SPLASH, gBootSplashStartMs);
    }
    setBtState("STREAMING");
    return true;
}

void applyBrightness(uint8_t pct, uint32_t now) {
    uint8_t clamped = (pct < 25) ? 25 : (pct > 100 ? 100 : pct);
    gBrightness = clamped;
    gOverlayPct = clamped;
    gLastBriSendMs = now;
    const uint8_t brPayload[2] = {0x74, gBrightness};
    sendClassicCommand(brPayload, sizeof(brPayload));
    gBriOverlayUntilMs = now + 900;
    gBurstUntilMs = now + 1000;
    gLastFrameMs = 0;
    Serial.printf("[BRI] Brightness = %u%%\n", static_cast<unsigned>(gBrightness));
    Serial.flush();
}

void launchMenuSlot(uint8_t slot, uint32_t now) {
    slot %= MENU_COUNT;
    if (slot == SLOT_LOOP) {
        gLoopEnabled = !gLoopEnabled;
        gReadySinceMs = now;
        gLastFrameMs = 0;
        playSfx(gLoopEnabled ? SFX_LOOP_ON : SFX_LOOP_OFF);
        Serial.printf("[LOOP] Auto-loop %s\n", gLoopEnabled ? "ON" : "OFF");
        Serial.flush();
        return;
    }
    if (slot == SLOT_SONIFY) {
        SonifyMode cur = gSynth.sonifyMode();
        SonifyMode next = (cur == SONIFY_PENTATONIC) ? SONIFY_RAW_XYZ
                        : ((cur == SONIFY_RAW_XYZ) ? SONIFY_OFF : SONIFY_PENTATONIC);
        gSynth.setSonifyMode(next);
        gReadySinceMs = now;
        gLastFrameMs = 0;
        if (next == SONIFY_PENTATONIC)      playSfx(SFX_LOOP_ON);
        else if (next == SONIFY_RAW_XYZ)    playSfx(SFX_BLUEPRINT);
        else                                playSfx(SFX_LOOP_OFF);
        Serial.printf("[SONIFY] Mode = %s\n", sonifyModeName(next));
        Serial.flush();
        return;
    }

    if (!gFluidNC.isConnected()) {
        Serial.println("[SHOW] Lever ignored (Mikro offline)");
        Serial.flush();
        return;
    }
    if (slot < PLAYLIST_COUNT) {
        if (gFluidNC.isPreviewLoading() || gPreviewLoadingIdx >= 0) {
            gFluidNC.abortPreviewFetch();
            gPreviewLoadingIdx = -1;
        }
        gActiveIdx = slot;
        gNextIdx = slot;
        gHomeOnly = false;
        playSfx(SFX_LAUNCH);
        sayGroup(VGRP_PAINT_START);
        if (gDryRun) {
            Serial.printf("[DRY] LEVER would start #%u (%s)\n",
                          static_cast<unsigned>(gActiveIdx + 1),
                          PLAYLIST[gActiveIdx].label);
            Serial.flush();
            return;
        }
        Serial.printf(
            "[SHOW] LEVER -> Launching #%u (%s)\n",
            static_cast<unsigned>(gActiveIdx + 1),
            PLAYLIST[gActiveIdx].label
        );
        Serial.flush();
        setShowState(ST_LAUNCH_FLASH, now);
    } else if (slot == SLOT_HOME) {
        playSfx(SFX_HOME);
        sayGroup(VGRP_HOME);
        if (gDryRun) {
            Serial.println("[DRY] LEVER would run 12-step Mikro HOME");
            Serial.flush();
            return;
        }
        gHomeOnly = true;
        Serial.println("[SHOW] LEVER -> Starting 12-step Mikro HOME");
        Serial.flush();
        if (gFluidNC.startMikroHoming()) {
            setShowState(ST_HOMING, now);
        }
    }
}

void triggerSunAction(uint32_t now) {
    if (gShowState == ST_MENU) {
        if (gMenuIdx < PLAYLIST_COUNT) {
            gMenuBlueprint = !gMenuBlueprint;
            gLastFrameMs = 0;
            playSfx(SFX_BLUEPRINT);
            Serial.printf("[MENU] Blueprint preview %s\n", gMenuBlueprint ? "ON" : "OFF");
        } else {
            sayRandom();
        }
        Serial.flush();
    } else if (gShowState == ST_ALARM) {
        playSfx(SFX_UNLOCK);
        Serial.println("[SHOW] SUN in ALARM -> sending $X unlock");
        Serial.flush();
        gFluidNC.sendLine("$X");
    } else if (gShowState == ST_PAINTING || gShowState == ST_STARTING_RUN || gShowState == ST_PAUSED) {
        if (gStopConfirmUntilMs != 0 && timeBefore(now, gStopConfirmUntilMs)) {
            gStopConfirmUntilMs = 0;
            playSfx(SFX_STOP_CONFIRM);
            sayGroup(VGRP_STOP);
            Serial.println("[SHOW] SUN x2 -> Stopping SD run, homing, and returning to menu");
            Serial.flush();
            gFluidNC.stopSdJobSoft();
            gHomeOnly = true;
            setShowState(ST_STOPPING, now);
        } else {
            gStopConfirmUntilMs = now + STOP_CONFIRM_MS;
            gInfoPeekUntilMs = 0;
            gLastFrameMs = 0;
            playSfx(SFX_STOP_ARM);
            Serial.println("[SHOW] SUN during painting -> press SUN again within 5s to STOP & HOME");
            Serial.flush();
        }
    } else {
        Serial.printf("[SHOW] SUN ignored in state %s\n", showcaseStateName(gShowState));
        Serial.flush();
    }
}

void triggerLeverAction(uint32_t now) {
    if (gShowState == ST_MENU || gShowState == ST_DONE_PAUSE) {
        if (gShowState == ST_DONE_PAUSE) setShowState(ST_MENU, now);
        launchMenuSlot(gMenuIdx, now);
    } else if (gShowState == ST_PAINTING) {
        playSfx(SFX_PAUSE);
        sayGroup(VGRP_PAUSE);
        Serial.println("[SHOW] LEVER -> PAUSED (!)");
        Serial.flush();
        gFluidNC.sendRealtime('!');
        setShowState(ST_PAUSED, now);
    } else if (gShowState == ST_PAUSED) {
        playSfx(SFX_RESUME);
        Serial.println("[SHOW] LEVER -> RESUMED (~)");
        Serial.flush();
        gFluidNC.sendRealtime('~');
        setShowState(ST_PAINTING, now);
    } else if (gShowState == ST_ALARM) {
        playSfx(SFX_UNLOCK);
        Serial.println("[SHOW] LEVER in ALARM -> sending $X unlock");
        Serial.flush();
        gFluidNC.sendLine("$X");
    } else {
        Serial.printf("[SHOW] LEVER ignored in state %s\n", showcaseStateName(gShowState));
        Serial.flush();
    }
}

void stepMenuOrPeek(int8_t delta, uint32_t now) {
    if (gShowState == ST_MENU || gShowState == ST_DONE_PAUSE) {
        if (gShowState == ST_DONE_PAUSE) setShowState(ST_MENU, now);
        gMenuIdx = static_cast<uint8_t>((gMenuIdx + MENU_COUNT + delta) % MENU_COUNT);
        if (gMenuIdx < PLAYLIST_COUNT) {
            gNextIdx = gMenuIdx;
        }
        gReadySinceMs = now;
        gLastFrameMs = 0;
        playSfx((delta > 0) ? SFX_MENU_NEXT : SFX_MENU_PREV);
        if (gMenuIdx < PLAYLIST_COUNT) {
            Serial.printf("[MENU] Slot %u: #%u %s\n",
                          static_cast<unsigned>(gMenuIdx + 1),
                          static_cast<unsigned>(gMenuIdx + 1),
                          PLAYLIST[gMenuIdx].label);
        } else if (gMenuIdx == SLOT_HOME) {
            Serial.printf("[MENU] Slot %u: HOME\n", static_cast<unsigned>(SLOT_HOME + 1));
        } else if (gMenuIdx == SLOT_LOOP) {
            Serial.printf("[MENU] Slot %u: AUTO-LOOP (%s)\n",
                          static_cast<unsigned>(SLOT_LOOP + 1),
                          gLoopEnabled ? "ON" : "OFF");
        } else {
            Serial.printf("[MENU] Slot %u: SONIFY (%s)\n",
                          static_cast<unsigned>(SLOT_SONIFY + 1),
                          sonifyModeName(gSynth.sonifyMode()));
        }
        Serial.flush();
    } else if (gShowState == ST_PAINTING || gShowState == ST_STARTING_RUN) {
        gInfoPeekUntilMs = now + 1500;
        gLastFrameMs = 0;
        playSfx((delta > 0) ? SFX_MENU_NEXT : SFX_MENU_PREV);
        Serial.printf("[SHOW] Info peek #%u (%s)\n",
                      static_cast<unsigned>(gActiveIdx + 1),
                      PLAYLIST[gActiveIdx].label);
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
        } else if (ev == BTN_NEXT) {
            gBurstUntilMs = now + 900;
            stepMenuOrPeek(+1, now);
        } else if (ev == BTN_PREV) {
            gBurstUntilMs = now + 900;
            stepMenuOrPeek(-1, now);
        } else if (ev == BTN_LEVER) {
            gBurstUntilMs = now + 1000;
            gLastFrameMs = 0;
            triggerLeverAction(now);
        } else if (ev == BTN_VOL_UP || ev == BTN_VOL_DOWN) {
            int sppVol = gBtnParser.lastVolume();
            uint8_t volPct = 50;
            if (sppVol >= 0) {
                volPct = static_cast<uint8_t>(constrain((sppVol * 100) / 16, 0, 100));
            } else if (gLastAvrcVol >= 0) {
                volPct = static_cast<uint8_t>(constrain((gLastAvrcVol * 100) / 127, 0, 100));
            } else {
                volPct = (ev == BTN_VOL_UP) ? 75 : 25;
            }
            gOverlayPct = volPct;
            gBriOverlayUntilMs = now + 900;
            gBurstUntilMs = now + 800;
            gLastFrameMs = 0;
            playSfx(SFX_VOL_TICK);
            Serial.printf("[VOL] Speaker volume = %u%%\n", static_cast<unsigned>(volPct));
            Serial.flush();
        }
    }

    if (gPendingBriAtMs != 0 && timeReached(now, gPendingBriAtMs)) {
        if (gStopConfirmUntilMs != 0 && timeBefore(now, gStopConfirmUntilMs)) {
            gPendingBriAtMs = gStopConfirmUntilMs + 150;
        } else {
            gPendingBriAtMs = 0;
            gLastBriSendMs = now;
            const uint8_t brPayload[2] = {0x74, gBrightness};
            sendClassicCommand(brPayload, sizeof(brPayload));
            gBurstUntilMs = now + 1000;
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
            } else if (gFluidNC.isHold()) {
                setShowState(ST_PAUSED, now);
            } else if (gFluidNC.isRunning()) {
                gActiveIdx = matchPlaylistIndex(gFluidNC.status.sdFile, gNextIdx);
                gClearTrail = true;
                setShowState(ST_PAINTING, now);
            } else {
                setShowState(ST_MENU, now);
            }
        }
        return;
    }

    if (!gFluidNC.isConnected()) {
        if (gShowState == ST_PAINTING) {
            gWasPaintingBeforeDrop = true;
            gLastPaintingIdx = gActiveIdx;
            gPaintingDropMs = now;
        }
        setShowState(ST_CONNECTING, now);
        return;
    }

    if (gFluidNC.hasFreshStatus()) {
        gEverConnectedToMikro = true;
    }

    if (gShowState == ST_CONNECTING) {
        if (!gFluidNC.hasFreshStatus()) {
            return;
        }
        if (gFluidNC.isAlarm()) {
            gWasPaintingBeforeDrop = false;
            setShowState(ST_ALARM, now);
        } else if (gFluidNC.isHold()) {
            gWasPaintingBeforeDrop = false;
            setShowState(ST_PAUSED, now);
        } else if (gFluidNC.isRunning()) {
            uint8_t fallbackIdx = gWasPaintingBeforeDrop ? gLastPaintingIdx : gNextIdx;
            gActiveIdx = matchPlaylistIndex(gFluidNC.status.sdFile, fallbackIdx);
            bool resumeSame = gWasPaintingBeforeDrop &&
                              (gActiveIdx == gLastPaintingIdx) &&
                              ((now - gPaintingDropMs) < 90000u);
            gClearTrail = !resumeSame;
            gWasPaintingBeforeDrop = false;
            setShowState(ST_PAINTING, now);
        } else {
            gWasPaintingBeforeDrop = false;
            setShowState(ST_MENU, now);
        }
    }

    switch (gShowState) {
        case ST_BOOT_SPLASH:
        case ST_CONNECTING:
            break;

        case ST_ALARM:
            if (!gFluidNC.isAlarm()) {
                setShowState(ST_MENU, now);
            }
            break;

        case ST_MENU:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
                break;
            }
            if (gFluidNC.isHold()) {
                setShowState(ST_PAUSED, now);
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
                    if (gDryRun) {
                        gReadySinceMs = now;
                        Serial.println("[DRY] Auto-loop cooldown elapsed");
                        Serial.flush();
                    } else {
                        gActiveIdx = gNextIdx % PLAYLIST_COUNT;
                        gMenuIdx = gActiveIdx;
                        gHomeOnly = false;
                        setShowState(ST_LAUNCH_FLASH, now);
                    }
                }
            }
            break;

        case ST_LAUNCH_FLASH:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
                break;
            }
            if ((now - gStateEnteredMs) >= LAUNCH_FLASH_MS) {
                gHomeOnly = false;
                if (gFluidNC.startMikroHoming()) {
                    setShowState(ST_HOMING, now);
                } else {
                    Serial.println("[SHOW] Failed to start Mikro homing");
                    Serial.flush();
                    setShowState(ST_MENU, now);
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
                    setShowState(ST_MENU, now);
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
                    setShowState(ST_MENU, now);
                } else {
                    const char *path = PLAYLIST[gActiveIdx % PLAYLIST_COUNT].path;
                    Serial.printf("[SHOW] Homing done -> launching %s\n", path);
                    Serial.flush();
                    if (gFluidNC.runSdFile(path)) {
                        setShowState(ST_STARTING_RUN, now);
                    } else {
                        Serial.println("[SHOW] Failed to send $SD/Run");
                        Serial.flush();
                        setShowState(ST_MENU, now);
                    }
                }
            } else if (hr == HOME_FAILED) {
                gFluidNC.clearHomingResult();
                gHomeOnly = false;
                Serial.println("[SHOW] Homing failed");
                Serial.flush();
                setShowState(gFluidNC.isAlarm() ? ST_ALARM : ST_MENU, now);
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
                setShowState(ST_MENU, now);
            }
            break;

        case ST_PAINTING:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
                break;
            }
            if (gFluidNC.isHold()) {
                setShowState(ST_PAUSED, now);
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

        case ST_PAUSED:
            if (gFluidNC.isAlarm()) {
                setShowState(ST_ALARM, now);
                break;
            }
            if (gFluidNC.isRunning()) {
                setShowState(ST_PAINTING, now);
                break;
            }
            if (gFluidNC.isIdle()) {
                if (gPauseIdleSinceMs == 0) {
                    gPauseIdleSinceMs = now;
                } else if ((now - gPauseIdleSinceMs) >= 1500) {
                    setShowState(ST_MENU, now);
                }
            } else {
                gPauseIdleSinceMs = 0;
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
                gMenuIdx = gNextIdx;
                Serial.printf(
                    "[SHOW] Next queued: #%u (%s)\n",
                    static_cast<unsigned>(gNextIdx + 1),
                    PLAYLIST[gNextIdx].label
                );
                Serial.flush();
                setShowState(ST_MENU, now);
            }
            break;
    }
}

void handleSerialLine(const char *cmd) {
    uint32_t now = millis();
    if (strcmp(cmd, "sun") == 0) {
        triggerSunAction(now);
    } else if (strcmp(cmd, "prev") == 0) {
        stepMenuOrPeek(-1, now);
    } else if (strcmp(cmd, "next") == 0) {
        stepMenuOrPeek(+1, now);
    } else if (strcmp(cmd, "lever") == 0 || strcmp(cmd, "go") == 0) {
        triggerLeverAction(now);
    } else if (strncmp(cmd, "bri ", 4) == 0) {
        applyBrightness(static_cast<uint8_t>(atoi(cmd + 4)), now);
    } else if (strcmp(cmd, "pause") == 0) {
        gFluidNC.sendRealtime('!');
        setShowState(ST_PAUSED, now);
    } else if (strcmp(cmd, "dry on") == 0) {
        gDryRun = true;
        Serial.println("[DRY] Dry-run button test ENABLED (no motor moves)");
    } else if (strcmp(cmd, "dry off") == 0) {
        gDryRun = false;
        Serial.println("[DRY] Dry-run button test DISABLED");
    } else if (strcmp(cmd, "bt") == 0) {
        Serial.println("[CLI] Reconnecting Classic BT...");
        SerialBT.disconnect();
        gBtConnected = false;
        gLastBtRetryMs = 0;
    } else if (strcmp(cmd, "wifi bounce") == 0) {
        gFluidNC.forceWifiBounce("cli");
    } else if (strcmp(cmd, "a2d") == 0) {
        esp_err_t rc = esp_a2d_source_connect(DITOO_CLASSIC_ADDR);
        Serial.printf("[CLI] A2DP connect() -> %d\n", static_cast<int>(rc));
    } else if (strcmp(cmd, "a2d start") == 0) {
        esp_err_t rc = esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_START);
        Serial.printf("[CLI] A2DP media_ctrl_start() -> %d\n", static_cast<int>(rc));
    } else if (strcmp(cmd, "a2d stop") == 0) {
        esp_err_t rc = esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_STOP);
        Serial.printf("[CLI] A2DP media_ctrl_stop() -> %d\n", static_cast<int>(rc));
    } else if (strcmp(cmd, "a2d restart") == 0) {
        Serial.println("[CLI] Restarting A2DP stream...");
        Serial.flush();
        esp_a2d_source_disconnect(DITOO_CLASSIC_ADDR);
        gPendingA2dReconnectAtMs = now + 2500u;
        gA2dStallStage = 0;
    } else if (strcmp(cmd, "reboot") == 0) {
        Serial.println("[CLI] Clean rebooting ESP32...");
        Serial.flush();
        SerialBT.disconnect();
        WiFi.disconnect(false, false);
        delay(200);
        ESP.restart();
    } else if (strcmp(cmd, "audio on") == 0) {
        gSynth.setEnabled(true);
        Serial.println("[AUDIO] Synth ENABLED");
    } else if (strcmp(cmd, "audio off") == 0) {
        gSynth.setEnabled(false);
        Serial.println("[AUDIO] Synth DISABLED");
    } else if (strncmp(cmd, "audio gain ", 11) == 0) {
        gSynth.setGainPct(static_cast<uint8_t>(atoi(cmd + 11)));
        Serial.printf("[AUDIO] Gain = %u%%\n", static_cast<unsigned>(gSynth.gainPct()));
    } else if (strcmp(cmd, "sonify on") == 0) {
        gSynth.setSonifyMode(SONIFY_PENTATONIC);
        gLastFrameMs = 0;
        Serial.println("[SONIFY] Mode = PENTATONIC");
    } else if (strcmp(cmd, "sonify off") == 0) {
        gSynth.setSonifyMode(SONIFY_OFF);
        gLastFrameMs = 0;
        Serial.println("[SONIFY] Mode = OFF");
    } else if (strncmp(cmd, "sonify mode ", 12) == 0) {
        int m = atoi(cmd + 12);
        SonifyMode mode = (m == 0) ? SONIFY_OFF : ((m == 2) ? SONIFY_RAW_XYZ : SONIFY_PENTATONIC);
        gSynth.setSonifyMode(mode);
        gLastFrameMs = 0;
        Serial.printf("[SONIFY] Mode = %s\n", sonifyModeName(mode));
    } else if (strncmp(cmd, "sonify gain ", 12) == 0) {
        gSynth.setSonifyGainPct(static_cast<uint8_t>(atoi(cmd + 12)));
        Serial.printf("[SONIFY] Gain = %u%%\n", static_cast<unsigned>(gSynth.sonifyGainPct()));
    } else if (strcmp(cmd, "sonify demo") == 0) {
        if (gSynth.sonifyMode() == SONIFY_OFF) {
            gSynth.setSonifyMode(SONIFY_PENTATONIC);
        }
        gSonifyDemoActive = true;
        gSonifyDemoStartMs = now;
        gSonifyDemoPhase = 255;
        Serial.printf("[SONIFY_DEMO] Starting 12s virtual Brushograph demo (mode=%s)\n",
                      sonifyModeName(gSynth.sonifyMode()));
    } else if (strcmp(cmd, "sonify stop") == 0) {
        gSonifyDemoActive = false;
        gSonifyDemoPhase = 255;
        gSynth.setSonifyIdle();
        Serial.println("[SONIFY_DEMO] Stopped");
    } else if (strcmp(cmd, "say") == 0 || strcmp(cmd, "say random") == 0) {
        sayRandom();
    } else if (strcmp(cmd, "say list") == 0) {
        Serial.printf("[VOICE] %u embedded clips (11025 Hz 4-bit IMA-ADPCM):\n",
                      static_cast<unsigned>(VOICE_CLIP_COUNT));
        for (uint8_t i = 0; i < VOICE_CLIP_COUNT; ++i) {
            const VoiceClipMeta &m = VOICE_CLIPS[i];
            float dur = static_cast<float>(m.sampleCount) / static_cast<float>(VOICE_SAMPLE_RATE);
            Serial.printf("  [%02u] %-5s %4.2fs (%5lu B)  %s\n",
                          static_cast<unsigned>(i),
                          m.lang,
                          dur,
                          static_cast<unsigned long>(m.byteLen),
                          m.label);
        }
    } else if (strncmp(cmd, "say ", 4) == 0) {
        int idx = atoi(cmd + 4);
        if (idx >= 0 && idx < VOICE_CLIP_COUNT) {
            sayClip(static_cast<uint8_t>(idx));
        } else {
            Serial.printf("[CLI] Usage: say [random | list | 0..%u]\n",
                          static_cast<unsigned>(VOICE_CLIP_COUNT - 1));
        }
    } else if (strcmp(cmd, "voice on") == 0) {
        gSynth.setVoiceEnabled(true);
        Serial.println("[VOICE] Voice clips ENABLED");
    } else if (strcmp(cmd, "voice off") == 0) {
        gSynth.setVoiceEnabled(false);
        Serial.println("[VOICE] Voice clips DISABLED");
    } else if (strncmp(cmd, "voice gain ", 11) == 0) {
        gSynth.setVoiceGainPct(static_cast<uint8_t>(atoi(cmd + 11)));
        Serial.printf("[VOICE] Gain = %u%%\n", static_cast<unsigned>(gSynth.voiceGainPct()));
    } else if (strncmp(cmd, "sfx ", 4) == 0) {
        const char *name = cmd + 4;
        if      (strcmp(name, "boot") == 0)    playSfx(SFX_BOOT);
        else if (strcmp(name, "prev") == 0)    playSfx(SFX_MENU_PREV);
        else if (strcmp(name, "next") == 0)    playSfx(SFX_MENU_NEXT);
        else if (strcmp(name, "blue") == 0)    playSfx(SFX_BLUEPRINT);
        else if (strcmp(name, "launch") == 0)  playSfx(SFX_LAUNCH);
        else if (strcmp(name, "home") == 0)    playSfx(SFX_HOME);
        else if (strcmp(name, "loopon") == 0)  playSfx(SFX_LOOP_ON);
        else if (strcmp(name, "loopoff") == 0) playSfx(SFX_LOOP_OFF);
        else if (strcmp(name, "pause") == 0)   playSfx(SFX_PAUSE);
        else if (strcmp(name, "resume") == 0)  playSfx(SFX_RESUME);
        else if (strcmp(name, "stoparm") == 0) playSfx(SFX_STOP_ARM);
        else if (strcmp(name, "stop") == 0)    playSfx(SFX_STOP_CONFIRM);
        else if (strcmp(name, "done") == 0)    playSfx(SFX_DONE);
        else if (strcmp(name, "alarm") == 0)   playSfx(SFX_ALARM);
        else if (strcmp(name, "unlock") == 0)  playSfx(SFX_UNLOCK);
        else if (strcmp(name, "tick") == 0)    playSfx(SFX_VOL_TICK);
        else Serial.println("[CLI] sfx <boot|prev|next|blue|launch|home|loopon|loopoff|pause|resume|stoparm|stop|done|alarm|unlock|tick>");
    } else if (strncmp(cmd, "select ", 7) == 0) {
        int sel = atoi(cmd + 7);
        if (sel >= 1 && sel <= PLAYLIST_COUNT) {
            gNextIdx = static_cast<uint8_t>(sel - 1);
            gMenuIdx = gNextIdx;
            gReadySinceMs = now;
            gLastFrameMs = 0;
            Serial.printf(
                "[CLI] Queued #%u (%s)\n",
                static_cast<unsigned>(gNextIdx + 1),
                PLAYLIST[gNextIdx].label
            );
        } else {
            Serial.printf("[CLI] Usage: select <1..%u>\n", static_cast<unsigned>(PLAYLIST_COUNT));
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
        setShowState(ST_MENU, now);
    } else if (strcmp(cmd, "list") == 0) {
        gFluidNC.requestSdList();
    } else if (strcmp(cmd, "status") == 0) {
        Serial.printf(
            "[STATUS] bt=%d wifi=%d link=%d show=%s cnc=%s pos=(%.2f,%.2f,%.2f) sdPct=%.1f next=#%u(%s) loop=%d files=%u\n",
            gBtConnected ? 1 : 0,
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
        Serial.println("[CLI] Commands: prev | next | lever | go | sun | bri <25..100> | select <1..8> | home | stop | pause | resume | preview | list | status | run <idx|path> | loop on|off | dry on|off | hold | unlock | bt | wifi bounce | reboot | a2d [start|stop|restart] | audio on|off | audio gain <10..100> | sonify <on|off|mode 0..2|gain 10..100|demo|stop> | say [list|random|0..19] | voice <on|off|gain 10..100> | sfx <name>");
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
    if (gLastAnimTickMs == 0 || (now - gLastAnimTickMs) >= 180) {
        gLastAnimTickMs = now;
        gAnimStep = gAnimStep + 1;
    }

    ShowcaseScreen scr = SCR_CONNECT;
    uint8_t iconIdx = gMenuIdx % MENU_COUNT;
    float cooldownFrac = 0.0f;

    switch (gShowState) {
        case ST_BOOT_SPLASH:
            scr = SCR_BOOT;
            break;
        case ST_CONNECTING:
            scr = SCR_CONNECT;
            break;
        case ST_MENU:
            scr = SCR_MENU;
            iconIdx = gMenuIdx % MENU_COUNT;
            if (gLoopEnabled && gLoopCooldownMs > 0) {
                uint32_t elapsed = now - gReadySinceMs;
                cooldownFrac = constrain(static_cast<float>(elapsed) / gLoopCooldownMs, 0.0f, 1.0f);
            }
            break;
        case ST_LAUNCH_FLASH:
            scr = SCR_LAUNCH;
            iconIdx = gActiveIdx % PLAYLIST_COUNT;
            break;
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
        case ST_PAUSED:
            scr = SCR_PAUSED;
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

    uint8_t rgb[256][3];
    bool showInfoPeek = ((gShowState == ST_PAINTING || gShowState == ST_STARTING_RUN) &&
                         gInfoPeekUntilMs != 0 && timeBefore(now, gInfoPeekUntilMs));
    bool showStopConfirm = ((gShowState == ST_PAINTING || gShowState == ST_STARTING_RUN || gShowState == ST_PAUSED) &&
                            gStopConfirmUntilMs != 0 && timeBefore(now, gStopConfirmUntilMs));
    uint8_t stopSecs = 1;
    float stopFrac = 0.0f;
    if (showStopConfirm) {
        uint32_t remMs = gStopConfirmUntilMs - now;
        stopSecs = static_cast<uint8_t>(constrain((remMs + 999u) / 1000u, 1u, 5u));
        stopFrac = static_cast<float>(remMs) / static_cast<float>(STOP_CONFIRM_MS);
    }
    bool showBriOverlay = (gBriOverlayUntilMs != 0 && timeBefore(now, gBriOverlayUntilMs));
    bool previewsLoading = (gFluidNC.isPreviewLoading() || gPreviewLoadingIdx >= 0);
    const uint8_t *prevMask = (iconIdx < PLAYLIST_COUNT && gPreviewLoaded[iconIdx]) ? gPreviewMasks[iconIdx] : nullptr;
    uint8_t idArg = (scr == SCR_MENU) ? (gMenuIdx % MENU_COUNT) : PLAYLIST[iconIdx % PLAYLIST_COUNT].iconId;
    visuals::renderShowcaseScreen(
        rgb,
        scr,
        gAnimStep,
        idArg,
        gMenuBlueprint,
        gLoopEnabled,
        cooldownFrac,
        gFluidNC.status.wifiConnected,
        gFluidNC.isConnected(),
        previewsLoading,
        gFluidNC.homingStep(),
        gFluidNC.homingTotal(),
        gFluidNC.status.x,
        gFluidNC.status.y,
        gFluidNC.status.z,
        gFluidNC.isRunning(),
        gFluidNC.status.sdPct,
        gClearTrail,
        showInfoPeek,
        showStopConfirm,
        stopSecs,
        stopFrac,
        showBriOverlay,
        gOverlayPct,
        prevMask,
        static_cast<uint8_t>(gSynth.sonifyMode())
    );
    gClearTrail = false;

    static uint8_t framePayload[280];
    size_t payloadLen = encode16x16Payload(rgb, framePayload, sizeof(framePayload));
    if (payloadLen == 0) return;

    sendClassicCommand(framePayload, payloadLen);
    gFramesSent = gFramesSent + 1;
}

}  // namespace

void updateSonification(uint32_t now) {
    if (gLastSonifyTickMs != 0 && (now - gLastSonifyTickMs) < 25u) {
        return;
    }
    gLastSonifyTickMs = now;

    if (gSonifyDemoActive) {
        uint32_t dt = now - gSonifyDemoStartMs;
        if (dt >= 12000u) {
            gSonifyDemoActive = false;
            gSonifyDemoPhase = 255;
            gSynth.setSonifyIdle();
            Serial.println("[SONIFY_DEMO] Complete");
            Serial.flush();
            return;
        }

        uint8_t phase = 0;
        float wx = 4.0f, wy = 6.0f, wz = 2.0f, speed = 15.0f;
        visuals::MikroPot pot = visuals::POT_WATER;
        bool dipWater = false;
        bool dipPaint = false;
        const char *phaseDesc = nullptr;

        if (dt < 2200u) {
            phase = 0;
            pot = visuals::POT_WATER;
            wx = 3.0f + 2.0f * sinf(dt * 0.008f);
            wy = 5.0f;
            wz = 2.0f;
            dipWater = true;
            speed = 18.0f;
            phaseDesc = "Water dip & swirl";
        } else if (dt < 4600u) {
            phase = 1;
            pot = visuals::POT_C1;
            uint32_t p = dt - 2200u;
            if (p < 400u) {
                wx = 17.0f; wy = 6.0f; wz = 2.0f; dipPaint = true; speed = 0.0f;
            } else {
                float u = static_cast<float>(p - 400u) / 2000.0f;
                wx = 6.0f + u * 54.0f;
                wy = 35.0f + 45.0f * sinf(u * 3.14159f);
                wz = 1.2f;
                speed = 24.0f;
            }
            phaseDesc = "C1 Red dip + curve";
        } else if (dt < 7000u) {
            phase = 2;
            pot = visuals::POT_C2;
            uint32_t p = dt - 4600u;
            if (p < 400u) {
                wx = 33.0f; wy = 6.0f; wz = 2.0f; dipPaint = true; speed = 0.0f;
            } else {
                float u = static_cast<float>(p - 400u) / 2000.0f;
                wx = 58.0f - u * 50.0f;
                wy = 85.0f - u * 45.0f;
                wz = 1.0f;
                speed = 26.0f;
            }
            phaseDesc = "C2 Green dip + sweep";
        } else if (dt < 7700u) {
            phase = 3;
            pot = visuals::POT_C2;
            wx = 8.0f; wy = 40.0f; wz = 9.0f; speed = 0.0f;
            phaseDesc = "Brush lift pause";
        } else if (dt < 9800u) {
            phase = 4;
            pot = visuals::POT_C3;
            uint32_t p = dt - 7700u;
            if (p < 400u) {
                wx = 49.0f; wy = 6.0f; wz = 2.0f; dipPaint = true; speed = 0.0f;
            } else {
                float u = static_cast<float>(p - 400u) / 1700.0f;
                wx = 12.0f + 44.0f * u;
                wy = 28.0f + 50.0f * u;
                wz = 0.8f;
                speed = 18.0f;
            }
            phaseDesc = "C3 Blue dip + arc";
        } else {
            phase = 5;
            pot = visuals::POT_C4;
            uint32_t p = dt - 9800u;
            if (p < 400u) {
                wx = 63.0f; wy = 6.0f; wz = 2.0f; dipPaint = true; speed = 0.0f;
            } else {
                float u = static_cast<float>(p - 400u) / 1800.0f;
                wx = 32.0f + 28.0f * sinf(u * 6.28318f);
                wy = 60.0f + 30.0f * cosf(u * 6.28318f);
                wz = 1.0f;
                speed = 30.0f;
            }
            phaseDesc = "C4 Magenta dip + accent";
        }

        if (phase != gSonifyDemoPhase) {
            gSonifyDemoPhase = phase;
            Serial.printf("[SONIFY_DEMO] Phase %u: %s\n", static_cast<unsigned>(phase), phaseDesc);
            Serial.flush();
            if (phase == 0 || phase == 1 || phase == 2 || phase == 4 || phase == 5) {
                gSynth.triggerPotDip(static_cast<uint8_t>(pot));
            }
        }
        gSynth.updateSonify(wx, wy, wz, static_cast<uint8_t>(pot), true, dipWater, dipPaint, speed);
        return;
    }

    if (gShowState == ST_HOMING) {
        gSynth.setSonifyIdle();
        uint8_t step = gFluidNC.homingStep();
        uint8_t total = gFluidNC.homingTotal();
        if (step > 0 && step != gLastHomingPulseStep) {
            gLastHomingPulseStep = step;
            gSynth.triggerHomingPulse(step, total);
        }
        return;
    }

    if (gShowState == ST_PAINTING && gFluidNC.isRunning()) {
        float wx = gFluidNC.status.x;
        float wy = gFluidNC.status.y;
        float wz = gFluidNC.status.z;

        if (gPrevPosMs == 0) {
            gPrevWx = wx;
            gPrevWy = wy;
            gPrevPosMs = now;
            gSmoothSpeed = 0.0f;
        } else if (wx != gPrevWx || wy != gPrevWy) {
            float dtSec = static_cast<float>(now - gPrevPosMs) / 1000.0f;
            if (dtSec < 0.02f) dtSec = 0.02f;
            float instSpeed = hypotf(wx - gPrevWx, wy - gPrevWy) / dtSec;
            float clamped = constrain(instSpeed, 0.0f, 60.0f);
            gSmoothSpeed = 0.6f * gSmoothSpeed + 0.4f * clamped;
            gPrevWx = wx;
            gPrevWy = wy;
            gPrevPosMs = now;
        } else if ((now - gPrevPosMs) > 500u) {
            gSmoothSpeed *= 0.7f;
        }

        visuals::MikroPot dipped = visuals::classifyMikroPot(wx, wy, wz);
        if (dipped != visuals::POT_NONE) {
            gSonifyPot = dipped;
            if (dipped != gLastDippedPot) {
                gSynth.triggerPotDip(static_cast<uint8_t>(dipped));
                Serial.printf("[SONIFY] Dip pot=%u\n", static_cast<unsigned>(dipped));
                Serial.flush();
                if (gLastDipVoiceMs == 0 || (now - gLastDipVoiceMs) >= VOICE_DIP_COOLDOWN_MS) {
                    gLastDipVoiceMs = now;
                    sayGroup((dipped == visuals::POT_WATER) ? VGRP_WATER_DIP : VGRP_COLOR_DIP);
                }
            }
        }
        gLastDippedPot = dipped;

        bool dipW = (dipped == visuals::POT_WATER);
        bool dipP = (dipped >= visuals::POT_C1 && dipped <= visuals::POT_C4);
        gSynth.updateSonify(
            wx,
            wy,
            wz,
            static_cast<uint8_t>(gSonifyPot),
            true,
            dipW,
            dipP,
            gSmoothSpeed
        );
        return;
    }

    gLastDippedPot = visuals::POT_NONE;
    gLastHomingPulseStep = 0;
    gPrevPosMs = 0;
    gSmoothSpeed = 0.0f;
    gSynth.setSonifyIdle();
}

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

    if (gShowState == ST_MENU && gFluidNC.isConnected() && gFluidNC.isIdle() && !gFluidNC.isHoming()) {
        uint32_t lastEnd = gFluidNC.lastPreviewEndMs();
        if (lastEnd != 0 && (millis() - lastEnd) < 1500u) {
            return;
        }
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
    setBtState("BOOT");
    Serial.begin(115200);
    randomSeed(esp_random());
    xTaskCreate(heartbeatTask, "hb", 3072, nullptr, 1, nullptr);

    Serial.println("[BOOT] Brushograph x Classic Ditoo + Sonify (ESP32 Dev)");
    Serial.flush();

    setBtState("BT_INIT");
    if (!SerialBT.begin("BrushoClassic", true)) {
        Serial.println("[BT] SerialBT.begin() failed!");
        Serial.flush();
    } else {
        SerialBT.setPin("0000");
        delay(150);
        Serial.println("[BT] BluetoothSerial Master initialized");

        esp_err_t r1 = esp_avrc_tg_register_callback(avrcTgCallback);
        esp_err_t r2 = esp_avrc_tg_init();
        delay(150);
        esp_avrc_psth_bit_mask_t cmdSet = {0};
        esp_err_t r3 = esp_avrc_tg_get_psth_cmd_filter(ESP_AVRC_PSTH_FILTER_ALLOWED_CMD, &cmdSet);
        esp_err_t r4 = (r3 == ESP_OK)
            ? esp_avrc_tg_set_psth_cmd_filter(ESP_AVRC_PSTH_FILTER_SUPPORTED_CMD, &cmdSet)
            : ESP_ERR_INVALID_STATE;

        esp_err_t r5 = esp_a2d_register_callback(a2dSourceCallback);
        esp_err_t r6 = esp_a2d_source_register_data_callback(a2dAudioDataCb);
        esp_err_t r7 = esp_a2d_source_init();
        delay(150);
        Serial.printf("[AVRCP/A2DP] init rc: avrc=(%d,%d,%d,%d) a2d=(%d,%d,%d)\n",
                      r1, r2, r3, r4, r5, r6, r7);
        Serial.flush();
    }

    esp_err_t wdtInit = esp_task_wdt_init(30, true);
    esp_err_t wdtAdd = esp_task_wdt_add(nullptr);
    gWdtInitialized = (wdtAdd == ESP_OK || wdtAdd == ESP_ERR_INVALID_STATE);
    Serial.printf("[WDT] init=%d add=%d (30s timeout)\n",
                  static_cast<int>(wdtInit),
                  static_cast<int>(wdtAdd));
    Serial.flush();
}

void loop() {
    uint32_t now = millis();
    if (gWdtInitialized) esp_task_wdt_reset();
    readSerialCommands();
    if (!gWifiStarted && (gBtConnected || now >= 8000u)) {
        gWifiStarted = true;
        gFluidNC.begin();
    }
    if (gWifiStarted) {
        gFluidNC.tick(now);
        updatePreviewCache();
    }
    updateShowcase(now);
    updateSonification(now);

    if (gWifiStarted && !gFluidNC.isConnected() && gShowState == ST_CONNECTING) {
        uint32_t offMs = gFluidNC.offlineDurationMs(now);
        bool zombieWedged = (gFluidNC.zombieBounceCount() >= 4u && offMs >= 180000u);
        bool lostLong = (gEverConnectedToMikro && offMs >= 300000u);
        if (zombieWedged || lostLong) {
            Serial.printf("[SYS] Extended Wi-Fi/CNC stall (offline=%lus bounces=%lu zombie=%lu) -> clean ESP.restart()\n",
                          static_cast<unsigned long>(offMs / 1000u),
                          static_cast<unsigned long>(gFluidNC.wifiBounceCount()),
                          static_cast<unsigned long>(gFluidNC.zombieBounceCount()));
            Serial.flush();
            SerialBT.disconnect();
            WiFi.disconnect(false, false);
            delay(200);
            ESP.restart();
        }
    }

    if (gPendingBootChimeAtMs != 0 && timeReached(now, gPendingBootChimeAtMs)) {
        gPendingBootChimeAtMs = 0;
        playSfx(SFX_BOOT);
    }
    if (gPendingBootVoiceAtMs != 0 && timeReached(now, gPendingBootVoiceAtMs)) {
        gPendingBootVoiceAtMs = 0;
        sayGroup(VGRP_BOOT);
    }

    if (gPendingA2dReconnectAtMs != 0 && timeReached(now, gPendingA2dReconnectAtMs)) {
        gPendingA2dReconnectAtMs = 0;
        if (gBtConnected && !gA2dConnected) {
            Serial.println("[A2DP] Reconnecting A2DP...");
            Serial.flush();
            esp_a2d_source_connect(DITOO_CLASSIC_ADDR);
            gLastA2dReconnectAttemptMs = now;
        }
    }
    if (gBtConnected && !gA2dConnected && gPendingA2dReconnectAtMs == 0 &&
        (now - gUnlockDoneMs) >= 10000u &&
        (now - gLastA2dReconnectAttemptMs) >= 15000u) {
        gLastA2dReconnectAttemptMs = now;
        Serial.println("[A2DP] Watchdog reconnecting A2DP...");
        Serial.flush();
        esp_a2d_source_connect(DITOO_CLASSIC_ADDR);
    }
    if (gA2dConnected && !gA2dAudioStarted && (gLastA2dKickMs == 0 || static_cast<int32_t>(now - gLastA2dKickMs) >= 3000)) {
        gLastA2dKickMs = now;
        esp_err_t rc = esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_CHECK_SRC_RDY);
        Serial.printf("[A2DP] watchdog check_src_rdy() -> %d\n", static_cast<int>(rc));
        Serial.flush();
    }
    if (gBtConnected && gA2dConnected && gA2dAudioStarted) {
        uint32_t cbNow = gA2dCbCount;
        if (gLastA2dCbMoveMs == 0 || cbNow != gLastA2dCbSeen) {
            gLastA2dCbSeen = cbNow;
            gLastA2dCbMoveMs = now;
            gA2dStallStage = 0;
        } else if (gA2dStallStage == 0 && (now - gLastA2dCbMoveMs) >= 12000u) {
            gA2dStallStage = 1;
            Serial.printf("[A2DP] Audio callback stalled (cb=%lu) -> kick STOP\n",
                          static_cast<unsigned long>(cbNow));
            Serial.flush();
            esp_a2d_media_ctrl(ESP_A2D_MEDIA_CTRL_STOP);
        } else if (gA2dStallStage == 1 && (now - gLastA2dCbMoveMs) >= 22000u) {
            gA2dStallStage = 2;
            Serial.printf("[A2DP] Audio still stalled (cb=%lu) -> disconnect & reconnect A2DP\n",
                          static_cast<unsigned long>(cbNow));
            Serial.flush();
            esp_a2d_source_disconnect(DITOO_CLASSIC_ADDR);
            gPendingA2dReconnectAtMs = now + 2500u;
            gLastA2dCbMoveMs = now;
        }
    } else {
        gLastA2dCbMoveMs = 0;
        gA2dStallStage = 0;
    }

    if (!gBtConnected || !SerialBT.connected()) {
        if (gBtConnected) {
            Serial.println("[BT] Classic Ditoo disconnected");
            Serial.flush();
            gBtConnected = false;
            if (!gA2dConnected) {
                gA2dAudioStarted = false;
            }
            setBtState("IDLE_WAIT");
        }
        if (gLastBtRetryMs == 0 || (now - gLastBtRetryMs) >= 4000) {
            gLastBtRetryMs = now;
            connectClassicDitoo();
        }
        delay(20);
        return;
    }

    pumpBtIncoming();
    uint32_t acksNow = gBtnParser.ackCount();
    if (acksNow != gAckWatchLastAckCount) {
        gAckWatchLastAckCount = acksNow;
        gAckWatchFramesAtLastAck = gFramesSent;
    } else if ((now - gUnlockDoneMs) >= 6000u &&
               (gFramesSent - gAckWatchFramesAtLastAck) >= 80u) {
        Serial.println("[BT] SPP ACK stall (80 frames w/o ACK) -> reconnecting Classic BT");
        Serial.flush();
        SerialBT.disconnect();
        gBtConnected = false;
        gLastBtRetryMs = 0;
        setBtState("IDLE_WAIT");
        return;
    }

    processButtons(now);

    uint32_t frameInterval = (gBurstUntilMs != 0 && timeBefore(now, gBurstUntilMs)) ? 40u : 80u;
    if (gLastFrameMs == 0 || (now - gLastFrameMs) >= frameInterval) {
        gLastFrameMs = now;
        renderAndSendFrame(now);
    }
    delay(5);
}
