// Provisioning data INI, byte transforms (encode-run) and serial records.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

struct PrivateField {
  std::string name;
  std::string base;
  std::string patterns;  // text as stored in the INI
  std::string valid;
  std::string subdir;
  std::string value;  // current value
  int pattern = 0;    // 10, 16 or other (fixed)
};

struct PrivateData {
  std::string file;
  std::string rootdir;
  std::string type;
  std::string fssizeText;
  uint64_t fssizeBytes = 0;
  uint32_t count = 0;
  uint32_t used = 0;
  uint32_t valid = 0;
  int mode = -1;  // struct 2, subdir/file 1, other -1
  std::vector<PrivateField> fields;

  bool load(const std::string& path, std::string& err);
  // Advances every field from base by `used` steps.
  bool computeCurrent(std::string& err);
  // Checks the limit, advances each value once more, builds the block.
  bool buildBlock(Bytes& block, uint32_t& newUsed, std::string& err);
  // Replaces only the used entry in [global] and leaves the rest unchanged.
  bool saveUsed(uint32_t newUsed, std::string& err) const;
  static bool advance(const std::string& base, int pattern, uint32_t times, std::string& out, std::string& err);
};

// Parses the key text: literal bytes, or "hex:" followed by hex pairs. At most 256 bytes.
bool parseTransformKey(const std::string& arg, Bytes& key, std::string& err);
// Applies mode 8, 128 or 2048 in place.
void transformBytes(int mode, const Bytes& key, uint8_t* data, size_t len, bool decode);
