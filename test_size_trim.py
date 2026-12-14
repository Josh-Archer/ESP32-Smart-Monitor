#!/usr/bin/env python3
"""Flash-size trim tests.

The combined MQTT+web build only fits the 1.25 MB OTA app slot on espressif32
platform 9 (Arduino-ESP32 4) because of the size trims in platformio.ini. The
old escape hatch was a `platform = espressif32@8.0.0` pin (#59, #63). These
tests keep the pin out and the trims in:

1. No env in platformio.ini pins espressif32 to a version.
2. The trim flags are in the base [env] and every build env inherits them.
3. The --wrap=mbedtls_strerror flag and its stub in src/size_trim.cpp stay
   together (one without the other fails to link or silently wastes flash).
4. The stub behaves: compiled natively and run (tests/test_size_trim.cpp).
5. src/ does not call strftime, which links about 3 KB of libc.
6. src/ has no try/catch/throw: the build has exceptions off.
7. scripts/check_image_size.py is wired in and measures the image correctly.
   PlatformIO's own size check leaves .eh_frame out, so it cannot be trusted
   to say the image fits the slot.
"""

import configparser
import glob
import importlib.util
import os
import re
import subprocess
import tempfile
import unittest

PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(PROJECT_ROOT, "src")

TRIM_FLAGS = (
    "-DESP32_ARDUINO_NO_RGB_BUILTIN",
    "-Wl,--wrap=mbedtls_strerror",
    "-fno-exceptions",
    "-fno-unwind-tables",
    "-fno-asynchronous-unwind-tables",
)


def _load_ini():
    cfg = configparser.ConfigParser(
        interpolation=None, inline_comment_prefixes=(";",), comment_prefixes=(";", "#")
    )
    cfg.read(os.path.join(PROJECT_ROOT, "platformio.ini"), encoding="utf-8")
    return cfg


def _build_envs(cfg):
    return [s for s in cfg.sections() if s.startswith("env:")]


def _inherits_base_flags(cfg, section, seen=()):
    """True if the env's build_flags come from, or include, the base [env]'s."""
    if section == "env":
        return True
    if section in seen:
        return False
    if cfg.has_option(section, "build_flags"):
        flags = cfg.get(section, "build_flags")
        if "${env.build_flags}" in flags:
            return True
        parents = re.findall(r"\$\{(env:[^.}]+)\.build_flags\}", flags)
        return any(_inherits_base_flags(cfg, p, seen + (section,)) for p in parents)
    parent = cfg.get(section, "extends", fallback="env").strip()
    return _inherits_base_flags(cfg, parent, seen + (section,))


class TestPlatformNotPinned(unittest.TestCase):
    def test_no_env_pins_an_espressif32_version(self):
        cfg = _load_ini()
        self.assertEqual(cfg.get("env", "platform").strip(), "espressif32")
        for section in _build_envs(cfg):
            with self.subTest(env=section):
                self.assertFalse(
                    cfg.has_option(section, "platform"),
                    f"[{section}] sets its own platform; make the build fit instead of pinning",
                )

    def test_no_version_pin_text_anywhere(self):
        with open(os.path.join(PROJECT_ROOT, "platformio.ini"), encoding="utf-8") as fh:
            for lineno, line in enumerate(fh, 1):
                code = re.split(r"[;#]", line, maxsplit=1)[0]
                self.assertNotRegex(code, r"espressif32\s*@", f"platformio.ini:{lineno}")


class TestTrimFlags(unittest.TestCase):
    def test_base_env_has_trim_flags(self):
        flags = _load_ini().get("env", "build_flags").split()
        for flag in TRIM_FLAGS:
            with self.subTest(flag=flag):
                self.assertIn(flag, flags)

    def test_every_build_env_inherits_base_flags(self):
        cfg = _load_ini()
        envs = _build_envs(cfg)
        self.assertGreaterEqual(len(envs), 6)
        for section in envs:
            with self.subTest(env=section):
                self.assertTrue(
                    _inherits_base_flags(cfg, section),
                    f"[{section}] build_flags must include ${{env.build_flags}}",
                )

    def test_wrap_flags_and_stubs_match(self):
        flags = _load_ini().get("env", "build_flags").split()
        wrapped = sorted(f.split("--wrap=", 1)[1] for f in flags if "--wrap=" in f)
        defined = set()
        for path in glob.glob(os.path.join(SRC, "*.c*")):
            with open(path, encoding="utf-8") as fh:
                defined.update(re.findall(r"\b__wrap_(\w+)\s*\(", fh.read()))
        self.assertEqual(wrapped, sorted(defined))

    def test_sources_do_not_use_strftime(self):
        offenders = []
        for path in sorted(glob.glob(os.path.join(SRC, "*.cpp")) + glob.glob(os.path.join(SRC, "*.h"))):
            with open(path, encoding="utf-8") as fh:
                for lineno, line in enumerate(fh, 1):
                    code = line.split("//", 1)[0]
                    if re.search(r"\bstrftime\s*\(", code):
                        offenders.append(f"{os.path.relpath(path, PROJECT_ROOT)}:{lineno}")
        self.assertEqual(offenders, [], "strftime links ~3 KB of libc; format with snprintf")


class TestExceptionsOff(unittest.TestCase):
    def test_framework_exceptions_flag_is_removed(self):
        cfg = _load_ini()
        self.assertIn("-fexceptions", cfg.get("env", "build_unflags").split())
        for section in _build_envs(cfg):
            with self.subTest(env=section):
                self.assertFalse(
                    cfg.has_option(section, "build_unflags"),
                    f"[{section}] overrides build_unflags and would bring -fexceptions back",
                )

    def test_sources_do_not_use_exceptions(self):
        offenders = []
        for path in sorted(glob.glob(os.path.join(SRC, "*.cpp")) + glob.glob(os.path.join(SRC, "*.h"))):
            with open(path, encoding="utf-8") as fh:
                for lineno, line in enumerate(fh, 1):
                    code = line.split("//", 1)[0]
                    if re.search(r"\btry\s*\{|\bcatch\s*\(|\bthrow\b", code):
                        offenders.append(f"{os.path.relpath(path, PROJECT_ROOT)}:{lineno}")
        self.assertEqual(offenders, [], "the firmware is built with -fno-exceptions")


class TestImageSizeCheck(unittest.TestCase):
    SCRIPT = os.path.join(PROJECT_ROOT, "scripts", "check_image_size.py")

    def _load(self):
        spec = importlib.util.spec_from_file_location("check_image_size", self.SCRIPT)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        return module

    def test_registered_as_post_script_in_base_env(self):
        cfg = _load_ini()
        self.assertIn("post:scripts/check_image_size.py", cfg.get("env", "extra_scripts").split())
        for section in _build_envs(cfg):
            with self.subTest(env=section):
                self.assertFalse(cfg.has_option(section, "extra_scripts"))

    def test_overflow_is_measured_against_the_slot(self):
        check = self._load()
        slot = 0x140000
        reserve = check.OTA_TRAILER_RESERVE
        # A signed espota upload writes image + trailer into the slot.
        self.assertEqual(check.image_overflow(slot - reserve, slot), 0)
        self.assertEqual(check.image_overflow(slot - reserve + 1, slot), 1)
        self.assertEqual(check.image_overflow(slot, slot), reserve)
        self.assertLess(check.image_overflow(1288368, slot), 0)
        # The image the old PlatformIO-only check passed at "98.5%".
        self.assertEqual(check.image_overflow(1340464, slot), 29744 + reserve)

    def test_reserve_matches_the_firmware_signature_length(self):
        check = self._load()
        with open(os.path.join(SRC, "ota_signing_config.h"), encoding="utf-8") as fh:
            match = re.search(r"#define\s+OTA_ECDSA_SIG_LEN\s+(\d+)", fh.read())
        self.assertIsNotNone(match, "OTA_ECDSA_SIG_LEN not found in src/ota_signing_config.h")
        self.assertEqual(check.OTA_TRAILER_RESERVE, int(match.group(1)))

    def test_message_names_the_overflow(self):
        check = self._load()
        self.assertIn("29808 over", check.describe(1340464, 0x140000))
        self.assertIn("22288 free", check.describe(1288368, 0x140000))


class TestStrerrorStub(unittest.TestCase):
    def test_stub_native(self):
        with tempfile.TemporaryDirectory(prefix="size_trim_") as tmp:
            binary = os.path.join(tmp, "test_size_trim")
            cmd = [
                os.environ.get("CXX", "g++"),
                "-std=c++17",
                "-O2",
                "-Wall",
                "-Wextra",
                "-Werror",
                os.path.join(PROJECT_ROOT, "tests", "test_size_trim.cpp"),
                os.path.join(SRC, "size_trim.cpp"),
                "-o",
                binary,
            ]
            built = subprocess.run(cmd, capture_output=True, text=True, check=False)
            self.assertEqual(built.returncode, 0, "harness build failed:\n" + built.stderr)
            ran = subprocess.run([binary], capture_output=True, text=True, check=False)
            self.assertEqual(ran.returncode, 0, ran.stdout + ran.stderr)
            self.assertIn("OK", ran.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
