#!/usr/bin/python3
"""Targeted BLE GATT probe on DitooPro-Light: Test A (0x01..0x02) & Test B (FE EF AA 55 + SetUTC)."""
from __future__ import annotations

import datetime
import math
import sys
import time
from typing import Dict, List, Sequence, Tuple

import dbus
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

BLUEZ_SERVICE = "org.bluez"
ADAPTER_PATH = "/org/bluez/hci0"
DEV_PATH = "/org/bluez/hci0/dev_B1_21_81_5F_34_53"

UUID_RX = "49535343-8841-43f4-a8d4-ecbe34729bb3"
UUID_TX = "49535343-1e4d-4bd9-ba61-23c647249616"

Pixel = Tuple[int, int, int]


def frame_spp_raw(payload: bytes) -> bytes:
    length = len(payload) + 2
    len_bytes = length.to_bytes(2, "little")
    crc = sum(len_bytes + payload) & 0xFFFF
    return b"\x01" + len_bytes + payload + crc.to_bytes(2, "little") + b"\x02"


def frame_ble_feef(payload: bytes, seq: int, len_offset: int) -> bytes:
    len_bytes = (len(payload) + len_offset).to_bytes(2, "little")
    seq_bytes = seq.to_bytes(2, "big")
    body = len_bytes + seq_bytes + b"\x00\x00\x00" + payload
    crc = sum(body) & 0xFFFF
    return b"\xfe\xef\xaa\x55" + body + crc.to_bytes(2, "little")


def payload_set_datetime() -> bytes:
    now = datetime.datetime.now()
    return bytes([
        0x18,
        now.year % 100,
        now.year // 100,
        now.month,
        now.day,
        now.hour,
        now.minute,
        now.second,
        0x00,
    ])


def payload_lamp(r: int, g: int, b: int, brightness: int = 100) -> bytes:
    return bytes([0x45, 0x01, r, g, b, brightness, 0x00, 0x01, 0x00, 0x00, 0x00])


def payload_crosshair_frame() -> bytes:
    black: Pixel = (0, 0, 0)
    cyan: Pixel = (0, 255, 255)
    magenta: Pixel = (255, 0, 200)
    pixels: List[Pixel] = []
    for y in range(16):
        for x in range(16):
            if x in (0, 15) or y in (0, 15):
                pixels.append(cyan)
            elif x in (7, 8) or y in (7, 8):
                pixels.append(magenta)
            else:
                pixels.append(black)

    palette: List[Pixel] = []
    cidx: Dict[Pixel, int] = {}
    indices: List[int] = []
    for c in pixels:
        if c not in cidx:
            cidx[c] = len(palette)
            palette.append(c)
        indices.append(cidx[c])

    bpp = max(1, math.ceil(math.log2(max(2, len(palette)))))
    bitbuf = 0
    bitlen = 0
    packed = bytearray()
    for idx in indices:
        bitbuf |= idx << bitlen
        bitlen += bpp
        while bitlen >= 8:
            packed.append(bitbuf & 0xFF)
            bitbuf >>= 8
            bitlen -= 8
    if bitlen > 0:
        packed.append(bitbuf & 0xFF)

    pal_bytes = bytearray()
    for pr, pg, pb in palette:
        pal_bytes.extend((pr, pg, pb))

    frame_len = 7 + len(pal_bytes) + len(packed)
    header = (
        bytes([0xAA])
        + frame_len.to_bytes(2, "little")
        + (0).to_bytes(2, "little")
        + bytes([0x00, len(palette) & 0xFF])
    )
    return bytes([0x44, 0x00, 0x0A, 0x0A, 0x04]) + header + bytes(pal_bytes) + bytes(packed)


def ensure_connected(bus: dbus.SystemBus) -> None:
    om = dbus.Interface(bus.get_object(BLUEZ_SERVICE, "/"), "org.freedesktop.DBus.ObjectManager")
    objs = om.GetManagedObjects()
    dev_obj = objs.get(DEV_PATH, {}).get("org.bluez.Device1")
    if dev_obj and bool(dev_obj.get("Connected")) and bool(dev_obj.get("ServicesResolved")):
        return

    adapter = dbus.Interface(bus.get_object(BLUEZ_SERVICE, ADAPTER_PATH), "org.bluez.Adapter1")
    dev = dbus.Interface(bus.get_object(BLUEZ_SERVICE, DEV_PATH), "org.bluez.Device1")
    props = dbus.Interface(bus.get_object(BLUEZ_SERVICE, DEV_PATH), "org.freedesktop.DBus.Properties")
    adapter.SetDiscoveryFilter({"Transport": dbus.String("le")})
    adapter.StartDiscovery()
    time.sleep(3.0)
    try:
        dev.Connect()
    finally:
        try:
            adapter.StopDiscovery()
        except Exception:
            pass
    for _ in range(20):
        if bool(props.Get("org.bluez.Device1", "ServicesResolved")):
            return
        time.sleep(0.25)
    raise RuntimeError("ServicesResolved did not become True")


def resolve_chars(bus: dbus.SystemBus) -> Dict[str, str]:
    om = dbus.Interface(bus.get_object(BLUEZ_SERVICE, "/"), "org.freedesktop.DBus.ObjectManager")
    objs = om.GetManagedObjects()
    chars: Dict[str, str] = {}
    for p, ifaces in objs.items():
        if p.startswith(DEV_PATH + "/") and "org.bluez.GattCharacteristic1" in ifaces:
            uuid = str(ifaces["org.bluez.GattCharacteristic1"]["UUID"]).lower()
            chars[uuid] = str(p)
    return chars


def pump_glib(sec: float) -> None:
    loop = GLib.MainLoop()
    GLib.timeout_add(int(sec * 1000), loop.quit)
    loop.run()


def send_packet(c_rx: dbus.Interface, pkt: bytes, chunk_size: int = 20, delay_ms: int = 20) -> None:
    opts = dbus.Dictionary({"type": dbus.String("command")}, signature="sv")
    for idx in range(0, len(pkt), chunk_size):
        chunk = pkt[idx : idx + chunk_size]
        arr = dbus.Array([dbus.Byte(b) for b in chunk], signature="y")
        c_rx.WriteValue(arr, opts)
        if idx + chunk_size < len(pkt) and delay_ms > 0:
            time.sleep(delay_ms / 1000.0)


def main() -> int:
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    ensure_connected(bus)
    chars = resolve_chars(bus)

    if UUID_RX not in chars or UUID_TX not in chars:
        print("Missing RX or TX characteristic:", chars)
        return 2

    c_rx = dbus.Interface(bus.get_object(BLUEZ_SERVICE, chars[UUID_RX]), "org.bluez.GattCharacteristic1")
    c_tx = dbus.Interface(bus.get_object(BLUEZ_SERVICE, chars[UUID_TX]), "org.bluez.GattCharacteristic1")

    all_notifies: List[Tuple[str, bytes]] = []
    cmd_acks: List[Tuple[str, bytes]] = []

    def on_props(iface, changed, invalidated, path=None):
        if str(path) != chars[UUID_TX] or "Value" not in changed:
            return
        raw = bytes(changed["Value"])
        all_notifies.append((time.strftime("%H:%M:%S"), raw))
        tag = "HEARTBEAT" if b"\x04\xf7\x55" in raw else "CMD_ACK"
        if tag == "CMD_ACK":
            cmd_acks.append((time.strftime("%H:%M:%S"), raw))
        print(f"[{time.strftime('%H:%M:%S')}] NOTIFY ({tag}): {raw.hex(' ')}", flush=True)

    bus.add_signal_receiver(
        on_props,
        signal_name="PropertiesChanged",
        dbus_interface="org.freedesktop.DBus.Properties",
        path_keyword="path",
    )

    c_tx.StartNotify()
    print(f"StartNotify active on {chars[UUID_TX]}; settling 0.6s...", flush=True)
    pump_glib(0.6)

    try:
        # --- Test A: 0x01..0x02 unescaped on char_rx [command] ---
        print("\n=== TEST A: 0x01..0x02 unescaped on char_rx [command] ===", flush=True)
        test_a = [
            ("set_datetime(0x18)", frame_spp_raw(payload_set_datetime())),
            ("get_alarms(0x42)", frame_spp_raw(bytes([0x42]))),
            ("lamp_red(0x45 0x01)", frame_spp_raw(payload_lamp(255, 0, 0, 100))),
            ("visualizer(0x45 0x04 0x02)", frame_spp_raw(bytes([0x45, 0x04, 0x02]))),
        ]
        for label, pkt in test_a:
            print(f"-> A:{label} ({len(pkt)}B): {pkt.hex(' ')}", flush=True)
            send_packet(c_rx, pkt)
            pump_glib(1.0)
            if cmd_acks:
                print(f"*** Command ACK in Test A after {label}! Sending 16x16 crosshair frame... ***", flush=True)
                fpkt = frame_spp_raw(payload_crosshair_frame())
                print(f"-> A:crosshair(0x44) ({len(fpkt)}B)", flush=True)
                send_packet(c_rx, fpkt, chunk_size=20, delay_ms=20)
                pump_glib(1.2)
                return 0

        # --- Test B: FE EF AA 55 with SetUTC (seq=0x0001) + seq_hi=0x01 ---
        print("\n=== TEST B1: FE EF AA 55 (len=payload+7) + seq_hi=0x01 ===", flush=True)
        test_b1 = [
            ("set_datetime(0x18) seq=0x0001", frame_ble_feef(payload_set_datetime(), 0x0001, 7)),
            ("get_alarms(0x42) seq=0x0102", frame_ble_feef(bytes([0x42]), 0x0102, 7)),
            ("lamp_green(0x45 0x01) seq=0x0103", frame_ble_feef(payload_lamp(0, 255, 0, 100), 0x0103, 7)),
            ("crosshair(0x44) seq=0x0104", frame_ble_feef(payload_crosshair_frame(), 0x0104, 7)),
        ]
        for label, pkt in test_b1:
            print(f"-> B1:{label} ({len(pkt)}B): {pkt[:28].hex(' ')}{' ...' if len(pkt) > 28 else ''}", flush=True)
            send_packet(c_rx, pkt, chunk_size=20, delay_ms=20)
            pump_glib(1.0)
            if cmd_acks:
                print(f"*** Command ACK in Test B1 after {label}! ***", flush=True)
                return 0

        print("\n=== TEST B2: FE EF AA 55 (len=payload+2) + seq_hi=0x01 ===", flush=True)
        test_b2 = [
            ("set_datetime(0x18) seq=0x0001", frame_ble_feef(payload_set_datetime(), 0x0001, 2)),
            ("get_alarms(0x42) seq=0x0102", frame_ble_feef(bytes([0x42]), 0x0102, 2)),
            ("lamp_blue(0x45 0x01) seq=0x0103", frame_ble_feef(payload_lamp(0, 0, 255, 100), 0x0103, 2)),
        ]
        for label, pkt in test_b2:
            print(f"-> B2:{label} ({len(pkt)}B): {pkt.hex(' ')}", flush=True)
            send_packet(c_rx, pkt, chunk_size=20, delay_ms=20)
            pump_glib(1.0)
            if cmd_acks:
                print(f"*** Command ACK in Test B2 after {label}! ***", flush=True)
                return 0
    finally:
        try:
            c_tx.StopNotify()
        except Exception:
            pass
        print(f"\nDone. total_notifies={len(all_notifies)} cmd_acks={len(cmd_acks)}", flush=True)

    return 0


if __name__ == "__main__":
    sys.exit(main())
