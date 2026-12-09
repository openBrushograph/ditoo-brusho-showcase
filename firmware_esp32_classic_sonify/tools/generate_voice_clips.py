#!/usr/bin/env python3
"""Synthesize 20 funny multilingual Brushograph TTS clips and encode as 11025 Hz 4-bit IMA-ADPCM C header."""
from __future__ import annotations

import math
import os
from pathlib import Path
import random
import struct
import subprocess
import tempfile
import wave

PIPER_DIR = Path("/home/dusjagr/Documents/SGMK/piper_tts/piper")
PIPER_BIN = PIPER_DIR / "piper"
MODELS = {
    "slovenian": PIPER_DIR / "sl_SI-artur-medium.onnx",
    "de": PIPER_DIR / "de_DE-thorsten-high.onnx",
    "fi": PIPER_DIR / "fi_FI-harri-medium.onnx",
    "id": PIPER_DIR / "id_ID-news_tts-medium.onnx",
}

FX_FILTERS = {
    "clean": None,
    "deep": "aresample=22050,asetrate=22050*0.76,aresample=22050,aecho=0.8:0.86:65:0.45",
    "cavern": "aecho=0.8:0.88:95|190:0.45|0.3",
    "flange": "flanger=delay=4:depth=3.2:regen=45:speed=1.9",
    "radio": "highpass=f=380,lowpass=f=2600,acompressor=threshold=-18dB:ratio=4",
    "sprite": "aresample=22050,asetrate=22050*1.20,aresample=22050",
}

OUT_HEADER = Path(__file__).resolve().parent.parent / "src" / "voice_clips.h"
SAMPLE_RATE = 11025

# (group_enum, engine, fx_or_voice, lang_tag, text, label)
CLIPS = [
    ("VGRP_BOOT", "zizek", "clean", "en-si",
     "Maj God, pjur ajdioloži! D Brašograf iz avejk, end šo on!",
     "Zizek: Brushograph awake"),
    ("VGRP_BOOT", "de", "deep", "de",
     "Achtung! Der offene Pinsel-Roboter erwacht aus Wasser, Pigment und lokalem Code.",
     "DE: Pinsel-Roboter erwacht"),
    ("VGRP_BOOT", "id", "radio", "id",
     "Selamat datang! Robot kuas terbuka sudah bangun, tanpa awan, seratus persen lokal!",
     "ID: Robot kuas bangun"),

    ("VGRP_PAINT_START", "zizek", "clean", "en-si",
     "Prisajsli! Dis iz not a printer, dis iz d tru Lakanijan braš, end šo on!",
     "Zizek: True Lacanian brush"),
    ("VGRP_PAINT_START", "fi", "cavern", "fi",
     "Maalaus alkaa! Pieni sivellin tanssii paperilla ilman pilveä.",
     "FI: Pieni sivellin tanssii"),
    ("VGRP_PAINT_START", "de", "clean", "de",
     "Pinsel runter! Die Farbe fließt, kein Algorithmus aus Kalifornien darf zuschauen.",
     "DE: Farbe fliesst lokal"),
    ("VGRP_PAINT_START", "espeak", "es-419+m5|radio", "es",
     "Fuego en el pincel! Pintura libre y radical en marcha!",
     "ES: Fuego en el pincel"),

    ("VGRP_HOME", "de", "radio", "de",
     "Kalibrierung läuft. Zurück zum Nullpunkt, mein Freund.",
     "DE: Zurueck zum Nullpunkt"),
    ("VGRP_HOME", "id", "clean", "id",
     "Kembali ke titik nol! Kalibrasi mesin kuas sedang berjalan.",
     "ID: Kembali ke titik nol"),

    ("VGRP_WATER_DIP", "de", "flange", "de",
     "Bruce Lee sagte: Sei wie Wasser, mein Freund!",
     "DE: Sei wie Wasser"),
    ("VGRP_WATER_DIP", "fi", "sprite", "fi",
     "Vettä siveltimelle! Puhdasta ja märkää.",
     "FI: Vetta siveltimelle"),

    ("VGRP_COLOR_DIP", "zizek", "clean", "en-si",
     "Aha! Mor pigment! Pjur materijaliti, end šo on!",
     "Zizek: Pure materiality"),
    ("VGRP_COLOR_DIP", "espeak", "fr+whisper|cavern", "fr",
     "Un peu plus de couleur. La machine locale murmure sur le papier.",
     "FR: Plus de couleur"),
    ("VGRP_COLOR_DIP", "espeak", "la+croak|deep", "la",
     "Ex pigmento et aqua, ars mechanica nascitur.",
     "LA: Ars mechanica"),

    ("VGRP_PAUSE", "de", "deep", "de",
     "Es tut mir leid, Dave. Der Pinsel macht kurz Pause.",
     "DE: Tut mir leid Dave"),
    ("VGRP_PAUSE", "id", "cavern", "id",
     "Berhenti sejenak. Dengarkan napas mesin lokal.",
     "ID: Berhenti sejenak"),

    ("VGRP_DONE", "zizek", "clean", "en-si",
     "Maj God, vot a masterpis! No ej pi aj ki, džas ink end pejper, end šo on!",
     "Zizek: What a masterpiece"),
    ("VGRP_DONE", "de", "clean", "de",
     "Fertig gemalt! Ein echtes Meisterwerk aus Erde, Wasser und offenem Code.",
     "DE: Meisterwerk fertig"),
    ("VGRP_DONE", "fi", "clean", "fi",
     "Valmis! Taideteos on syntynyt ilman internetiä.",
     "FI: Valmis ilman netti"),

    ("VGRP_STOP", "de", "radio", "de",
     "Abbruch bestätigt! Der Pinsel fährt sicher nach Hause.",
     "DE: Abbruch bestaetigt"),
]

IMA_INDEX_TABLE = [
    -1, -1, -1, -1, 2, 4, 6, 8,
    -1, -1, -1, -1, 2, 4, 6, 8,
]

IMA_STEP_TABLE = [
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17,
    19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118,
    130, 143, 157, 173, 190, 209, 230, 253, 279, 307,
    337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
    876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066,
    2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428, 4871, 5358,
    5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899,
    15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767,
]


def encode_ima_adpcm(samples: list[int]) -> bytes:
    """Encode signed 16-bit mono PCM into standard Intel/DVI 4-bit IMA-ADPCM (low nibble first)."""
    predictor = 0
    step_index = 0
    out = bytearray()
    low_nibble = None

    for sample in samples:
        step = IMA_STEP_TABLE[step_index]
        diff = sample - predictor
        nibble = 0
        if diff < 0:
            nibble = 8
            diff = -diff

        mask = 4
        delta = 0
        temp_step = step
        for _ in range(3):
            if diff >= temp_step:
                nibble |= mask
                diff -= temp_step
                delta += temp_step
            temp_step >>= 1
            mask >>= 1
        delta += step >> 3

        if nibble & 8:
            predictor -= delta
        else:
            predictor += delta

        if predictor > 32767:
            predictor = 32767
        elif predictor < -32768:
            predictor = -32768

        step_index += IMA_INDEX_TABLE[nibble]
        if step_index < 0:
            step_index = 0
        elif step_index > 88:
            step_index = 88

        if low_nibble is None:
            low_nibble = nibble & 0x0F
        else:
            out.append(low_nibble | ((nibble & 0x0F) << 4))
            low_nibble = None

    if low_nibble is not None:
        out.append(low_nibble)
    return bytes(out)


def make_sniff_wav(path: Path) -> None:
    """Synthesize a crisp 120 ms bandpass-filtered nasal sniff WAV."""
    sr = 22050
    n = int(sr * 0.12)
    rng = random.Random(42)
    raw_path = path.with_suffix(".raw.wav")
    frames = bytearray()
    for i in range(n):
        t = i / float(n - 1)
        env = math.sin(math.pi * t) ** 1.5
        val = int(max(-32767, min(32767, rng.gauss(0.0, 0.30) * env * 32767.0)))
        frames += struct.pack("<h", val)
    with wave.open(str(raw_path), "wb") as wf:
        wf.setnchannels(1)
        wf.setsampwidth(2)
        wf.setframerate(sr)
        wf.writeframes(bytes(frames))

    subprocess.run(
        [
            "ffmpeg", "-y", "-loglevel", "error",
            "-i", str(raw_path),
            "-af", "bandpass=f=1900:width_type=q:w=1.8,highpass=f=900",
            str(path),
        ],
        check=True,
    )
    raw_path.unlink(missing_ok=True)


def synth_clip(idx: int, engine: str, fx_spec: str, text: str, tmp_dir: Path, sniff_wav: Path) -> list[int]:
    raw_wav = tmp_dir / f"clip_{idx}_raw.wav"
    mid_wav = tmp_dir / f"clip_{idx}_mid.wav"
    final_wav = tmp_dir / f"clip_{idx}_final.wav"

    fx_key = fx_spec
    if engine == "zizek":
        speech_wav = tmp_dir / f"clip_{idx}_sp.wav"
        subprocess.run(
            [
                str(PIPER_BIN),
                "--model", str(MODELS["slovenian"]),
                "--length_scale", "0.65",
                "--noise_scale", "1.10",
                "--noise_w", "1.15",
                "--output_file", str(speech_wav),
            ],
            input=text.encode("utf-8"),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            check=True,
        )
        subprocess.run(
            [
                "ffmpeg", "-y", "-loglevel", "error",
                "-i", str(sniff_wav), "-i", str(speech_wav),
                "-filter_complex",
                "[1:a]asetrate=22050*0.93,aresample=22050,atempo=1.08[sp];"
                "[0:a][sp]concat=n=2:v=0:a=1,"
                "equalizer=f=950:t=q:w=1.4:g=4.0,equalizer=f=3600:t=q:w=1.8:g=3.0[out]",
                "-map", "[out]",
                str(raw_wav),
            ],
            check=True,
        )
    elif engine == "espeak":
        ev, fx_key = fx_spec.split("|", 1)
        subprocess.run(
            ["espeak-ng", "-v", ev, "-p", "48", "-s", "148", "-w", str(raw_wav), text],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            check=True,
        )
    else:
        cmd = [str(PIPER_BIN), "--model", str(MODELS[engine]), "--output_file", str(raw_wav)]
        if engine == "fi":
            cmd.extend(["--length_scale", "1.15"])
        subprocess.run(
            cmd,
            input=text.encode("utf-8"),
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            check=True,
        )

    af = FX_FILTERS.get(fx_key)
    if af:
        subprocess.run(
            ["ffmpeg", "-y", "-loglevel", "error", "-i", str(raw_wav), "-af", af, str(mid_wav)],
            check=True,
        )
        src_for_final = mid_wav
    else:
        src_for_final = raw_wav

    # Trim leading/trailing silence (without truncating mid-sentence pauses) + clarity normalization + 11025 Hz mono s16
    subprocess.run(
        [
            "ffmpeg", "-y", "-loglevel", "error",
            "-i", str(src_for_final),
            "-af",
            "silenceremove=start_periods=1:start_threshold=-42dB,"
            "areverse,silenceremove=start_periods=1:start_threshold=-42dB,areverse,"
            "highpass=f=120,lowpass=f=5000,dynaudnorm=f=100:g=7,volume=0.92",
            "-ar", str(SAMPLE_RATE),
            "-ac", "1",
            "-sample_fmt", "s16",
            str(final_wav),
        ],
        check=True,
    )

    with wave.open(str(final_wav), "rb") as wf:
        assert wf.getnchannels() == 1
        assert wf.getsampwidth() == 2
        assert wf.getframerate() == SAMPLE_RATE
        raw_bytes = wf.readframes(wf.getnframes())
    samples = list(struct.unpack(f"<{len(raw_bytes) // 2}h", raw_bytes))
    return samples


def c_escape(s: str) -> str:
    return s.replace("\\", "\\\\").replace('"', '\\"')


def main() -> None:
    if not PIPER_BIN.exists():
        raise FileNotFoundError(f"Missing Piper binary: {PIPER_BIN}")
    for name, path in MODELS.items():
        if not path.exists():
            raise FileNotFoundError(f"Missing model {name}: {path}")

    encoded_clips = []
    total_bytes = 0

    with tempfile.TemporaryDirectory(prefix="brusho_tts_") as td:
        tmp_dir = Path(td)
        sniff_wav = tmp_dir / "sniff.wav"
        make_sniff_wav(sniff_wav)

        for idx, (group, engine, fx_spec, lang, text, label) in enumerate(CLIPS):
            samples = synth_clip(idx, engine, fx_spec, text, tmp_dir, sniff_wav)
            if len(samples) < 2000:
                raise RuntimeError(f"Clip {idx} ({label}) unexpectedly short: {len(samples)} samples")
            adpcm = encode_ima_adpcm(samples)
            dur_s = len(samples) / float(SAMPLE_RATE)
            total_bytes += len(adpcm)
            encoded_clips.append((idx, group, lang, label, len(samples), adpcm, dur_s))
            print(f"[{idx:02d}] {group:<16} {lang:<5} {dur_s:4.2f}s {len(adpcm):6d} B  {label}")

    print(f"Total encoded size: {total_bytes} bytes ({total_bytes / 1024.0:.1f} KB)")
    assert total_bytes < 650_000, f"ADPCM bank too large: {total_bytes} bytes"

    lines = [
        "#pragma once",
        "",
        "#include <stdint.h>",
        "",
        "// Auto-generated by tools/generate_voice_clips.py (11025 Hz mono 4-bit IMA-ADPCM)",
        "",
        "enum VoiceGroup : uint8_t {",
        "    VGRP_BOOT = 0,",
        "    VGRP_PAINT_START,",
        "    VGRP_HOME,",
        "    VGRP_WATER_DIP,",
        "    VGRP_COLOR_DIP,",
        "    VGRP_PAUSE,",
        "    VGRP_DONE,",
        "    VGRP_STOP,",
        "    VGRP_COUNT,",
        "};",
        "",
        "struct VoiceClipMeta {",
        "    const uint8_t *data;",
        "    uint32_t byteLen;",
        "    uint32_t sampleCount;",
        "    VoiceGroup group;",
        "    const char *lang;",
        "    const char *label;",
        "};",
        "",
        f"static constexpr uint32_t VOICE_SAMPLE_RATE = {SAMPLE_RATE}u;",
        f"static constexpr uint8_t VOICE_CLIP_COUNT = {len(encoded_clips)}u;",
        "",
    ]

    for idx, _group, _lang, _label, _samples, adpcm, _dur in encoded_clips:
        lines.append(f"static const uint8_t VOICE_DATA_{idx}[] = {{")
        for off in range(0, len(adpcm), 16):
            chunk = adpcm[off:off + 16]
            hex_vals = ", ".join(f"0x{b:02X}" for b in chunk)
            lines.append(f"    {hex_vals},")
        lines.append("};")
        lines.append("")

    lines.append("static const VoiceClipMeta VOICE_CLIPS[VOICE_CLIP_COUNT] = {")
    for idx, group, lang, label, n_samples, adpcm, _dur in encoded_clips:
        lines.append(
            f'    {{VOICE_DATA_{idx}, {len(adpcm)}u, {n_samples}u, {group}, "{c_escape(lang)}", "{c_escape(label)}"}},'
        )
    lines.append("};")
    lines.append("")

    OUT_HEADER.write_text("\n".join(lines), encoding="utf-8")
    print(f"Wrote {OUT_HEADER}")


if __name__ == "__main__":
    main()
