import hashlib
import json
import os
import re
import struct
from pathlib import Path

from create_ota_release import parse_size, validate_firmware


UF2_START_0 = 0x0A324655
UF2_START_1 = 0x9E5D5157
UF2_END = 0x0AB16F30
RELEASE_DIR = Path("release")


def fail(message):
    raise SystemExit(message)


def validate_uf2_blocks(data, name):
    if not data or len(data) % 512:
        fail(f"{name} is not a complete UF2 file")

    for offset in range(0, len(data), 512):
        block = data[offset:offset + 512]
        magic_0, magic_1 = struct.unpack_from("<2I", block)
        magic_end, = struct.unpack_from("<I", block, 508)
        if (magic_0, magic_1, magic_end) != (
                UF2_START_0, UF2_START_1, UF2_END):
            fail(f"{name} has an invalid UF2 block at offset {offset}")


def main():
    tag = os.environ.get("GITHUB_REF_NAME", "")
    tag_match = re.fullmatch(r"v(\d+\.\d+\.\d+)", tag)
    if not tag_match:
        fail(f"Expected a vX.Y.Z release tag, got {tag!r}")

    firmware_metadata = json.loads(Path("firmware.json").read_text())
    version = firmware_metadata.get("version")
    if version != tag_match.group(1):
        fail(f"Release tag {tag!r} does not match firmware version {version!r}")

    required_files = {
        "firmware": RELEASE_DIR / "epd.uf2",
        "manifest": RELEASE_DIR / "ota-manifest.json",
        "partition table": RELEASE_DIR / "ota-partition-table.uf2",
    }
    for name, path in required_files.items():
        if not path.is_file() or path.stat().st_size == 0:
            fail(f"Missing prebuilt release {name}: {path}")

    firmware = required_files["firmware"].read_bytes()
    manifest = json.loads(required_files["manifest"].read_text())
    if manifest.get("version") != version:
        fail(
            f"Release manifest version {manifest.get('version')!r} does not "
            f"match firmware.json version {version!r}"
        )
    if manifest.get("board") != "pico2_w":
        fail(
            f"Release manifest board {manifest.get('board')!r} does not match "
            "'pico2_w'"
        )
    if manifest.get("size") != len(firmware):
        fail("Manifest firmware size does not match release/epd.uf2")
    if manifest.get("sha256") != hashlib.sha256(firmware).hexdigest():
        fail("Manifest SHA-256 does not match release/epd.uf2")

    partition_table = json.loads(
        Path("lib/pico_w/wifi/ota_release/partition_table.json").read_text()
    )
    app_partitions = [
        partition for partition in partition_table.get("partitions", [])
        if "rp2350-arm-s" in partition.get("families", [])
    ]
    if len(app_partitions) != 2:
        fail("OTA partition table must define exactly two RP2350 ARM-S slots")
    slot_sizes = [parse_size(partition["size"]) for partition in app_partitions]
    if slot_sizes[0] != slot_sizes[1]:
        fail("OTA application slots must have equal sizes")

    validate_firmware(firmware, slot_sizes[0])
    validate_uf2_blocks(
        required_files["partition table"].read_bytes(),
        required_files["partition table"].name,
    )


if __name__ == "__main__":
    main()
