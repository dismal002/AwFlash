// RC6-32/20/32 (32-bit words, 20 rounds, 256-bit key), written from the RC6 paper.
// ECB over 16-byte blocks. All plaintext/ciphertext words are little-endian here.
#pragma once

#include <cstddef>
#include <cstdint>

class Rc6 {
 public:
  explicit Rc6(const uint8_t key[32]);
  void encryptBlock(uint8_t block[16]) const;
  void decryptBlock(uint8_t block[16]) const;
  void encrypt(uint8_t* data, size_t len) const;  // len must be a multiple of 16
  void decrypt(uint8_t* data, size_t len) const;

 private:
  uint32_t S_[44];
};
