#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>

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

        portENTER_CRITICAL(&mux_);
        startSfx = pendingPlay_;
        pendingPlay_ = SFX_NONE;
        doStop = pendingStop_;
        pendingStop_ = false;
        en = enabled_;
        gain = gainPct_;
        portEXIT_CRITICAL(&mux_);

        if (doStop || !en) {
            activeSfx_ = SFX_NONE;
            activeSteps_ = nullptr;
            activeStepCount_ = 0;
            stepIdx_ = 0;
            stepSample_ = 0;
            stepTotalSamples_ = 0;
        }

        if (en && startSfx != SFX_NONE) {
            beginSfx(startSfx);
        }

        const int32_t totalFrames = len / 4;
        const int32_t tailBytes = len - (totalFrames * 4);
        int16_t *out = reinterpret_cast<int16_t *>(buf);

        // Peak at 100% gain = ~9000/32767 (default 65% = ~5850) to keep Ditoo speaker clean.
        const int32_t masterScaleQ8 = (static_cast<int32_t>(gain) * 9000 * 256) / (100 * 32768);

        for (int32_t f = 0; f < totalFrames; ++f) {
            int32_t raw = 0;

            if (en && activeSfx_ != SFX_NONE && activeSteps_ != nullptr) {
                if (stepSample_ >= stepTotalSamples_) {
                    advanceStep();
                }

                if (activeSfx_ != SFX_NONE && activeSteps_ != nullptr) {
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

                        raw = sampleOsc(st.wave);

                        // Envelope: 3 ms attack + smooth release tail to prevent clicks.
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

                        raw = (raw * envQ8) >> 8;
                        raw = (raw * static_cast<int32_t>(st.volPct)) / 100;
                        raw = (raw * masterScaleQ8) >> 8;
                    }
                    ++stepSample_;
                }
            }

            // 1-pole low-pass filter softens square/saw edges on the small speaker.
            lp_ += (raw - lp_) >> 2;
            int32_t s = lp_;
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
                // Asymmetric zero-DC 25% duty pulse (+27000 / -9000 -> ~zero DC average)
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
