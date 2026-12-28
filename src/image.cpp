#include "image.h"

#include <algorithm>
#include <cstring>

#include "rc6.h"

namespace {

const size_t kMagicLen = 8;
const size_t kHeaderLen = 80;  // first 80 bytes hold the header fields we need

bool isMagic(const uint8_t* p) { return std::memcmp(p, "IMAGEWTY", 8) == 0; }

}  // namespace

std::string Image::storedKey(int which) {
  return std::string(32, char(which));  // 0x00, 0x01 or 0x02 repeated 32 times
}

bool Image::open(const std::string& path, std::string& err) {
  Bytes b;
  if (!util::readFile(path, b)) {
    err = "cannot read image: " + path;
    return false;
  }
  return openMemory(std::move(b), err);
}

bool Image::openMemory(Bytes data, std::string& err) {
  data_ = std::move(data);
  hdr_ = ImageHeader();
  items_.clear();
  if (!parse(err)) {
    items_.clear();
    return false;
  }
  return true;
}

bool Image::parse(std::string& err) {
  if (data_.size() < kHeaderLen) {
    err = "image is too short";
    return false;
  }

  bool plain = isMagic(data_.data());
  Bytes header(data_.begin(), data_.begin() + kHeaderLen);
  if (!plain) {
    std::string k = storedKey(0);
    Rc6 rc6(reinterpret_cast<const uint8_t*>(k.data()));
    rc6.decrypt(header.data(), header.size());
    if (!isMagic(header.data())) {
      err = "not an IMAGEWTY image (bad magic)";
      return false;
    }
    hdr_.encrypted = true;
  }

  hdr_.version = util::rd32(header.data() + 8);
  hdr_.v3 = hdr_.version >= 0x300;
  uint32_t count = 0, tableOff = 0, entrySize = 1024;
  if (hdr_.v3) {
    entrySize = util::rd32(header.data() + 0x38);
    count = util::rd32(header.data() + 0x3C);
    tableOff = util::rd32(header.data() + 0x40);
  } else {
    count = util::rd32(header.data() + 0x38);
    tableOff = util::rd32(header.data() + 0x3C);
  }
  if (hdr_.encrypted) entrySize = 1024;  // spec 4.3: encrypted images use 1024

  if (count == 0 || count > 4096) {
    err = "image item count out of range";
    return false;
  }
  if (entrySize < 0x140 || entrySize > 0x10000) {
    err = "image table entry size out of range";
    return false;
  }
  uint64_t tableLen = uint64_t(count) * uint64_t(entrySize);
  if (uint64_t(tableOff) + tableLen > data_.size()) {
    err = "image item table is out of range";
    return false;
  }
  hdr_.entrySize = entrySize;
  hdr_.count = count;
  hdr_.tableOffset = tableOff;

  Bytes table(data_.begin() + tableOff, data_.begin() + tableOff + size_t(tableLen));
  if (hdr_.encrypted) {
    std::string k = storedKey(1);
    Rc6 rc6(reinterpret_cast<const uint8_t*>(k.data()));
    rc6.decrypt(table.data(), table.size());
  }
  // Decrypted table is cached back over the file bytes? No: keep data_ as the
  // file content and parse item fields from the decrypted table copy.
  items_.reserve(count);
  for (uint32_t i = 0; i < count; i++) {
    const uint8_t* e = table.data() + size_t(i) * entrySize;
    ImageItem it;
    std::memcpy(it.mainRaw.data(), e + 0x08, 8);
    std::memcpy(it.subRaw.data(), e + 0x10, 16);
    it.mainType = util::fieldText(it.mainRaw.data(), 8);
    it.subType = util::fieldText(it.subRaw.data(), 16);
    if (hdr_.v3) {
      it.storedLen = util::rd64(e + 0x124);
      it.origLen = util::rd64(e + 0x12C);
      it.offset = util::rd64(e + 0x134);
    } else {
      // Older layout. The spec's table marks the two length fields as [?] and
      // asks for verification; public IMAGEWTY documentation puts the stored
      // length at 0x24 and the original length at 0x28 (stored >= original).
      it.storedLen = util::rd32(e + 0x24);
      it.origLen = util::rd32(e + 0x28);
      it.offset = util::rd32(e + 0x2C);
    }
    if (it.offset > data_.size() || it.storedLen > data_.size() - it.offset) {
      err = "image item " + std::to_string(i) + " points outside the file";
      return false;
    }
    if (it.origLen > it.storedLen) {
      err = "image item " + std::to_string(i) + " has original length above stored length";
      return false;
    }
    items_.push_back(std::move(it));
  }
  return true;
}

int Image::find(const std::string& mainType, const std::string& subType) const {
  std::string m = util::fieldText(reinterpret_cast<const uint8_t*>(mainType.data()), mainType.size());
  std::string s = util::fieldText(reinterpret_cast<const uint8_t*>(subType.data()), subType.size());
  for (size_t i = 0; i < items_.size(); i++) {
    const ImageItem& it = items_[i];
    bool mainOk = hdr_.v3 ? util::ieq(it.mainType, m) : (it.mainType == m);
    bool subOk = hdr_.v3 ? util::ieq(it.subType, s) : (it.subType == s);
    if (mainOk && subOk) return int(i);
  }
  return -1;
}

int Image::findByMain(const std::string& mainType) const {
  std::string m = util::fieldText(reinterpret_cast<const uint8_t*>(mainType.data()), mainType.size());
  for (size_t i = 0; i < items_.size(); i++) {
    bool ok = hdr_.v3 ? util::ieq(items_[i].mainType, m) : (items_[i].mainType == m);
    if (ok) return int(i);
  }
  return -1;
}

bool Image::extract(int index, Bytes& out, std::string& err, uint32_t chunk) const {
  out.clear();
  if (index < 0 || size_t(index) >= items_.size()) {
    err = "image item index out of range";
    return false;
  }
  if (chunk == 0) chunk = 32768;
  const ImageItem& it = items_[index];
  if (it.offset > data_.size() || it.storedLen > data_.size() - it.offset) {
    err = "image item data is outside the file";
    return false;
  }
  if (it.origLen > it.storedLen) {
    err = "image item original length above stored length";
    return false;
  }
  uint64_t need = it.origLen;
  out.reserve(size_t(need));
  if (!hdr_.encrypted) {
    // Copy in read-size pieces; plain data needs no alignment.
    uint64_t done = 0;
    while (done < need) {
      uint64_t n = std::min<uint64_t>(chunk, need - done);
      const uint8_t* p = data_.data() + it.offset + done;
      out.insert(out.end(), p, p + n);
      done += n;
    }
    return true;
  }
  // Encrypted: blocks are aligned to the start of the item. Decrypt whole
  // blocks and keep the needed slice. Never read past stored length.
  std::string k = storedKey(2);
  Rc6 rc6(reinterpret_cast<const uint8_t*>(k.data()));
  uint64_t blocks = (need + 15) / 16;
  uint64_t bytesNeeded = blocks * 16;
  if (bytesNeeded > it.storedLen) {
    err = "image item encrypted blocks exceed stored length";
    return false;
  }
  // Process in groups of whole blocks no larger than chunk (rounded up).
  uint64_t blocksPerChunk = std::max<uint64_t>(1, (uint64_t(chunk) + 15) / 16);
  uint64_t block = 0;
  while (block < blocks) {
    uint64_t nb = std::min(blocksPerChunk, blocks - block);
    Bytes tmp(size_t(nb * 16));
    const uint8_t* src = data_.data() + it.offset + block * 16;
    std::memcpy(tmp.data(), src, tmp.size());
    rc6.decrypt(tmp.data(), tmp.size());
    uint64_t have = uint64_t(out.size());
    uint64_t take = std::min<uint64_t>(tmp.size(), need - have);
    out.insert(out.end(), tmp.begin(), tmp.begin() + ptrdiff_t(take));
    block += nb;
  }
  return true;
}
