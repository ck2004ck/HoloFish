#pragma once

#include <Arduino.h>
#include <mbedtls/md.h>

class PasswordKdf {
public:
  static constexpr size_t kDigestBytes = 32;
  static constexpr size_t kMaxPasswordBytes = 64;
  static constexpr size_t kMaxSaltBytes = 32;

  enum class State : uint8_t {
    Idle,
    Running,
    Done,
    Failed,
  };

  PasswordKdf();
  ~PasswordKdf();
  PasswordKdf(const PasswordKdf&) = delete;
  PasswordKdf& operator=(const PasswordKdf&) = delete;

  bool begin(const char* password, const uint8_t* salt, size_t saltLength,
             uint32_t iterations);
  State step(uint32_t rounds);
  State state() const { return state_; }
  bool copyDigest(uint8_t digest[kDigestBytes]) const;
  void clear();

  static bool deriveCooperative(const char* password, const uint8_t* salt,
                                size_t saltLength, uint32_t iterations,
                                uint8_t digest[kDigestBytes], uint32_t roundsPerYield = 64);

private:
  mbedtls_md_context_t context_;
  State state_ = State::Idle;
  char password_[kMaxPasswordBytes + 1] = {};
  uint8_t salt_[kMaxSaltBytes] = {};
  uint8_t round_[kDigestBytes] = {};
  uint8_t result_[kDigestBytes] = {};
  size_t passwordLength_ = 0;
  size_t saltLength_ = 0;
  uint32_t iterations_ = 0;
  uint32_t completed_ = 0;
};
