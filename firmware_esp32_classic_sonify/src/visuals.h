#pragma once

#include <Arduino.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

enum ShowcaseScreen : uint8_t {
    SCR_BOOT = 0,
    SCR_CONNECT,
    SCR_MENU,
    SCR_LAUNCH,
    SCR_STOPPING,
    SCR_HOMING,
    SCR_PAINTING,
    SCR_PAUSED,
    SCR_DONE,
    SCR_ALARM,
};

namespace visuals {

static constexpr uint8_t PAINTING_COUNT  = 8;
static constexpr uint8_t MENU_SLOT_COUNT = 11;  // 0..7 paintings, 8=HOME, 9=AUTO-LOOP, 10=SONIFY

enum MikroPot : uint8_t {
    POT_NONE  = 0,
    POT_WATER = 1,
    POT_C1    = 2,
    POT_C2    = 3,
    POT_C3    = 4,
    POT_C4    = 5,
};

inline void mapMikroToPixel(float wx, float wy, int &px, int &py) {
    px = constrain(1 + static_cast<int>(roundf((wx / 64.0f) * 13.0f)), 1, 14);
    if (wy < 15.0f) {
        py = 14;
    } else {
        py = constrain(13 - static_cast<int>(roundf(((wy - 15.0f) / 90.0f) * 12.0f)), 1, 13);
    }
}

inline MikroPot classifyMikroPot(float wx, float wy, float wz) {
    if (wy >= 15.5f || wz > 4.0f) return POT_NONE;
    if (wx < 9.0f)  return POT_WATER;
    if (wx < 25.0f) return POT_C1;
    if (wx < 41.0f) return POT_C2;
    if (wx < 56.0f) return POT_C3;
    return POT_C4;
}

inline void potColor(MikroPot pot, uint8_t &r, uint8_t &g, uint8_t &b) {
    switch (pot) {
        case POT_WATER: r = 135; g = 215; b = 255; break; // Icy light blue
        case POT_C1:    r = 245; g = 35;  b = 130; break; // Vivid Magenta-Red
        case POT_C2:    r = 25;  g = 135; b = 255; break; // Vivid Electric Blue
        case POT_C3:    r = 35;  g = 225; b = 85;  break; // Vivid Emerald Green
        case POT_C4:    r = 255; g = 120; b = 15;  break; // Vivid Orange
        default:        r = 0;   g = 0;   b = 0;   break;
    }
}

inline void setPx(uint8_t rgb[256][3], int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || x >= 16 || y < 0 || y >= 16) return;
    int idx = y * 16 + x;
    rgb[idx][0] = r;
    rgb[idx][1] = g;
    rgb[idx][2] = b;
}

inline void clearPx(uint8_t rgb[256][3], uint8_t r = 0, uint8_t g = 0, uint8_t b = 0) {
    for (int i = 0; i < 256; ++i) {
        rgb[i][0] = r;
        rgb[i][1] = g;
        rgb[i][2] = b;
    }
}

inline void drawBorder(uint8_t rgb[256][3], uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < 16; ++i) {
        setPx(rgb, i, 0, r, g, b);
        setPx(rgb, i, 15, r, g, b);
        setPx(rgb, 0, i, r, g, b);
        setPx(rgb, 15, i, r, g, b);
    }
}

inline void fillRect(uint8_t rgb[256][3], int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            setPx(rgb, x, y, r, g, b);
        }
    }
}

inline void drawSmallDigit(uint8_t rgb[256][3], int ox, int oy, uint8_t digit1to9, uint8_t r, uint8_t g, uint8_t b) {
    static const uint8_t DIGITS[9][5] = {
        {0b010, 0b110, 0b010, 0b010, 0b111}, // 1
        {0b111, 0b001, 0b111, 0b100, 0b111}, // 2
        {0b111, 0b001, 0b111, 0b001, 0b111}, // 3
        {0b101, 0b101, 0b111, 0b001, 0b001}, // 4
        {0b111, 0b100, 0b111, 0b001, 0b111}, // 5
        {0b111, 0b100, 0b111, 0b101, 0b111}, // 6
        {0b111, 0b001, 0b010, 0b010, 0b010}, // 7
        {0b111, 0b101, 0b111, 0b101, 0b111}, // 8
        {0b111, 0b101, 0b111, 0b001, 0b111}, // 9
    };
    uint8_t clamped = (digit1to9 < 1) ? 1 : (digit1to9 > 9 ? 9 : digit1to9);
    uint8_t d = clamped - 1;
    for (int row = 0; row < 5; ++row) {
        for (int col = 0; col < 3; ++col) {
            if (DIGITS[d][row] & (1 << (2 - col))) {
                setPx(rgb, ox + col, oy + row, r, g, b);
            }
        }
    }
}

inline void drawBrushographB(uint8_t rgb[256][3], int ox, int oy, uint8_t r, uint8_t g, uint8_t b, int revealRows = 7) {
    static const uint8_t B_GLYPH[7] = {
        0b11110,
        0b10001,
        0b10001,
        0b11110,
        0b10001,
        0b10001,
        0b11110,
    };
    for (int row = 0; row < 7 && row < revealRows; ++row) {
        for (int col = 0; col < 5; ++col) {
            if (B_GLYPH[row] & (1 << (4 - col))) {
                setPx(rgb, ox + col, oy + row, r, g, b);
            }
        }
    }
}

// Crisp 16x16 pixel-art previews for the 8 curated paintings (<= 6 colors each)
inline void renderPaintingIcon(uint8_t rgb[256][3], uint8_t paintingIdx) {
    uint8_t idx = paintingIdx % PAINTING_COUNT;
    if (idx == 0) {
        // #1 RandenTree: emerald canopy + warm trunk on mossy dark forest
        clearPx(rgb, 4, 12, 6);
        fillRect(rgb, 0, 14, 15, 15, 24, 58, 22);
        fillRect(rgb, 3, 13, 12, 13, 24, 58, 22);

        // Trunk & roots
        fillRect(rgb, 7, 9, 8, 14, 120, 65, 25);
        setPx(rgb, 6, 14, 120, 65, 25);
        setPx(rgb, 9, 14, 120, 65, 25);

        // Dark canopy shadow
        fillRect(rgb, 3, 5, 12, 10, 15, 110, 45);
        fillRect(rgb, 5, 2, 10, 11, 15, 110, 45);
        // Mid canopy
        fillRect(rgb, 4, 4, 11, 9, 35, 175, 65);
        fillRect(rgb, 6, 2, 9, 10, 35, 175, 65);
        // Bright highlights
        fillRect(rgb, 5, 3, 9, 5, 95, 235, 95);
        fillRect(rgb, 7, 2, 8, 3, 95, 235, 95);
        setPx(rgb, 5, 7, 95, 235, 95);
        setPx(rgb, 10, 6, 95, 235, 95);
    } else if (idx == 1) {
        // #2 Ebuka: stylized geometric portrait/mask in cyan, magenta, gold & ivory
        clearPx(rgb, 8, 4, 22);
        // Hair/crown frame
        fillRect(rgb, 3, 2, 12, 11, 30, 18, 70);
        fillRect(rgb, 4, 1, 11, 2, 230, 35, 165);
        // Face base
        fillRect(rgb, 4, 4, 11, 12, 0, 175, 220);
        fillRect(rgb, 5, 13, 10, 14, 0, 175, 220);
        // Symmetric geometric cheeks/temple bars
        fillRect(rgb, 4, 8, 5, 10, 230, 35, 165);
        fillRect(rgb, 10, 8, 11, 10, 230, 35, 165);
        // Gold forehead & nose bridge
        fillRect(rgb, 7, 4, 8, 9, 250, 200, 30);
        // Ivory expressive eyes & mouth
        setPx(rgb, 5, 6, 245, 240, 225);
        setPx(rgb, 6, 6, 245, 240, 225);
        setPx(rgb, 9, 6, 245, 240, 225);
        setPx(rgb, 10, 6, 245, 240, 225);
        fillRect(rgb, 6, 11, 9, 11, 245, 240, 225);
    } else if (idx == 2) {
        // #3 Flower: vibrant pink blossom + gold core + green stem/leaves
        clearPx(rgb, 4, 8, 20);
        // Stem & leaves
        fillRect(rgb, 7, 9, 8, 14, 30, 175, 70);
        fillRect(rgb, 4, 11, 6, 12, 30, 175, 70);
        setPx(rgb, 5, 11, 80, 225, 100);
        fillRect(rgb, 9, 10, 11, 11, 30, 175, 70);
        setPx(rgb, 10, 10, 80, 225, 100);

        // Blossom petals (magenta base + light pink tips)
        fillRect(rgb, 5, 2, 10, 9, 225, 35, 145);
        fillRect(rgb, 3, 4, 12, 7, 225, 35, 145);
        fillRect(rgb, 6, 1, 9, 2, 255, 120, 195);
        fillRect(rgb, 6, 9, 9, 10, 255, 120, 195);
        fillRect(rgb, 3, 5, 4, 6, 255, 120, 195);
        fillRect(rgb, 11, 5, 12, 6, 255, 120, 195);
        // Gold center
        fillRect(rgb, 7, 5, 8, 6, 255, 215, 25);
    } else if (idx == 3) {
        // #4 Nam: vermilion ink-stamp seal + ivory 'N' brush glyph + cyan water wave
        clearPx(rgb, 16, 6, 12);
        fillRect(rgb, 3, 3, 12, 12, 215, 40, 55);
        // Gold stamp corners
        setPx(rgb, 3, 3, 255, 210, 45);
        setPx(rgb, 12, 3, 255, 210, 45);
        setPx(rgb, 3, 12, 255, 210, 45);
        setPx(rgb, 12, 12, 255, 210, 45);
        // Stylized ivory 'N' calligraphy
        fillRect(rgb, 5, 5, 5, 10, 245, 240, 225);
        fillRect(rgb, 10, 5, 10, 10, 245, 240, 225);
        setPx(rgb, 6, 6, 245, 240, 225);
        setPx(rgb, 7, 7, 245, 240, 225);
        setPx(rgb, 8, 8, 245, 240, 225);
        setPx(rgb, 9, 9, 245, 240, 225);
        // Cyan wave accent below stamp
        fillRect(rgb, 3, 13, 12, 13, 40, 195, 220);
        setPx(rgb, 5, 14, 40, 195, 220);
        setPx(rgb, 10, 14, 40, 195, 220);
    } else if (idx == 4) {
        // #5 DusjagrQuad: 4 vivid Brusho color quadrants + glowing gold center spark
        clearPx(rgb, 8, 10, 18);
        fillRect(rgb, 2, 2, 6, 6, 245, 35, 130);   // TL Magenta-Red
        fillRect(rgb, 9, 2, 13, 6, 25, 135, 255);  // TR Electric Blue
        fillRect(rgb, 2, 9, 6, 13, 35, 225, 85);   // BL Emerald Green
        fillRect(rgb, 9, 9, 13, 13, 255, 120, 15); // BR Vivid Orange
        fillRect(rgb, 7, 7, 8, 8, 255, 235, 60);   // Center gold spark
    } else if (idx == 5) {
        // #6 TeslaSig: electric blue halo + jagged gold/white lightning bolt + sparks
        clearPx(rgb, 6, 8, 28);
        // Electric blue aura behind bolt
        fillRect(rgb, 6, 3, 10, 11, 20, 95, 220);
        // Gold lightning bolt
        setPx(rgb, 10, 1, 255, 230, 40);
        setPx(rgb, 9, 2, 255, 230, 40); setPx(rgb, 10, 2, 255, 230, 40);
        setPx(rgb, 8, 3, 255, 230, 40); setPx(rgb, 9, 3, 255, 230, 40);
        setPx(rgb, 7, 4, 255, 230, 40); setPx(rgb, 8, 4, 255, 230, 40);
        setPx(rgb, 6, 5, 255, 230, 40); setPx(rgb, 7, 5, 255, 230, 40);
        fillRect(rgb, 6, 6, 10, 7, 255, 230, 40);
        setPx(rgb, 8, 8, 255, 230, 40); setPx(rgb, 9, 8, 255, 230, 40);
        setPx(rgb, 7, 9, 255, 230, 40); setPx(rgb, 8, 9, 255, 230, 40);
        setPx(rgb, 6, 10, 255, 230, 40); setPx(rgb, 7, 10, 255, 230, 40);
        setPx(rgb, 6, 11, 255, 230, 40); setPx(rgb, 7, 11, 255, 230, 40);
        setPx(rgb, 5, 12, 255, 230, 40); setPx(rgb, 6, 12, 255, 230, 40);
        setPx(rgb, 5, 13, 255, 230, 40);
        setPx(rgb, 5, 14, 255, 230, 40);
        // White-hot core pixels
        setPx(rgb, 9, 2, 240, 250, 255);
        setPx(rgb, 8, 4, 240, 250, 255);
        setPx(rgb, 7, 6, 240, 250, 255);
        setPx(rgb, 9, 7, 240, 250, 255);
        setPx(rgb, 8, 9, 240, 250, 255);
        setPx(rgb, 6, 12, 240, 250, 255);
        // Twin cyan sparks
        setPx(rgb, 3, 4, 40, 220, 255);
        setPx(rgb, 12, 11, 40, 220, 255);
    } else if (idx == 6) {
        // #7 GenRibbon: sweeping multi-band S-curve watercolor ribbon
        clearPx(rgb, 6, 12, 22);
        // Upper cyan + electric blue arc (y=1..5)
        fillRect(rgb, 4, 1, 9, 2, 40, 220, 255);
        fillRect(rgb, 7, 3, 11, 4, 25, 135, 255);
        fillRect(rgb, 9, 5, 12, 5, 25, 135, 255);
        // Middle magenta bend (y=6..9)
        fillRect(rgb, 7, 6, 11, 7, 245, 35, 130);
        fillRect(rgb, 4, 8, 9, 9, 245, 35, 130);
        // Lower orange + gold sweep (y=10..14)
        fillRect(rgb, 3, 10, 7, 11, 255, 120, 15);
        fillRect(rgb, 5, 12, 10, 13, 255, 120, 15);
        fillRect(rgb, 8, 13, 12, 14, 255, 215, 40);
    } else {
        // #8 LogoMikro: openBrushograph 'B' monogram + gold brush + water drop + 4-color Brusho bar
        clearPx(rgb, 6, 10, 24);
        drawBorder(rgb, 20, 75, 120);
        drawBrushographB(rgb, 6, 3, 235, 245, 255);
        // Diagonal gold brush tip & wood handle
        setPx(rgb, 11, 4, 255, 235, 60);
        setPx(rgb, 12, 3, 255, 235, 60);
        setPx(rgb, 13, 2, 190, 120, 45);
        // Water droplet accent
        setPx(rgb, 3, 8, 135, 215, 255);
        setPx(rgb, 3, 9, 135, 215, 255);
        // 4-color Brusho watercolor bar
        fillRect(rgb, 2, 11, 4, 12, 245, 35, 130);
        fillRect(rgb, 5, 11, 7, 12, 25, 135, 255);
        fillRect(rgb, 8, 11, 10, 12, 35, 225, 85);
        fillRect(rgb, 11, 11, 13, 12, 255, 120, 15);
    }
}

inline void renderBoot(uint8_t rgb[256][3], uint32_t step, bool wifiConnected, bool cncConnected) {
    clearPx(rgb, 6, 8, 16);
    drawBorder(rgb, 24, 38, 64);

    // Progressive Brushograph 'B' reveal over steps 0..10
    int reveal = constrain(static_cast<int>(step), 1, 7);
    drawBrushographB(rgb, 5, 2, 235, 245, 255, reveal);

    // Animated yellow brush head sweeping while drawing the logo
    if (step < 10) {
        int bx = 4 + static_cast<int>((step * 3) % 8);
        int by = 2 + static_cast<int>(step % 7);
        setPx(rgb, bx, by, 255, 245, 60);
    } else if ((step % 2) == 0) {
        setPx(rgb, 11, 2, 255, 245, 60);
    }

    // 4-color Brusho watercolor stroke strip across y=10..11
    int stripeW = constrain(static_cast<int>(step) + 1, 1, 12);
    for (int i = 0; i < stripeW; ++i) {
        int x = 2 + i;
        MikroPot pot = static_cast<MikroPot>(POT_C1 + (i / 3));
        uint8_t r, g, b;
        potColor(pot, r, g, b);
        setPx(rgb, x, 10, r, g, b);
        setPx(rgb, x, 11, r, g, b);
    }

    // Bottom connection status bar (y=14): BLE (blue) | Wi-Fi | CNC
    fillRect(rgb, 2, 14, 4, 14, 25, 135, 255);
    bool blink = (step % 2) == 0;
    if (wifiConnected) fillRect(rgb, 7, 14, 8, 14, 35, 225, 85);
    else               fillRect(rgb, 7, 14, 8, 14, blink ? 255 : 90, blink ? 165 : 50, blink ? 20 : 5);
    if (cncConnected)  fillRect(rgb, 11, 14, 13, 14, 35, 225, 85);
    else               fillRect(rgb, 11, 14, 13, 14, blink ? 255 : 90, blink ? 165 : 50, blink ? 20 : 5);
}

inline void renderConnectStatus(uint8_t rgb[256][3], uint32_t step, bool wifiConnected, bool cncConnected) {
    clearPx(rgb, 2, 6, 16);
    drawBorder(rgb, 20, 40, 72);

    // Center animated Wi-Fi / Link arcs (amber while waiting Wi-Fi, cyan once Wi-Fi up)
    uint8_t ar = wifiConnected ? 40 : 255;
    uint8_t ag = wifiConnected ? 210 : 165;
    uint8_t ab = wifiConnected ? 255 : 20;
    int phase = static_cast<int>((step / 2) % 4);

    fillRect(rgb, 7, 9, 8, 9, ar, ag, ab);
    if (phase >= 1) {
        fillRect(rgb, 6, 7, 9, 7, ar, ag, ab);
        setPx(rgb, 5, 8, ar, ag, ab);
        setPx(rgb, 10, 8, ar, ag, ab);
    }
    if (phase >= 2) {
        fillRect(rgb, 5, 5, 10, 5, ar, ag, ab);
        setPx(rgb, 4, 6, ar, ag, ab);
        setPx(rgb, 11, 6, ar, ag, ab);
    }
    if (phase >= 3) {
        fillRect(rgb, 4, 3, 11, 3, ar, ag, ab);
        setPx(rgb, 3, 4, ar, ag, ab);
        setPx(rgb, 12, 4, ar, ag, ab);
    }

    // Bottom 3-stage connection dashboard (y=12..13): BLE | Wi-Fi | CNC
    bool blink = (step % 2) == 0;
    fillRect(rgb, 2, 12, 4, 13, 25, 135, 255); // BLE up
    if (wifiConnected) fillRect(rgb, 6, 12, 9, 13, 35, 225, 85);
    else               fillRect(rgb, 6, 12, 9, 13, blink ? 255 : 75, blink ? 165 : 45, blink ? 20 : 5);
    if (cncConnected)  fillRect(rgb, 11, 12, 13, 13, 35, 225, 85);
    else               fillRect(rgb, 11, 12, 13, 13, blink ? 245 : 80, blink ? 55 : 18, blink ? 40 : 12);
}

inline void renderMenu(
    uint8_t rgb[256][3],
    uint32_t step,
    uint8_t menuIdx,
    bool showBlueprint,
    bool autoLoop,
    float cooldownFrac,
    bool previewsLoading,
    const uint8_t *previewMask,
    uint8_t sonifyMode = 1
) {
    uint8_t slot = menuIdx % MENU_SLOT_COUNT;

    if (slot < PAINTING_COUNT) {
        if (showBlueprint && previewMask) {
            clearPx(rgb, 4, 8, 18);
            drawBorder(rgb, 18, 38, 68);
            for (int y = 1; y <= 13; ++y) {
                for (int x = 1; x <= 14; ++x) {
                    if (previewMask[y * 16 + x] != 0) {
                        setPx(rgb, x, y, 40, 220, 255);
                    }
                }
            }
            static const MikroPot P5[5] = {POT_WATER, POT_C1, POT_C2, POT_C3, POT_C4};
            static const int X5[5] = {2, 5, 7, 10, 12};
            for (int i = 0; i < 5; ++i) {
                uint8_t r, g, b;
                potColor(P5[i], r, g, b);
                setPx(rgb, X5[i], 14, r, g, b);
            }
        } else {
            renderPaintingIcon(rgb, slot);
        }

        // Top-left dark badge + white numeral (1..8)
        fillRect(rgb, 0, 0, 4, 6, 6, 6, 14);
        drawSmallDigit(rgb, 1, 1, slot + 1, 255, 255, 255);

        // Top-right pulsing green GO indicator
        if ((step / 2) % 2 == 0) setPx(rgb, 14, 1, 35, 225, 85);
        else                      setPx(rgb, 14, 1, 18, 85, 35);
    } else if (slot == PAINTING_COUNT) {
        // HOME action tile
        clearPx(rgb, 4, 10, 24);
        drawBorder(rgb, 0, 145, 195);
        // Bold centered 'H'
        fillRect(rgb, 5, 3, 6, 10, 235, 245, 255);
        fillRect(rgb, 9, 3, 10, 10, 235, 245, 255);
        fillRect(rgb, 7, 6, 8, 7, 235, 245, 255);
        // Converging yellow arrows to bottom-left corner (2, 13)
        int phase = static_cast<int>(step % 3);
        setPx(rgb, 4 - phase, 11 + phase, 255, 220, 40);
        setPx(rgb, 2, 13, 255, 220, 40);
        setPx(rgb, 3, 13, 255, 220, 40);
        setPx(rgb, 2, 12, 255, 220, 40);
    } else if (slot == PAINTING_COUNT + 1) {
        // AUTO-LOOP toggle tile
        clearPx(rgb, 6, 10, 20);
        drawBorder(rgb, 18, 38, 68);
        uint8_t cr = autoLoop ? 35 : 255;
        uint8_t cg = autoLoop ? 225 : 165;
        uint8_t cb = autoLoop ? 85 : 20;
        // Circular cycle arrows box (x=4..11, y=4..11)
        fillRect(rgb, 5, 4, 10, 4, cr, cg, cb);
        fillRect(rgb, 5, 11, 10, 11, cr, cg, cb);
        fillRect(rgb, 4, 5, 4, 9, cr, cg, cb);
        fillRect(rgb, 11, 6, 11, 10, cr, cg, cb);
        // Arrowheads rotating gently
        if ((step / 2) % 2 == 0) {
            setPx(rgb, 11, 5, 255, 255, 255);
            setPx(rgb, 4, 10, 255, 255, 255);
        } else {
            setPx(rgb, 10, 3, 255, 255, 255);
            setPx(rgb, 5, 12, 255, 255, 255);
        }
        // Top-right ON/OFF indicator
        if (autoLoop) fillRect(rgb, 13, 1, 14, 2, 35, 225, 85);
        else          fillRect(rgb, 13, 1, 14, 2, 245, 55, 40);
    } else {
        // Slot 5: SONIFY mode selector tile (1=PENTATONIC, 2=RAW_XYZ, 0=OFF)
        clearPx(rgb, 6, 8, 20);
        drawBorder(rgb, 18, 38, 68);
        uint8_t nr = 40, ng = 220, nb = 255;
        if (sonifyMode == 2u) {
            nr = 235; ng = 90; nb = 245;
        } else if (sonifyMode == 0u) {
            nr = 90; ng = 95; nb = 110;
        }
        // Beamed musical note glyph
        fillRect(rgb, 5, 4, 9, 5, nr, ng, nb);
        fillRect(rgb, 5, 6, 5, 11, nr, ng, nb);
        fillRect(rgb, 9, 6, 9, 10, nr, ng, nb);
        fillRect(rgb, 3, 10, 5, 12, nr, ng, nb);
        fillRect(rgb, 7, 9, 9, 11, nr, ng, nb);

        if (sonifyMode != 0u) {
            int wPhase = static_cast<int>((step / 2) % 3);
            if (wPhase >= 1) {
                fillRect(rgb, 11, 7, 11, 9, 255, 255, 255);
            }
            if (wPhase >= 2) {
                fillRect(rgb, 13, 6, 13, 10, nr, ng, nb);
            }
        }

        // Top-right mode indicator dot
        if (sonifyMode == 1u)      fillRect(rgb, 13, 1, 14, 2, 35, 225, 85);
        else if (sonifyMode == 2u) fillRect(rgb, 13, 1, 14, 2, 255, 220, 40);
        else                       fillRect(rgb, 13, 1, 14, 2, 245, 55, 40);
    }

    // Left / Right carousel chevrons (browse with < and >)
    uint8_t chR = ((step / 3) % 2 == 0) ? 255 : 140;
    uint8_t chG = ((step / 3) % 2 == 0) ? 220 : 120;
    uint8_t chB = ((step / 3) % 2 == 0) ? 40 : 25;
    setPx(rgb, 0, 7, chR, chG, chB);
    setPx(rgb, 0, 8, chR, chG, chB);
    setPx(rgb, 15, 7, chR, chG, chB);
    setPx(rgb, 15, 8, chR, chG, chB);

    if (previewsLoading && (step % 2) == 0) {
        setPx(rgb, 15, 0, 40, 220, 255);
    }

    // Bottom row y=15: loop cooldown bar when autoLoop ON, else 11-dot menu page indicator (8 paintings + gap + 3 controls)
    if (autoLoop) {
        setPx(rgb, 15, 0, 35, 225, 85);
        int fill = constrain(static_cast<int>(roundf(cooldownFrac * 14.0f)), 0, 14);
        for (int x = 1; x <= fill; ++x) {
            setPx(rgb, x, 15, 35, 225, 85);
        }
    } else {
        static const int DOTS[MENU_SLOT_COUNT] = {2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13};
        for (int i = 0; i < MENU_SLOT_COUNT; ++i) {
            if (i == slot) {
                setPx(rgb, DOTS[i], 15, 255, 220, 40);
            } else if (i < PAINTING_COUNT) {
                setPx(rgb, DOTS[i], 15, 55, 65, 90);
            } else {
                setPx(rgb, DOTS[i], 15, 35, 85, 105);
            }
        }
    }
}

inline void renderPaused(uint8_t rgb[256][3], uint32_t step, float sdPct) {
    clearPx(rgb, 24, 14, 2);
    if ((step % 2) == 0) drawBorder(rgb, 255, 175, 20);
    else                 drawBorder(rgb, 120, 75, 10);

    // Bold centered Pause bars
    fillRect(rgb, 4, 4, 6, 11, 255, 245, 210);
    fillRect(rgb, 9, 4, 11, 11, 255, 245, 210);

    // Bottom green SD progress bar
    if (sdPct >= 0.0f) {
        int fill = constrain(static_cast<int>(roundf((sdPct / 100.0f) * 14.0f)), 0, 14);
        for (int x = 1; x <= fill; ++x) {
            setPx(rgb, x, 15, 35, 225, 85);
        }
    }
}

inline void drawBrightnessOverlay(uint8_t rgb[256][3], uint8_t brightnessPct) {
    fillRect(rgb, 1, 12, 14, 14, 6, 6, 14);
    int fill = constrain(static_cast<int>(roundf((static_cast<float>(brightnessPct) / 100.0f) * 12.0f)), 1, 12);
    for (int x = 2; x <= 13; ++x) {
        if ((x - 1) <= fill) setPx(rgb, x, 13, 255, 220, 40);
        else                 setPx(rgb, x, 13, 55, 65, 90);
    }
}

inline void renderInfoSplash(uint8_t rgb[256][3], uint32_t step, uint8_t paintingIdx) {
    renderPaintingIcon(rgb, paintingIdx);

    bool flash = (step % 2) == 0;
    if (flash) drawBorder(rgb, 40, 255, 90);
    else       drawBorder(rgb, 255, 215, 30);

    // Crisp framed badge with painting number + green play arrow
    fillRect(rgb, 2, 4, 13, 11, 6, 6, 14);
    drawSmallDigit(rgb, 4, 5, (paintingIdx % PAINTING_COUNT) + 1, 255, 255, 255);

    // Green play triangle ► at x=9..11, y=5..9
    setPx(rgb, 9, 5, 40, 255, 90);
    setPx(rgb, 9, 6, 40, 255, 90);
    setPx(rgb, 9, 7, 40, 255, 90);
    setPx(rgb, 9, 8, 40, 255, 90);
    setPx(rgb, 9, 9, 40, 255, 90);
    setPx(rgb, 10, 6, 40, 255, 90);
    setPx(rgb, 10, 7, 40, 255, 90);
    setPx(rgb, 10, 8, 40, 255, 90);
    setPx(rgb, 11, 7, 40, 255, 90);
}

inline void renderHoming(
    uint8_t rgb[256][3],
    uint32_t step,
    uint8_t homeStep,
    uint8_t homeTotal,
    float wx,
    float wy
) {
    clearPx(rgb, 2, 6, 18);
    drawBorder(rgb, 0, 80, 110);

    // Subtle 'H' glyph in center
    fillRect(rgb, 5, 5, 5, 10, 0, 105, 135);
    fillRect(rgb, 10, 5, 10, 10, 0, 105, 135);
    fillRect(rgb, 6, 7, 9, 8, 0, 105, 135);

    // Animated arrows converging toward home corner (1, 14) = (X0, Y0)
    int phase = static_cast<int>(step % 4);
    int ax = 5 - phase;
    int ay = 10 + phase;
    setPx(rgb, ax, ay, 255, 190, 30);
    setPx(rgb, 1, 14, 255, 190, 30);
    setPx(rgb, 2, 14, 255, 190, 30);
    setPx(rgb, 1, 13, 255, 190, 30);

    // Live (wx, wy) gantry position mapped to Mikro 64x105mm space
    int px = 1, py = 14;
    mapMikroToPixel(wx, wy, px, py);
    setPx(rgb, px, py, 255, 255, 255);

    // Bottom yellow homing step progress bar (1..14)
    int fill = (homeTotal > 0)
        ? constrain(static_cast<int>(roundf((static_cast<float>(homeStep) / homeTotal) * 14.0f)), 1, 14)
        : 1;
    for (int x = 1; x <= fill; ++x) {
        setPx(rgb, x, 15, 255, 220, 40);
    }

    // Pulsing yellow status LED at (0,0)
    if ((step % 2) == 0) setPx(rgb, 0, 0, 255, 220, 40);
    else                 setPx(rgb, 0, 0, 140, 100, 10);
}

inline void renderStopConfirm(
    uint8_t rgb[256][3],
    uint32_t step,
    uint8_t secsRemaining,
    float fracRemaining
) {
    clearPx(rgb, 22, 4, 4);
    if ((step % 2) == 0) drawBorder(rgb, 255, 35, 35);
    else                 drawBorder(rgb, 255, 165, 20);

    // Bold Stop square (white border + red core) at center-left
    fillRect(rgb, 3, 5, 9, 11, 255, 255, 255);
    fillRect(rgb, 4, 6, 8, 10, 255, 35, 35);

    // Top-right 5..1 countdown digit
    fillRect(rgb, 11, 0, 15, 6, 6, 6, 14);
    drawSmallDigit(rgb, 12, 1, secsRemaining, 255, 220, 40);

    // Bottom shrinking red/amber bar on y=15
    fillRect(rgb, 1, 15, 14, 15, 6, 6, 14);
    if (fracRemaining > 0.0f) {
        int fill = constrain(static_cast<int>(ceilf(fracRemaining * 14.0f)), 1, 14);
        for (int x = 1; x <= fill; ++x) {
            if ((step % 2) == 0) setPx(rgb, x, 15, 255, 35, 35);
            else                 setPx(rgb, x, 15, 255, 165, 20);
        }
    }
}

inline void renderPainting(
    uint8_t rgb[256][3],
    uint32_t step,
    uint8_t paintingIdx,
    float wx,
    float wy,
    float wz,
    bool isRunning,
    float sdPct,
    bool clearTrail,
    bool showInfoPeek,
    bool showStopConfirm,
    uint8_t stopSecs,
    float stopFrac,
    const uint8_t *previewMask
) {
    static uint8_t trail[256];
    static MikroPot activePot = POT_C1;
    if (clearTrail) {
        memset(trail, 0, sizeof(trail));
        activePot = POT_C1;
    }

    int px = 1, py = 14;
    mapMikroToPixel(wx, wy, px, py);

    if (isRunning) {
        MikroPot dipped = classifyMikroPot(wx, wy, wz);
        if (dipped != POT_NONE) {
            activePot = dipped;
        } else if (wy >= 15.5f && wz <= 2.5f && py >= 1 && py <= 13) {
            trail[py * 16 + px] = static_cast<uint8_t>(activePot);
        }
    }

    if (showStopConfirm) {
        renderStopConfirm(rgb, step, stopSecs, stopFrac);
        return;
    }
    if (showInfoPeek) {
        renderInfoSplash(rgb, step, paintingIdx);
        return;
    }

    clearPx(rgb, 0, 0, 0);
    drawBorder(rgb, 14, 26, 48);

    // 1) Dark Grey G-code Preview layer on paper area (y=1..13, x=1..14)
    if (previewMask) {
        for (int y = 1; y <= 13; ++y) {
            for (int x = 1; x <= 14; ++x) {
                if (previewMask[y * 16 + x] != 0) {
                    setPx(rgb, x, y, 42, 42, 48);
                }
            }
        }
    }

    // 2) Multi-Color Painted Trail layer (y=1..13, x=1..14)
    for (int y = 1; y <= 13; ++y) {
        for (int x = 1; x <= 14; ++x) {
            uint8_t t = trail[y * 16 + x];
            if (t >= POT_WATER && t <= POT_C4) {
                uint8_t r, g, b;
                potColor(static_cast<MikroPot>(t), r, g, b);
                setPx(rgb, x, y, r, g, b);
            }
        }
    }

    // 3) Bottom 5-Pot Palette Tray on Row y=14 (1px inactive, 2px active)
    struct PotSlot {
        MikroPot pot;
        int x0;
    };
    static const PotSlot SLOTS[5] = {
        {POT_WATER, 1},
        {POT_C1,    4},
        {POT_C2,    7},
        {POT_C3,    10},
        {POT_C4,    13},
    };
    for (int i = 0; i < 5; ++i) {
        uint8_t r, g, b;
        potColor(SLOTS[i].pot, r, g, b);
        setPx(rgb, SLOTS[i].x0, 14, r, g, b);
        if (activePot == SLOTS[i].pot) {
            setPx(rgb, SLOTS[i].x0 + 1, 14, r, g, b);
        }
    }

    // 4) Live Brush Head: Bright Yellow when down/dipping, Crisp White when lifted
    bool brushDown = (wz <= 2.5f) || (wy < 15.5f && wz <= 4.0f);
    if (brushDown) {
        setPx(rgb, px, py, 255, 245, 60);
    } else {
        setPx(rgb, px, py, 235, 245, 255);
    }

    // 5) Top-right yellow dots showing active painting #1..#8
    uint8_t count = (paintingIdx % PAINTING_COUNT) + 1;
    for (uint8_t i = 0; i < count; ++i) {
        setPx(rgb, 14 - i, 0, 255, 245, 60);
    }

    // 6) Bottom green SD progress bar (y=15)
    if (sdPct >= 0.0f) {
        int fill = constrain(static_cast<int>(roundf((sdPct / 100.0f) * 14.0f)), 0, 14);
        for (int x = 1; x <= fill; ++x) {
            setPx(rgb, x, 15, 35, 225, 85);
        }
    } else {
        int spinner = 1 + static_cast<int>(step % 14);
        setPx(rgb, spinner, 15, 35, 225, 85);
    }

    // 7) Pulsing green RUN corner LED at (0,0)
    if ((step % 3) != 0) setPx(rgb, 0, 0, 35, 225, 85);
    else                 setPx(rgb, 0, 0, 18, 65, 35);
}

inline void renderDone(uint8_t rgb[256][3], uint32_t step, uint8_t finishedIdx) {
    renderPaintingIcon(rgb, finishedIdx);
    if ((step % 2) == 0) drawBorder(rgb, 40, 255, 90);
    else                 drawBorder(rgb, 15, 130, 50);

    fillRect(rgb, 4, 4, 11, 11, 6, 6, 14);
    // White/green checkmark
    setPx(rgb, 5, 8, 255, 255, 255);
    setPx(rgb, 6, 9, 255, 255, 255);
    setPx(rgb, 7, 8, 255, 255, 255);
    setPx(rgb, 8, 7, 255, 255, 255);
    setPx(rgb, 9, 6, 255, 255, 255);
    setPx(rgb, 10, 5, 40, 255, 90);
}

inline void renderAlarm(uint8_t rgb[256][3], uint32_t step) {
    clearPx(rgb, 18, 0, 0);
    if ((step % 2) == 0) drawBorder(rgb, 255, 30, 30);
    else                 drawBorder(rgb, 110, 10, 10);

    fillRect(rgb, 7, 3, 8, 9, 255, 220, 40);
    fillRect(rgb, 7, 11, 8, 12, 255, 220, 40);
}

inline void renderShowcaseScreen(
    uint8_t rgb[256][3],
    ShowcaseScreen screen,
    uint32_t step,
    uint8_t menuOrPaintingIdx,
    bool showBlueprint,
    bool autoLoop,
    float cooldownFrac,
    bool wifiConnected,
    bool cncConnected,
    bool previewsLoading,
    uint8_t homeStep,
    uint8_t homeTotal,
    float wx,
    float wy,
    float wz,
    bool cncRun,
    float sdPct,
    bool clearTrail,
    bool showInfoPeek,
    bool showStopConfirm,
    uint8_t stopSecs,
    float stopFrac,
    bool showBriOverlay,
    uint8_t brightnessPct,
    const uint8_t *previewMask,
    uint8_t sonifyMode = 1
) {
    switch (screen) {
        case SCR_BOOT:
            renderBoot(rgb, step, wifiConnected, cncConnected);
            break;
        case SCR_CONNECT:
            renderConnectStatus(rgb, step, wifiConnected, cncConnected);
            break;
        case SCR_MENU:
            renderMenu(rgb, step, menuOrPaintingIdx, showBlueprint, autoLoop, cooldownFrac, previewsLoading, previewMask, sonifyMode);
            break;
        case SCR_LAUNCH:
            renderInfoSplash(rgb, step, menuOrPaintingIdx);
            break;
        case SCR_STOPPING:
            renderStopConfirm(rgb, step, 1, 0.0f);
            break;
        case SCR_HOMING:
            renderHoming(rgb, step, homeStep, homeTotal, wx, wy);
            break;
        case SCR_PAINTING:
            renderPainting(rgb, step, menuOrPaintingIdx, wx, wy, wz, cncRun, sdPct, clearTrail, showInfoPeek, showStopConfirm, stopSecs, stopFrac, previewMask);
            break;
        case SCR_PAUSED:
            renderPaused(rgb, step, sdPct);
            break;
        case SCR_DONE:
            renderDone(rgb, step, menuOrPaintingIdx);
            break;
        case SCR_ALARM:
            renderAlarm(rgb, step);
            break;
    }

    if (showBriOverlay) {
        drawBrightnessOverlay(rgb, brightnessPct);
    }
}

}  // namespace visuals
