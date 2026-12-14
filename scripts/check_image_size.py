"""Fail the build when firmware.bin is larger than the OTA app slot.

PlatformIO's own "Checking size" step adds up a fixed list of ELF sections
and leaves out others that are in the flashed image (.eh_frame, the app
descriptor, init arrays). On espressif32 9 that hid about 50 KB: a build could
report 98% and still be too big to flash or to take over OTA. This check
measures the real file.

The signed espota path writes the image plus its 64-byte signature trailer into
the slot (scripts/sign_firmware.py, OTA_ECDSA_SIG_LEN in src/ota_signing_config.h), so
that much of the slot is held back.
"""

import os

try:
    from SCons.Script import Import
    Import("env")
except Exception:
    env = None


# Bytes of the slot kept for the signature trailer of a signed espota upload.
OTA_TRAILER_RESERVE = 64


def image_overflow(image_size, slot_size):
    """Bytes by which image plus trailer exceed the slot (0 or less: it fits)."""
    return int(image_size) + OTA_TRAILER_RESERVE - int(slot_size)


def describe(image_size, slot_size):
    over = image_overflow(image_size, slot_size)
    percent = 100.0 * image_size / slot_size
    if over > 0:
        return ("firmware.bin is %d bytes, %d over the %d byte app slot (%.1f%%) "
                "with the %d-byte OTA signature trailer") % (
            image_size, over, slot_size, percent, OTA_TRAILER_RESERVE)
    return "firmware.bin is %d of %d bytes in the app slot (%.1f%%, %d free)" % (
        image_size, slot_size, percent, -over)


def _check(source, target, env):
    image = str(target[0])
    slot = int(env.BoardConfig().get("upload.maximum_size"))
    size = os.path.getsize(image)
    message = describe(size, slot)
    if image_overflow(size, slot) > 0:
        print("Error: " + message)
        env.Exit(1)
        return
    print("Image size: " + message)


if env is not None:
    env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", _check)
