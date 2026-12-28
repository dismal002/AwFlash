// IMAGEWTY firmware image reader (plain or encrypted).
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

struct ImageHeader {
  bool encrypted = false;
  uint32_t version = 0;
  uint32_t entrySize = 0;
  uint32_t count = 0;
  uint32_t tableOffset = 0;
  bool v3 = false;
};

struct ImageItem {
  std::string mainType;  // trailing NUL/space removed
  std::string subType;
  std::array<uint8_t, 8> mainRaw{};
  std::array<uint8_t, 16> subRaw{};
  uint64_t storedLen = 0;
  uint64_t origLen = 0;
  uint64_t offset = 0;
};

class Image {
 public:
  // Opens a file read-only and keeps a private copy of its bytes.
  bool open(const std::string& path, std::string& err);
  bool openMemory(Bytes data, std::string& err);

  const ImageHeader& header() const { return hdr_; }
  const std::vector<ImageItem>& items() const { return items_; }
  const Bytes& bytes() const { return data_; }

  // Look up by main and sub type. Case-insensitive for v3, exact for older.
  int find(const std::string& mainType, const std::string& subType) const;
  // Look up by main type alone.
  int findByMain(const std::string& mainType) const;

  // Extracts exactly the original length. chunk is the read size in bytes.
  bool extract(int index, Bytes& out, std::string& err, uint32_t chunk = 32768) const;

 private:
  bool parse(std::string& err);
  static std::string storedKey(int which);  // 0 header, 1 table, 2 data

  Bytes data_;
  ImageHeader hdr_;
  std::vector<ImageItem> items_;
};
