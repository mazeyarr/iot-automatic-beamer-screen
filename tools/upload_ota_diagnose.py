#!/usr/bin/env python3
"""Upload a compiled ESP32 application using a fixed OTA return port.

The OTA password is entered privately with getpass and is never placed in the
command line or written to disk. Uses the locally installed ESP32 3.0.3 tool.
"""
import argparse
import getpass
import importlib.util
import ipaddress
from pathlib import Path
import sys


def load_espota():
    path = (Path.home() / "Library/Arduino15/packages/esp32/hardware/esp32"
            / "3.0.3/tools/espota.py")
    if not path.is_file():
        raise RuntimeError("ESP32-core 3.0.3 en zijn espota.py zijn niet gevonden.")
    spec = importlib.util.spec_from_file_location("beamer_espota", path)
    if spec is None or spec.loader is None:
        raise RuntimeError("De OTA-uploader kon niet worden geladen.")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def main():
    parser = argparse.ArgumentParser(description="OTA-upload met vaste terugpoort 3233")
    parser.add_argument("address", help="IPv4-adres van de ESP32")
    parser.add_argument("firmware", type=Path, help="Geëxporteerde .ino.bin (geen merged bestand)")
    args = parser.parse_args()
    try:
        ipaddress.IPv4Address(args.address)
        if not args.firmware.name.endswith(".ino.bin") or not args.firmware.is_file():
            raise ValueError("Kies de bestaande .ino.bin, niet een bootloader of merged bestand.")
        with args.firmware.open("rb") as firmware:
            if firmware.read(1) != b"\xe9":
                raise ValueError("Dit bestand heeft geen geldige ESP32-firmwareheader.")
        espota = load_espota()
        espota.PROGRESS = True
        espota.TIMEOUT = 10
        password = getpass.getpass("OTA-code (niet zichtbaar): ")
        if not password:
            raise ValueError("Geen OTA-code ingevoerd.")
        print("Start OTA-upload; terugpoort TCP 3233 op deze computer.", flush=True)
        return espota.serve(args.address, "0.0.0.0", 3232, 3233, password, str(args.firmware))
    except (ValueError, OSError, RuntimeError) as error:
        print(f"OTA-proef niet gestart: {error}", file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        print("\nOTA-proef afgebroken.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
