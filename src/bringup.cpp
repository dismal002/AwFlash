#include "bringup.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "util.h"

namespace {

const uint32_t kDramMagic = 0x4D415244u;  // ASCII "DRAM"
const uint32_t kBlockSize = 256;
const uint32_t kScratch = 0x23000;

// Gen A fixed addresses.
const uint32_t kGenAStage2 = 0x2000;
const uint32_t kGenAParam = 0x7010;
const uint32_t kGenAResult = 0x7210;
const uint32_t kGenAStage1 = 0x7220;
const uint32_t kGenATest = 0x40100000;
const uint32_t kGenAFesMain = 0x40200000;

const uint32_t kGenBConfigBase = 0x200000;

void sleepMs(uint32_t ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

struct Ini {
  std::map<std::string, std::map<std::string, std::string>> sec;
};

std::string stripComment(const std::string& line) {
  bool inQuote = false;
  char quote = 0;
  for (size_t i = 0; i < line.size(); i++) {
    char c = line[i];
    if (inQuote) {
      if (c == quote) inQuote = false;
      continue;
    }
    if (c == '"' || c == '\'') {
      inQuote = true;
      quote = c;
      continue;
    }
    if (c == ';' || c == '#') return line.substr(0, i);
  }
  return line;
}

Ini parseIni(const std::string& text) {
  Ini ini;
  std::string section;
  size_t start = 0;
  while (start <= text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(start, end - start);
    start = end + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    line = stripComment(line);
    line = util::trim(line);
    if (line.empty()) {
      if (end == text.size()) break;
      continue;
    }
    if (line.front() == '[') {
      size_t close = line.find(']');
      if (close != std::string::npos) section = util::lower(util::trim(line.substr(1, close - 1)));
      if (end == text.size()) break;
      continue;
    }
    size_t eq = line.find('=');
    if (eq == std::string::npos || section.empty()) {
      if (end == text.size()) break;
      continue;
    }
    std::string key = util::lower(util::trim(line.substr(0, eq)));
    std::string val = util::trim(line.substr(eq + 1));
    if (val.size() >= 2 && (val.front() == '"' || val.front() == '\'') && val.back() == val.front()) {
      val = val.substr(1, val.size() - 2);
    }
    if (!key.empty()) ini.sec[section][key] = val;
    if (end == text.size()) break;
  }
  return ini;
}

bool parseU32Value(const std::string& raw, uint32_t& out) {
  std::string s = util::trim(raw);
  if (s.empty()) return false;
  if ((s.front() == '"' || s.front() == '\'') && s.size() >= 2 && s.back() == s.front()) {
    s = util::trim(s.substr(1, s.size() - 2));
  }
  // Use the first token when a value carries trailing words.
  size_t sp = s.find_first_of(" \t");
  if (sp != std::string::npos) s = s.substr(0, sp);
  if (s.empty()) return false;
  int base = 10;
  size_t i = 0;
  if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    base = 16;
    i = 2;
  }
  if (i >= s.size()) return false;
  uint64_t v = 0;
  for (; i < s.size(); i++) {
    char c = s[i];
    int d;
    if (c >= '0' && c <= '9') {
      d = c - '0';
    } else if (base == 16 && c >= 'a' && c <= 'f') {
      d = c - 'a' + 10;
    } else if (base == 16 && c >= 'A' && c <= 'F') {
      d = c - 'A' + 10;
    } else {
      return false;
    }
    v = v * uint64_t(base) + uint64_t(d);
    if (v > 0xFFFFFFFFull) return false;
  }
  out = uint32_t(v);
  return true;
}

bool iniGet(const Ini& ini, const char* section, const char* key, uint32_t& out, bool& any) {
  auto s = ini.sec.find(util::lower(section));
  if (s == ini.sec.end()) return false;
  auto k = s->second.find(util::lower(key));
  if (k == s->second.end()) return false;
  uint32_t v = 0;
  if (!parseU32Value(k->second, v)) return false;
  out = v;
  any = true;
  return true;
}

void setWord(uint8_t* out, size_t offset, uint32_t v) { util::wr32(out + offset, v); }

bool getItem(const Image& img, const char* mainType, const char* subType, Bytes& out, bool required,
             std::string& err) {
  int idx = img.find(mainType, subType);
  if (idx < 0) {
    if (required) err = std::string("image item not found: ") + mainType + " / " + subType;
    return !required;
  }
  if (!img.extract(idx, out, err)) return false;
  return true;
}

bool hasItem(const Image& img, const char* mainType, const char* subType) {
  return img.find(mainType, subType) >= 0;
}

bool findSysConfigText(const Image& img, std::string& text, std::string& source, std::string& err) {
  const char* preferred[2] = {"SYS_CONFIG100000", "SYS_CONFIG000000"};
  for (const char* sub : preferred) {
    int idx = img.find("COMMON", sub);
    if (idx < 0) continue;
    Bytes b;
    if (!img.extract(idx, b, err)) return false;
    std::string t(reinterpret_cast<const char*>(b.data()), b.size());
    if (util::trim(t).empty()) continue;
    // Only use it when it looks like a sys_config INI text.
    if (t.find("[platform]") == std::string::npos && t.find("[dram_para]") == std::string::npos) continue;
    text = t;
    source = std::string("COMMON / ") + sub;
    return true;
  }
  // Fall back to any small COMMON item that looks like sys_config text.
  for (size_t i = 0; i < img.items().size(); i++) {
    const ImageItem& it = img.items()[i];
    if (!util::ieq(it.mainType, "COMMON")) continue;
    if (it.origLen == 0 || it.origLen > 512u * 1024u) continue;
    Bytes b;
    std::string e;
    if (!img.extract(int(i), b, e)) continue;
    std::string t(reinterpret_cast<const char*>(b.data()), b.size());
    if (t.find("[dram_para]") == std::string::npos && t.find("[platform]") == std::string::npos) continue;
    text = t;
    source = "COMMON / " + it.subType;
    return true;
  }
  return false;
}

// Polls the DRAM result block. Sleeps waitMs before each read, up to maxPolls
// times. Stops when the magic appears. err stays empty on a plain timeout.
bool pollResult(Usb& usb, uint32_t addr, uint32_t len, int maxPolls, uint32_t waitMs, uint32_t& status,
                Bytes& block, std::string& err) {
  for (int i = 0; i < maxPolls; i++) {
    sleepMs(waitMs);
    Bytes b;
    if (!usb.readMem(addr, len, b, err)) return false;
    if (b.size() >= 8 && util::rd32(b.data()) == kDramMagic) {
      status = util::rd32(b.data() + 4);
      block = b;
      return true;
    }
  }
  return false;  // timeout
}

bool normalizeSoc(uint32_t v, uint16_t& soc) {
  if (v == 0) return false;
  if (v <= 0xFFFFu) {
    soc = uint16_t(v);
    return true;
  }
  // A raw FEL board word such as 0x00162500: SoC number is bits 8..23.
  if ((v & 0xFFu) == 0 && ((v >> 8) & 0xFFFFu) != 0) {
    soc = uint16_t((v >> 8) & 0xFFFFu);
    return true;
  }
  return false;
}

bool platformTextToSoc(const uint8_t* p, size_t n, uint16_t& soc) {
  std::string s = util::trim(util::fieldText(p, n));
  if (s.empty()) return false;
  uint32_t v = 0;
  if (!parseU32Value(s, v)) return false;
  return normalizeSoc(v, soc);
}

bool resolveDramParams(const Image& img, const BringupOptions& opt, uint8_t out[180], std::string& err) {
  std::memset(out, 0, 180);
  bool any = false;
  if (!opt.paramsPath.empty()) {
    Bytes raw;
    if (!util::readFile(opt.paramsPath, raw)) {
      err = "cannot read params file: " + opt.paramsPath;
      return false;
    }
    std::string text(reinterpret_cast<const char*>(raw.data()), raw.size());
    bool looksIni = text.find('[') != std::string::npos && text.find('=') != std::string::npos;
    if (!looksIni && raw.size() >= 180) {
      std::memcpy(out, raw.data(), 180);
      std::printf("dram-init: gen=A params=raw(%s) bytes=180\n", opt.paramsPath.c_str());
      return true;
    }
    buildDramParamsFromIni(text, out, &any);
    if (!any) {
      err = "params file has no known DRAM keys: " + opt.paramsPath;
      return false;
    }
    std::printf("dram-init: gen=A params=ini(%s)\n", opt.paramsPath.c_str());
    return true;
  }
  std::string text, source, ferr;
  if (!findSysConfigText(img, text, source, ferr)) {
    err = "Gen A needs a sys_config text item or --params <file>";
    return false;
  }
  buildDramParamsFromIni(text, out, &any);
  if (!any) {
    err = "sys_config text has no known DRAM keys (" + source + ")";
    return false;
  }
  std::printf("dram-init: gen=A params=%s\n", source.c_str());
  return true;
}

// Each 64 KiB chunk is sent as three FEL writes: zeros to scratch+offset, data
// to the destination, zeros to scratch+offset again. Reason is not documented.
bool writeWithScratch(Usb& usb, uint32_t dest, const uint8_t* data, size_t len, std::string& err) {
  const size_t kChunk = 64 * 1024;
  Bytes zeros;
  size_t done = 0;
  while (done < len) {
    size_t n = std::min(kChunk, len - done);
    if (zeros.size() < n) zeros.assign(n, 0);
    if (!usb.writeMem(kScratch + uint32_t(done), zeros.data(), uint32_t(n), err)) return false;
    if (!usb.writeMem(dest + uint32_t(done), data + done, uint32_t(n), err)) return false;
    if (!usb.writeMem(kScratch + uint32_t(done), zeros.data(), uint32_t(n), err)) return false;
    done += n;
  }
  return true;
}

bool waitForFes(const std::string& selector, uint32_t timeoutSec, IdentifyReply& outId, std::string& err) {
  uint32_t waited = 0;
  while (waited < timeoutSec * 1000u) {
    sleepMs(250);
    waited += 250;
    Usb fresh;
    std::string oerr, ierr;
    if (!fresh.open(selector, oerr)) continue;
    IdentifyReply id;
    if (!fresh.identify(id, ierr)) continue;
    if (id.stage == 2) {
      outId = id;
      return true;
    }
  }
  err = "device did not answer verify device in FES mode within timeout";
  return false;
}

}  // namespace

void buildDramParamsFromIni(const std::string& text, uint8_t out[180], bool* anyKey) {
  std::memset(out, 0, 180);
  bool any = false;
  Ini ini = parseIni(text);
  uint32_t v = 0;

  if (iniGet(ini, "platform", "chip", v, any)) setWord(out, 0, v);
  if (iniGet(ini, "platform", "pid", v, any)) setWord(out, 4, v);
  if (iniGet(ini, "platform", "sid", v, any)) setWord(out, 8, v);
  if (iniGet(ini, "platform", "bid", v, any)) setWord(out, 12, v);
  if (iniGet(ini, "target", "debugenable", v, any)) setWord(out, 16, v);
  if (iniGet(ini, "target", "burn_clk", v, any)) setWord(out, 20, v);
  if (iniGet(ini, "uart_para", "uart_debug_tx", v, any)) setWord(out, 24, v);
  if (iniGet(ini, "uart_para", "uart_debug_port", v, any)) setWord(out, 28, v);

  static const char* const kDramKeys[20] = {
      "dram_baseaddr", "dram_clk",    "dram_type",     "dram_rank_num",
      "dram_chip_density", "dram_io_width", "dram_bus_width", "dram_cas",
      "dram_zq",      "dram_odt_en", "dram_size",     "dram_tpr0",
      "dram_tpr1",    "dram_tpr2",   "dram_tpr3",     "dram_tpr4",
      "dram_tpr5",    "dram_emr1",   "dram_emr2",     "dram_emr3",
  };
  for (int i = 0; i < 20; i++) {
    if (iniGet(ini, "dram_para", kDramKeys[i], v, any)) setWord(out, size_t(92 + 4 * i), v);
  }
  if (iniGet(ini, "power", "battery_cap", v, any)) setWord(out, 172, v);
  if (iniGet(ini, "power", "discharge_current_rate", v, any)) setWord(out, 176, v);
  if (anyKey) *anyKey = any;
}

bool parseFesLoaderHeader(const Bytes& item, std::string& magic, uint32_t& resultAddr, uint32_t& runAddr,
                          std::string& err) {
  resultAddr = 0;
  runAddr = 0;
  magic.clear();
  if (item.size() < 36) {
    err = "DRAM loader item is too short for its header";
    return false;
  }
  magic = util::fieldText(item.data() + 4, 8);
  resultAddr = util::rd32(item.data() + 28);
  runAddr = util::rd32(item.data() + 32);
  if (resultAddr == 0 || runAddr == 0) {
    err = "DRAM loader header has a zero result or load address";
    return false;
  }
  return true;
}

Generation detectGeneration(const Image& img) {
  if (hasItem(img, "FES", "FES_1-0000000000")) return Generation::GenB;
  if (hasItem(img, "FES", "FES_1-1000000000")) return Generation::GenA;
  return Generation::Auto;
}

bool imageSocHint(const Image& img, Generation gen, uint16_t& soc, std::string& source) {
  soc = 0;
  source.clear();
  const char* loaderSub = nullptr;
  if (gen == Generation::GenB) {
    loaderSub = "FES_1-0000000000";
  } else if (gen == Generation::GenA) {
    loaderSub = "FES_1-1000000000";
  }
  if (loaderSub) {
    int idx = img.find("FES", loaderSub);
    if (idx >= 0) {
      Bytes item;
      std::string err;
      if (img.extract(idx, item, err) && item.size() >= 48) {
        if (platformTextToSoc(item.data() + 40, 8, soc)) {
          source = std::string("loader header platform (") + loaderSub + ")";
          return true;
        }
      }
    }
  }
  std::string text, cfgSource, err;
  if (findSysConfigText(img, text, cfgSource, err)) {
    Ini ini = parseIni(text);
    auto s = ini.sec.find("platform");
    if (s != ini.sec.end()) {
      auto k = s->second.find("chip");
      if (k != s->second.end()) {
        uint32_t v = 0;
        if (parseU32Value(k->second, v) && normalizeSoc(v, soc)) {
          source = cfgSource + " [platform] chip";
          return true;
        }
      }
    }
  }
  return false;
}

int dramInitGenB(Usb& usb, const Image& img, std::string& err) {
  Bytes item;
  if (!getItem(img, "FES", "FES_1-0000000000", item, true, err)) return 1;
  std::string magic;
  uint32_t resultAddr = 0, runAddr = 0;
  if (!parseFesLoaderHeader(item, magic, resultAddr, runAddr, err)) return 1;
  std::printf("dram-init: gen=B magic=%s load=0x%08x result=0x%08x size=%zu\n", magic.c_str(), runAddr,
              resultAddr, item.size());

  uint8_t zeros[16] = {0};
  if (!usb.writeMem(resultAddr, zeros, sizeof(zeros), err)) return 1;
  if (!usb.writeMem(runAddr, item.data(), uint32_t(item.size()), err)) return 1;
  if (!usb.execute(runAddr, err)) return 1;

  uint32_t status = 0;
  Bytes block;
  std::string perr;
  bool found = pollResult(usb, resultAddr, 136, 5, 500, status, block, perr);
  if (!found) {
    err = perr.empty() ? "DRAM result block timed out" : perr;
    return 1;
  }
  std::printf("dram-init: result status=%u\n", status);
  if (block.size() >= 136) {
    for (int i = 0; i < 32; i++) {
      std::printf("dram-init: para[%02d]=0x%08x\n", i, util::rd32(block.data() + 8 + 4 * i));
    }
  }
  if (status != 1) {
    err = "DRAM init failed: status is " + std::to_string(status) + ", expected 1";
    return 1;
  }
  return 0;
}

int dramInitGenA(Usb& usb, const Image& img, const BringupOptions& opt, std::string& err) {
  uint8_t params[180];
  if (!resolveDramParams(img, opt, params, err)) return 1;

  Bytes stage1;
  if (!getItem(img, "FES", "FES_1-1000000000", stage1, true, err)) return 1;
  if (stage1.size() > 2784) {
    err = "FES_1-1000000000 is larger than 2784 bytes";
    return 1;
  }
  stage1.resize(2784, 0);  // zero-pad the stage 1 loader
  Bytes stage2;
  if (!getItem(img, "FES", "FES_1-2000000000", stage2, true, err)) return 1;
  if (stage2.size() > 10240) {
    err = "FES_1-2000000000 is larger than 10240 bytes";
    return 1;
  }
  std::printf("dram-init: gen=A stage1=%zu stage2=%zu\n", stage1.size(), stage2.size());

  uint8_t zeros[16] = {0};
  if (!usb.writeMem(kGenAParam, params, 180, err)) return 1;
  if (!usb.writeMem(kGenAResult, zeros, sizeof(zeros), err)) return 1;
  if (!usb.writeMem(kGenAStage1, stage1.data(), uint32_t(stage1.size()), err)) return 1;
  if (!usb.execute(kGenAStage1, err)) return 1;

  uint32_t status = 0;
  Bytes block;
  std::string perr;
  bool found = pollResult(usb, kGenAResult, 16, 5, 500, status, block, perr);
  if (!found) {
    err = perr.empty() ? "DRAM stage 1 result timed out" : perr;
    return 1;
  }
  std::printf("dram-init: stage1 result status=%u\n", status);
  if (status != 1) {
    err = "DRAM stage 1 failed: status is " + std::to_string(status) + ", expected 1";
    return 1;
  }
  Bytes updated;
  if (!usb.readMem(kGenAParam, 180, updated, err)) return 1;
  std::printf("dram-init: dram_size=%u\n", util::rd32(updated.data() + 132));

  if (!usb.writeMem(kGenAResult, zeros, sizeof(zeros), err)) return 1;
  if (!usb.writeMem(kGenAStage2, stage2.data(), uint32_t(stage2.size()), err)) return 1;
  if (!usb.execute(kGenAStage2, err)) return 1;
  status = 0;
  block.clear();
  perr.clear();
  found = pollResult(usb, kGenAResult, 16, 5, 500, status, block, perr);
  if (!found) {
    err = perr.empty() ? "DRAM stage 2 result timed out" : perr;
    return 1;
  }
  std::printf("dram-init: stage2 result status=%u\n", status);
  if (status != 1) {
    err = "DRAM stage 2 failed: status is " + std::to_string(status) + ", expected 1";
    return 1;
  }
  if (!usb.readMem(kGenAParam, 180, updated, err)) return 1;
  std::printf("dram-init: dram_size=%u\n", util::rd32(updated.data() + 132));

  // 8 KiB memory test at 0x40100000.
  const size_t kTest = 8 * 1024;
  std::random_device rd;
  std::mt19937 gen(rd() ^ uint32_t(std::chrono::steady_clock::now().time_since_epoch().count()));
  Bytes pattern(kTest);
  for (size_t i = 0; i < kTest; i++) pattern[i] = uint8_t(gen() & 0xFF);
  if (!usb.writeMem(kGenATest, pattern.data(), uint32_t(kTest), err)) return 1;
  Bytes back;
  if (!usb.readMem(kGenATest, uint32_t(kTest), back, err)) return 1;
  if (back.size() != kTest || std::memcmp(back.data(), pattern.data(), kTest) != 0) {
    err = "DRAM memory test failed: read-back data differs";
    return 1;
  }
  std::printf("dram-init: memory test ok bytes=%zu\n", kTest);
  return 0;
}

int loadFesGenB(Usb& usb, const Image& img, std::string& err) {
  Bytes ub;
  if (!getItem(img, "12345678", "UBOOT_0000000000", ub, true, err)) return 1;
  if (ub.size() < 228) {
    err = "UBOOT_0000000000 is too short for header offsets 44 and 224";
    return 1;
  }
  uint32_t load = util::rd32(ub.data() + 44);
  if (load == 0) {
    err = "UBOOT load address at offset 44 is zero";
    return 1;
  }
  util::wr32(ub.data() + 224, util::rd32(ub.data() + 224) | 0x10u);
  uint32_t base = load + kGenBConfigBase;
  std::printf("fes-load: gen=B uboot=0x%08x bytes=%zu config_base=0x%08x\n", load, ub.size(), base);
  if (!usb.writeMem(load, ub.data(), uint32_t(ub.size()), err)) return 1;

  struct ConfigItem {
    const char* sub;
    uint32_t offset;
    bool required;
  };
  const ConfigItem items[3] = {
      {"DTB_CONFIG000000", 0x000000, false},
      {"SYS_CONFIG_BIN00", 0x100000, true},
      {"BOARD_CONFIG_BIN", 0x180000, false},
  };
  for (const ConfigItem& ci : items) {
    int idx = img.find("COMMON", ci.sub);
    if (idx < 0) {
      if (ci.required) {
        err = std::string("image item not found: COMMON / ") + ci.sub;
        return 1;
      }
      std::printf("fes-load: skip %s (not present)\n", ci.sub);
      continue;
    }
    Bytes data;
    if (!img.extract(idx, data, err)) return 1;
    size_t padded = (data.size() + 511u) & ~size_t(511u);
    if (padded > data.size()) data.resize(padded, 0);
    if (!data.empty() && !usb.writeMem(base + ci.offset, data.data(), uint32_t(data.size()), err)) return 1;
    std::printf("fes-load: wrote %s at 0x%08x bytes=%zu\n", ci.sub, base + ci.offset, data.size());
  }
  if (!usb.execute(load, err)) return 1;
  std::printf("fes-load: executed uboot at 0x%08x\n", load);
  return 0;
}

int loadFesGenA(Usb& usb, const Image& img, std::string& err) {
  uint8_t zeros[16] = {0};
  if (!usb.writeMem(kGenAResult, zeros, sizeof(zeros), err)) return 1;
  Bytes mainFes;
  if (!getItem(img, "FES", "FES_000000000000", mainFes, true, err)) return 1;
  if (mainFes.size() > 512u * 1024u) {
    err = "FES_000000000000 is larger than 512 KiB";
    return 1;
  }
  Bytes launcher;
  if (!getItem(img, "FES", "FES_200000000000", launcher, true, err)) return 1;
  if (launcher.size() > 2784) {
    err = "FES_200000000000 is larger than 2784 bytes";
    return 1;
  }
  std::printf("fes-load: gen=A fes=%zu launcher=%zu\n", mainFes.size(), launcher.size());
  if (!writeWithScratch(usb, kGenAFesMain, mainFes.data(), mainFes.size(), err)) return 1;
  if (!writeWithScratch(usb, kGenAStage1, launcher.data(), launcher.size(), err)) return 1;
  if (!usb.execute(kGenAStage1, err)) return 1;
  std::printf("fes-load: executed launcher at 0x%08x\n", kGenAStage1);
  return 0;
}

int runBringup(const std::string& selector, const std::string& imagePath, const BringupOptions& opt,
               BringupMode mode, std::string& err) {
  if (selector.empty() || imagePath.empty()) {
    err = "bringup needs <device> <image>";
    return 2;
  }
  if (opt.timeoutSec == 0) {
    err = "--timeout must be at least 1 second";
    return 2;
  }
  Bytes imgBytes;
  if (!util::readFile(imagePath, imgBytes)) {
    err = "cannot read image: " + imagePath;
    return 1;
  }
  Image img;
  if (!img.openMemory(std::move(imgBytes), err)) return 1;

  Generation gen = opt.gen;
  if (gen == Generation::Auto) {
    gen = detectGeneration(img);
    if (gen == Generation::Auto) {
      err = "image has no FES DRAM loader items (FES_1-0000000000 or FES_1-1000000000)";
      return 1;
    }
  }
  const char* genName = gen == Generation::GenA ? "A" : "B";
  std::printf("bringup: image=%s gen=%s\n", imagePath.c_str(), genName);

  Usb usb;
  if (!usb.open(selector, err)) return 1;
  IdentifyReply id;
  if (!usb.identify(id, err)) {
    err = "identify failed: " + err;
    return 1;
  }
  std::printf("bringup: device soc=0x%08x soc_id=0x%04x firmware=0x%08x mode=%u stage=%u data_addr=0x%08x "
              "data_size=%u\n",
              id.socId, id.socNumber(), id.firmware, unsigned(id.mode), unsigned(id.stage), id.dataAddr,
              id.dataSize);
  if (id.stage != 1) {
    if (id.stage == 2 && mode == BringupMode::Full) {
      std::printf("bringup: device is already in FES mode\n");
      return 0;
    }
    err = "device is not in FEL mode";
    return 1;
  }

  // SoC check before loading any code.
  uint16_t deviceSoc = id.socNumber();
  if (opt.haveExpectedSoc && deviceSoc != opt.expectedSoc && !opt.force) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "SoC mismatch: device soc_id=0x%04x, expected 0x%04x; use --force to override",
                  deviceSoc, opt.expectedSoc);
    err = buf;
    return 1;
  }
  if (!opt.haveExpectedSoc && !opt.force) {
    uint16_t imgSoc = 0;
    std::string source;
    if (imageSocHint(img, gen, imgSoc, source)) {
      std::printf("bringup: image soc_id=0x%04x source=%s\n", imgSoc, source.c_str());
      if (imgSoc != deviceSoc) {
        char buf[128];
        std::snprintf(buf, sizeof(buf),
                      "SoC mismatch: device soc_id=0x%04x, image soc_id=0x%04x (%s); use --force to override",
                      deviceSoc, imgSoc, source.c_str());
        err = buf;
        return 1;
      }
    } else {
      std::printf("bringup: warning: image has no readable SoC id; SoC check skipped\n");
    }
  }

  if (mode != BringupMode::FesLoadOnly) {
    int rc = (gen == Generation::GenA) ? dramInitGenA(usb, img, opt, err) : dramInitGenB(usb, img, err);
    if (rc != 0) return rc;
    std::printf("bringup: DRAM init ok\n");
  }

  if (mode != BringupMode::DramOnly) {
    int rc = (gen == Generation::GenA) ? loadFesGenA(usb, img, err) : loadFesGenB(usb, img, err);
    if (rc != 0) return rc;
    usb.close();
    IdentifyReply fid;
    std::string werr;
    if (!waitForFes(selector, opt.timeoutSec, fid, werr)) {
      err = werr;
      return 1;
    }
    std::printf("bringup: FES ready soc=0x%08x mode=%u stage=%u data_addr=0x%08x\n", fid.socId,
                unsigned(fid.mode), unsigned(fid.stage), fid.dataAddr);
  }
  return 0;
}
