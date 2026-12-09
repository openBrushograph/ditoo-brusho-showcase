#!/usr/bin/python3
"""Standalone BLE GATT test tool for Divoom Ditoo-light (no external repo imports)."""
from __future__ import annotations

import argparse
import math
import subprocess
import sys
import time
from typing import Dict, List, Optional, Sequence, Tuple

import dbus

DEFAULT_MAC = "11:75:58:24:6E:39"
DEFAULT_SERVICE_UUID = "49535343-fe7d-4ae5-8fa9-9fafd205e455"
DEFAULT_CHAR_UUID = "49535343-8841-43f4-a8d4-ecbe34729bb3"
DEFAULT_NOTIFY_UUID = "49535343-1e4d-4bd9-ba61-23c647249616"

BLUEZ_SERVICE = "org.bluez"
DBUS_OM_IFACE = "org.freedesktop.DBus.ObjectManager"
DBUS_PROP_IFACE = "org.freedesktop.DBus.Properties"
GATT_SVC_IFACE = "org.bluez.GattService1"
GATT_CHAR_IFACE = "org.bluez.GattCharacteristic1"
DEVICE_IFACE = "org.bluez.Device1"

Pixel = Tuple[int, int, int]


def build_packet(payload: bytes) -> bytes:
    """Wrap payload in Divoom 0x01..0x02 framing."""
    length = len(payload) + 2
    len_bytes = length.to_bytes(2, "little")
    crc = sum(len_bytes + payload) & 0xFFFF
    crc_bytes = crc.to_bytes(2, "little")
    return b"\x01" + len_bytes + payload + crc_bytes + b"\x02"


def cmd_brightness(level: int) -> bytes:
    level = max(0, min(100, int(level)))
    return build_packet(bytes([0x74, level]))


def cmd_lamp(r: int, g: int, b: int, brightness: int = 80) -> bytes:
    r = max(0, min(255, int(r)))
    g = max(0, min(255, int(g)))
    b = max(0, min(255, int(b)))
    brightness = max(0, min(100, int(brightness)))
    payload = bytes([0x45, 0x01, r, g, b, brightness, 0x00, 0x01, 0x00, 0x00, 0x00])
    return build_packet(payload)


def _pack_lsb_palette(pixels: Sequence[Pixel]) -> Tuple[int, bytes, bytes]:
    palette: List[Pixel] = []
    color_idx: Dict[Pixel, int] = {}
    indices: List[int] = []
    for rgb in pixels:
        c = (int(rgb[0]) & 0xFF, int(rgb[1]) & 0xFF, int(rgb[2]) & 0xFF)
        if c not in color_idx:
            color_idx[c] = len(palette)
            palette.append(c)
        indices.append(color_idx[c])

    n_colors = len(palette)
    bpp = max(1, math.ceil(math.log2(max(2, n_colors))))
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
    return n_colors, bytes(pal_bytes), bytes(packed)


def encode_16x16_frame(pixels: Sequence[Pixel]) -> bytes:
    """Encode 256 RGB pixels into a live 0x44 packet."""
    if len(pixels) != 256:
        raise ValueError(f"Expected 256 pixels, got {len(pixels)}")
    n_colors, pal_bytes, packed = _pack_lsb_palette(pixels)
    frame_len = 7 + len(pal_bytes) + len(packed)
    header = (
        bytes([0xAA])
        + frame_len.to_bytes(2, "little")
        + (0).to_bytes(2, "little")
        + bytes([0x00, n_colors & 0xFF])
    )
    payload = bytes([0x44, 0x00, 0x0A, 0x0A, 0x04]) + header + pal_bytes + packed
    return build_packet(payload)


def make_test_crosshair_frame() -> List[Pixel]:
    """Generate a 3-color 16x16 cyan border + magenta brush crosshair on black."""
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
    return pixels


def _mac_to_path_suffix(mac: str) -> str:
    return "dev_" + mac.strip().upper().replace(":", "_")


def _get_managed_objects() -> Dict[str, Dict[str, Dict]]:
    bus = dbus.SystemBus()
    om = dbus.Interface(bus.get_object(BLUEZ_SERVICE, "/"), DBUS_OM_IFACE)
    return om.GetManagedObjects()


def find_device_path(objects: Dict[str, Dict[str, Dict]], mac: str) -> Optional[str]:
    suffix = _mac_to_path_suffix(mac)
    for path, ifaces in objects.items():
        if DEVICE_IFACE in ifaces and path.endswith(suffix):
            return str(path)
    return None


def list_gatt_attributes(mac: str) -> Tuple[Optional[str], List[Dict]]:
    objects = _get_managed_objects()
    dev_path = find_device_path(objects, mac)
    if not dev_path:
        return None, []

    services: Dict[str, Dict] = {}
    chars: List[Dict] = []

    for path, ifaces in sorted(objects.items()):
        if not path.startswith(dev_path + "/"):
            continue
        if GATT_SVC_IFACE in ifaces:
            props = ifaces[GATT_SVC_IFACE]
            services[str(path)] = {
                "path": str(path),
                "uuid": str(props.get("UUID", "")),
                "primary": bool(props.get("Primary", False)),
            }
        elif GATT_CHAR_IFACE in ifaces:
            props = ifaces[GATT_CHAR_IFACE]
            svc_path = str(props.get("Service", ""))
            chars.append(
                {
                    "path": str(path),
                    "uuid": str(props.get("UUID", "")),
                    "service": svc_path,
                    "service_uuid": services.get(svc_path, {}).get("uuid", ""),
                    "flags": [str(f) for f in props.get("Flags", [])],
                    "mtu": int(props["MTU"]) if "MTU" in props else None,
                    "notifying": bool(props.get("Notifying", False))
                    if "Notifying" in props
                    else None,
                }
            )
    return dev_path, chars


def print_gatt_attributes(mac: str) -> int:
    objects = _get_managed_objects()
    dev_path = find_device_path(objects, mac)
    if not dev_path:
        print(f"Device {mac} not found in BlueZ ObjectManager.")
        return 1

    dev_props = objects[dev_path].get(DEVICE_IFACE, {})
    print(
        f"Device: {dev_path} | Name={dev_props.get('Name')} "
        f"| Connected={bool(dev_props.get('Connected', False))} "
        f"| ServicesResolved={bool(dev_props.get('ServicesResolved', False))}"
    )

    _, chars = list_gatt_attributes(mac)
    if not chars:
        print("No GATT characteristics exposed by BlueZ for this device.")
        return 2

    for ch in chars:
        print(
            f"  Char {ch['uuid']} (svc={ch['service_uuid']})\n"
            f"    path={ch['path']}\n"
            f"    flags={ch['flags']} mtu={ch['mtu']} notifying={ch['notifying']}"
        )
    return 0


def find_characteristic(
    mac: str, char_uuid: str
) -> Tuple[Optional[Dict], List[Dict]]:
    _, chars = list_gatt_attributes(mac)
    target = char_uuid.lower()
    for ch in chars:
        if ch["uuid"].lower() == target:
            return ch, chars
    return None, chars


def write_dbus_packet(
    char_info: Dict,
    packet: bytes,
    write_type: str = "command",
    chunk_size: Optional[int] = None,
    delay_ms: int = 15,
) -> None:
    bus = dbus.SystemBus()
    char_obj = bus.get_object(BLUEZ_SERVICE, char_info["path"])
    char_iface = dbus.Interface(char_obj, GATT_CHAR_IFACE)
    prop_iface = dbus.Interface(char_obj, DBUS_PROP_IFACE)

    mtu = char_info.get("mtu")
    try:
        mtu_val = prop_iface.Get(GATT_CHAR_IFACE, "MTU")
        mtu = int(mtu_val)
    except Exception:
        pass

    eff_chunk = chunk_size
    if eff_chunk is None:
        eff_chunk = max(20, mtu - 3) if mtu and mtu > 23 else 20

    print(
        f"Writing {len(packet)} bytes to {char_info['uuid']} "
        f"(type={write_type}, chunk={eff_chunk}, mtu={mtu}, delay={delay_ms}ms)"
    )
    print(f"Hex: {packet.hex(' ')}")

    opts = dbus.Dictionary({"type": dbus.String(write_type)}, signature="sv")
    for idx in range(0, len(packet), eff_chunk):
        chunk = packet[idx : idx + eff_chunk]
        arr = dbus.Array([dbus.Byte(b) for b in chunk], signature="y")
        char_iface.WriteValue(arr, opts)
        if idx + eff_chunk < len(packet) and delay_ms > 0:
            time.sleep(delay_ms / 1000.0)


def write_gatttool_packet(
    mac: str,
    handle: str,
    packet: bytes,
    addr_type: str = "public",
    write_type: str = "command",
    chunk_size: int = 20,
    delay_ms: int = 15,
) -> int:
    cmd_flag = "--char-write-req" if write_type == "request" else "--char-write"
    print(
        f"Fallback gatttool write {len(packet)} bytes to {mac} ({addr_type}) "
        f"handle={handle} {cmd_flag} chunk={chunk_size}"
    )
    print(f"Hex: {packet.hex(' ')}")
    for idx in range(0, len(packet), chunk_size):
        chunk = packet[idx : idx + chunk_size]
        args = [
            "gatttool",
            "-t",
            addr_type,
            "-b",
            mac,
            cmd_flag,
            f"--handle={handle}",
            f"--value={chunk.hex()}",
        ]
        res = subprocess.run(args, capture_output=True, text=True, timeout=10)
        if res.returncode != 0:
            print(f"gatttool failed (rc={res.returncode}): {res.stdout} {res.stderr}".strip())
            return res.returncode
        if res.stdout.strip():
            print(f"gatttool stdout: {res.stdout.strip()}")
        if idx + chunk_size < len(packet) and delay_ms > 0:
            time.sleep(delay_ms / 1000.0)
    return 0


def parse_rgb(val: str) -> Tuple[int, int, int]:
    parts = [p.strip() for p in val.split(",")]
    if len(parts) != 3:
        raise argparse.ArgumentTypeError("Expected R,G,B (e.g. 0,255,128)")
    return int(parts[0]), int(parts[1]), int(parts[2])


def main() -> int:
    parser = argparse.ArgumentParser(description="Test BLE GATT control of Divoom Ditoo-light.")
    parser.add_argument("--mac", default=DEFAULT_MAC, help=f"Target BLE MAC (default: {DEFAULT_MAC})")
    parser.add_argument("--list", action="store_true", help="Dump BlueZ GATT services and characteristics")
    parser.add_argument("--brightness", type=int, help="Send brightness command (0..100)")
    parser.add_argument("--lamp", type=parse_rgb, help="Send mood lamp R,G,B command (e.g. 0,255,128)")
    parser.add_argument("--frame", action="store_true", help="Send 16x16 cyan/magenta crosshair frame")
    parser.add_argument("--char-uuid", default=DEFAULT_CHAR_UUID, help="Target GATT write characteristic UUID")
    parser.add_argument(
        "--write-type",
        choices=["command", "request"],
        default="command",
        help="BlueZ WriteValue type: 'command' (write-without-response) or 'request' (write-with-response)",
    )
    parser.add_argument("--chunk", type=int, default=None, help="Override BLE write chunk size in bytes")
    parser.add_argument("--delay-ms", type=int, default=15, help="Inter-chunk delay in ms (default: 15)")
    parser.add_argument("--gatttool-handle", help="Fallback: write directly using gatttool handle (e.g. 0x000c)")
    parser.add_argument(
        "--addr-type",
        choices=["public", "random"],
        default="public",
        help="Address type for --gatttool-handle fallback",
    )

    args = parser.parse_args()

    if args.list:
        rc = print_gatt_attributes(args.mac)
        if not (args.brightness is not None or args.lamp or args.frame):
            return rc

    packets: List[Tuple[str, bytes]] = []
    if args.brightness is not None:
        packets.append((f"brightness({args.brightness})", cmd_brightness(args.brightness)))
    if args.lamp:
        r, g, b = args.lamp
        packets.append((f"lamp({r},{g},{b})", cmd_lamp(r, g, b, 80)))
    if args.frame:
        packets.append(("frame(crosshair)", encode_16x16_frame(make_test_crosshair_frame())))

    if not packets:
        if not args.list:
            parser.print_help()
        return 0

    if args.gatttool_handle:
        chunk_sz = args.chunk or 20
        for label, pkt in packets:
            print(f"\n--- Sending {label} via gatttool ---")
            rc = write_gatttool_packet(
                args.mac,
                args.gatttool_handle,
                pkt,
                addr_type=args.addr_type,
                write_type=args.write_type,
                chunk_size=chunk_sz,
                delay_ms=args.delay_ms,
            )
            if rc != 0:
                return rc
        return 0

    ch, all_chars = find_characteristic(args.mac, args.char_uuid)
    if not ch:
        print(f"Characteristic {args.char_uuid} not found on {args.mac} via BlueZ D-Bus.")
        if all_chars:
            print("Available characteristics:")
            for c in all_chars:
                print(f"  - {c['uuid']} flags={c['flags']}")
        else:
            print("No GATT characteristics found in BlueZ. Try disconnecting Classic ACL and forcing a BLE connection, or pass --gatttool-handle.")
        return 2

    for label, pkt in packets:
        print(f"\n--- Sending {label} ---")
        try:
            write_dbus_packet(
                ch,
                pkt,
                write_type=args.write_type,
                chunk_size=args.chunk,
                delay_ms=args.delay_ms,
            )
        except dbus.exceptions.DBusException as exc:
            print(f"DBus write error on {label}: {exc}")
            return 3
        time.sleep(0.05)

    print("\nDone.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
