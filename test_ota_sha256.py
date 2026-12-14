#!/usr/bin/env python3
"""OTA SHA-256 tests.

OTA hashing moved off mbedtls/sha256.h (private in Arduino-ESP32 4 /
espressif32 platform 9) to the self-contained OtaSha256 in src/ota_sha256.*.
These tests compile that code natively and check:

1. NIST known answers and the API contract (tests/test_ota_sha256.cpp).
2. Digests match hashlib for many lengths and chunkings, including every
   SHA-256 padding boundary and a multi-megabyte input.
3. End to end: packages produced by scripts/sign_firmware.py (sign-only and
   encrypt+sign) and scripts/package_ota.py are hashed the way the device's
   signed-HTTP handler streams them, and the device-side digest verifies the
   ECDSA trailer. A tampered package must not verify.
4. Legacy mbedTLS crypto headers stay out of src/ and the base [env] is not
   pinned to espressif32 8.
"""

import configparser
import glob
import hashlib
import os
import random
import re
import subprocess
import sys
import tempfile
import unittest

PROJECT_ROOT = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(PROJECT_ROOT, "src")
SCRIPTS = os.path.join(PROJECT_ROOT, "scripts")

try:
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives import hashes, serialization
    from cryptography.hazmat.primitives.asymmetric import ec, utils

    HAS_CRYPTO = True
except ImportError:
    HAS_CRYPTO = False


def _build_harness(tmpdir):
    binary = os.path.join(tmpdir, "test_ota_sha256")
    cmd = [
        os.environ.get("CXX", "g++"),
        "-std=c++17",
        "-O2",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-I",
        SRC,
        os.path.join(PROJECT_ROOT, "tests", "test_ota_sha256.cpp"),
        os.path.join(SRC, "ota_sha256.cpp"),
        "-o",
        binary,
    ]
    built = subprocess.run(cmd, capture_output=True, text=True, check=False)
    if built.returncode != 0:
        raise RuntimeError("harness build failed:\n" + built.stderr)
    return binary


class OtaSha256Base(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls._tmp = tempfile.TemporaryDirectory(prefix="ota_sha256_")
        cls.tmp = cls._tmp.name
        cls.binary = _build_harness(cls.tmp)

    @classmethod
    def tearDownClass(cls):
        cls._tmp.cleanup()

    def run_harness(self, *args):
        result = subprocess.run(
            [self.binary, *args], capture_output=True, text=True, check=False
        )
        if result.returncode != 0:
            self.fail(f"harness {args} exited {result.returncode}: {result.stderr}")
        return result.stdout.strip()

    def write(self, name, data):
        path = os.path.join(self.tmp, name)
        with open(path, "wb") as f:
            f.write(data)
        return path

    def stream_digest(self, data, chunks):
        path = self.write("input.bin", data)
        return self.run_harness("hash", path, ",".join(str(c) for c in chunks))


class TestOtaSha256Output(OtaSha256Base):
    def test_selftest_known_answers_and_contract(self):
        self.assertEqual(self.run_harness("selftest"), "OK")

    def test_padding_boundaries_match_hashlib(self):
        rng = random.Random(60)
        for length in list(range(0, 130)) + [191, 192, 193, 255, 256, 257, 1023, 1024, 1025]:
            data = bytes(rng.getrandbits(8) for _ in range(length))
            with self.subTest(length=length):
                self.assertEqual(
                    self.stream_digest(data, [length or 1]),
                    hashlib.sha256(data).hexdigest(),
                )

    def test_chunking_does_not_change_digest(self):
        rng = random.Random(8267)
        data = rng.randbytes(70_001)
        expected = hashlib.sha256(data).hexdigest()
        patterns = [
            [1],
            [63],
            [64],
            [65],
            [0, 7, 0, 129],
            [25, 1024],
            [4096],
            [rng.randint(1, 3000) for _ in range(17)],
        ]
        for chunks in patterns:
            with self.subTest(chunks=chunks[:5]):
                self.assertEqual(self.stream_digest(data, chunks), expected)

    def test_firmware_sized_input(self):
        # Close to MAX_OTA_BYTES (0x180000) so length encoding past 2^20 bits
        # and many blocks are exercised.
        data = random.Random(1).randbytes(0x17FF00)
        self.assertEqual(
            self.stream_digest(data, [1024]), hashlib.sha256(data).hexdigest()
        )


@unittest.skipUnless(HAS_CRYPTO, "cryptography not installed")
class TestOtaSignedPackageEndToEnd(OtaSha256Base):
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.key = ec.generate_private_key(ec.SECP256R1())
        cls.key_path = os.path.join(cls.tmp, "ota_private.pem")
        with open(cls.key_path, "wb") as f:
            f.write(
                cls.key.private_bytes(
                    serialization.Encoding.PEM,
                    serialization.PrivateFormat.PKCS8,
                    serialization.NoEncryption(),
                )
            )
        cls.aes_path = os.path.join(cls.tmp, "ota_aes.key")
        with open(cls.aes_path, "w") as f:
            f.write(os.urandom(32).hex())

    def firmware_images(self):
        rng = random.Random(59)
        images = [("synthetic", rng.randbytes(300_017))]
        built = sorted(glob.glob(os.path.join(PROJECT_ROOT, ".pio", "build", "*", "firmware.bin")))
        if built:
            with open(built[0], "rb") as f:
                images.append((os.path.relpath(built[0], PROJECT_ROOT), f.read()))
        return images

    def device_verify(self, package_path):
        digest_hex, trailer_hex = self.run_harness("device", package_path).split()
        digest = bytes.fromhex(digest_hex)
        trailer = bytes.fromhex(trailer_hex)
        r = int.from_bytes(trailer[:32], "big")
        s = int.from_bytes(trailer[32:], "big")
        try:
            self.key.public_key().verify(
                utils.encode_dss_signature(r, s),
                digest,
                ec.ECDSA(utils.Prehashed(hashes.SHA256())),
            )
            return True
        except InvalidSignature:
            return False

    def run_script(self, *args):
        result = subprocess.run(
            [sys.executable, *args], capture_output=True, text=True, check=False, cwd=self.tmp
        )
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        return result.stdout

    def test_sign_firmware_packages_verify_with_device_digest(self):
        for label, image in self.firmware_images():
            fw = self.write("firmware.bin", image)
            for extra in ([], ["--encrypt", "--aes-key", self.aes_path]):
                with self.subTest(image=label, encrypt=bool(extra)):
                    out = os.path.join(self.tmp, "pkg.bin")
                    self.run_script(
                        os.path.join(SCRIPTS, "sign_firmware.py"),
                        fw,
                        "--private-key",
                        self.key_path,
                        "-o",
                        out,
                        *extra,
                    )
                    with open(out, "rb") as f:
                        pkg = f.read()
                    if extra:
                        self.assertTrue(pkg.startswith(b"ESMOTA1"))
                    # Device digest equals the digest the signer printed.
                    digest_hex = self.run_harness("device", out).split()[0]
                    self.assertEqual(digest_hex, hashlib.sha256(pkg[:-64]).hexdigest())
                    self.assertTrue(self.device_verify(out))

                    tampered = bytearray(pkg)
                    tampered[len(pkg) // 2] ^= 0x01
                    bad = self.write("tampered.bin", bytes(tampered))
                    self.assertFalse(self.device_verify(bad))

    def test_package_ota_signed_package_verifies(self):
        for label, image in self.firmware_images():
            with self.subTest(image=label):
                fw = self.write("firmware.bin", image)
                out = os.path.join(self.tmp, "framed.bin")
                self.run_script(
                    os.path.join(SCRIPTS, "package_ota.py"),
                    fw,
                    "--private-key",
                    self.key_path,
                    "-o",
                    out,
                    "--require-signed",
                )
                self.assertTrue(self.device_verify(out))


class TestNoLegacyMbedtlsHashing(unittest.TestCase):
    LEGACY = re.compile(r'#\s*include\s*[<"]mbedtls/(sha256|aes|ecdsa|ecp|bignum)\.h[>"]')

    def test_sources_do_not_include_private_mbedtls_headers(self):
        offenders = []
        for path in glob.glob(os.path.join(SRC, "**", "*.[ch]*"), recursive=True):
            with open(path, encoding="utf-8", errors="replace") as f:
                for lineno, line in enumerate(f, 1):
                    if self.LEGACY.search(line):
                        offenders.append(f"{os.path.relpath(path, PROJECT_ROOT)}:{lineno}")
        self.assertEqual(offenders, [], "legacy mbedTLS crypto headers are private on platform 9")

    def test_base_env_not_pinned_to_espressif32_8(self):
        # The global [env] pin from #59 existed only because of the mbedtls
        # hash API. The combined MQTT+web env lost its own pin in #63;
        # test_size_trim.py checks every env.
        cfg = configparser.ConfigParser(interpolation=None, inline_comment_prefixes=(";",))
        cfg.read(os.path.join(PROJECT_ROOT, "platformio.ini"), encoding="utf-8")
        self.assertNotRegex(cfg.get("env", "platform"), r"@\s*8")
        for env in ("env:esp32-c3-devkitm-1", "env:esp32-c3-devkitm-1-webserver"):
            with self.subTest(env=env):
                self.assertFalse(cfg.has_option(env, "platform"), f"{env} should use the base platform")


if __name__ == "__main__":
    unittest.main(verbosity=2)
