import argparse
import hashlib
import json
import os
import re
import shutil
import struct
import subprocess
from pathlib import Path


UF2_START_0 = 0x0A324655
UF2_START_1 = 0x9E5D5157
UF2_END = 0x0AB16F30
RP2350_ARM_S_FAMILY_ID = 0xE48BFF59
FLASH_BASE = 0x10000000


def fail(message):
    raise SystemExit(message)


def parse_size(value):
    match = re.fullmatch(r"(\d+)([KMG]?)", value, re.IGNORECASE)
    if not match:
        fail(f"Invalid partition size: {value!r}")
    multiplier = {"": 1, "K": 1024, "M": 1024**2, "G": 1024**3}
    return int(match.group(1)) * multiplier[match.group(2).upper()]


def validate_firmware(firmware, slot_size):
    if not firmware or len(firmware) > 4 * 1024 * 1024 or len(firmware) % 512:
        fail("Built UF2 has an invalid size")

    blocks = [
        firmware[offset:offset + 512]
        for offset in range(0, len(firmware), 512)
    ]
    if len(blocks) < 2:
        fail("Built UF2 is missing its RP2350 application blocks")

    first = blocks[0]
    magic_0, magic_1, flags, _, payload_size, block_number, metadata_blocks, _ = (
        struct.unpack_from("<8I", first)
    )
    magic_end, = struct.unpack_from("<I", first, 508)
    if (magic_0, magic_1, magic_end) != (UF2_START_0, UF2_START_1, UF2_END):
        fail("First UF2 block is missing its markers")
    if not flags & 0x8000 or flags & 0x1 or payload_size != 256 \
            or block_number != 0 or metadata_blocks != 2:
        fail("First UF2 block is not valid absolute metadata")

    data_blocks = blocks[1:]
    if len(data_blocks) * 256 > slot_size:
        fail("Firmware payload exceeds an OTA application slot")

    for index, block in enumerate(data_blocks):
        (magic_0, magic_1, flags, target, payload_size,
         block_number, number_of_blocks, family_id) = struct.unpack_from(
             "<8I", block
         )
        magic_end, = struct.unpack_from("<I", block, 508)
        if ((magic_0, magic_1, magic_end) != (
                UF2_START_0, UF2_START_1, UF2_END)
            or flags & (0x8000 | 0x1)
            or not flags & 0x2000
            or target != FLASH_BASE + index * 256
            or payload_size != 256
            or block_number != index
            or number_of_blocks != len(data_blocks)
            or family_id != RP2350_ARM_S_FAMILY_ID):
            fail(f"Invalid RP2350 application UF2 block {index}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--firmware", type=Path, required=True)
    parser.add_argument("--firmware-metadata", type=Path, required=True)
    parser.add_argument("--partition-table", type=Path, required=True)
    parser.add_argument("--picotool", required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()

    metadata = json.loads(args.firmware_metadata.read_text())
    version = metadata.get("version")
    if not isinstance(version, str) or not re.fullmatch(
            r"\d+\.\d+\.\d+", version):
        fail("firmware.json must contain a valid semantic version")

    tag = os.environ.get("GITHUB_REF_NAME")
    if tag is not None:
        match = re.fullmatch(r"v(\d+\.\d+\.\d+)", tag)
        if not match or match.group(1) != version:
            fail(f"Release tag {tag!r} does not match firmware version {version!r}")

    partition_table = json.loads(args.partition_table.read_text())
    app_partitions = [
        partition for partition in partition_table.get("partitions", [])
        if "rp2350-arm-s" in partition.get("families", [])
    ]
    if len(app_partitions) != 2:
        fail("OTA partition table must define exactly two RP2350 ARM-S slots")
    slot_sizes = [parse_size(partition["size"]) for partition in app_partitions]
    if slot_sizes[0] != slot_sizes[1]:
        fail("OTA application slots must have equal sizes")

    firmware = args.firmware.read_bytes()
    validate_firmware(firmware, slot_sizes[0])

    args.output_dir.mkdir(parents=True, exist_ok=True)
    output_firmware = args.output_dir / "epd.uf2"
    output_partition_table = args.output_dir / "ota-partition-table.uf2"
    shutil.copyfile(args.firmware, output_firmware)
    subprocess.run(
        [
            args.picotool,
            "partition",
            "create",
            str(args.partition_table),
            str(output_partition_table),
            "--abs-block",
        ],
        check=True,
    )

    manifest = {
        "version": version,
        "board": "pico2_w",
        "size": len(firmware),
        "sha256": hashlib.sha256(firmware).hexdigest(),
    }
    (args.output_dir / "ota-manifest.json").write_text(
        json.dumps(manifest, indent=2) + "\n"
    )


if __name__ == "__main__":
    main()
