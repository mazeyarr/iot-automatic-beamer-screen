#!/usr/bin/env python3
"""Build the web app and ESP32 sketch, then upload firmware over Wi-Fi."""

import argparse
import getpass
import importlib.util
import ipaddress
import logging
from pathlib import Path
import shutil
import subprocess
import sys

PROJECT_ROOT = Path(__file__).resolve().parents[1]
SKETCH_DIR = PROJECT_ROOT / "mazeyar_iot_beamer_screen"
BUILD_DIR = SKETCH_DIR / "build" / "esp32.esp32.esp32"
FIRMWARE = BUILD_DIR / "mazeyar_iot_beamer_screen.ino.bin"
BOARD = "esp32:esp32:esp32:FlashSize=4M,PartitionScheme=default"
RETURN_PORT = 3233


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


def find_arduino_cli():
    installed = shutil.which("arduino-cli")
    bundled = Path("/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli")
    if installed:
        return installed
    if bundled.is_file():
        return str(bundled)
    raise RuntimeError("arduino-cli ontbreekt. Installeer Arduino IDE met de ESP32-core.")


def build_web_assets():
    if not (PROJECT_ROOT / "web" / "node_modules").is_dir():
        raise RuntimeError("Webafhankelijkheden ontbreken. Voer eerst 'cd web && npm ci' uit.")
    print("Webapp in firmware verwerken...", flush=True)
    subprocess.run(["npm", "run", "build:firmware"], cwd=PROJECT_ROOT / "web", check=True)


def compile_firmware(arduino_cli):
    BUILD_DIR.mkdir(parents=True, exist_ok=True)
    print("ESP32-firmware compileren...", flush=True)
    subprocess.run([arduino_cli, "compile", "--fqbn", BOARD,
                    "--build-path", str(BUILD_DIR), str(SKETCH_DIR)], check=True)
    if not FIRMWARE.is_file():
        raise RuntimeError("De compilatie leverde geen .ino.bin op.")
    with FIRMWARE.open("rb") as firmware:
        if firmware.read(1) != b"\xe9":
            raise RuntimeError("De gegenereerde ESP32-firmware heeft geen geldige header.")
    return FIRMWARE


def upload_firmware(address, firmware):
    uploader = load_espota()
    uploader.PROGRESS = True
    uploader.TIMEOUT = 10
    password = getpass.getpass("OTA-code (niet zichtbaar): ")
    if not password:
        raise RuntimeError("Geen OTA-code ingevoerd.")
    logging.basicConfig(level=logging.INFO, format="%(levelname)s: %(message)s")
    print(f"OTA-upload naar {address} via TCP-terugpoort {RETURN_PORT}...", flush=True)
    result = uploader.serve(address, "0.0.0.0", 3232, RETURN_PORT,
                            password, str(firmware))
    print()  # De voortgangsbalk eindigt met een carriage return.
    if result != 0:
        raise RuntimeError("OTA-upload mislukt; de vorige firmware blijft normaal actief.")
    print("OTA-upload geslaagd. De ESP32 start opnieuw op.")


def main():
    parser = argparse.ArgumentParser(description="Bouw en upload de beamer-firmware via wifi")
    parser.add_argument("address", nargs="?", help="IPv4-adres van de ESP32, bijvoorbeeld 192.168.1.162")
    parser.add_argument("--build-only", action="store_true", help="Alleen bouwen, zonder OTA-upload")
    args = parser.parse_args()
    if not args.build_only:
        if not args.address:
            parser.error("geef het IPv4-adres van de ESP32 op")
        try:
            ipaddress.IPv4Address(args.address)
        except ipaddress.AddressValueError as error:
            parser.error(str(error))
    try:
        build_web_assets()
        firmware = compile_firmware(find_arduino_cli())
        if args.build_only:
            print(f"Firmware gereed: {firmware}")
        else:
            upload_firmware(args.address, firmware)
        return 0
    except subprocess.CalledProcessError as error:
        print(f"Bouwen mislukt (exitcode {error.returncode}). Er is niets geüpload.", file=sys.stderr)
        return 1
    except (OSError, RuntimeError) as error:
        print(f"OTA niet voltooid: {error}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        print("\nOTA afgebroken.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
