#!/usr/bin/env python3
"""Reboot a running Modxo into BOOTSEL via the Pico USB reset interface, then copy a UF2.

Designed to run as root in a privileged container with /dev mounted.
Baud-rate BOOTSEL is disabled in this firmware (see CMakeLists.txt), so we
use vendor interface 4 (RESET_INTERFACE_PROTOCOL=1) instead.
"""

from __future__ import annotations

import argparse
import ctypes as C
import ctypes.util
import glob
import os
import subprocess
import sys
import time


def libusb():
    name = ctypes.util.find_library("usb-1.0")
    if not name:
        raise SystemExit("libusb-1.0 not found")
    usb = C.CDLL(name)
    usb.libusb_init.argtypes = [C.POINTER(C.c_void_p)]
    usb.libusb_exit.argtypes = [C.c_void_p]
    usb.libusb_open_device_with_vid_pid.argtypes = [
        C.c_void_p,
        C.c_uint16,
        C.c_uint16,
    ]
    usb.libusb_open_device_with_vid_pid.restype = C.c_void_p
    usb.libusb_claim_interface.argtypes = [C.c_void_p, C.c_int]
    usb.libusb_control_transfer.argtypes = [
        C.c_void_p,
        C.c_uint8,
        C.c_uint8,
        C.c_uint16,
        C.c_uint16,
        C.c_void_p,
        C.c_uint16,
        C.c_uint,
    ]
    usb.libusb_control_transfer.restype = C.c_int
    usb.libusb_release_interface.argtypes = [C.c_void_p, C.c_int]
    usb.libusb_close.argtypes = [C.c_void_p]
    usb.libusb_detach_kernel_driver.argtypes = [C.c_void_p, C.c_int]
    usb.libusb_kernel_driver_active.argtypes = [C.c_void_p, C.c_int]
    usb.libusb_kernel_driver_active.restype = C.c_int
    usb.libusb_set_auto_detach_kernel_driver.argtypes = [C.c_void_p, C.c_int]
    return usb


def reboot_bootsel(iface: int = 4) -> None:
    usb = libusb()
    ctx = C.c_void_p()
    if usb.libusb_init(C.byref(ctx)) != 0:
        raise SystemExit("libusb_init failed")

    running = usb.libusb_open_device_with_vid_pid(ctx, 0x2E8A, 0x000A)
    bootsel = usb.libusb_open_device_with_vid_pid(ctx, 0x2E8A, 0x0003)
    if bootsel:
        print("already in BOOTSEL")
        usb.libusb_close(bootsel)
        usb.libusb_exit(ctx)
        return
    if not running:
        usb.libusb_exit(ctx)
        raise SystemExit("Modxo device 2e8a:000a not found")

    print(f"opened Modxo; claiming reset iface {iface}")
    usb.libusb_set_auto_detach_kernel_driver(running, 1)
    if usb.libusb_kernel_driver_active(running, iface) == 1:
        usb.libusb_detach_kernel_driver(running, iface)
    claim = usb.libusb_claim_interface(running, iface)
    print(f"claim={claim}")
    # Match picotool: Host->Device | Class | Interface (0x21), RESET_REQUEST_BOOTSEL=1.
    # Vendor-type 0x41 stalls on this interface; IO errors after a successful
    # reboot are expected because the device drops off the bus mid-transfer.
    rc = usb.libusb_control_transfer(running, 0x21, 0x01, 0x0000, iface, None, 0, 2000)
    print(f"BOOTSEL control transfer rc={rc}")
    # Device drops off the bus; ignore cleanup errors.
    try:
        usb.libusb_release_interface(running, iface)
    except Exception:
        pass
    try:
        usb.libusb_close(running)
    except Exception:
        pass
    usb.libusb_exit(ctx)


def wait_rp2_block(timeout_s: float = 15.0) -> str:
    deadline = time.time() + timeout_s
    labels = (
        "/dev/disk/by-label/RPI-RP2",
        "/dev/disk/by-label/RPI-RP2350",
    )
    while time.time() < deadline:
        for cand in labels:
            if os.path.exists(cand):
                return os.path.realpath(cand)
        # Also notice the USB device even before the block node appears.
        for p in glob.glob("/sys/bus/usb/devices/*/idProduct"):
            try:
                if open(p, encoding="utf-8").read().strip() != "0003":
                    continue
                if (
                    open(
                        os.path.join(os.path.dirname(p), "idVendor"),
                        encoding="utf-8",
                    )
                    .read()
                    .strip()
                    != "2e8a"
                ):
                    continue
                print(f"saw BOOTSEL USB at {os.path.dirname(p)}")
            except OSError:
                pass
        time.sleep(0.2)
    raise SystemExit("timed out waiting for RPI-RP2 mass storage")


def flash_uf2(uf2_path: str, blockdev: str, mnt: str = "/mnt/rp2") -> None:
    os.makedirs(mnt, exist_ok=True)
    subprocess.run(["umount", mnt], stderr=subprocess.DEVNULL, check=False)
    subprocess.run(["umount", blockdev], stderr=subprocess.DEVNULL, check=False)
    r = subprocess.run(
        ["mount", "-t", "vfat", blockdev, mnt],
        capture_output=True,
        text=True,
        check=False,
    )
    if r.returncode != 0:
        raise SystemExit(f"mount failed: {r.stderr.strip()}")

    dst = os.path.join(mnt, os.path.basename(uf2_path))
    print(f"copying {uf2_path} -> {dst} ({os.path.getsize(uf2_path)} bytes)")
    with open(uf2_path, "rb") as src, open(dst, "wb") as out:
        while True:
            chunk = src.read(256 * 1024)
            if not chunk:
                break
            out.write(chunk)
        out.flush()
        os.fsync(out.fileno())
    subprocess.run(["sync"], check=False)
    subprocess.run(["umount", mnt], check=False)
    print("UF2 written; board should reboot into firmware")


def main() -> None:
    ap = argparse.ArgumentParser()
    ap.add_argument("uf2", help="Path to .uf2 to flash")
    ap.add_argument("--iface", type=int, default=4, help="USB reset interface number")
    args = ap.parse_args()
    if not os.path.isfile(args.uf2):
        raise SystemExit(f"UF2 not found: {args.uf2}")

    reboot_bootsel(args.iface)
    print("waiting for BOOTSEL mass storage...")
    node = wait_rp2_block()
    print(f"found block device {node}")
    flash_uf2(args.uf2, node)


if __name__ == "__main__":
    main()
