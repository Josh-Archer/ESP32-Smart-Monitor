#ifndef OTA_SHA256_H
#define OTA_SHA256_H

// Self-contained streaming SHA-256 (FIPS 180-4) used by OTA verification.
//
// OTA hashing used to call mbedtls/sha256.h directly. Arduino-ESP32 4
// (espressif32 platform 9, mbedTLS 4 / TF-PSA-Crypto) made that header
// private, which forced the platform pin in #59. This implementation has no
// framework or mbedTLS dependency, so it builds on every platform version and
// on the host, where tests/test_ota_sha256.cpp checks it against hashlib.

#include <stddef.h>
#include <stdint.h>

#define OTA_SHA256_DIGEST_LEN 32
#define OTA_SHA256_BLOCK_LEN 64

class OtaSha256 {
 public:
  OtaSha256();

  // Reset to the initial state. Safe to call at any time.
  void begin();

  // Absorb `length` bytes. A null pointer is accepted only for length 0.
  // Returns false if data is null with length > 0, after finish(), or if the
  // total message would exceed 2^61-1 bytes.
  bool update(const uint8_t* data, size_t length);

  // Write the digest and wipe the internal state. Returns false if out is null
  // or finish() was already called without an intervening begin().
  bool finish(uint8_t out[OTA_SHA256_DIGEST_LEN]);

  // One-shot helper.
  static bool hash(const uint8_t* data, size_t length, uint8_t out[OTA_SHA256_DIGEST_LEN]);

 private:
  void processBlock(const uint8_t block[OTA_SHA256_BLOCK_LEN]);
  void wipe();

  uint32_t state_[8];
  uint64_t totalBytes_;
  uint8_t buffer_[OTA_SHA256_BLOCK_LEN];
  size_t bufferLen_;
  bool finished_;
};

#endif
