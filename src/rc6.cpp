#include "rc6.h"

#include "util.h"

namespace {

inline uint32_t rotl(uint32_t x, uint32_t n) {
  n &= 31;
  return n == 0 ? x : (x << n) | (x >> (32 - n));
}
inline uint32_t rotr(uint32_t x, uint32_t n) {
  n &= 31;
  return n == 0 ? x : (x >> n) | (x << (32 - n));
}

const uint32_t P32 = 0xB7E15163u;
const uint32_t Q32 = 0x9E3779B9u;

}  // namespace

Rc6::Rc6(const uint8_t key[32]) {
  // Key schedule: c = 8 words, t = 2r + 4 = 44 words, v = 3 * max(c, t) = 132.
  const int c = 8;
  const int t = 44;
  const int v = 3 * (t > c ? t : c);
  uint32_t L[c];
  for (int i = 0; i < c; i++) L[i] = util::rd32(key + 4 * i);
  S_[0] = P32;
  for (int i = 1; i < t; i++) S_[i] = S_[i - 1] + Q32;
  uint32_t A = 0, B = 0;
  int i = 0, j = 0;
  for (int k = 0; k < v; k++) {
    A = S_[i] = rotl(S_[i] + A + B, 3);
    B = L[j] = rotl(L[j] + A + B, A + B);
    i = (i + 1) % t;
    j = (j + 1) % c;
  }
}

void Rc6::encryptBlock(uint8_t block[16]) const {
  uint32_t A = util::rd32(block + 0);
  uint32_t B = util::rd32(block + 4) + S_[0];
  uint32_t C = util::rd32(block + 8);
  uint32_t D = util::rd32(block + 12) + S_[1];
  for (int r = 1; r <= 20; r++) {
    uint32_t t = rotl(B * (2 * B + 1), 5);
    uint32_t u = rotl(D * (2 * D + 1), 5);
    A = rotl(A ^ t, u) + S_[2 * r];
    C = rotl(C ^ u, t) + S_[2 * r + 1];
    uint32_t tmp = A;
    A = B;
    B = C;
    C = D;
    D = tmp;
  }
  A += S_[42];
  C += S_[43];
  util::wr32(block + 0, A);
  util::wr32(block + 4, B);
  util::wr32(block + 8, C);
  util::wr32(block + 12, D);
}

void Rc6::decryptBlock(uint8_t block[16]) const {
  uint32_t A = util::rd32(block + 0) - S_[42];
  uint32_t B = util::rd32(block + 4);
  uint32_t C = util::rd32(block + 8) - S_[43];
  uint32_t D = util::rd32(block + 12);
  for (int r = 20; r >= 1; r--) {
    // undo the rotate (A,B,C,D) = (B,C,D,A): now (D,A,B,C)
    uint32_t tmp = D;
    D = C;
    C = B;
    B = A;
    A = tmp;
    uint32_t u = rotl(D * (2 * D + 1), 5);
    uint32_t t = rotl(B * (2 * B + 1), 5);
    C = rotr(C - S_[2 * r + 1], t) ^ u;
    A = rotr(A - S_[2 * r], u) ^ t;
  }
  B -= S_[0];
  D -= S_[1];
  util::wr32(block + 0, A);
  util::wr32(block + 4, B);
  util::wr32(block + 8, C);
  util::wr32(block + 12, D);
}

void Rc6::encrypt(uint8_t* data, size_t len) const {
  for (size_t off = 0; off + 16 <= len; off += 16) encryptBlock(data + off);
}

void Rc6::decrypt(uint8_t* data, size_t len) const {
  for (size_t off = 0; off + 16 <= len; off += 16) decryptBlock(data + off);
}
