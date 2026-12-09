# openBrushograph × Divoom Ditoo Showcase

> 🎨 **Interactive Visual Guide & Live Simulator:** [**openbrushograph.github.io/ditoo-brusho-showcase/**](https://openbrushograph.github.io/ditoo-brusho-showcase/) *(or open [`docs/index.html`](docs/index.html) locally in any browser)*

A standalone, **100% offline** exhibition and museum controller pairing the **openBrushograph** robotic watercolor plotter with a **Divoom Ditoo** 16×16 Bluetooth arcade speaker. No laptop, phone app, or cloud connection needed — the Ditoo becomes a tactile control panel, live 16×16 brush tracker, chiptune painting synthesizer, and 7-language voice narrator.

| 10-Slot Arcade Menu | Live 5-Pot Paint Tracker | Chiptune Sonification & Voices |
| :---: | :---: | :---: |
| <img src="docs/screenshots/03_menu_1_randentree.png" alt="10-Slot Menu" width="140"> | <img src="docs/screenshots/14_painting.png" alt="Live Painting Tracker" width="140"> | <img src="docs/screenshots/09_menu_6_sonify_pent.png" alt="Sonify Mode" width="140"> |

## Quick Controls

- **`←` / `→`** — Browse the 10-slot menu (7 paintings, Home, Auto-Loop, Sonify) or peek info during a painting.
- **`Lever`** — Launch a painting / Home / toggle Auto-Loop / cycle Sonify mode, or Pause & Resume mid-stroke.
- **`☼ Sun`** — Toggle a real G-code blueprint preview in the menu, trigger a funny quote on utility slots, or tap twice within 5 s while painting to Stop & Home.
- **`+` / `−`** — Adjust Ditoo speaker volume.

## Repository Structure

- [`firmware_esp32_classic_sonify/`](firmware_esp32_classic_sonify/) — **Active Museum Edition** for ESP32 Dev Board + Classic Ditoo (10-slot menu, 7 paintings, live pentatonic/raw-XYZ sonification, 20 embedded TTS voice quotes, and multi-day Wi-Fi/BT/watchdog self-healing).
- [`firmware_esp32_classic/`](firmware_esp32_classic/) — Saved SFX-only edition for ESP32 Dev Board + Classic Ditoo.
- [`firmware/`](firmware/) — ESP32-S3 + DitooPro BLE GATT visual showcase edition (no audio).
- [`docs/`](docs/) — Standalone interactive exhibition guide & live Ditoo simulator ([`docs/index.html`](docs/index.html)) + rendered 16×16 screenshots.
- [`tools/`](tools/) — Python BLE GATT probing scripts used during Ditoo reverse-engineering.
- [`DEV_NOTES.md`](DEV_NOTES.md) — Detailed technical development notes, serial CLI reference, FluidNC protocol details, and Bluetooth packet findings.

## The openBrushograph Ecosystem

This controller connects to a stock **openBrushograph ("mikro")** running FluidNC over its local Wi-Fi hotspot:

- **openBrushograph Website & G-Code Painting Tools:** https://openbrushograph.github.io/
- **openBrushograph GitHub Organization:** https://github.com/openBrushograph
- **SGMK Wiki (Swiss Mechatronic Art Society):** https://wiki.sgmk-ssam.ch/wiki/Brushograph

---

<div align="center">

[![Bruce Lee Showdown](docs/artwork/c64_bruce_showdown.gif)](https://dusseiller.ch/)

*Bruce Lee rules · Open source — hack, remix, share.*

</div>
