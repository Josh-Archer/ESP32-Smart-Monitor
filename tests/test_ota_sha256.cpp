// Host harness for src/ota_sha256.cpp (driven by test_ota_sha256.py).
//
//   test_ota_sha256 selftest
//       Known-answer and API-contract checks; prints "OK".
//   test_ota_sha256 hash <file> <chunk>[,<chunk>...]
//       Streams the file through OtaSha256 using the chunk sizes in rotation
//       (0 is allowed and exercises empty updates); prints the hex digest.
//   test_ota_sha256 device <package>
//       Mirrors the signed-HTTP OTA handler in src/ota_manager.cpp: hashes the
//       signed region (everything but the 64-byte trailer) as a 25-byte header
//       peek followed by 1024-byte reads; prints "<digest-hex> <trailer-hex>".

#include "ota_sha256.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

#define CHECK(cond)                                                        \
  do {                                                                     \
    if (!(cond)) {                                                         \
      std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
      g_failures++;                                                        \
    }                                                                      \
  } while (0)

std::string toHex(const uint8_t* data, size_t len) {
  static const char* kDigits = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; i++) {
    out.push_back(kDigits[data[i] >> 4]);
    out.push_back(kDigits[data[i] & 0x0f]);
  }
  return out;
}

std::string digestHex(const std::string& msg) {
  uint8_t out[OTA_SHA256_DIGEST_LEN];
  if (!OtaSha256::hash(reinterpret_cast<const uint8_t*>(msg.data()), msg.size(), out)) {
    return "<error>";
  }
  return toHex(out, sizeof(out));
}

bool readFile(const char* path, std::vector<uint8_t>& out) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return false;
  }
  out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

int selftest() {
  // FIPS 180-4 / NIST CAVP known answers.
  CHECK(digestHex("") ==
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(digestHex("abc") ==
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(digestHex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
  CHECK(digestHex("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmn"
                  "hijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu") ==
        "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");

  // One million 'a' fed in awkward 997-byte pieces.
  {
    std::string piece(997, 'a');
    OtaSha256 sha;
    size_t left = 1000000;
    while (left > 0) {
      size_t n = left < piece.size() ? left : piece.size();
      CHECK(sha.update(reinterpret_cast<const uint8_t*>(piece.data()), n));
      left -= n;
    }
    uint8_t out[OTA_SHA256_DIGEST_LEN];
    CHECK(sha.finish(out));
    CHECK(toHex(out, sizeof(out)) ==
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
  }

  // Byte-at-a-time must equal one-shot across every padding boundary.
  for (size_t len = 0; len <= 200; len++) {
    std::string msg;
    for (size_t i = 0; i < len; i++) {
      msg.push_back(static_cast<char>((i * 31 + len) & 0xff));
    }
    OtaSha256 sha;
    for (size_t i = 0; i < len; i++) {
      CHECK(sha.update(reinterpret_cast<const uint8_t*>(msg.data()) + i, 1));
    }
    uint8_t out[OTA_SHA256_DIGEST_LEN];
    CHECK(sha.finish(out));
    CHECK(toHex(out, sizeof(out)) == digestHex(msg));
  }

  // API contract.
  {
    OtaSha256 sha;
    uint8_t out[OTA_SHA256_DIGEST_LEN];
    CHECK(sha.update(nullptr, 0));         // empty update is a no-op
    CHECK(!sha.update(nullptr, 1));        // null data with length is rejected
    CHECK(!sha.finish(nullptr));           // null output is rejected...
    CHECK(sha.finish(out));                // ...and does not consume the context
    CHECK(toHex(out, sizeof(out)) == digestHex(""));
    CHECK(!sha.finish(out));               // finish twice is an error
    CHECK(!sha.update(out, 1));            // update after finish is an error

    sha.begin();                           // begin() makes it reusable
    CHECK(sha.update(reinterpret_cast<const uint8_t*>("abc"), 3));
    CHECK(sha.finish(out));
    CHECK(toHex(out, sizeof(out)) == digestHex("abc"));

    CHECK(!OtaSha256::hash(nullptr, 1, out));
    CHECK(!OtaSha256::hash(reinterpret_cast<const uint8_t*>("abc"), 3, nullptr));
  }

  if (g_failures != 0) {
    std::fprintf(stderr, "%d check(s) failed\n", g_failures);
    return 1;
  }
  std::printf("OK\n");
  return 0;
}

int hashFile(const char* path, const char* chunkSpec) {
  std::vector<uint8_t> data;
  if (!readFile(path, data)) {
    std::fprintf(stderr, "cannot read %s\n", path);
    return 2;
  }
  std::vector<size_t> chunks;
  std::string spec(chunkSpec);
  size_t pos = 0;
  while (pos <= spec.size()) {
    size_t comma = spec.find(',', pos);
    if (comma == std::string::npos) {
      comma = spec.size();
    }
    chunks.push_back(std::strtoul(spec.substr(pos, comma - pos).c_str(), nullptr, 10));
    pos = comma + 1;
  }
  bool anyNonZero = false;
  for (size_t c : chunks) {
    anyNonZero = anyNonZero || c > 0;
  }
  if (!anyNonZero) {
    std::fprintf(stderr, "need at least one non-zero chunk size\n");
    return 2;
  }

  OtaSha256 sha;
  size_t off = 0;
  size_t idx = 0;
  while (off < data.size()) {
    size_t n = chunks[idx++ % chunks.size()];
    if (n > data.size() - off) {
      n = data.size() - off;
    }
    if (!sha.update(data.data() + off, n)) {
      return 3;
    }
    off += n;
  }
  uint8_t out[OTA_SHA256_DIGEST_LEN];
  if (!sha.finish(out)) {
    return 3;
  }
  std::printf("%s\n", toHex(out, sizeof(out)).c_str());
  return 0;
}

int devicePath(const char* path) {
  const size_t kSigLen = 64;
  const size_t kHeaderPeek = 7 + 1 + 1 + 16;  // ENC_HEADER_LEN in ota_manager.cpp
  std::vector<uint8_t> pkg;
  if (!readFile(path, pkg)) {
    std::fprintf(stderr, "cannot read %s\n", path);
    return 2;
  }
  if (pkg.size() < kSigLen + kHeaderPeek) {
    std::fprintf(stderr, "package too small\n");
    return 2;
  }
  const size_t signedLen = pkg.size() - kSigLen;

  OtaSha256 sha;
  sha.update(pkg.data(), kHeaderPeek);
  size_t off = kHeaderPeek;
  while (off < signedLen) {
    size_t n = signedLen - off > 1024 ? 1024 : signedLen - off;
    sha.update(pkg.data() + off, n);
    off += n;
  }
  uint8_t out[OTA_SHA256_DIGEST_LEN];
  if (!sha.finish(out)) {
    return 3;
  }
  std::printf("%s %s\n", toHex(out, sizeof(out)).c_str(),
              toHex(pkg.data() + signedLen, kSigLen).c_str());
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc >= 2 && std::strcmp(argv[1], "selftest") == 0) {
    return selftest();
  }
  if (argc == 4 && std::strcmp(argv[1], "hash") == 0) {
    return hashFile(argv[2], argv[3]);
  }
  if (argc == 3 && std::strcmp(argv[1], "device") == 0) {
    return devicePath(argv[2]);
  }
  std::fprintf(stderr, "usage: %s selftest | hash <file> <chunks> | device <package>\n", argv[0]);
  return 2;
}
