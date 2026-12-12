#include "ota_crypto.h"
#include "ota_signing_config.h"
#include "telnet.h"

#include <esp_ota_ops.h>
#include <string.h>

#include "ota_sha256.h"

// PSA Crypto is the public mbedTLS crypto API on both mbedTLS 3.x
// (Arduino-ESP32 3) and mbedTLS 4 / TF-PSA-Crypto (Arduino-ESP32 4), where the
// legacy mbedtls/{sha256,ecdsa,aes}.h headers are private.
#include "psa/crypto.h"

static bool isAllZero(const uint8_t* buf, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if (buf[i] != 0) {
      return false;
    }
  }
  return true;
}

bool otaPublicKeyConfigured() {
  return !isAllZero(OTA_PUBLIC_KEY_X, sizeof(OTA_PUBLIC_KEY_X)) &&
         !isAllZero(OTA_PUBLIC_KEY_Y, sizeof(OTA_PUBLIC_KEY_Y));
}

bool otaAesKeyConfigured() {
  return !isAllZero(OTA_AES_KEY, sizeof(OTA_AES_KEY));
}

bool otaSignatureRequired() {
#if OTA_SIGNATURE_ENFORCE
  return true;
#else
  return otaPublicKeyConfigured();
#endif
}

const char* otaSigningStatusString() {
  if (otaSignatureRequired()) {
    if (!otaPublicKeyConfigured()) {
      return "enforced-but-no-key";
    }
    return otaAesKeyConfigured() ? "signed+encrypt-ready" : "signed-required";
  }
  if (otaPublicKeyConfigured()) {
    return otaAesKeyConfigured() ? "signed+encrypt-optional" : "signed-optional";
  }
  return "password-only";
}

static bool ensurePsaReady() {
  // psa_crypto_init() is idempotent; ESP-IDF may already have called it.
  return psa_crypto_init() == PSA_SUCCESS;
}

bool otaSha256Buffer(const uint8_t* data, size_t length, uint8_t outHash[32]) {
  if (!data || !outHash) {
    return false;
  }
  return OtaSha256::hash(data, length, outHash);
}

bool otaSha256Partition(const esp_partition_t* part, size_t offset, size_t length,
                        uint8_t outHash[32]) {
  if (!part || !outHash) {
    return false;
  }
  if (offset > part->size || length > part->size - offset) {
    return false;
  }

  OtaSha256 sha;
  uint8_t buf[1024];
  size_t remaining = length;
  size_t pos = offset;
  while (remaining > 0) {
    size_t chunk = remaining > sizeof(buf) ? sizeof(buf) : remaining;
    if (esp_partition_read(part, pos, buf, chunk) != ESP_OK) {
      return false;
    }
    if (!sha.update(buf, chunk)) {
      return false;
    }
    pos += chunk;
    remaining -= chunk;
  }
  return sha.finish(outHash);
}

bool otaVerifyEcdsaP256(const uint8_t hash[32], const uint8_t signature[OTA_ECDSA_SIG_LEN]) {
  if (!hash || !signature || !otaPublicKeyConfigured()) {
    return false;
  }
  if (!ensurePsaReady()) {
    return false;
  }

  // Uncompressed SEC1 point: 0x04 || X || Y. psa_import_key validates that the
  // point is on the curve, replacing the old mbedtls_ecp_check_pubkey call.
  uint8_t pub[65];
  pub[0] = 0x04;
  memcpy(pub + 1, OTA_PUBLIC_KEY_X, 32);
  memcpy(pub + 33, OTA_PUBLIC_KEY_Y, 32);

  psa_key_attributes_t attrs = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attrs, PSA_KEY_TYPE_ECC_PUBLIC_KEY(PSA_ECC_FAMILY_SECP_R1));
  psa_set_key_bits(&attrs, 256);
  psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_VERIFY_HASH);
  psa_set_key_algorithm(&attrs, PSA_ALG_ECDSA(PSA_ALG_SHA_256));

  psa_key_id_t key = 0;
  if (psa_import_key(&attrs, pub, sizeof(pub), &key) != PSA_SUCCESS) {
    psa_reset_key_attributes(&attrs);
    return false;
  }
  psa_reset_key_attributes(&attrs);

  // PSA's ECDSA signature format is raw r||s, matching our 64-byte trailer.
  psa_status_t status = psa_verify_hash(key, PSA_ALG_ECDSA(PSA_ALG_SHA_256), hash, 32,
                                        signature, OTA_ECDSA_SIG_LEN);
  psa_destroy_key(key);
  return status == PSA_SUCCESS;
}

bool otaVerifyPartitionSignature(const esp_partition_t* part, size_t totalWritten,
                                 size_t* imageSizeOut) {
  if (!part || totalWritten <= OTA_ECDSA_SIG_LEN) {
    return false;
  }
  if (!otaPublicKeyConfigured()) {
    return false;
  }
  if (totalWritten > part->size) {
    return false;
  }

  const size_t imageSize = totalWritten - OTA_ECDSA_SIG_LEN;
  uint8_t hash[32];
  if (!otaSha256Partition(part, 0, imageSize, hash)) {
    Serial.printf("[%10lu ms] [OTA] Signature verify: failed to hash partition\r\n", millis());
    return false;
  }

  uint8_t signature[OTA_ECDSA_SIG_LEN];
  if (esp_partition_read(part, imageSize, signature, OTA_ECDSA_SIG_LEN) != ESP_OK) {
    Serial.printf("[%10lu ms] [OTA] Signature verify: failed to read signature trailer\r\n", millis());
    return false;
  }

  if (!otaVerifyEcdsaP256(hash, signature)) {
    Serial.printf("[%10lu ms] [OTA] Signature verify: ECDSA check FAILED\r\n", millis());
    telnetPrintf("[%10lu ms] [OTA] Signature verify: ECDSA check FAILED\r\n", millis());
    return false;
  }

  if (imageSizeOut) {
    *imageSizeOut = imageSize;
  }

  Serial.printf("[%10lu ms] [OTA] Signature verify: OK (%u-byte image)\r\n",
                millis(), (unsigned)imageSize);
  telnetPrintf("[%10lu ms] [OTA] Signature verify: OK (%u-byte image)\r\n",
               millis(), (unsigned)imageSize);
  return true;
}

bool OtaAesCtrStream::begin(const uint8_t iv[16]) {
  end();
  if (!iv || !otaAesKeyConfigured() || !ensurePsaReady()) {
    return false;
  }

  psa_key_attributes_t attrs = PSA_KEY_ATTRIBUTES_INIT;
  psa_set_key_type(&attrs, PSA_KEY_TYPE_AES);
  psa_set_key_bits(&attrs, 256);
  psa_set_key_usage_flags(&attrs, PSA_KEY_USAGE_DECRYPT | PSA_KEY_USAGE_ENCRYPT);
  psa_set_key_algorithm(&attrs, PSA_ALG_CTR);

  psa_key_id_t key = 0;
  psa_status_t status = psa_import_key(&attrs, OTA_AES_KEY, sizeof(OTA_AES_KEY), &key);
  psa_reset_key_attributes(&attrs);
  if (status != PSA_SUCCESS) {
    return false;
  }

  psa_cipher_operation_t* op = new psa_cipher_operation_t;
  *op = psa_cipher_operation_init();
  // CTR is symmetric; the 16-byte IV is the initial big-endian counter block,
  // the same layout mbedtls_aes_crypt_ctr used.
  if (psa_cipher_decrypt_setup(op, key, PSA_ALG_CTR) != PSA_SUCCESS ||
      psa_cipher_set_iv(op, iv, 16) != PSA_SUCCESS) {
    psa_cipher_abort(op);
    delete op;
    psa_destroy_key(key);
    return false;
  }

  key_ = key;
  op_ = op;
  return true;
}

bool OtaAesCtrStream::crypt(const uint8_t* in, uint8_t* out, size_t length) {
  if (!op_ || (!in && length > 0) || (!out && length > 0)) {
    return false;
  }
  psa_cipher_operation_t* op = static_cast<psa_cipher_operation_t*>(op_);
  size_t produced = 0;
  if (psa_cipher_update(op, in, length, out, length, &produced) != PSA_SUCCESS) {
    return false;
  }
  // CTR is a stream mode; PSA must hand back exactly what it was given.
  return produced == length;
}

void OtaAesCtrStream::end() {
  if (op_) {
    psa_cipher_operation_t* op = static_cast<psa_cipher_operation_t*>(op_);
    psa_cipher_abort(op);
    delete op;
    op_ = nullptr;
  }
  if (key_) {
    psa_destroy_key(static_cast<psa_key_id_t>(key_));
    key_ = 0;
  }
}

bool otaAesCtrCrypt(const uint8_t iv[16], uint8_t* data, size_t length) {
  if (!iv || !data) {
    return false;
  }
  OtaAesCtrStream ctr;
  if (!ctr.begin(iv)) {
    return false;
  }
  // PSA does not promise in-place cipher updates, so go through a bounce buffer.
  uint8_t out[256];
  size_t pos = 0;
  while (pos < length) {
    size_t chunk = length - pos > sizeof(out) ? sizeof(out) : length - pos;
    if (!ctr.crypt(data + pos, out, chunk)) {
      return false;
    }
    memcpy(data + pos, out, chunk);
    pos += chunk;
  }
  return true;
}

bool otaRestoreRunningBootPartition() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  if (!running) {
    Serial.printf("[%10lu ms] [OTA] Cannot restore boot partition: no running partition\r\n", millis());
    return false;
  }

  esp_err_t err = esp_ota_set_boot_partition(running);
  if (err != ESP_OK) {
    Serial.printf("[%10lu ms] [OTA] Failed to restore boot partition: %s\r\n",
                  millis(), esp_err_to_name(err));
    telnetPrintf("[%10lu ms] [OTA] Failed to restore boot partition: %s\r\n",
                 millis(), esp_err_to_name(err));
    return false;
  }

  Serial.printf("[%10lu ms] [OTA] Boot partition restored to running app (previous firmware stays bootable)\r\n",
                millis());
  telnetPrintf("[%10lu ms] [OTA] Boot partition restored — previous firmware remains bootable\r\n",
               millis());
  return true;
}
