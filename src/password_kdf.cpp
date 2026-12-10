#include "password_kdf.h"

#include <mbedtls/platform_util.h>

#include <string.h>

PasswordKdf::PasswordKdf() {
  mbedtls_md_init(&context_);
}

PasswordKdf::~PasswordKdf() {
  clear();
}

bool PasswordKdf::begin(const char* password, const uint8_t* salt,
                        size_t saltLength, uint32_t iterations) {
  clear();
  if (!password || !salt || iterations == 0 || saltLength == 0 ||
      saltLength > sizeof(salt_)) return false;
  passwordLength_ = strnlen(password, sizeof(password_));
  if (passwordLength_ == 0 || passwordLength_ > kMaxPasswordBytes) return false;
  memcpy(password_, password, passwordLength_);
  memcpy(salt_, salt, saltLength);
  saltLength_ = saltLength;
  iterations_ = iterations;

  const mbedtls_md_info_t* info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (!info || mbedtls_md_setup(&context_, info, 1) != 0 ||
      mbedtls_md_hmac_starts(&context_, reinterpret_cast<const uint8_t*>(password_),
                             passwordLength_) != 0) {
    clear();
    state_ = State::Failed;
    return false;
  }
  state_ = State::Running;
  return true;
}

PasswordKdf::State PasswordKdf::step(uint32_t rounds) {
  if (state_ != State::Running || rounds == 0) return state_;
  const uint8_t block[] = {0, 0, 0, 1};
  while (state_ == State::Running && rounds--) {
    int status = 0;
    if (completed_ == 0) {
      status = mbedtls_md_hmac_update(&context_, salt_, saltLength_);
      if (status == 0) status = mbedtls_md_hmac_update(&context_, block, sizeof(block));
      if (status == 0) status = mbedtls_md_hmac_finish(&context_, round_);
      if (status == 0) memcpy(result_, round_, sizeof(result_));
    } else {
      status = mbedtls_md_hmac_reset(&context_);
      if (status == 0) status = mbedtls_md_hmac_update(&context_, round_, sizeof(round_));
      if (status == 0) status = mbedtls_md_hmac_finish(&context_, round_);
      if (status == 0) {
        for (size_t index = 0; index < sizeof(result_); ++index) result_[index] ^= round_[index];
      }
    }
    if (status != 0) {
      state_ = State::Failed;
      break;
    }
    if (++completed_ >= iterations_) state_ = State::Done;
  }
  return state_;
}

bool PasswordKdf::copyDigest(uint8_t digest[kDigestBytes]) const {
  if (state_ != State::Done || !digest) return false;
  memcpy(digest, result_, sizeof(result_));
  return true;
}

void PasswordKdf::clear() {
  mbedtls_md_free(&context_);
  mbedtls_md_init(&context_);
  mbedtls_platform_zeroize(password_, sizeof(password_));
  mbedtls_platform_zeroize(salt_, sizeof(salt_));
  mbedtls_platform_zeroize(round_, sizeof(round_));
  mbedtls_platform_zeroize(result_, sizeof(result_));
  passwordLength_ = saltLength_ = 0;
  iterations_ = completed_ = 0;
  state_ = State::Idle;
}

bool PasswordKdf::deriveCooperative(const char* password, const uint8_t* salt,
                                    size_t saltLength, uint32_t iterations,
                                    uint8_t digest[kDigestBytes], uint32_t roundsPerYield) {
  PasswordKdf kdf;
  if (!kdf.begin(password, salt, saltLength, iterations)) return false;
  while (kdf.state() == State::Running) {
    kdf.step(roundsPerYield);
    if (kdf.state() == State::Running) vTaskDelay(1);
  }
  return kdf.copyDigest(digest);
}
