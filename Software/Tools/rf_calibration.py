#!/usr/bin/env python3
"""Pack calibration CSVs and load them through the meter's SCPI interface."""

import argparse
import csv
import socket
import struct
import sys
import zlib
from collections import defaultdict
from contextlib import contextmanager
from decimal import Decimal
from pathlib import Path


FORMAT_VERSION = 1
STRATEGY_VERSION = 1
MIN_FREQUENCY_KHZ = 100_000
MAX_FREQUENCY_KHZ = 40_000_000
SLOT_PAYLOAD_BYTES = 128 * 1024 - 32
CHUNK_BYTES = 384
SCPI_TABLE = "CALC:CORR:TABL"
PACKAGE_HEADER = struct.Struct("<4s4I")


def read_points(path):
    columns = defaultdict(list)
    with path.open(encoding="utf-8-sig", newline="") as source:
        reader = csv.DictReader(source)
        fields = reader.fieldnames or []
        voltage_in_uv = "detector_voltage_uv" in fields
        voltage_key = "detector_voltage_uv" if voltage_in_uv else "detector_voltage_v"
        required = {"frequency_ghz", "reference_power_dbm", voltage_key}
        if not required.issubset(fields):
            raise ValueError("CSV needs frequency_ghz, reference_power_dbm and detector voltage in V or uV.")
        for row in reader:
            if "use_in_reference_fit" in row and row["use_in_reference_fit"] != "1":
                continue
            try:
                power_text = row["reference_power_dbm"].strip()
                voltage_text = row[voltage_key].strip()
                if "use_in_reference_fit" in row and not power_text and not voltage_text:
                    continue
                frequency_khz = round(Decimal(row["frequency_ghz"]) * 1_000_000)
                power_mdbm = round(Decimal(power_text) * 1000)
                voltage_uv = round(Decimal(voltage_text) * (1 if voltage_in_uv else 1_000_000))
                columns[frequency_khz].append((power_mdbm, voltage_uv))
            except (ArithmeticError, ValueError, AttributeError) as error:
                raise ValueError(f"{path}:{reader.line_num}: invalid calibration point") from error
    return columns


def pack_table(columns):
    frequencies = sorted(columns)
    if len(frequencies) < 2 or (frequencies[0], frequencies[-1]) != (
        MIN_FREQUENCY_KHZ, MAX_FREQUENCY_KHZ
    ):
        raise ValueError("The table must cover 100 MHz through 40 GHz.")

    directory = bytearray()
    nodes = bytearray()
    previous_bounds = None
    offset = 0
    for frequency in frequencies:
        points = sorted(columns[frequency])
        if len(points) < 2 or any(
            p0 >= p1 or v0 >= v1 for (p0, v0), (p1, v1) in zip(points, points[1:])
        ):
            raise ValueError(f"{frequency} kHz needs at least two strictly ascending power and voltage points.")
        bounds = points[0][0], points[-1][0]
        if previous_bounds and max(bounds[0], previous_bounds[0]) >= min(bounds[1], previous_bounds[1]):
            raise ValueError(f"{frequency} kHz and its previous column must share a power interval.")
        previous_bounds = bounds
        directory.extend(struct.pack("<3I", frequency, offset, len(points)))
        for power, voltage in points:
            nodes.extend(struct.pack("<2i", power, voltage))
        offset += len(points)
    payload = struct.pack("<2I", len(frequencies), offset) + directory + nodes
    if len(payload) > SLOT_PAYLOAD_BYTES:
        raise ValueError("The table exceeds the Flash slot capacity.")
    return payload


def write_factory_include(path, payload):
    lines = ["/* Generated from aaa_rf_power_table.csv (manufacturer data, 25 C). */",
             "static const uint8_t factory_payload[] = {"]
    for offset in range(0, len(payload), 16):
        lines.append("    " + ", ".join(f"0x{b:02X}" for b in payload[offset:offset + 16]) + ",")
    lines.append("};")
    path.write_text("\n".join(lines) + "\n", encoding="ascii")


def encode_file(payload):
    return PACKAGE_HEADER.pack(b"RFCT", FORMAT_VERSION, STRATEGY_VERSION,
                               len(payload), zlib.crc32(payload)) + payload


def verify_file(data):
    if len(data) < PACKAGE_HEADER.size:
        raise ValueError("Calibration file is truncated.")
    magic, version, strategy, length, crc = PACKAGE_HEADER.unpack_from(data)
    payload = data[PACKAGE_HEADER.size:]
    if magic != b"RFCT" or version != FORMAT_VERSION or strategy != STRATEGY_VERSION:
        raise ValueError("Unsupported calibration file format or strategy.")
    if length != len(payload) or length > SLOT_PAYLOAD_BYTES or (zlib.crc32(payload) != crc):
        raise ValueError("Calibration file length or CRC is invalid.")
    return version, strategy, crc, payload


@contextmanager
def raw_tcp(address, port, timeout):
    with socket.create_connection((address, port), timeout=timeout) as connection:
        with connection.makefile("rb") as replies:
            def query(command):
                connection.sendall(command.encode("ascii") + b"\n")
                reply = replies.readline()
                if not reply:
                    raise ConnectionError("The instrument closed the SCPI session.")
                return reply.decode("ascii").strip()

            yield query


@contextmanager
def visa_session(resource, timeout):
    try:
        import pyvisa
    except ImportError as error:
        raise ValueError("Install PyVISA to use a VISA resource.") from error
    manager = pyvisa.ResourceManager()
    try:
        with manager.open_resource(resource, timeout=int(timeout * 1000)) as instrument:
            instrument.write_termination = "\n"
            instrument.read_termination = "\n"
            yield instrument.query
    finally:
        manager.close()


def checked_write(query, command):
    response = query(command + ";:SYST:ERR?")
    if int(response.split(",", 1)[0]) != 0:
        raise ValueError(f"{command.split(' ', 1)[0]} failed: {response}")


def load_table(query, version, strategy, crc, payload):
    for _ in range(32):
        response = query("SYST:ERR?")
        if int(response.split(",", 1)[0]) == 0:
            break
        print(f"Existing instrument error: {response}", file=sys.stderr)
    else:
        raise ValueError("The instrument error queue did not settle.")
    before = query(f"{SCPI_TABLE}:STAT?")
    checked_write(query, f"{SCPI_TABLE}:BEG {version},{strategy},{len(payload)},{crc}")
    for offset in range(0, len(payload), CHUNK_BYTES):
        chunk = payload[offset:offset + CHUNK_BYTES].hex()
        checked_write(query, f'{SCPI_TABLE}:DATA {offset},"{chunk}"')
    checked_write(query, f"{SCPI_TABLE}:COMM")
    after = query(f"{SCPI_TABLE}:STAT?")
    previous_sequence = int(before.split(",")[1])
    expected_sequence = (previous_sequence + 1) & 0xFFFFFFFF or 1
    if after != f"FLASH,{expected_sequence},{version},{strategy}":
        raise ValueError(f"The instrument reported an unexpected calibration status: {after}")
    return after


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    export = commands.add_parser("export", help="Pack a CSV into a loadable calibration file.")
    export.add_argument("csv", type=Path)
    export.add_argument("output", type=Path)
    export.add_argument("--factory-include", type=Path, help="Also emit the built-in TYP C array.")
    load = commands.add_parser("load", help="Upload a CSV or a packed calibration file.")
    load.add_argument("file", type=Path)
    address = load.add_mutually_exclusive_group(required=True)
    address.add_argument("--host", help="Instrument Raw TCP address.")
    address.add_argument("--visa", help="VISA resource for VXI-11, USBTMC, or USB CDC.")
    load.add_argument("--port", type=int, default=5025)
    load.add_argument("--timeout", type=float, default=10.0)
    args = parser.parse_args()

    try:
        if args.command == "export":
            payload = pack_table(read_points(args.csv))
            args.output.write_bytes(encode_file(payload))
            if args.factory_include:
                write_factory_include(args.factory_include, payload)
            print(f"{args.output}: {len(payload)} payload bytes")
            return
        data = (encode_file(pack_table(read_points(args.file))) if args.file.suffix.lower() == ".csv"
                else args.file.read_bytes())
        version, strategy, crc, payload = verify_file(data)
        session = (raw_tcp(args.host, args.port, args.timeout) if args.host
                   else visa_session(args.visa, args.timeout))
        with session as query:
            print(load_table(query, version, strategy, crc, payload))
    except (OSError, ValueError, struct.error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
