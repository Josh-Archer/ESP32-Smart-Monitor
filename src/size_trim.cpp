// Flash-size trims for the prebuilt framework libraries. See the "size trims"
// build flags in platformio.ini.
#include <stddef.h>
#include <stdio.h>

extern "C" {

// Linked in place of mbedtls_strerror() through -Wl,--wrap=mbedtls_strerror.
//
// The real one carries about 10 KB of TLS error text. Its only callers are
// NetworkClientSecure::lastError(), which this firmware never calls, and the
// TLS client's error logging, which is compiled out at CORE_DEBUG_LEVEL 0.
// Writing the code as the usual -0xNNNN keeps any future caller useful.
void __wrap_mbedtls_strerror(int errnum, char* buffer, size_t buflen) {
  if (buffer == nullptr || buflen == 0) {
    return;
  }
  const unsigned int code =
      errnum < 0 ? 0u - static_cast<unsigned int>(errnum) : static_cast<unsigned int>(errnum);
  snprintf(buffer, buflen, "mbedTLS error %s0x%04X", errnum < 0 ? "-" : "", code);
}

}  // extern "C"
