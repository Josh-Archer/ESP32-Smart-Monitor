#include "ota_sha256.h"

#include <string.h>

namespace {

const uint32_t kRoundConstants[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

const uint32_t kInitialState[8] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19,
};

// SHA-256 limits the message to 2^64-1 bits.
const uint64_t kMaxMessageBytes = (UINT64_C(1) << 61) - 1;

inline uint32_t rotr(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

inline uint32_t loadBe32(const uint8_t* p) {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline void storeBe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v >> 24);
  p[1] = static_cast<uint8_t>(v >> 16);
  p[2] = static_cast<uint8_t>(v >> 8);
  p[3] = static_cast<uint8_t>(v);
}

// memset that the optimiser may not drop (state can hold key-derived data
// in other uses; cheap insurance here).
void secureZero(void* p, size_t n) {
  volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
  while (n--) {
    *v++ = 0;
  }
}

}  // namespace

OtaSha256::OtaSha256() { begin(); }

void OtaSha256::begin() {
  memcpy(state_, kInitialState, sizeof(state_));
  totalBytes_ = 0;
  bufferLen_ = 0;
  finished_ = false;
  memset(buffer_, 0, sizeof(buffer_));
}

void OtaSha256::wipe() {
  secureZero(state_, sizeof(state_));
  secureZero(buffer_, sizeof(buffer_));
  totalBytes_ = 0;
  bufferLen_ = 0;
}

void OtaSha256::processBlock(const uint8_t block[OTA_SHA256_BLOCK_LEN]) {
  uint32_t w[64];
  for (int i = 0; i < 16; i++) {
    w[i] = loadBe32(block + 4 * i);
  }
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }

  uint32_t a = state_[0], b = state_[1], c = state_[2], d = state_[3];
  uint32_t e = state_[4], f = state_[5], g = state_[6], h = state_[7];

  for (int i = 0; i < 64; i++) {
    uint32_t S1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t t1 = h + S1 + ch + kRoundConstants[i] + w[i];
    uint32_t S0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + maj;
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }

  state_[0] += a;
  state_[1] += b;
  state_[2] += c;
  state_[3] += d;
  state_[4] += e;
  state_[5] += f;
  state_[6] += g;
  state_[7] += h;
}

bool OtaSha256::update(const uint8_t* data, size_t length) {
  if (finished_) {
    return false;
  }
  if (length == 0) {
    return true;
  }
  if (!data) {
    return false;
  }
  if (static_cast<uint64_t>(length) > kMaxMessageBytes - totalBytes_) {
    return false;
  }
  totalBytes_ += length;

  if (bufferLen_ > 0) {
    size_t take = OTA_SHA256_BLOCK_LEN - bufferLen_;
    if (take > length) {
      take = length;
    }
    memcpy(buffer_ + bufferLen_, data, take);
    bufferLen_ += take;
    data += take;
    length -= take;
    if (bufferLen_ < OTA_SHA256_BLOCK_LEN) {
      return true;
    }
    processBlock(buffer_);
    bufferLen_ = 0;
  }

  while (length >= OTA_SHA256_BLOCK_LEN) {
    processBlock(data);
    data += OTA_SHA256_BLOCK_LEN;
    length -= OTA_SHA256_BLOCK_LEN;
  }

  if (length > 0) {
    memcpy(buffer_, data, length);
    bufferLen_ = length;
  }
  return true;
}

bool OtaSha256::finish(uint8_t out[OTA_SHA256_DIGEST_LEN]) {
  if (!out || finished_) {
    return false;
  }

  const uint64_t bitLength = totalBytes_ * 8;

  buffer_[bufferLen_++] = 0x80;
  if (bufferLen_ > OTA_SHA256_BLOCK_LEN - 8) {
    memset(buffer_ + bufferLen_, 0, OTA_SHA256_BLOCK_LEN - bufferLen_);
    processBlock(buffer_);
    bufferLen_ = 0;
  }
  memset(buffer_ + bufferLen_, 0, OTA_SHA256_BLOCK_LEN - 8 - bufferLen_);
  storeBe32(buffer_ + 56, static_cast<uint32_t>(bitLength >> 32));
  storeBe32(buffer_ + 60, static_cast<uint32_t>(bitLength));
  processBlock(buffer_);

  for (int i = 0; i < 8; i++) {
    storeBe32(out + 4 * i, state_[i]);
  }

  wipe();
  finished_ = true;
  return true;
}

bool OtaSha256::hash(const uint8_t* data, size_t length, uint8_t out[OTA_SHA256_DIGEST_LEN]) {
  OtaSha256 ctx;
  if (!ctx.update(data, length)) {
    return false;
  }
  return ctx.finish(out);
}
