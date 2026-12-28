#include "private.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <sstream>

namespace {

int digitValue(char c, int base) {
  int d = -1;
  if (c >= '0' && c <= '9')
    d = c - '0';
  else if (base == 16 && c >= 'a' && c <= 'f')
    d = c - 'a' + 10;
  else if (base == 16 && c >= 'A' && c <= 'F')
    d = c - 'A' + 10;
  if (d < 0 || d >= base) return -1;
  return d;
}

bool parseInt(const std::string& s, long& out) {
  std::string t = util::trim(s);
  if (t.empty()) return false;
  size_t i = 0;
  bool neg = false;
  if (t[0] == '-' || t[0] == '+') {
    neg = t[0] == '-';
    i = 1;
  }
  if (i >= t.size()) return false;
  long v = 0;
  for (; i < t.size(); i++) {
    if (t[i] < '0' || t[i] > '9') return false;
    v = v * 10 + (t[i] - '0');
    if (v > 2147483647L) return false;
  }
  out = neg ? -v : v;
  return true;
}

// Parses a plain number with an optional K or M suffix.
bool parseSize(const std::string& s, uint64_t& out) {
  std::string t = util::trim(s);
  if (t.empty()) return false;
  uint64_t factor = 1;
  char last = t.back();
  if (last == 'K' || last == 'k') {
    factor = 1024ull;
    t.pop_back();
  } else if (last == 'M' || last == 'm') {
    factor = 1048576ull;
    t.pop_back();
  }
  t = util::trim(t);
  if (t.empty()) return false;
  uint64_t v = 0;
  for (char c : t) {
    if (c < '0' || c > '9') return false;
    if (v > (UINT64_MAX - uint64_t(c - '0')) / 10) return false;
    v = v * 10 + uint64_t(c - '0');
  }
  if (v > UINT64_MAX / factor) return false;
  out = v * factor;
  return true;
}

}  // namespace

bool PrivateData::advance(const std::string& base, int pattern, uint32_t times, std::string& out, std::string& err) {
  out = base;
  if (pattern != 10 && pattern != 16) return true;  // fixed pattern: no arithmetic
  if (base.empty()) {
    err = "empty base value";
    return false;
  }
  uint64_t v = 0;
  for (char c : base) {
    int d = digitValue(c, pattern);
    if (d < 0) {
      err = "invalid digit in value: " + base;
      return false;
    }
    if (v > (UINT64_MAX - uint64_t(d)) / uint64_t(pattern)) {
      err = "value overflow: " + base;
      return false;
    }
    v = v * uint64_t(pattern) + uint64_t(d);
  }
  // Largest value that fits in the same width.
  uint64_t maxV = 0;
  bool saturated = false;
  for (size_t i = 0; i < base.size(); i++) {
    if (maxV > (UINT64_MAX - uint64_t(pattern - 1)) / uint64_t(pattern)) {
      saturated = true;
      break;
    }
    maxV = maxV * uint64_t(pattern) + uint64_t(pattern - 1);
  }
  if (saturated) {
    if (v > UINT64_MAX - uint64_t(times)) {
      err = "value overflow: " + base;
      return false;
    }
    v += times;
  } else {
    if (uint64_t(times) > maxV - std::min(v, maxV) || v > maxV) {
      err = "value overflow: " + base;
      return false;
    }
    v += times;
  }
  // Format with the same width, zero padded, upper-case hex for base 16.
  static const char* digits = "0123456789ABCDEF";
  std::string s(base.size(), '0');
  uint64_t tmp = v;
  for (size_t i = base.size(); i-- > 0;) {
    if (tmp == 0) break;
    s[i] = digits[tmp % uint64_t(pattern)];
    tmp /= uint64_t(pattern);
  }
  if (tmp != 0) {
    err = "value overflow: " + base;
    return false;
  }
  out = s;
  return true;
}

bool PrivateData::load(const std::string& path, std::string& err) {
  file = path;
  rootdir.clear();
  type.clear();
  fssizeText.clear();
  fssizeBytes = 0;
  count = used = valid = 0;
  mode = -1;
  fields.clear();

  std::string text = util::readText(path);
  if (!util::fileExists(path)) {
    err = "cannot read INI file: " + path;
    return false;
  }
  std::istringstream in(text);
  std::string line, section;
  bool inGlobal = false;
  bool sawGlobal = false;
  struct Pending {
    std::string name, base, patterns, valid, subdir;
    bool hasBase = false, hasPatterns = false;
  };
  std::vector<Pending> pend;
  while (std::getline(in, line)) {
    std::string t = util::trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#') continue;
    if (t.front() == '[' && t.back() == ']') {
      section = util::trim(t.substr(1, t.size() - 2));
      inGlobal = (section == "global");
      if (inGlobal) {
        sawGlobal = true;
      } else if (!section.empty()) {
        Pending p;
        p.name = section;
        pend.push_back(p);
      }
      continue;
    }
    size_t eq = t.find('=');
    if (eq == std::string::npos) continue;
    std::string k = util::trim(t.substr(0, eq));
    std::string v = util::trim(t.substr(eq + 1));
    if (inGlobal) {
      if (k == "count") {
        long n;
        if (!parseInt(v, n) || n < 0) {
          err = "bad count";
          return false;
        }
        count = uint32_t(n);
      } else if (k == "used") {
        long n;
        if (!parseInt(v, n) || n < 0) {
          err = "bad used";
          return false;
        }
        used = uint32_t(n);
      } else if (k == "valid") {
        long n;
        if (!parseInt(v, n) || n < 0) {
          err = "bad valid";
          return false;
        }
        valid = uint32_t(n);
      } else if (k == "rootdir") {
        rootdir = v;
      } else if (k == "type") {
        type = v;
      } else if (k == "fssize") {
        fssizeText = v;
        if (!parseSize(v, fssizeBytes)) {
          err = "bad fssize";
          return false;
        }
      }
    } else if (!pend.empty()) {
      Pending& p = pend.back();
      if (k == "base") {
        p.base = v;
        p.hasBase = true;
      } else if (k == "patterns") {
        p.patterns = v;
        p.hasPatterns = true;
      } else if (k == "valid") {
        p.valid = v;
      } else if (k == "subdir") {
        p.subdir = v;
      }
      // a "cur" entry is ignored
    }
  }
  if (!sawGlobal) {
    err = "INI has no [global] section";
    return false;
  }
  if (type == "struct")
    mode = 2;
  else if (type == "subdir" || type == "file")
    mode = 1;
  else
    mode = -1;

  for (const Pending& p : pend) {
    PrivateField f;
    f.name = p.name;
    f.base = p.hasBase ? p.base : std::string("0");
    f.patterns = p.hasPatterns ? p.patterns : std::string("10");
    f.valid = p.valid;
    f.subdir = p.subdir;
    if (f.patterns == "10") {
      f.pattern = 10;
    } else if (f.patterns == "16") {
      f.pattern = 16;
    } else {
      f.pattern = 0;  // fixed
    }
    fields.push_back(f);
  }
  return computeCurrent(err);
}

bool PrivateData::computeCurrent(std::string& err) {
  for (PrivateField& f : fields) {
    std::string val;
    if (!advance(f.base, f.pattern, used, val, err)) return false;
    f.value = val;
  }
  return true;
}

bool PrivateData::buildBlock(Bytes& block, uint32_t& newUsed, std::string& err) {
  if (used >= count) {
    err = "used has reached count";
    return false;
  }
  if (fields.size() > 256) {
    err = "more than 256 fields";
    return false;
  }
  std::vector<std::string> values;
  values.reserve(fields.size());
  for (const PrivateField& f : fields) {
    std::string val;
    // Each query advances the value once more before writing it.
    std::string cur;
    if (!advance(f.base, f.pattern, used, cur, err)) return false;
    if (!advance(cur, f.pattern, 1, val, err)) return false;
    values.push_back(val);
  }
  if (uint64_t(used) + 1 > 0xFFFFFFFFull) {
    err = "used overflow";
    return false;
  }
  block.assign(24 + fields.size() * 176, 0);
  std::memcpy(block.data(), "awpdata", 8);  // includes the NUL terminator
  util::wr32(block.data() + 8, uint32_t(fields.size()));
  util::wr32(block.data() + 12, 2);
  util::wr32(block.data() + 16, 0);
  util::wr32(block.data() + 20, 0);
  for (size_t i = 0; i < fields.size(); i++) {
    uint8_t* p = block.data() + 24 + i * 176;
    util::putField(p, 32, fields[i].name);
    util::putField(p + 32, 128, values[i]);
    long validNum = 0;
    parseInt(fields[i].valid, validNum);
    util::wr32(p + 160, uint32_t(validNum));
    // 12 zero bytes follow (already zero).
  }
  newUsed = used + 1;
  return true;
}

bool PrivateData::saveUsed(uint32_t newUsed, std::string& err) const {
  Bytes raw;
  if (!util::readFile(file, raw)) {
    err = "cannot read INI file for update";
    return false;
  }
  std::string text(raw.begin(), raw.end());
  size_t pos = 0;
  bool inGlobal = false;
  bool replaced = false;
  while (pos <= text.size()) {
    size_t nl = text.find('\n', pos);
    size_t end = (nl == std::string::npos) ? text.size() : nl;
    size_t lineEnd = end;
    bool crlf = false;
    if (lineEnd > pos && text[lineEnd - 1] == '\r') {
      lineEnd--;
      crlf = true;
    }
    std::string line = text.substr(pos, lineEnd - pos);
    std::string t = util::trim(line);
    if (t.size() >= 2 && t.front() == '[' && t.back() == ']') {
      inGlobal = (util::trim(t.substr(1, t.size() - 2)) == "global");
    } else if (inGlobal) {
      size_t eq = line.find('=');
      if (eq != std::string::npos && util::trim(line.substr(0, eq)) == "used") {
        std::string newLine = line.substr(0, eq + 1) + std::to_string(newUsed);
        text.replace(pos, lineEnd - pos, newLine);
        replaced = true;
        break;
      }
    }
    (void)crlf;
    if (nl == std::string::npos) break;
    pos = nl + 1;
  }
  if (!replaced) {
    err = "INI has no used entry in [global]";
    return false;
  }
  if (!util::atomicWriteFile(file, Bytes(text.begin(), text.end()))) {
    err = "cannot update INI file";
    return false;
  }
  return true;
}

bool parseTransformKey(const std::string& arg, Bytes& key, std::string& err) {
  key.clear();
  if (arg.rfind("hex:", 0) == 0) {
    bool ok = false;
    key = util::unhex(arg.substr(4), &ok);
    if (!ok) {
      err = "bad hex key";
      return false;
    }
  } else {
    key.assign(arg.begin(), arg.end());
  }
  if (key.size() > 256) {
    err = "key is longer than 256 bytes";
    return false;
  }
  return true;
}

void transformBytes(int mode, const Bytes& key, uint8_t* data, size_t len, bool decode) {
  if (mode == 8) return;
  if (mode == 128) {
    for (size_t i = 0; i < len; i++) data[i] = uint8_t((data[i] >> 4) | (data[i] << 4));
    return;
  }
  if (mode == 2048) {
    unsigned sum = 0;
    for (uint8_t b : key) sum += b;
    unsigned n = sum & 0x1F;
    if (n == 0) n = 17;
    unsigned rot = n % 8;
    if (rot == 0) return;
    for (size_t i = 0; i < len; i++) {
      uint8_t b = data[i];
      // encode: rotate right; decode: rotate left
      data[i] = decode ? uint8_t((b << rot) | (b >> (8 - rot))) : uint8_t((b >> rot) | (b << (8 - rot)));
    }
  }
}
