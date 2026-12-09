#!/usr/bin/python3
"""Probe BLE GATT framings & characteristics on Divoom DitooPro-Light."""
from __future__ import annotations

import sys
import time
from typing import Callable, Dict, List, Optional, Tuple

import dbus
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

MAC = "B1:21:81:5F:34:53"
BLUEZ_SERVICE = "org.bluez"
ADAPTER_PATH = "/org/bluez/hci0"
DEV_PATH = "/org/bluez/hci0/dev_B1_21_81_5F_34_53"

UUID_CTRL = "49535343-aca3-481c-91ec-d85e28a60318"
UUID_READ = "49535343-6daa-4d02-abf6-19569aca69fe"
UUID_RX = "49535343-8841-43f4-a8d4-ecbe34729bb3"
UUID_TX = "49535343-1e4d-4bd9-ba61-23c647249616"


def frame_spp_raw(payload: bytes) -> bytes:
    length = len(payload) + 2
    len_bytes = length.to_bytes(2, "little")
    crc = sum(len_bytes + payload) & 0xFFFF
    return b"\x01" + len_bytes + payload + crc.to_bytes(2, "little") + b"\x02"


def frame_spp_escaped(payload: bytes) -> bytes:
    length = len(payload) + 2
    len_bytes = length.to_bytes(2, "little")
    crc = sum(len_bytes + payload) & 0xFFFF
    inner = len_bytes + payload + crc.to_bytes(2, "little")
    out = bytearray([0x01])
    for b in inner:
        if b == 0x01:
            out.extend((0x03, 0x04))
        elif b == 0x02:
            out.extend((0x03, 0x05))
        elif b == 0x03:
            out.extend((0x03, 0x06))
        else:
            out.append(b)
    out.append(0x02)
    return bytes(out)


def frame_ble_feef_a(payload: bytes, seq: int = 1) -> bytes:
    len_bytes = (len(payload) + 2).to_bytes(2, "little")
    seq_bytes = seq.to_bytes(2, "big")
    body = len_bytes + seq_bytes + b"\x00\x00\x00" + payload
    crc = sum(body) & 0xFFFF
    return b"\xfe\xef\xaa\x55" + body + crc.to_bytes(2, "little")


def frame_ble_feef_b(payload: bytes, seq: int = 1) -> bytes:
    len_bytes = (len(payload) + 7).to_bytes(2, "little")
    seq_bytes = seq.to_bytes(2, "big")
    body = len_bytes + seq_bytes + b"\x00\x00\x00" + payload
    crc = sum(body) & 0xFFFF
    return b"\xfe\xef\xaa\x55" + body + crc.to_bytes(2, "little")


def frame_ble_feef_c(payload: bytes, seq: int = 1) -> bytes:
    len_bytes = (len(payload) + 2).to_bytes(2, "little")
    seq_bytes = seq.to_bytes(2, "little")
    hdr_body = b"\xfe\xef\xaa\x55" + len_bytes + seq_bytes + b"\x00\x00\x00" + payload
    crc = sum(hdr_body) & 0xFFFF
    return hdr_body + crc.to_bytes(2, "little")


def frame_ble_feef_d(payload: bytes, seq: int = 1) -> bytes:
    len_bytes = (len(payload) + 7).to_bytes(2, "little")
    seq_bytes = seq.to_bytes(2, "little")
    hdr_body = b"\xfe\xef\xaa\x55" + len_bytes + seq_bytes + b"\x00\x00\x00" + payload
    crc = sum(hdr_body) & 0xFFFF
    return hdr_body + crc.to_bytes(2, "little")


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


def write_pkt(
    bus: dbus.SystemBus, char_path: str, pkt: bytes, write_type: str
) -> None:
    iface = dbus.Interface(
        bus.get_object(BLUEZ_SERVICE, char_path), "org.bluez.GattCharacteristic1"
    )
    arr = dbus.Array([dbus.Byte(b) for b in pkt], signature="y")
    opts = dbus.Dictionary({"type": dbus.String(write_type)}, signature="sv")
    iface.WriteValue(arr, opts)


def main() -> int:
    DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    ensure_connected(bus)
    chars = resolve_chars(bus)
    print("Resolved characteristics:")
    for u, p in sorted(chars.items()):
        print(f"  {u} -> {p}")

    for req_uuid in (UUID_CTRL, UUID_READ, UUID_RX, UUID_TX):
        if req_uuid not in chars:
            print(f"Missing expected characteristic {req_uuid}")
            return 2

    c_read = dbus.Interface(
        bus.get_object(BLUEZ_SERVICE, chars[UUID_READ]), "org.bluez.GattCharacteristic1"
    )
    try:
        rval = bytes(c_read.ReadValue(dbus.Dictionary({}, signature="sv")))
        print(f"char_read ({UUID_READ}): hex={rval.hex(' ')} ascii={rval!r}")
    except Exception as exc:
        print(f"char_read error: {exc}")

    c_tx = dbus.Interface(
        bus.get_object(BLUEZ_SERVICE, chars[UUID_TX]), "org.bluez.GattCharacteristic1"
    )
    c_ctrl = dbus.Interface(
        bus.get_object(BLUEZ_SERVICE, chars[UUID_CTRL]), "org.bluez.GattCharacteristic1"
    )

    notifications: List[Tuple[str, bytes]] = []
    path_to_uuid = {v: k for k, v in chars.items()}

    def on_props(iface, changed, invalidated, path=None):
        if "Value" in changed:
            raw = bytes(changed["Value"])
            u = path_to_uuid.get(str(path), str(path))
            print(f"[{time.strftime('%H:%M:%S')}] NOTIFY {u}: {raw.hex(' ')}", flush=True)
            if b"\x04\xf7\x55" in raw or b"\x04\x06\x55" in raw:
                return
            notifications.append((u, raw))

    bus.add_signal_receiver(
        on_props,
        signal_name="PropertiesChanged",
        dbus_interface="org.freedesktop.DBus.Properties",
        path_keyword="path",
    )

    c_tx.StartNotify()
    print(f"StartNotify ok on char_tx ({UUID_TX})")
    c_ctrl.StartNotify()
    print(f"StartNotify ok on char_ctrl ({UUID_CTRL})")

    payload_status = bytes([0x46])
    payload_lamp_red = bytes([0x45, 0x01, 255, 0, 0, 100, 0x00, 0x01, 0x00, 0x00, 0x00])
    payload_lamp_green = bytes([0x45, 0x01, 0, 255, 0, 100, 0x00, 0x01, 0x00, 0x00, 0x00])

    probes: List[Tuple[str, str, str, bytes]] = [
        # Probe 1: frame_spp_raw
        ("spp_raw(status) -> char_rx [request]", UUID_RX, "request", frame_spp_raw(payload_status)),
        ("spp_raw(lamp_red) -> char_rx [request]", UUID_RX, "request", frame_spp_raw(payload_lamp_red)),
        ("spp_raw(status) -> char_tx [command]", UUID_TX, "command", frame_spp_raw(payload_status)),
        ("spp_raw(lamp_red) -> char_tx [command]", UUID_TX, "command", frame_spp_raw(payload_lamp_red)),
        ("spp_raw(status) -> char_ctrl [request]", UUID_CTRL, "request", frame_spp_raw(payload_status)),
        ("spp_raw(lamp_red) -> char_ctrl [request]", UUID_CTRL, "request", frame_spp_raw(payload_lamp_red)),
        # Probe 2: frame_spp_escaped
        ("spp_escaped(lamp_red) -> char_rx [command]", UUID_RX, "command", frame_spp_escaped(payload_lamp_red)),
        ("spp_escaped(lamp_red) -> char_rx [request]", UUID_RX, "request", frame_spp_escaped(payload_lamp_red)),
        ("spp_escaped(lamp_red) -> char_tx [command]", UUID_TX, "command", frame_spp_escaped(payload_lamp_red)),
        # Probe 3: frame_ble_feef_a/b/c/d
        ("feef_a(status) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_a(payload_status, 1)),
        ("feef_a(lamp_green) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_a(payload_lamp_green, 2)),
        ("feef_a(status) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_a(payload_status, 3)),
        ("feef_a(lamp_green) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_a(payload_lamp_green, 4)),
        ("feef_b(status) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_b(payload_status, 5)),
        ("feef_b(lamp_green) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_b(payload_lamp_green, 6)),
        ("feef_b(status) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_b(payload_status, 7)),
        ("feef_b(lamp_green) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_b(payload_lamp_green, 8)),
        ("feef_c(status) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_c(payload_status, 9)),
        ("feef_c(lamp_green) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_c(payload_lamp_green, 10)),
        ("feef_c(status) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_c(payload_status, 11)),
        ("feef_c(lamp_green) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_c(payload_lamp_green, 12)),
        ("feef_d(status) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_d(payload_status, 13)),
        ("feef_d(lamp_green) -> char_rx [command]", UUID_RX, "command", frame_ble_feef_d(payload_lamp_green, 14)),
        ("feef_d(status) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_d(payload_status, 15)),
        ("feef_d(lamp_green) -> char_rx [request]", UUID_RX, "request", frame_ble_feef_d(payload_lamp_green, 16)),
    ]

    winning_probe: Optional[Tuple[str, str, str]] = None
    try:
        for label, uuid, wtype, pkt in probes:
            print(f"\n-> {label}\n   hex={pkt.hex(' ')}", flush=True)
            write_pkt(bus, chars[uuid], pkt, wtype)
            pump_glib(0.8)
            if notifications:
                print(f"\n*** ACK RECEIVED after probe: {label} ***", flush=True)
                winning_probe = (label, uuid, wtype)
                break
    finally:
        for obj in (c_tx, c_ctrl):
            try:
                obj.StopNotify()
            except Exception:
                pass

    print(f"\nSummary: notifications={len(notifications)} winning_probe={winning_probe}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
