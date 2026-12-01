#!/usr/bin/python3
# SPDX-License-Identifier: GPL-2.0-only
"""Select the Linux USB-stream transport for a TASCAM US-122MKII."""

import argparse
import fcntl
import os
from pathlib import Path
import subprocess
import sys

USB = Path("/sys/bus/usb")
DRIVER = "snd-usb-us122l"
NATIVE = "snd-usb-tascam122"
GENERIC = "snd-usb-audio"


def attr(path):
    return path.read_text().strip()


def devices(usb=USB):
    result = []
    for path in sorted((usb / "devices").glob("*")):
        try:
            if attr(path / "idVendor") == "0644" and attr(path / "idProduct") == "8021":
                result.append(path)
        except FileNotFoundError:
            continue
    return result


def interfaces(device):
    configuration = attr(device / "bConfigurationValue")
    paths = [device.parent / f"{device.name}:{configuration}.{n}" for n in (0, 1)]
    for number, path in enumerate(paths):
        if int(attr(path / "bInterfaceNumber"), 16) != number:
            raise RuntimeError(f"Interfaz USB inesperada en {path}")
    return paths


def owner(interface):
    link = interface / "driver"
    return link.resolve(strict=True).name if link.is_symlink() else None


def select(device_name):
    found = devices()
    if device_name:
        found = [dev for dev in found if dev.name == device_name]
    if len(found) != 1:
        names = ", ".join(dev.name for dev in found)
        raise RuntimeError(f"Se esperaba una US-122MKII. Encontradas: {len(found)} {names}. "
                           "Para elegir una, usa --device PUERTO.")
    return found[0]


def endpoints(device):
    for interface in interfaces(device):
        for ep in sorted(interface.glob("ep_*")):
            yield f"{interface.name} {ep.name} {attr(ep / 'type')} {attr(ep / 'direction')}"


def card_number(device):
    audio = interfaces(device)[1]
    driver = owner(audio)
    if driver not in (DRIVER, NATIVE):
        raise RuntimeError("El transporte dúplex no está activo. Ejecuta sudo us122mkii activate.")
    cards = sorted((audio / "sound").glob("card[0-9]*"))
    if len(cards) != 1:
        raise RuntimeError(f"ALSA no registró una sola tarjeta bajo {audio}.")
    number = int(cards[0].name[4:])
    audio_nodes = ([f"pcmC{number}D0p", f"pcmC{number}D0c"] if driver == NATIVE
                   else [f"hwC{number}D0"])
    for node in [*audio_nodes, f"midiC{number}D0"]:
        if not Path("/dev/snd", node).exists():
            raise RuntimeError(f"Falta /dev/snd/{node}. Revisa el registro del kernel.")
    return number


def pcm_name(dev, number):
    if owner(interfaces(dev)[1]) == NATIVE:
        return f"hw:{number},0"
    return f"us122mkii:CARD={number}"


def bind(interface, driver, action):
    node = USB / "drivers" / driver / action
    node.write_text(interface.name)


def switch(paths, target, verify, get_owner=owner, write=bind):
    previous = [get_owner(p) for p in paths]
    if any(driver not in (None, DRIVER, GENERIC, NATIVE) for driver in previous):
        raise RuntimeError(f"Un controlador distinto tiene la interfaz: {previous}")
    try:
        for p in paths:
            driver = get_owner(p)
            if driver and driver != target:
                write(p, driver, "unbind")
        for p in paths:
            if get_owner(p) != target:
                write(p, target, "bind")
        verify()
    except (OSError, RuntimeError) as exc:
        # A composite driver's probe/disconnect may claim/release both interfaces.
        errors = []
        for p, wanted in zip(reversed(paths), reversed(previous)):
            try:
                current = get_owner(p)
                if current and current != wanted and current == target:
                    write(p, current, "unbind")
            except OSError as err:
                errors.append(str(err))
        for p, wanted in zip(paths, previous):
            try:
                if wanted and get_owner(p) is None:
                    write(p, wanted, "bind")
            except OSError as err:
                errors.append(str(err))
        if errors:
            raise RuntimeError(f"{exc}. Reconexión incompleta: {' / '.join(errors)}") from exc
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["status", "activate", "pcm", "midi"])
    parser.add_argument("--device", help="Puerto USB, por ejemplo 1-2.3")
    parser.add_argument("--backend", choices=["native", "stock"], help="Transporte para activate")
    args = parser.parse_args()
    if args.action == "status":
        found = devices()
        if args.device:
            found = [d for d in found if d.name == args.device]
        if not found:
            print("US-122MKII (0644:8021) ausente.")
            return 1
        for dev in found:
            print(f"{dev.name} 0644:8021  {attr(dev / 'speed')} Mbit/s")
            for path in interfaces(dev):
                print(f"{path.name}: {owner(path) or 'sin controlador'}")
            for endpoint in endpoints(dev):
                print(endpoint)
            try:
                number = card_number(dev)
                print(f"PCM {pcm_name(dev, number)}  MIDI hw:{number},0")
            except RuntimeError as err:
                print(err)
        return 0

    dev = select(args.device)
    if args.action == "activate":
        if os.geteuid() != 0:
            raise RuntimeError("La selección del controlador requiere sudo.")
        with Path(f"/run/us122mkii-{dev.name}.lock").open("a") as lock:
            fcntl.flock(lock, fcntl.LOCK_EX)
            backend = args.backend
            if backend is None:
                installed = subprocess.run(["modinfo", NATIVE], stdout=subprocess.DEVNULL,
                                           stderr=subprocess.DEVNULL).returncode == 0
                backend = "native" if installed else "stock"
            target = NATIVE if backend == "native" else DRIVER
            subprocess.run(["modprobe", target], check=True)
            switch(interfaces(dev), target, lambda: card_number(dev))
    number = card_number(dev)
    print(f"hw:{number},0" if args.action == "midi" else pcm_name(dev, number))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        sys.exit(f"us122mkii: {error}")
