// Native check of the mbedtls_strerror stand-in from src/size_trim.cpp.
// Built and run by test_size_trim.py.
#include <stdio.h>
#include <string.h>

extern "C" void __wrap_mbedtls_strerror(int errnum, char* buffer, size_t buflen);

static int failures = 0;

static void expect(bool ok, const char* what) {
  if (!ok) {
    printf("FAIL: %s\n", what);
    failures++;
  }
}

static void expectText(int errnum, const char* want) {
  char buf[64];
  memset(buf, 'x', sizeof(buf));
  __wrap_mbedtls_strerror(errnum, buf, sizeof(buf));
  if (strcmp(buf, want) != 0) {
    printf("FAIL: errnum %d gave \"%s\", want \"%s\"\n", errnum, buf, want);
    failures++;
  }
}

int main() {
  // MBEDTLS_ERR_SSL_BAD_INPUT_DATA, MBEDTLS_ERR_X509_CERT_VERIFY_FAILED.
  expectText(-0x7100, "mbedTLS error -0x7100");
  expectText(-0x2700, "mbedTLS error -0x2700");
  expectText(-1, "mbedTLS error -0x0001");
  expectText(0, "mbedTLS error 0x0000");
  expectText(0x50, "mbedTLS error 0x0050");

  // A short buffer is truncated and still terminated; bytes past it are untouched.
  char small[16];
  memset(small, 'x', sizeof(small));
  __wrap_mbedtls_strerror(-0x7100, small, 8);
  expect(strcmp(small, "mbedTLS") == 0, "8-byte buffer holds a terminated prefix");
  expect(small[8] == 'x', "bytes past buflen are untouched");

  char one[2] = {'x', 'x'};
  __wrap_mbedtls_strerror(-0x7100, one, 1);
  expect(one[0] == '\0' && one[1] == 'x', "1-byte buffer becomes an empty string");

  // Zero length and null buffers must not be written to.
  char untouched[4] = {'x', 'x', 'x', 'x'};
  __wrap_mbedtls_strerror(-0x7100, untouched, 0);
  expect(untouched[0] == 'x', "zero length leaves the buffer alone");
  __wrap_mbedtls_strerror(-0x7100, nullptr, 16);

  if (failures == 0) {
    printf("OK\n");
  }
  return failures == 0 ? 0 : 1;
}
