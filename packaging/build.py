#!/usr/bin/env python3
"""Build a deterministic Debian binary package with Python's standard library."""
import argparse
import gzip
import io
from pathlib import Path, PurePosixPath
import tarfile

ROOT = Path(__file__).resolve().parents[1]
VERSION = "0.2.0"
FILES = {
    "usr/bin/us122mkii": ("src/us122mkii.py", 0o755),
    "usr/bin/us122mkii-test": ("src/test_device.py", 0o755),
    "etc/alsa/conf.d/71-us122mkii.conf": ("linux/71-us122mkii.conf", 0o644),
    "usr/lib/udev/rules.d/71-us122mkii.rules": ("linux/71-us122mkii.rules", 0o644),
    "usr/lib/systemd/system/us122mkii@.service": ("linux/us122mkii@.service", 0o644),
    "usr/share/doc/tascam-us122mkii/copyright": ("LICENSE", 0o644),
    "usr/share/doc/tascam-us122mkii/README.md": ("README.md", 0o644),
    "usr/share/doc/tascam-us122mkii/docs/protocolo.md": ("docs/protocolo.md", 0o644),
}


def tarball(files):
    buf = io.BytesIO()
    directories = set()
    with tarfile.open(fileobj=buf, mode="w", format=tarfile.USTAR_FORMAT) as tar:
        for path, data, mode in files:
            for parent in reversed(PurePosixPath(path).parents):
                if str(parent) == "." or parent in directories:
                    continue
                directory = tarfile.TarInfo("./" + str(parent))
                directory.type = tarfile.DIRTYPE
                directory.mode = 0o755
                tar.addfile(directory)
                directories.add(parent)
            item = tarfile.TarInfo("./" + path)
            item.size = len(data)
            item.mode = mode
            tar.addfile(item, io.BytesIO(data))
    compressed = io.BytesIO()
    with gzip.GzipFile(fileobj=compressed, mode="wb", mtime=0, compresslevel=9) as gz:
        gz.write(buf.getvalue())
    return compressed.getvalue()


def build(destination, native):
    package = "tascam-us122mkii-dkms" if native else "tascam-us122mkii"
    dependencies = (f"dkms, tascam-us122mkii (= {VERSION})" if native else
                    "python3 (>= 3.8), kmod, alsa-utils, libasound2-plugins")
    control = f"""Package: {package}
Version: {VERSION}
Architecture: all
Maintainer: aboymood-og <aboymood-og@users.noreply.github.com>
Section: sound
Priority: optional
Depends: {dependencies}
Description: TASCAM US-122MKII duplex audio and MIDI for ALSA
 Kernel transport and tools for USB 0644:8021.
"""
    hook = b"#!/bin/sh\nset -e\nif [ -d /run/systemd/system ]; then systemctl daemon-reload; fi\nif [ -S /run/udev/control ]; then udevadm control --reload; fi\n"
    files = FILES
    scripts = [("postinst", hook, 0o755), ("postrm", hook, 0o755),
               ("conffiles", b"/etc/alsa/conf.d/71-us122mkii.conf\n", 0o644)]
    if native:
        sources = ("dkms.conf", "Makefile", "us122mkii.c", "us122mkii.h",
                   "midi.c", "usb_stream.c", "usb_stream.h")
        files = {f"usr/src/tascam-us122mkii-{VERSION}/{s}": ("kernel/" + s, 0o644)
                 for s in sources}
        files["usr/share/doc/tascam-us122mkii-dkms/copyright"] = ("LICENSE", 0o644)
        scripts = [(s, (ROOT / "packaging" / ("dkms." + s)).read_text().encode(), 0o755)
                   for s in ("postinst", "prerm")]
    ctrl = tarball([("control", control.encode(), 0o644), *scripts])
    data = tarball((name, (ROOT / src).read_bytes().replace(b"\r\n", b"\n"), mode)
                   for name, (src, mode) in files.items())
    with destination.open("wb") as archive:
        archive.write(b"!<arch>\n")
        for name, content in [("debian-binary", b"2.0\n"), ("control.tar.gz", ctrl),
                              ("data.tar.gz", data)]:
            header = f"{name + '/':16}{0:<12}{0:<6}{0:<6}{'100644':8}{len(content):<10}" + chr(96) + "\n"
            archive.write(header.encode("ascii") + content)
            if len(content) % 2:
                archive.write(b"\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("output_directory", nargs="?", type=Path, default=Path("dist"))
    output = parser.parse_args().output_directory
    output.mkdir(exist_ok=True, parents=True)
    for native, name in ((False, "tascam-us122mkii"), (True, "tascam-us122mkii-dkms")):
        build(output / f"{name}_{VERSION}_all.deb", native)
