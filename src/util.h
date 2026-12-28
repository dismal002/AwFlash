// Small shared helpers. C++17, no platform API outside the few #ifdef blocks.
#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

using Bytes = std::vector<uint8_t>;

namespace util {

uint16_t rd16(const uint8_t* p);
uint32_t rd32(const uint8_t* p);
uint64_t rd64(const uint8_t* p);
void wr16(uint8_t* p, uint16_t v);
void wr32(uint8_t* p, uint32_t v);
void wr64(uint8_t* p, uint64_t v);

std::string hex(const uint8_t* p, size_t n);
std::string hex(const Bytes& b);
// Hex pairs only, no prefix. Empty input gives an empty output with ok=true.
Bytes unhex(const std::string& s, bool* ok);

std::string lower(const std::string& s);
std::string upper(const std::string& s);
std::string trim(const std::string& s);
bool ieq(const std::string& a, const std::string& b);
// Fixed-width text field: stop at the first NUL, strip trailing spaces and NULs.
std::string fieldText(const uint8_t* p, size_t n);
// Pad or truncate to width, NUL padded (no terminator if len == width).
void putField(uint8_t* p, size_t width, const std::string& s);

bool readFile(const std::string& path, Bytes& out);
bool writeFile(const std::string& path, const uint8_t* data, size_t n);
bool writeFile(const std::string& path, const Bytes& b);
// Write to a temp file in the same folder, then rename over the old file.
bool atomicWriteFile(const std::string& path, const Bytes& b);
bool fileExists(const std::string& path);
std::string readText(const std::string& path);
uint64_t fileSize(const std::string& path);

std::string exeDir();
std::string cwd();
std::string uuid4();
bool parseU32(const std::string& s, uint32_t& out, int base = 10);
std::string errnoText();

}  // namespace util
