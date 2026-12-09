#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <math.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include "voice_clips.h"

enum WaveType : uint8_t {
    WAVE_SILENCE = 0,
    WAVE_PULSE25,
    WAVE_SQUARE,
    WAVE_TRIANGLE,
    WAVE_SAW,
    WAVE_NOISE,
};

enum SfxId : uint8_t {
    SFX_NONE = 0,
    SFX_BOOT,
    SFX_MENU_PREV,
    SFX_MENU_NEXT,
    SFX_BLUEPRINT,
    SFX_LAUNCH,
    SFX_HOME,
    SFX_LOOP_ON,
    SFX_LOOP_OFF,
    SFX_PAUSE,
    SFX_RESUME,
    SFX_STOP_ARM,
    SFX_STOP_CONFIRM,
    SFX_DONE,
    SFX_ALARM,
    SFX_UNLOCK,
    SFX_VOL_TICK,
    SFX_COUNT,
};

enum SonifyMode : uint8_t {
    SONIFY_OFF = 0,
    SONIFY_PENTATONIC = 1,
    SONIFY_RAW_XYZ = 2,
};

inline const char *sonifyModeName(SonifyMode m) {
    switch (m) {
        case SONIFY_PENTATONIC: return "PENTATONIC";
        case SONIFY_RAW_XYZ:    return "RAW_XYZ";
        case SONIFY_OFF:
        default:                return "OFF";
    }
}

inline const char *sonifyShortName(SonifyMode m) {
    switch (m) {
        case SONIFY_PENTATONIC: return "PENT";
        case SONIFY_RAW_XYZ:    return "RAW";
        case SONIFY_OFF:
        default:                return "OFF";
    }
}

inline const char *sfxName(SfxId id) {
    switch (id) {
        case SFX_BOOT:         return "BOOT";
        case SFX_MENU_PREV:    return "MENU_PREV";
        case SFX_MENU_NEXT:    return "MENU_NEXT";
        case SFX_BLUEPRINT:    return "BLUEPRINT";
        case SFX_LAUNCH:       return "LAUNCH";
        case SFX_HOME:         return "HOME";
        case SFX_LOOP_ON:      return "LOOP_ON";
        case SFX_LOOP_OFF:     return "LOOP_OFF";
        case SFX_PAUSE:        return "PAUSE";
        case SFX_RESUME:       return "RESUME";
        case SFX_STOP_ARM:     return "STOP_ARM";
        case SFX_STOP_CONFIRM: return "STOP_CONFIRM";
        case SFX_DONE:         return "DONE";
        case SFX_ALARM:        return "ALARM";
        case SFX_UNLOCK:       return "UNLOCK";
        case SFX_VOL_TICK:     return "VOL_TICK";
        default:               return "NONE";
    }
}

struct SfxStep {
    float freqHz;
    uint16_t ms;
    WaveType wave;
    uint8_t volPct;
    float slideHzPerSec;
};

class AudioSynth {
public:
    static constexpr uint32_t SAMPLE_RATE = 44100u;

    void play(SfxId id) {
        if (id == SFX_NONE || id >= SFX_COUNT) return;
        portENTER_CRITICAL(&mux_);
        pendingPlay_ = id;
        pendingStop_ = false;
        portEXIT_CRITICAL(&mux_);
    }

    void stop() {
        portENTER_CRITICAL(&mux_);
        pendingStop_ = true;
        pendingPlay_ = SFX_NONE;
        portEXIT_CRITICAL(&mux_);
    }

    void setEnabled(bool en) {
        portENTER_CRITICAL(&mux_);
        enabled_ = en;
        if (!en) {
            pendingStop_ = true;
            pendingPlay_ = SFX_NONE;
            pendingVoiceStop_ = true;
            pendingVoiceClip_ = -1;
            sonPaintingActive_ = false;
            sonDipWater_ = false;
            sonDipPaint_ = false;
        }
        portEXIT_CRITICAL(&mux_);
    }

    bool isEnabled() const {
        return enabled_;
    }

    void setGainPct(uint8_t pct) {
        uint8_t clamped = (pct < 10u) ? 10u : (pct > 100u ? 100u : pct);
        portENTER_CRITICAL(&mux_);
        gainPct_ = clamped;
        portEXIT_CRITICAL(&mux_);
    }

    uint8_t gainPct() const {
        return gainPct_;
    }

    void setSonifyMode(SonifyMode m) {
        if (m > SONIFY_RAW_XYZ) m = SONIFY_PENTATONIC;
        portENTER_CRITICAL(&mux_);
        sonifyMode_ = m;
        portEXIT_CRITICAL(&mux_);
    }

    SonifyMode sonifyMode() const {
        return sonifyMode_;
    }

    void setSonifyGainPct(uint8_t pct) {
        uint8_t clamped = (pct < 10u) ? 10u : (pct > 100u ? 100u : pct);
        portENTER_CRITICAL(&mux_);
        sonifyGainPct_ = clamped;
        portEXIT_CRITICAL(&mux_);
    }

    uint8_t sonifyGainPct() const {
        return sonifyGainPct_;
    }

    void updateSonify(
        float wx,
        float wy,
        float wz,
        uint8_t potId,
        bool paintingActive,
        bool dippingWater,
        bool dippingPaint,
        float speedMmPerSec
    ) {
        portENTER_CRITICAL(&mux_);
        sonTargetWx_ = wx;
        sonTargetWy_ = wy;
        sonTargetWz_ = wz;
        sonPotId_ = (potId >= 1u && potId <= 5u) ? potId : 2u;
        sonPaintingActive_ = paintingActive;
        sonDipWater_ = dippingWater;
        sonDipPaint_ = dippingPaint;
        sonSpeed_ = (speedMmPerSec >= 0.0f) ? speedMmPerSec : 0.0f;
        portEXIT_CRITICAL(&mux_);
    }

    void setSonifyIdle() {
        portENTER_CRITICAL(&mux_);
        sonPaintingActive_ = false;
        sonDipWater_ = false;
        sonDipPaint_ = false;
        sonSpeed_ = 0.0f;
        portEXIT_CRITICAL(&mux_);
    }

    void triggerPotDip(uint8_t potId) {
        if (potId < 1u || potId > 5u) return;
        portENTER_CRITICAL(&mux_);
        pendingDipPot_ = potId;
        portEXIT_CRITICAL(&mux_);
    }

    void triggerHomingPulse(uint8_t step, uint8_t total) {
        if (step == 0u || total == 0u) return;
        portENTER_CRITICAL(&mux_);
        pendingHomingStep_ = step;
        pendingHomingTotal_ = total;
        portEXIT_CRITICAL(&mux_);
    }

    void playVoiceClip(uint8_t clipIdx) {
        if (clipIdx >= VOICE_CLIP_COUNT) return;
        portENTER_CRITICAL(&mux_);
        pendingVoiceClip_ = static_cast<int16_t>(clipIdx);
        pendingVoiceStop_ = false;
        lastVoiceClip_ = static_cast<int16_t>(clipIdx);
        portEXIT_CRITICAL(&mux_);
    }

    int8_t playRandomVoiceFromGroup(VoiceGroup group) {
        if (group >= VGRP_COUNT) return -1;
        uint8_t matches[VOICE_CLIP_COUNT];
        uint8_t count = 0;
        for (uint8_t i = 0; i < VOICE_CLIP_COUNT; ++i) {
            if (VOICE_CLIPS[i].group == group) {
                matches[count++] = i;
            }
        }
        if (count == 0) return -1;

        uint8_t pick = static_cast<uint8_t>(esp_random() % count);
        uint8_t chosen = matches[pick];
        if (count > 1u && static_cast<int16_t>(chosen) == lastGroupClip_[group]) {
            chosen = matches[(pick + 1u) % count];
        }
        lastGroupClip_[group] = static_cast<int16_t>(chosen);
        playVoiceClip(chosen);
        return static_cast<int8_t>(chosen);
    }

    int8_t playRandomVoiceAny() {
        if (VOICE_CLIP_COUNT == 0u) return -1;
        uint8_t chosen = static_cast<uint8_t>(esp_random() % VOICE_CLIP_COUNT);
        if (VOICE_CLIP_COUNT > 1u && static_cast<int16_t>(chosen) == lastVoiceClip_) {
            chosen = (chosen + 1u) % VOICE_CLIP_COUNT;
        }
        playVoiceClip(chosen);
        return static_cast<int8_t>(chosen);
    }

    void stopVoice() {
        portENTER_CRITICAL(&mux_);
        pendingVoiceStop_ = true;
        pendingVoiceClip_ = -1;
        portEXIT_CRITICAL(&mux_);
    }

    void setVoiceEnabled(bool en) {
        portENTER_CRITICAL(&mux_);
        voiceEnabled_ = en;
        if (!en) {
            pendingVoiceStop_ = true;
            pendingVoiceClip_ = -1;
        }
        portEXIT_CRITICAL(&mux_);
    }

    bool isVoiceEnabled() const {
        return voiceEnabled_;
    }

    void setVoiceGainPct(uint8_t pct) {
        uint8_t clamped = (pct < 10u) ? 10u : (pct > 100u ? 100u : pct);
        portENTER_CRITICAL(&mux_);
        voiceGainPct_ = clamped;
        portEXIT_CRITICAL(&mux_);
    }

    uint8_t voiceGainPct() const {
        return voiceGainPct_;
    }

    bool isVoicePlaying() const {
        return voiceActive_;
    }

    // Lock-safe, zero-heap 44.1 kHz 16-bit interleaved stereo PCM generator for A2DP source.
    int32_t render(uint8_t *buf, int32_t len) {
        if (!buf || len <= 0) {
            return 0;
        }

        // Snapshot control commands cleanly under minimal spinlock.
        SfxId startSfx = SFX_NONE;
        bool doStop = false;
        bool en = true;
        uint8_t gain = 65;

        SonifyMode sMode = SONIFY_PENTATONIC;
        uint8_t sGain = 55;
        float sWx = 0.0f;
        float sWy = 0.0f;
        float sWz = 10.0f;
        uint8_t sPot = 2u;
        bool sPaint = false;
        bool sDipWater = false;
        bool sDipPaint = false;
        float sSpeed = 0.0f;
        uint8_t dipPotEvt = 0u;
        uint8_t homeStepEvt = 0u;
        uint8_t homeTotalEvt = 0u;
        int16_t vStartClip = -1;
        bool vStop = false;
        bool vEn = true;
        uint8_t vGain = 85;

        portENTER_CRITICAL(&mux_);
        startSfx = pendingPlay_;
        pendingPlay_ = SFX_NONE;
        doStop = pendingStop_;
        pendingStop_ = false;
        en = enabled_;
        gain = gainPct_;

        sMode = sonifyMode_;
        sGain = sonifyGainPct_;
        sWx = sonTargetWx_;
        sWy = sonTargetWy_;
        sWz = sonTargetWz_;
        sPot = sonPotId_;
        sPaint = sonPaintingActive_;
        sDipWater = sonDipWater_;
        sDipPaint = sonDipPaint_;
        sSpeed = sonSpeed_;
        dipPotEvt = pendingDipPot_;
        pendingDipPot_ = 0u;
        homeStepEvt = pendingHomingStep_;
        homeTotalEvt = pendingHomingTotal_;
        pendingHomingStep_ = 0u;

        vStartClip = pendingVoiceClip_;
        pendingVoiceClip_ = -1;
        vStop = pendingVoiceStop_;
        pendingVoiceStop_ = false;
        vEn = voiceEnabled_;
        vGain = voiceGainPct_;
        portEXIT_CRITICAL(&mux_);

        if (doStop || !en) {
            activeSfx_ = SFX_NONE;
            activeSteps_ = nullptr;
            activeStepCount_ = 0;
            stepIdx_ = 0;
            stepSample_ = 0;
            stepTotalSamples_ = 0;
            transActive_ = false;
            voiceActive_ = false;
        }
        if (vStop || !vEn) {
            voiceActive_ = false;
        }

        if (en && startSfx != SFX_NONE) {
            beginSfx(startSfx);
        }

        if (en && sMode != SONIFY_OFF) {
            if (dipPotEvt >= 1u && dipPotEvt <= 5u) {
                startPotDipChime(dipPotEvt);
            } else if (homeStepEvt > 0u && homeTotalEvt > 0u) {
                startHomingPing(homeStepEvt, homeTotalEvt);
            }
        }

        if (en && vEn && vStartClip >= 0 && vStartClip < VOICE_CLIP_COUNT) {
            beginVoiceClip(static_cast<uint8_t>(vStartClip));
        }

        const int32_t totalFrames = len / 4;
        const int32_t tailBytes = len - (totalFrames * 4);
        int16_t *out = reinterpret_cast<int16_t *>(buf);

        const int32_t masterScaleQ8 = (static_cast<int32_t>(gain) * 9000 * 256) / (100 * 32768);
        const int32_t sonGainQ8 = (static_cast<int32_t>(sGain) * 7500 * 256) / (100 * 32768);
        const int32_t voiceScaleQ8 = (static_cast<int32_t>(vGain) * 18000 * 256) / (100 * 32768);

        for (int32_t f = 0; f < totalFrames; ++f) {
            // ------------------------------------------------------------
            // 1) Option 1 UI SFX Voice
            // ------------------------------------------------------------
            int32_t sfxRaw = 0;
            bool sfxPlaying = false;

            if (en && activeSfx_ != SFX_NONE && activeSteps_ != nullptr) {
                if (stepSample_ >= stepTotalSamples_) {
                    advanceStep();
                }

                if (activeSfx_ != SFX_NONE && activeSteps_ != nullptr) {
                    sfxPlaying = true;
                    const SfxStep &st = activeSteps_[stepIdx_];
                    if (st.wave != WAVE_SILENCE && st.freqHz > 1.0f && st.volPct > 0) {
                        if ((stepSample_ & 31u) == 0u) {
                            if (st.slideHzPerSec != 0.0f && stepSample_ > 0) {
                                curFreq_ += st.slideHzPerSec * (32.0f / static_cast<float>(SAMPLE_RATE));
                                if (curFreq_ < 40.0f) curFreq_ = 40.0f;
                                if (curFreq_ > 8000.0f) curFreq_ = 8000.0f;
                            }
                            phaseInc_ = static_cast<uint32_t>(curFreq_ * 97391.548f);
                            noiseDiv_ = static_cast<uint32_t>(static_cast<float>(SAMPLE_RATE) / curFreq_);
                            if (noiseDiv_ < 1u) noiseDiv_ = 1u;
                        }

                        sfxRaw = sampleOsc(st.wave);

                        int32_t envQ8 = 256;
                        static constexpr uint32_t ATTACK_SAMPLES = (SAMPLE_RATE * 3u) / 1000u;
                        if (stepSample_ < ATTACK_SAMPLES) {
                            envQ8 = static_cast<int32_t>((stepSample_ * 256u) / ATTACK_SAMPLES);
                        } else {
                            uint32_t rem = stepTotalSamples_ - stepSample_;
                            uint32_t relWin = stepTotalSamples_ / 3u;
                            if (relWin > 660u) relWin = 660u;
                            if (relWin > 0 && rem < relWin) {
                                bool lastStep = (stepIdx_ + 1u >= activeStepCount_) ||
                                                (activeSteps_[stepIdx_ + 1u].wave == WAVE_SILENCE);
                                int32_t floorQ8 = lastStep ? 0 : 96;
                                envQ8 = floorQ8 + static_cast<int32_t>(((256 - floorQ8) * rem) / relWin);
                            }
                        }

                        sfxRaw = (sfxRaw * envQ8) >> 8;
                        sfxRaw = (sfxRaw * static_cast<int32_t>(st.volPct)) / 100;
                        sfxRaw = (sfxRaw * masterScaleQ8) >> 8;
                    }
                    ++stepSample_;
                }
            }

            lp_ += (sfxRaw - lp_) >> 2;
            int32_t sfxOut = lp_;

            // ------------------------------------------------------------
            // 2) Option 2 Live Brushograph Sonification Voice
            // ------------------------------------------------------------
            int32_t sonRaw = 0;
            if ((sonCtrlCount_ & 31u) == 0u) {
                updateSonifyControl(en, sMode, sWx, sWy, sWz, sPot, sPaint, sDipWater, sDipPaint, sSpeed);
            }
            ++sonCtrlCount_;

            if (en && sMode != SONIFY_OFF && sonAmp_ > 0.002f) {
                sonRaw = renderSonifySample(sMode, sPot, sDipWater);
                int32_t ampQ8 = static_cast<int32_t>(sonAmp_ * 256.0f);
                sonRaw = (sonRaw * ampQ8) >> 8;
                sonRaw = (sonRaw * sonGainQ8) >> 8;
            } else {
                sonPhase_ += sonPhaseInc_;
                sonHarmPhase_ += sonHarmInc_;
            }

            sonLp_ += (sonRaw - sonLp_) >> sonLpfShift_;
            int32_t sonOut = sonLp_;

            // Dedicated pot-dip / homing transient chime
            int32_t transOut = 0;
            if (en && sMode != SONIFY_OFF && transActive_) {
                transOut = renderTransientSample();
                transOut = (transOut * sonGainQ8) >> 8;
            }

            // ------------------------------------------------------------
            // 3) Embedded IMA-ADPCM Multilingual Voice Clips (11025 Hz -> 44100 Hz)
            // ------------------------------------------------------------
            int32_t voiceOut = 0;
            bool voicePlaying = false;
            if (en && vEn && voiceActive_) {
                voicePlaying = true;
                voiceOut = renderVoiceSample(voiceScaleQ8);
            }

            // Duck continuous sonification beneath Voice (25%) or Option 1 UI SFX (50%)
            if (voicePlaying) {
                sonOut >>= 2;
            } else if (sfxPlaying) {
                sonOut >>= 1;
            }

            int32_t s = sfxOut + sonOut + transOut + voiceOut;
            if (s > 32767) s = 32767;
            if (s < -32767) s = -32767;

            int16_t s16 = static_cast<int16_t>(s);
            out[f * 2]     = s16;
            out[f * 2 + 1] = s16;
        }

        if (tailBytes > 0) {
            memset(buf + (totalFrames * 4), 0, static_cast<size_t>(tailBytes));
        }

        return len;
    }

private:
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;

    // Shared enable & Option 1 SFX state
    volatile bool enabled_ = true;
    volatile uint8_t gainPct_ = 65;
    volatile SfxId pendingPlay_ = SFX_NONE;
    volatile bool pendingStop_ = false;

    SfxId activeSfx_ = SFX_NONE;
    const SfxStep *activeSteps_ = nullptr;
    uint8_t activeStepCount_ = 0;
    uint8_t stepIdx_ = 0;
    uint32_t stepSample_ = 0;
    uint32_t stepTotalSamples_ = 0;

    uint32_t phase_ = 0;
    uint32_t phaseInc_ = 0;
    float curFreq_ = 440.0f;
    uint16_t lfsr_ = 0xACE1u;
    uint32_t noiseCount_ = 0;
    uint32_t noiseDiv_ = 40;
    int32_t lp_ = 0;

    // Option 2 Sonification control snapshot
    volatile SonifyMode sonifyMode_ = SONIFY_PENTATONIC;
    volatile uint8_t sonifyGainPct_ = 55;
    float sonTargetWx_ = 0.0f;
    float sonTargetWy_ = 0.0f;
    float sonTargetWz_ = 10.0f;
    uint8_t sonPotId_ = 2u;
    bool sonPaintingActive_ = false;
    bool sonDipWater_ = false;
    bool sonDipPaint_ = false;
    float sonSpeed_ = 0.0f;
    uint8_t pendingDipPot_ = 0u;
    uint8_t pendingHomingStep_ = 0u;
    uint8_t pendingHomingTotal_ = 0u;

    // Option 2 audio-thread DSP state
    uint32_t sonCtrlCount_ = 0;
    float sonCurFreq_ = 293.66f;
    float sonAmp_ = 0.0f;
    float sonYNorm_ = 0.5f;
    float sonSpeedNorm_ = 0.0f;
    bool sonBrushDown_ = false;
    float sonVibratoPhase_ = 0.0f;
    uint32_t sonPhase_ = 0;
    uint32_t sonPhaseInc_ = 0;
    uint32_t sonHarmPhase_ = 0;
    uint32_t sonHarmInc_ = 0;
    uint16_t sonLfsr_ = 0xBEEFu;
    uint32_t sonNoiseDivCount_ = 0;
    int32_t sonNoiseHold_ = 0;
    int32_t sonLp_ = 0;
    uint8_t sonLpfShift_ = 2;

    // Water bubble generator
    uint32_t bubbleTimer_ = 0;
    uint32_t bubbleSample_ = 0;
    uint32_t bubbleTotal_ = 0;
    uint32_t bubblePhase_ = 0;

    // Dedicated pot-dip / homing transient voice
    bool transActive_ = false;
    uint8_t transStepCount_ = 0;
    uint8_t transStepIdx_ = 0;
    float transFreqs_[2] = {440.0f, 659.25f};
    uint32_t transDurs_[2] = {3000u, 4000u};
    uint32_t transSample_ = 0;
    uint32_t transPhase_ = 0;
    uint32_t transPhaseInc_ = 0;

    // Embedded 11025 Hz 4-bit IMA-ADPCM Voice Playback state
    volatile bool voiceEnabled_ = true;
    volatile uint8_t voiceGainPct_ = 85;
    volatile int16_t pendingVoiceClip_ = -1;
    volatile bool pendingVoiceStop_ = false;
    int16_t lastVoiceClip_ = -1;
    int16_t lastGroupClip_[VGRP_COUNT] = {-1, -1, -1, -1, -1, -1, -1, -1};

    volatile bool voiceActive_ = false;
    uint8_t voiceClipIdx_ = 0;
    uint32_t voiceSampleIdx_ = 0;
    uint8_t voiceSubIdx_ = 0;
    int32_t voicePred_ = 0;
    int32_t voiceStepIdx_ = 0;
    int32_t voicePrevDec_ = 0;
    int32_t voiceCurDec_ = 0;

    void beginVoiceClip(uint8_t idx) {
        if (idx >= VOICE_CLIP_COUNT || VOICE_CLIPS[idx].sampleCount == 0u) {
            voiceActive_ = false;
            return;
        }
        voiceClipIdx_ = idx;
        voiceSampleIdx_ = 0u;
        voiceSubIdx_ = 0u;
        voicePred_ = 0;
        voiceStepIdx_ = 0;
        voicePrevDec_ = 0;
        voiceCurDec_ = decodeImaSample(0u);
        voiceActive_ = true;
    }

    int32_t decodeImaSample(uint32_t sampIdx) {
        static const int8_t IMA_IDX[16] = {
            -1, -1, -1, -1, 2, 4, 6, 8,
            -1, -1, -1, -1, 2, 4, 6, 8,
        };
        static const int16_t IMA_STEP[89] = {
            7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
            19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
            50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
            130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
            337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
            876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
            2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
            5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
            15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
        };

        const VoiceClipMeta &meta = VOICE_CLIPS[voiceClipIdx_];
        uint32_t bytePos = sampIdx >> 1;
        if (bytePos >= meta.byteLen) return voicePred_;

        uint8_t packed = meta.data[bytePos];
        uint8_t nibble = (sampIdx & 1u) ? ((packed >> 4) & 0x0Fu) : (packed & 0x0Fu);

        int32_t step = IMA_STEP[voiceStepIdx_];
        int32_t diffq = step >> 3;
        if (nibble & 4u) diffq += step;
        if (nibble & 2u) diffq += step >> 1;
        if (nibble & 1u) diffq += step >> 2;

        if (nibble & 8u) voicePred_ -= diffq;
        else             voicePred_ += diffq;

        if (voicePred_ > 32767) voicePred_ = 32767;
        else if (voicePred_ < -32768) voicePred_ = -32768;

        voiceStepIdx_ += IMA_IDX[nibble];
        if (voiceStepIdx_ < 0) voiceStepIdx_ = 0;
        else if (voiceStepIdx_ > 88) voiceStepIdx_ = 88;

        return voicePred_;
    }

    int32_t renderVoiceSample(int32_t voiceScaleQ8) {
        const VoiceClipMeta &meta = VOICE_CLIPS[voiceClipIdx_];
        if (voiceSampleIdx_ >= meta.sampleCount) {
            voiceActive_ = false;
            return 0;
        }

        int32_t interp = voicePrevDec_ +
                         ((voiceCurDec_ - voicePrevDec_) * static_cast<int32_t>(voiceSubIdx_ + 1u)) / 4;

        // 4 ms linear fade-in / fade-out (44 samples at 11025 Hz)
        static constexpr uint32_t FADE_SAMP = 44u;
        int32_t envQ8 = 256;
        uint32_t rem = meta.sampleCount - voiceSampleIdx_;
        if (voiceSampleIdx_ < FADE_SAMP) {
            envQ8 = static_cast<int32_t>((voiceSampleIdx_ * 256u) / FADE_SAMP);
        } else if (rem < FADE_SAMP) {
            envQ8 = static_cast<int32_t>((rem * 256u) / FADE_SAMP);
        }

        int32_t out = (interp * envQ8) >> 8;
        out = (out * voiceScaleQ8) >> 8;

        ++voiceSubIdx_;
        if (voiceSubIdx_ >= 4u) {
            voiceSubIdx_ = 0u;
            ++voiceSampleIdx_;
            if (voiceSampleIdx_ >= meta.sampleCount) {
                voiceActive_ = false;
            } else {
                voicePrevDec_ = voiceCurDec_;
                voiceCurDec_ = decodeImaSample(voiceSampleIdx_);
            }
        }
        return out;
    }

    static float clampf(float v, float lo, float hi) {
        if (v < lo) return lo;
        if (v > hi) return hi;
        return v;
    }

    static int32_t triFromPhase(uint32_t ph) {
        uint32_t top = ph >> 16;
        if (top < 32768u) {
            return static_cast<int32_t>(top) * 2 - 32768;
        }
        return 98303 - static_cast<int32_t>(top) * 2;
    }

    static int32_t pulse25FromPhase(uint32_t ph) {
        return ((ph >> 24) < 64u) ? 27000 : -9000;
    }

    void startPotDipChime(uint8_t potId) {
        // Root + Fifth matching each pot's harmonic palette
        static const float CHIMES[5][2] = {
            {659.25f, 987.77f},  // 1 WATER: E5 -> B5
            {293.66f, 440.00f},  // 2 C1 Red: D4 -> A4
            {392.00f, 587.33f},  // 3 C2 Green: G4 -> D5
            {261.63f, 392.00f},  // 4 C3 Blue: C4 -> G4
            {440.00f, 659.25f},  // 5 C4 Magenta: A4 -> E5
        };
        uint8_t idx = (potId >= 1u && potId <= 5u) ? (potId - 1u) : 1u;
        transFreqs_[0] = CHIMES[idx][0];
        transFreqs_[1] = CHIMES[idx][1];
        transDurs_[0] = (SAMPLE_RATE * 65u) / 1000u;
        transDurs_[1] = (SAMPLE_RATE * 95u) / 1000u;
        transStepCount_ = 2u;
        transStepIdx_ = 0u;
        transSample_ = 0u;
        transPhase_ = 0u;
        transPhaseInc_ = static_cast<uint32_t>(transFreqs_[0] * 97391.548f);
        transActive_ = true;
    }

    void startHomingPing(uint8_t step, uint8_t total) {
        float frac = clampf(static_cast<float>(step) / static_cast<float>(total), 0.0f, 1.0f);
        float freq = 260.0f + frac * 260.0f;
        transFreqs_[0] = freq;
        transDurs_[0] = (SAMPLE_RATE * 68u) / 1000u;
        transStepCount_ = 1u;
        transStepIdx_ = 0u;
        transSample_ = 0u;
        transPhase_ = 0u;
        transPhaseInc_ = static_cast<uint32_t>(freq * 97391.548f);
        transActive_ = true;
    }

    int32_t renderTransientSample() {
        if (!transActive_ || transStepIdx_ >= transStepCount_) {
            transActive_ = false;
            return 0;
        }
        uint32_t dur = transDurs_[transStepIdx_];
        if (transSample_ >= dur) {
            ++transStepIdx_;
            if (transStepIdx_ >= transStepCount_) {
                transActive_ = false;
                return 0;
            }
            transSample_ = 0u;
            transPhaseInc_ = static_cast<uint32_t>(transFreqs_[transStepIdx_] * 97391.548f);
            dur = transDurs_[transStepIdx_];
        }

        transPhase_ += transPhaseInc_;
        int32_t osc = triFromPhase(transPhase_);

        int32_t envQ8 = 256;
        static constexpr uint32_t ATT = 120u;
        if (transSample_ < ATT) {
            envQ8 = static_cast<int32_t>((transSample_ * 256u) / ATT);
        } else {
            uint32_t rem = dur - transSample_;
            envQ8 = static_cast<int32_t>((rem * 256u) / (dur > ATT ? (dur - ATT) : 1u));
        }
        ++transSample_;
        return (osc * envQ8) >> 8;
    }

    void updateSonifyControl(
        bool en,
        SonifyMode mode,
        float wx,
        float wy,
        float wz,
        uint8_t potId,
        bool paintingActive,
        bool dipWater,
        bool dipPaint,
        float speed
    ) {
        if (!en || mode == SONIFY_OFF) {
            sonAmp_ += (0.0f - sonAmp_) * 0.06f;
            sonBrushDown_ = false;
            return;
        }

        static const float POT_SCALES[5][8] = {
            // 1 WATER (Crystal bright)
            {587.33f, 659.25f, 783.99f, 880.00f, 1046.50f, 1174.66f, 1318.51f, 1567.98f},
            // 2 C1 Red (D-minor pentatonic)
            {293.66f, 349.23f, 392.00f, 440.00f, 523.25f, 587.33f, 698.46f, 880.00f},
            // 3 C2 Green (G-major pentatonic)
            {392.00f, 440.00f, 493.88f, 587.33f, 659.25f, 783.99f, 880.00f, 987.77f},
            // 4 C3 Blue (C-Lydian)
            {261.63f, 293.66f, 329.63f, 369.99f, 392.00f, 440.00f, 493.88f, 523.25f},
            // 5 C4 Magenta (A-minor high)
            {440.00f, 523.25f, 587.33f, 659.25f, 783.99f, 880.00f, 1046.50f, 1318.51f},
        };

        float xNorm = clampf(wx / 64.0f, 0.0f, 1.0f);
        float yNorm = clampf((wy - 15.5f) / 89.5f, 0.0f, 1.0f);
        sonYNorm_ = yNorm;
        sonSpeedNorm_ = clampf(speed / 30.0f, 0.0f, 1.0f);

        bool brushDown = paintingActive && (wy >= 15.5f) && (wz <= 2.5f);
        sonBrushDown_ = brushDown;

        uint8_t potIdx = (potId >= 1u && potId <= 5u) ? (potId - 1u) : 1u;
        float targetFreq = 293.66f;
        float harmRatio = 1.5f;

        if (mode == SONIFY_PENTATONIC) {
            int noteIdx = static_cast<int>(xNorm * 7.99f);
            if (noteIdx < 0) noteIdx = 0;
            if (noteIdx > 7) noteIdx = 7;
            targetFreq = POT_SCALES[potIdx][noteIdx];

            switch (potId) {
                case 2u: harmRatio = 0.5f; break;  // Warm sub
                case 3u: harmRatio = 1.5f; break;  // Fifth shimmer
                case 4u: harmRatio = 1.5f; break;  // Liquid fifth + vibrato
                case 5u: harmRatio = 2.0f; break;  // Bright octave
                case 1u:
                default: harmRatio = 1.5f; break;
            }
            sonCurFreq_ += (targetFreq - sonCurFreq_) * 0.03f;
        } else {
            // SONIFY_RAW_XYZ
            targetFreq = 220.0f + xNorm * 660.0f;
            harmRatio = 1.0f + 0.5f * yNorm;
            sonCurFreq_ += (targetFreq - sonCurFreq_) * 0.08f;
        }

        // Gentle 5 Hz vibrato for Blue pot (C3) or subtle shimmer
        float freqOut = sonCurFreq_;
        if (mode == SONIFY_PENTATONIC && potId == 4u) {
            sonVibratoPhase_ += 5.0f * (32.0f / static_cast<float>(SAMPLE_RATE));
            if (sonVibratoPhase_ >= 1.0f) sonVibratoPhase_ -= 1.0f;
            freqOut *= (1.0f + 0.006f * sinf(sonVibratoPhase_ * 6.2831853f));
        }

        sonPhaseInc_ = static_cast<uint32_t>(freqOut * 97391.548f);
        sonHarmInc_ = static_cast<uint32_t>((freqOut * harmRatio) * 97391.548f);

        // Brightness filter shift tracks Y position (low Y = warmer >>3, high Y = brighter >>1)
        sonLpfShift_ = (yNorm > 0.68f) ? 1u : ((yNorm > 0.30f) ? 2u : 3u);

        float targetAmp = 0.0f;
        if (dipWater) {
            targetAmp = 0.55f;
            sonLpfShift_ = 2u;
        } else if (brushDown) {
            float press = clampf(1.0f - (wz / 3.0f), 0.15f, 1.0f);
            targetAmp = press * (0.35f + 0.65f * sonSpeedNorm_);
        } else if (dipPaint) {
            targetAmp = 0.18f;
        }

        float slew = (targetAmp > sonAmp_) ? 0.04f : 0.004f;
        sonAmp_ += (targetAmp - sonAmp_) * slew;
    }

    int32_t stepSonNoise(uint32_t div) {
        if (++sonNoiseDivCount_ >= div) {
            sonNoiseDivCount_ = 0;
            if (sonLfsr_ & 1u) sonLfsr_ = (sonLfsr_ >> 1) ^ 0xB400u;
            else               sonLfsr_ >>= 1;
            if (sonLfsr_ == 0u) sonLfsr_ = 0xBEEFu;
            sonNoiseHold_ = (sonLfsr_ & 1u) ? 20000 : -20000;
        }
        return sonNoiseHold_;
    }

    int32_t renderSonifySample(SonifyMode mode, uint8_t potId, bool dipWater) {
        sonPhase_ += sonPhaseInc_;
        sonHarmPhase_ += sonHarmInc_;

        if (dipWater) {
            // Soft filtered water-wash noise + upward bubble droplets every ~150 ms
            int32_t wash = stepSonNoise(18u) >> 1;
            int32_t shimmer = triFromPhase(sonPhase_) >> 2;

            if (bubbleTotal_ == 0u) {
                ++bubbleTimer_;
                if (bubbleTimer_ >= 6615u) {
                    bubbleTimer_ = 0u;
                    bubbleSample_ = 0u;
                    bubbleTotal_ = (SAMPLE_RATE * 65u) / 1000u;  // 65 ms droplet
                    bubblePhase_ = 0u;
                }
            }

            int32_t bubble = 0;
            if (bubbleTotal_ > 0u) {
                float frac = static_cast<float>(bubbleSample_) / static_cast<float>(bubbleTotal_);
                float bFreq = 550.0f + frac * 600.0f;
                bubblePhase_ += static_cast<uint32_t>(bFreq * 97391.548f);
                int32_t osc = triFromPhase(bubblePhase_);
                int32_t envQ8 = static_cast<int32_t>(sinf(frac * 3.1415926f) * 256.0f);
                bubble = ((osc * envQ8) >> 9);
                ++bubbleSample_;
                if (bubbleSample_ >= bubbleTotal_) {
                    bubbleTotal_ = 0u;
                }
            }

            return (wash + shimmer + bubble);
        }

        bubbleTotal_ = 0u;
        bubbleTimer_ = 0u;

        int32_t mainOsc = 0;
        int32_t harmOsc = 0;
        if (mode == SONIFY_PENTATONIC) {
            if (potId == 5u) {
                mainOsc = pulse25FromPhase(sonPhase_);
                harmOsc = triFromPhase(sonHarmPhase_);
            } else if (potId == 2u) {
                mainOsc = triFromPhase(sonPhase_);
                harmOsc = pulse25FromPhase(sonHarmPhase_);
            } else {
                mainOsc = triFromPhase(sonPhase_);
                harmOsc = triFromPhase(sonHarmPhase_);
            }
        } else {
            mainOsc = triFromPhase(sonPhase_);
            harmOsc = pulse25FromPhase(sonHarmPhase_);
        }

        int32_t harmDepthQ8 = static_cast<int32_t>((0.22f + 0.35f * sonYNorm_) * 256.0f);
        int32_t out = ((mainOsc * 192) >> 8) + ((harmOsc * harmDepthQ8) >> 8);

        // Subtle bristle friction texture proportional to XY painting speed
        if (sonBrushDown_ && sonSpeedNorm_ > 0.05f) {
            int32_t fric = stepSonNoise(24u);
            int32_t fricQ8 = static_cast<int32_t>(sonSpeedNorm_ * 0.18f * 256.0f);
            out += (fric * fricQ8) >> 8;
        }

        return out;
    }

    static void lookupPattern(SfxId id, const SfxStep *&steps, uint8_t &count) {
        static const SfxStep PAT_BOOT[] = {
            {523.25f,  95, WAVE_PULSE25,  85,   0.0f},  // C5
            {659.25f,  95, WAVE_PULSE25,  90,   0.0f},  // E5
            {783.99f,  95, WAVE_PULSE25,  95,   0.0f},  // G5
            {1046.50f, 145, WAVE_PULSE25, 100,  0.0f},  // C6
        };
        static const SfxStep PAT_PREV[] = {
            {783.99f, 32, WAVE_PULSE25, 80, -300.0f},
            {659.25f, 35, WAVE_PULSE25, 75,    0.0f},
        };
        static const SfxStep PAT_NEXT[] = {
            {659.25f, 32, WAVE_PULSE25, 75, +300.0f},
            {880.00f, 35, WAVE_PULSE25, 85,    0.0f},
        };
        static const SfxStep PAT_BLUEPRINT[] = {
            {1046.50f, 55, WAVE_TRIANGLE, 95, 0.0f},
            {1567.98f, 68, WAVE_TRIANGLE, 90, 0.0f},
        };
        static const SfxStep PAT_LAUNCH[] = {
            {659.25f,   75, WAVE_PULSE25,  90, 0.0f},  // E5
            {783.99f,   75, WAVE_PULSE25,  95, 0.0f},  // G5
            {987.77f,   75, WAVE_PULSE25,  95, 0.0f},  // B5
            {1318.51f, 140, WAVE_PULSE25, 100, 0.0f},  // E6
        };
        static const SfxStep PAT_HOME[] = {
            {880.00f,  80, WAVE_TRIANGLE, 95, 0.0f},  // A5
            {659.25f,  80, WAVE_TRIANGLE, 90, 0.0f},  // E5
            {523.25f, 105, WAVE_TRIANGLE, 90, 0.0f},  // C5
        };
        static const SfxStep PAT_LOOP_ON[] = {
            {523.25f, 70, WAVE_PULSE25, 85, 0.0f},
            {783.99f, 95, WAVE_PULSE25, 95, 0.0f},
        };
        static const SfxStep PAT_LOOP_OFF[] = {
            {783.99f, 70, WAVE_TRIANGLE, 90, 0.0f},
            {523.25f, 95, WAVE_TRIANGLE, 80, 0.0f},
        };
        static const SfxStep PAT_PAUSE[] = {
            {1318.51f, 50, WAVE_PULSE25, 90, 0.0f},
            {1046.50f, 50, WAVE_PULSE25, 85, 0.0f},
            {1318.51f, 50, WAVE_PULSE25, 90, 0.0f},
            {1046.50f, 65, WAVE_PULSE25, 85, 0.0f},
        };
        static const SfxStep PAT_RESUME[] = {
            {523.25f, 55, WAVE_PULSE25, 85, 0.0f},
            {659.25f, 55, WAVE_PULSE25, 90, 0.0f},
            {783.99f, 85, WAVE_PULSE25, 95, 0.0f},
        };
        static const SfxStep PAT_STOP_ARM[] = {
            {880.00f, 70, WAVE_SQUARE,  85, 0.0f},
            {0.0f,    45, WAVE_SILENCE,  0, 0.0f},
            {880.00f, 85, WAVE_SQUARE,  90, 0.0f},
        };
        static const SfxStep PAT_STOP_CONFIRM[] = {
            {698.46f,  95, WAVE_SAW, 85, -350.0f},  // F5
            {587.33f,  95, WAVE_SAW, 85, -350.0f},  // D5
            {440.00f, 130, WAVE_SAW, 80, -400.0f},  // A4
        };
        static const SfxStep PAT_DONE[] = {
            {523.25f,   85, WAVE_PULSE25,  85, 0.0f},  // C5
            {659.25f,   85, WAVE_PULSE25,  90, 0.0f},  // E5
            {783.99f,   85, WAVE_PULSE25,  95, 0.0f},  // G5
            {1046.50f, 115, WAVE_PULSE25, 100, 0.0f},  // C6
            {783.99f,   80, WAVE_PULSE25,  90, 0.0f},  // G5
            {1046.50f, 175, WAVE_PULSE25, 100, 0.0f},  // C6
        };
        static const SfxStep PAT_ALARM[] = {
            {220.00f, 100, WAVE_SAW, 90, 0.0f},
            {329.63f, 105, WAVE_SAW, 90, 0.0f},
            {220.00f, 100, WAVE_SAW, 90, 0.0f},
            {329.63f, 115, WAVE_SAW, 90, 0.0f},
        };
        static const SfxStep PAT_UNLOCK[] = {
            {587.33f, 65, WAVE_TRIANGLE, 90, 0.0f},
            {880.00f, 85, WAVE_TRIANGLE, 95, 0.0f},
        };
        static const SfxStep PAT_VOL_TICK[] = {
            {1046.50f, 30, WAVE_TRIANGLE, 75, 0.0f},
        };

        switch (id) {
            case SFX_BOOT:         steps = PAT_BOOT;         count = sizeof(PAT_BOOT) / sizeof(PAT_BOOT[0]); break;
            case SFX_MENU_PREV:    steps = PAT_PREV;         count = sizeof(PAT_PREV) / sizeof(PAT_PREV[0]); break;
            case SFX_MENU_NEXT:    steps = PAT_NEXT;         count = sizeof(PAT_NEXT) / sizeof(PAT_NEXT[0]); break;
            case SFX_BLUEPRINT:    steps = PAT_BLUEPRINT;    count = sizeof(PAT_BLUEPRINT) / sizeof(PAT_BLUEPRINT[0]); break;
            case SFX_LAUNCH:       steps = PAT_LAUNCH;       count = sizeof(PAT_LAUNCH) / sizeof(PAT_LAUNCH[0]); break;
            case SFX_HOME:         steps = PAT_HOME;         count = sizeof(PAT_HOME) / sizeof(PAT_HOME[0]); break;
            case SFX_LOOP_ON:      steps = PAT_LOOP_ON;      count = sizeof(PAT_LOOP_ON) / sizeof(PAT_LOOP_ON[0]); break;
            case SFX_LOOP_OFF:     steps = PAT_LOOP_OFF;     count = sizeof(PAT_LOOP_OFF) / sizeof(PAT_LOOP_OFF[0]); break;
            case SFX_PAUSE:        steps = PAT_PAUSE;        count = sizeof(PAT_PAUSE) / sizeof(PAT_PAUSE[0]); break;
            case SFX_RESUME:       steps = PAT_RESUME;       count = sizeof(PAT_RESUME) / sizeof(PAT_RESUME[0]); break;
            case SFX_STOP_ARM:     steps = PAT_STOP_ARM;     count = sizeof(PAT_STOP_ARM) / sizeof(PAT_STOP_ARM[0]); break;
            case SFX_STOP_CONFIRM: steps = PAT_STOP_CONFIRM; count = sizeof(PAT_STOP_CONFIRM) / sizeof(PAT_STOP_CONFIRM[0]); break;
            case SFX_DONE:         steps = PAT_DONE;         count = sizeof(PAT_DONE) / sizeof(PAT_DONE[0]); break;
            case SFX_ALARM:        steps = PAT_ALARM;        count = sizeof(PAT_ALARM) / sizeof(PAT_ALARM[0]); break;
            case SFX_UNLOCK:       steps = PAT_UNLOCK;       count = sizeof(PAT_UNLOCK) / sizeof(PAT_UNLOCK[0]); break;
            case SFX_VOL_TICK:     steps = PAT_VOL_TICK;     count = sizeof(PAT_VOL_TICK) / sizeof(PAT_VOL_TICK[0]); break;
            default:               steps = nullptr;          count = 0; break;
        }
    }

    void beginSfx(SfxId id) {
        const SfxStep *steps = nullptr;
        uint8_t count = 0;
        lookupPattern(id, steps, count);
        if (!steps || count == 0) {
            activeSfx_ = SFX_NONE;
            activeSteps_ = nullptr;
            activeStepCount_ = 0;
            return;
        }
        activeSfx_ = id;
        activeSteps_ = steps;
        activeStepCount_ = count;
        stepIdx_ = 0;
        loadStep(0);
    }

    void loadStep(uint8_t idx) {
        const SfxStep &st = activeSteps_[idx];
        stepSample_ = 0;
        stepTotalSamples_ = (static_cast<uint32_t>(st.ms) * SAMPLE_RATE) / 1000u;
        if (stepTotalSamples_ == 0) stepTotalSamples_ = 1u;
        curFreq_ = st.freqHz;
        phaseInc_ = (curFreq_ > 1.0f) ? static_cast<uint32_t>(curFreq_ * 97391.548f) : 0u;
        noiseDiv_ = (curFreq_ > 1.0f) ? static_cast<uint32_t>(static_cast<float>(SAMPLE_RATE) / curFreq_) : 40u;
        if (noiseDiv_ < 1u) noiseDiv_ = 1u;
        noiseCount_ = 0;
    }

    void advanceStep() {
        uint8_t next = stepIdx_ + 1u;
        if (next >= activeStepCount_) {
            activeSfx_ = SFX_NONE;
            activeSteps_ = nullptr;
            activeStepCount_ = 0;
            stepIdx_ = 0;
            stepSample_ = 0;
            stepTotalSamples_ = 0;
            return;
        }
        stepIdx_ = next;
        loadStep(next);
    }

    int32_t sampleOsc(WaveType wave) {
        phase_ += phaseInc_;
        switch (wave) {
            case WAVE_PULSE25:
                return ((phase_ >> 24) < 64u) ? 27000 : -9000;
            case WAVE_SQUARE:
                return ((phase_ >> 24) < 128u) ? 32767 : -32767;
            case WAVE_TRIANGLE: {
                uint32_t top = phase_ >> 16;
                if (top < 32768u) {
                    return static_cast<int32_t>(top) * 2 - 32768;
                }
                return 98303 - static_cast<int32_t>(top) * 2;
            }
            case WAVE_SAW:
                return static_cast<int32_t>(phase_ >> 16) - 32768;
            case WAVE_NOISE: {
                if (++noiseCount_ >= noiseDiv_) {
                    noiseCount_ = 0;
                    if (lfsr_ & 1u) lfsr_ = (lfsr_ >> 1) ^ 0xB400u;
                    else            lfsr_ >>= 1;
                    if (lfsr_ == 0u) lfsr_ = 0xACE1u;
                }
                return (lfsr_ & 1u) ? 24000 : -24000;
            }
            default:
                return 0;
        }
    }
};
