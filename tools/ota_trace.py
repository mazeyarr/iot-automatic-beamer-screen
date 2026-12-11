#!/usr/bin/env python3
"""Diagnose the ESP32 OTA return connection without saving packet contents.

Run with sudo: macOS normally restricts packet capture to administrators.
Only aggregate TCP handshake counts are printed; raw capture lines are discarded.
"""
import argparse
import getpass
import importlib.util
import ipaddress
import os
from pathlib import Path
import pwd
import re
import socket
import subprocess
import sys
import threading
import time
import types


def load_uploader():
    user = os.environ.get("SUDO_USER")
    home = Path(pwd.getpwnam(user).pw_dir) if user else Path.home()
    path = home / "Library/Arduino15/packages/esp32/hardware/esp32/3.0.3/tools/espota.py"
    if not path.is_file():
        raise RuntimeError("ESP32-core 3.0.3 en zijn espota.py zijn niet gevonden.")
    spec = importlib.util.spec_from_file_location("beamer_espota", path)
    if spec is None or spec.loader is None:
        raise RuntimeError("De OTA-uploader kon niet worden geladen.")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    module.PROGRESS = True
    module.TIMEOUT = 10
    return module


def packet_kind(line):
    flags = re.search(r"Flags \[([^]]+)\]", line)
    # -vvv toont eerst de IP-pakketlengte en later de TCP-datalengte.
    lengths = re.findall(r"\blength (\d+)\b", line)
    if not flags:
        return "overig"
    value = flags.group(1)
    if "R" in value:
        return "reset"
    if "S" in value:
        return "syn_ack" if "." in value else "syn"
    if "F" in value:
        return "fin"
    if lengths and int(lengths[-1]) > 0:
        return "data"
    return "ack" if "." in value else "overig"


def note_handshake(flow, direction, kind, line):
    seq = re.search(r"\bseq (\d+)", line)
    ack = re.search(r"\back (\d+)", line)
    if direction == "van_esp" and kind == "syn" and seq:
        flow["syn"] = int(seq.group(1))
    elif direction == "naar_esp" and kind == "syn_ack" and seq and ack and flow["syn"] is not None:
        if int(ack.group(1)) == (flow["syn"] + 1) % (1 << 32):
            flow["synack"] = int(seq.group(1))
    elif direction == "van_esp" and kind == "ack" and ack and flow["synack"] is not None:
        flow["ack_seen"] = True
        # tcpdump kan het volgnummer van een ACK zonder data weglaten.
        valid_seq = not seq or int(seq.group(1)) == (flow["syn"] + 1) % (1 << 32)
        flow["matched"] = (valid_seq and int(ack.group(1)) == (flow["synack"] + 1) % (1 << 32)) or flow["matched"]


def trace_accept_errors(uploader):
    # Espressifs uploader verbergt de oorspronkelijke fout met een brede except.
    class TracedSocket(socket.socket):
        def accept(self):
            try:
                return super().accept()
            except socket.timeout:
                print("TCP accept: wachttijd verstreken", file=sys.stderr, flush=True)
                raise
            except OSError as error:
                print(f"TCP accept: systeemfout {error.errno} ({error.strerror})", file=sys.stderr, flush=True)
                raise

    uploader.socket = types.SimpleNamespace(socket=TracedSocket, AF_INET=socket.AF_INET,
                                            SOCK_STREAM=socket.SOCK_STREAM, SOCK_DGRAM=socket.SOCK_DGRAM)


def main():
    parser = argparse.ArgumentParser(description="Tel de OTA-TCP-handshake, zonder pakketinhoud op te slaan")
    parser.add_argument("address", help="IPv4-adres van de ESP32")
    parser.add_argument("firmware", type=Path, help="Geëxporteerde .ino.bin")
    args = parser.parse_args()
    try:
        ipaddress.IPv4Address(args.address)
        if os.geteuid() != 0:
            raise RuntimeError("Start dit script met sudo voor tijdelijke pakketobservatie.")
        if not args.firmware.name.endswith(".ino.bin") or not args.firmware.is_file():
            raise ValueError("Kies de bestaande .ino.bin, niet een merged bestand.")
        with args.firmware.open("rb") as firmware:
            if firmware.read(1) != b"\xe9":
                raise ValueError("Ongeldige ESP32-firmwareheader.")
        uploader = load_uploader()
        trace_accept_errors(uploader)
        route = subprocess.run(["/sbin/route", "-n", "get", args.address],
                               capture_output=True, text=True, check=True)
        match = re.search(r"^\s*interface:\s*(\S+)", route.stdout, re.MULTILINE)
        if not match:
            raise RuntimeError("De netwerkinterface naar de ESP32 kon niet worden bepaald.")
        password = getpass.getpass("OTA-code (niet zichtbaar): ")
        if not password:
            raise ValueError("Geen OTA-code ingevoerd.")
        capture = subprocess.Popen(["/usr/sbin/tcpdump", "-i", match.group(1), "-nn", "-l", "-S", "-vvv", "-s", "96",
                                    "tcp", "and", "host", args.address, "and", "port", "3233"],
                                   stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        kinds = ("syn", "syn_ack", "ack", "data", "fin", "reset", "overig")
        counts = {direction: {kind: 0 for kind in kinds} for direction in ("van_esp", "naar_esp")}
        flows = {}
        bad_inbound_checksums = 0
        def count_packets():
            nonlocal bad_inbound_checksums
            for line in capture.stdout:
                # Met -vvv staat extra IP-informatie vóór de twee eindpunten.
                marker = re.search(r"\b(\d{1,3}(?:\.\d{1,3}){3}\.\d+)\s+>\s+"
                                   r"(\d{1,3}(?:\.\d{1,3}){3}\.\d+):\s+Flags", line)
                if not marker:
                    continue
                source, destination = marker.group(1), marker.group(2)
                direction = "van_esp" if source.startswith(args.address + ".") else "naar_esp"
                kind = packet_kind(line)
                counts[direction][kind] += 1
                # Uitgaande pakketten kunnen door checksum-offload een schijnbaar
                # onjuiste checksum hebben; tel daarom alleen pakketten van de ESP.
                if direction == "van_esp" and re.search(r"\bcksum 0x[0-9a-f]+ \(incorrect", line):
                    bad_inbound_checksums += 1
                flow = flows.setdefault(tuple(sorted((source, destination))),
                                        {"syn": None, "synack": None, "ack_seen": False, "matched": False})
                note_handshake(flow, direction, kind, line)
        thread = threading.Thread(target=count_packets, daemon=True)
        thread.start()
        time.sleep(1)  # tcpdump moet luisteren vóór de ESP32 wordt uitgenodigd.
        if capture.poll() is not None:
            raise RuntimeError("Pakketobservatie kon niet starten.")
        print("Start OTA-proef met TCP-terugpoort 3233; alleen pakketaantallen worden getoond.", flush=True)
        try:
            result = uploader.serve(args.address, "0.0.0.0", 3232, 3233, password, str(args.firmware))
        finally:
            capture.terminate()
            try:
                capture.wait(timeout=3)
            except subprocess.TimeoutExpired:
                capture.kill()
                capture.wait()
            thread.join(timeout=2)
        print("\nTCP-pakketten ESP32 → Mac:", counts["van_esp"])
        print("TCP-pakketten Mac → ESP32:", counts["naar_esp"])
        print("Aantal afzonderlijke TCP-verbindingen:", len(flows))
        print("Passende handshake gezien:", "ja" if any(flow["matched"] for flow in flows.values()) else "niet vastgesteld")
        print("ACK zonder passend volgnummer:", sum(flow["ack_seen"] and not flow["matched"] for flow in flows.values()))
        print("Ongeldige TCP-checksums van ESP32:", bad_inbound_checksums)
        print("OTA-resultaat:", "geslaagd" if result == 0 else "mislukt")
        return result
    except (ValueError, OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"Diagnose niet gestart: {error}", file=sys.stderr)
        return 2
    except KeyboardInterrupt:
        print("\nDiagnose afgebroken.", file=sys.stderr)
        return 130


if __name__ == "__main__":
    sys.exit(main())
