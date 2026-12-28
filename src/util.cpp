#include "util.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#include <climits>
#else
#include <limits.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace util {

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (uint16_t(p[1]) << 8)); }
uint32_t rd32(const uint8_t* p) {
  return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint64_t rd64(const uint8_t* p) {
  return uint64_t(rd32(p)) | (uint64_t(rd32(p + 4)) << 32);
}
void wr16(uint8_t* p, uint16_t v) {
  p[0] = uint8_t(v);
  p[1] = uint8_t(v >> 8);
}
void wr32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v);
  p[1] = uint8_t(v >> 8);
  p[2] = uint8_t(v >> 16);
  p[3] = uint8_t(v >> 24);
}
void wr64(uint8_t* p, uint64_t v) {
  wr32(p, uint32_t(v));
  wr32(p + 4, uint32_t(v >> 32));
}

std::string hex(const uint8_t* p, size_t n) {
  static const char* d = "0123456789abcdef";
  std::string s;
  s.resize(n * 2);
  for (size_t i = 0; i < n; i++) {
    s[i * 2] = d[p[i] >> 4];
    s[i * 2 + 1] = d[p[i] & 15];
  }
  return s;
}

std::string hex(const Bytes& b) { return hex(b.data(), b.size()); }

static int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

Bytes unhex(const std::string& s, bool* ok) {
  Bytes out;
  bool good = (s.size() % 2) == 0;
  if (good) {
    out.reserve(s.size() / 2);
    for (size_t i = 0; i + 1 < s.size(); i += 2) {
      int a = hexNibble(s[i]), b = hexNibble(s[i + 1]);
      if (a < 0 || b < 0) {
        good = false;
        break;
      }
      out.push_back(uint8_t((a << 4) | b));
    }
  }
  if (ok) *ok = good;
  if (!good) out.clear();
  return out;
}

std::string lower(const std::string& s) {
  std::string r = s;
  for (char& c : r)
    if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
  return r;
}

std::string upper(const std::string& s) {
  std::string r = s;
  for (char& c : r)
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
  return r;
}

std::string trim(const std::string& s) {
  size_t a = 0, b = s.size();
  auto ws = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == 0; };
  while (a < b && ws((unsigned char)s[a])) a++;
  while (b > a && ws((unsigned char)s[b - 1])) b--;
  return s.substr(a, b - a);
}

bool ieq(const std::string& a, const std::string& b) { return lower(a) == lower(b); }

std::string fieldText(const uint8_t* p, size_t n) {
  size_t len = 0;
  while (len < n && p[len] != 0) len++;
  std::string s(reinterpret_cast<const char*>(p), len);
  while (!s.empty() && (s.back() == ' ' || s.back() == '\0')) s.pop_back();
  return s;
}

void putField(uint8_t* p, size_t width, const std::string& s) {
  std::memset(p, 0, width);
  size_t n = std::min(width, s.size());
  std::memcpy(p, s.data(), n);
}

bool readFile(const std::string& path, Bytes& out) {
  out.clear();
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  f.seekg(0, std::ios::end);
  std::streamoff n = f.tellg();
  if (n < 0) return false;
  f.seekg(0, std::ios::beg);
  out.resize(size_t(n));
  if (n > 0 && !f.read(reinterpret_cast<char*>(out.data()), n)) {
    out.clear();
    return false;
  }
  return true;
}

bool writeFile(const std::string& path, const uint8_t* data, size_t n) {
  std::ofstream f(path, std::ios::binary | std::ios::trunc);
  if (!f) return false;
  if (n > 0) f.write(reinterpret_cast<const char*>(data), std::streamsize(n));
  f.flush();
  return bool(f);
}

bool writeFile(const std::string& path, const Bytes& b) { return writeFile(path, b.data(), b.size()); }

bool atomicWriteFile(const std::string& path, const Bytes& b) {
  fs::path target(path);
  fs::path tmp = target;
  tmp += ".tmp" + std::to_string(uint64_t(reinterpret_cast<uintptr_t>(&b)) ^ uint64_t(std::time(nullptr)));
  if (!writeFile(tmp.string(), b)) {
    std::error_code ec;
    fs::remove(tmp, ec);
    return false;
  }
  std::error_code ec;
  fs::rename(tmp, target, ec);
  if (ec) {
#ifdef _WIN32
    // Some Windows filesystems refuse rename over an existing file.
    fs::remove(target, ec);
    ec.clear();
    fs::rename(tmp, target, ec);
#endif
  }
  if (ec) {
    std::error_code ec2;
    fs::remove(tmp, ec2);
    return false;
  }
  return true;
}

bool fileExists(const std::string& path) {
  std::error_code ec;
  return fs::exists(fs::path(path), ec);
}

std::string readText(const std::string& path) {
  Bytes b;
  if (!readFile(path, b)) return std::string();
  return std::string(b.begin(), b.end());
}

uint64_t fileSize(const std::string& path) {
  std::error_code ec;
  auto n = fs::file_size(fs::path(path), ec);
  return ec ? 0 : uint64_t(n);
}

std::string exeDir() {
#ifdef _WIN32
  std::wstring buf(32768, L'\0');
  DWORD n = GetModuleFileNameW(nullptr, &buf[0], DWORD(buf.size()));
  if (n == 0 || n >= buf.size()) return cwd();
  buf.resize(n);
  std::string utf8;
  int need = WideCharToMultiByte(CP_UTF8, 0, buf.c_str(), int(buf.size()), nullptr, 0, nullptr, nullptr);
  if (need > 0) {
    utf8.resize(size_t(need));
    WideCharToMultiByte(CP_UTF8, 0, buf.c_str(), int(buf.size()), &utf8[0], need, nullptr, nullptr);
  }
  return fs::path(utf8).parent_path().string();
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::string buf(size, '\0');
  if (_NSGetExecutablePath(&buf[0], &size) != 0) return cwd();
  buf.resize(std::strlen(buf.c_str()));
  std::error_code ec;
  fs::path p = fs::canonical(fs::path(buf), ec);
  if (ec) p = fs::path(buf);
  return p.parent_path().string();
#else
  char buf[PATH_MAX + 1];
  ssize_t n = readlink("/proc/self/exe", buf, PATH_MAX);
  if (n <= 0) return cwd();
  buf[n] = 0;
  return fs::path(buf).parent_path().string();
#endif
}

std::string cwd() {
  std::error_code ec;
  auto p = fs::current_path(ec);
  return ec ? std::string(".") : p.string();
}

std::string uuid4() {
  static thread_local std::mt19937_64 rng([] {
    std::random_device rd;
    return (uint64_t(rd()) << 32) ^ uint64_t(rd());
  }());
  uint8_t b[16];
  for (int i = 0; i < 16; i += 2) {
    uint64_t v = rng();
    b[i] = uint8_t(v >> 8);
    b[i + 1] = uint8_t(v);
  }
  b[6] = uint8_t((b[6] & 0x0F) | 0x40);  // version 4
  b[8] = uint8_t((b[8] & 0x3F) | 0x80);  // variant RFC 4122
  static const char* d = "0123456789ABCDEF";
  std::string s;
  for (int i = 0; i < 16; i++) {
    if (i == 4 || i == 6 || i == 8 || i == 10) s.push_back('-');
    s.push_back(d[b[i] >> 4]);
    s.push_back(d[b[i] & 15]);
  }
  return s;
}

bool parseU32(const std::string& s, uint32_t& out, int base) {
  std::string t = trim(s);
  if (t.empty()) return false;
  size_t i = 0;
  bool neg = false;
  if (t[0] == '-' || t[0] == '+') {
    neg = t[0] == '-';
    i = 1;
  }
  if (i >= t.size()) return false;
  uint64_t v = 0;
  for (; i < t.size(); i++) {
    char c = t[i];
    int d;
    if (c >= '0' && c <= '9')
      d = c - '0';
    else if (base == 16 && c >= 'a' && c <= 'f')
      d = c - 'a' + 10;
    else if (base == 16 && c >= 'A' && c <= 'F')
      d = c - 'A' + 10;
    else
      return false;
    if (d >= base) return false;
    v = v * uint64_t(base) + uint64_t(d);
    if (v > 0xFFFFFFFFull) return false;
  }
  if (neg) return false;
  out = uint32_t(v);
  return true;
}

std::string errnoText() { return std::string(std::strerror(errno)); }

}  // namespace util
