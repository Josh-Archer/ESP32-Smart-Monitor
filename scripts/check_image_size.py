"""Fail the build when firmware.bin is larger than the OTA app slot.

PlatformIO's own "Checking size" step adds up a fixed list of ELF sections
and leaves out others that are in the flashed image (.eh_frame, the app
descriptor, init arrays). On espressif32 9 that hid about 50 KB: a build could
report 98% and still be too big to flash or to take over OTA. This check
measures the real file.
"""

import os

try:
    from SCons.Script import Import
    Import("env")
except Exception:
    env = None


def image_overflow(image_size, slot_size):
    """Bytes by which the image exceeds the slot (0 or less means it fits)."""
    return int(image_size) - int(slot_size)


def describe(image_size, slot_size):
    over = image_overflow(image_size, slot_size)
    percent = 100.0 * image_size / slot_size
    if over > 0:
        return "firmware.bin is %d bytes, %d over the %d byte app slot (%.1f%%)" % (
            image_size, over, slot_size, percent)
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
