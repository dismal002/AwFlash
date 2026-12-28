#include "state.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <sstream>

namespace fs = std::filesystem;

namespace {

std::string localTimeString() {
  std::time_t t = std::time(nullptr);
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  char buf[64];
  std::snprintf(buf, sizeof(buf), "%04d_%02d_%02d_%02d_%02d_%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
                tm.tm_hour, tm.tm_min, tm.tm_sec);
  return std::string(buf);
}

bool parseLong(const std::string& s, long& out) {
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

}  // namespace

void buildSerialRecord(uint8_t rec[128], uint32_t counter, const uint32_t words[5]) {
  std::memset(rec, 0, 128);
  util::wr32(rec + 0, counter);
  for (int i = 0; i < 5; i++) util::wr32(rec + 4 + 4 * i, words ? words[i] : 0);
  std::string guid = util::uuid4();
  std::memcpy(rec + 24, guid.data(), std::min<size_t>(36, guid.size()));
  std::memset(rec + 60, 'C', 68);
}

std::string makeJobName() { return util::uuid4() + "_" + localTimeString(); }

ReportQueue::ReportQueue() : current_(0) {
  bufs_[0].limit = 128;
  bufs_[1].limit = 256;
}

bool ReportQueue::idle() const { return bufs_[0].items.empty() && bufs_[1].items.empty() && jobs_.empty(); }

void ReportQueue::addItem(const ReportItem& item) {
  Buffer& cur = bufs_[current_];
  if (cur.items.size() >= cur.limit) {
    // Buffer is full: log a job for it, empty it, switch to the other buffer.
    jobs_.push_back(makeJobName());
    cur.items.clear();
    cur.limit = 256;  // every later limit is 256
    current_ = 1 - current_;
    bufs_[current_].items.clear();
    bufs_[current_].limit = 256;
  }
  bufs_[current_].items.push_back(item);
}

void ReportQueue::addText(const std::string& text, uint32_t id) {
  ReportItem it;
  std::memset(it.text, 0, sizeof(it.text));
  size_t n = std::min<size_t>(127, text.size());
  std::memcpy(it.text, text.data(), n);
  it.id = id;
  addItem(it);
}

void ReportQueue::addRecord(const uint8_t rec[128], uint32_t id) {
  ReportItem it;
  std::memcpy(it.text, rec, 128);
  it.id = id;
  addItem(it);
}

void State::resolveDir(const std::string& cliDir) {
  if (!cliDir.empty()) {
    dir_ = cliDir;
    return;
  }
  const char* env = std::getenv("PHOENIX_DIR");
  if (env && *env) {
    dir_ = env;
    return;
  }
  dir_ = util::exeDir();
}

std::string State::path(const std::string& name) const { return (fs::path(dir_) / name).string(); }

bool State::init(std::string& err) {
  std::error_code ec;
  if (dir_.empty()) resolveDir("");
  for (const char* sub : {"sync", "work", "update", "product"}) {
    fs::create_directories(fs::path(dir_) / sub, ec);
    if (ec) {
      err = std::string("cannot create directory ") + sub + ": " + ec.message();
      return false;
    }
  }
  fs::create_directories(fs::path(dir_), ec);
  if (!util::fileExists(path("record.bin"))) {
    if (!saveRecords(err)) return false;
  } else if (!loadRecords(err)) {
    return false;
  }
  if (!util::fileExists(path("PhoenixPro.cfg"))) {
    config = PhoenixConfig();
    configLoaded = true;
    if (!saveConfig(err)) return false;
  } else if (!loadConfig(err)) {
    return false;
  }
  return true;
}

bool State::loadConfig(std::string& err) {
  Bytes raw;
  if (!util::readFile(path("PhoenixPro.cfg"), raw)) {
    err = "cannot read PhoenixPro.cfg";
    return false;
  }
  std::string text(raw.begin(), raw.end());
  std::istringstream in(text);
  std::string line, section;
  bool hasVer = false, hasKey = false, hasImage = false, hasPronum = false, hasProDynamic = false;
  PhoenixConfig c;
  while (std::getline(in, line)) {
    std::string t = util::trim(line);
    if (t.empty() || t[0] == ';' || t[0] == '#') continue;
    if (t.front() == '[' && t.back() == ']') {
      section = util::trim(t.substr(1, t.size() - 2));
      continue;
    }
    size_t eq = t.find('=');
    if (eq == std::string::npos) continue;
    std::string k = util::trim(t.substr(0, eq));
    std::string v = util::trim(t.substr(eq + 1));
    if (section == "system" && k == "ver") {
      long n;
      if (!parseLong(v, n)) {
        err = "PhoenixPro.cfg: bad ver";
        return false;
      }
      c.ver = int(n);
      hasVer = true;
    } else if (section == "config" && k == "key") {
      c.key = v;
      hasKey = true;
    } else if (section == "config" && k == "image") {
      c.image = v;
      hasImage = true;
    } else if (section == "config" && k == "pronum") {
      if (!parseLong(v, c.pronum)) {
        err = "PhoenixPro.cfg: bad pronum";
        return false;
      }
      hasPronum = true;
    } else if (section == "config" && k == "proDynamic") {
      if (!parseLong(v, c.proDynamic)) {
        err = "PhoenixPro.cfg: bad proDynamic";
        return false;
      }
      hasProDynamic = true;
    }
  }
  if (!hasVer || !hasKey || !hasImage || !hasPronum || !hasProDynamic) {
    err = "PhoenixPro.cfg: missing entry";
    return false;
  }
  // Backslashes in paths read as forward slashes. The key file content is never read.
  std::replace(c.key.begin(), c.key.end(), '\\', '/');
  std::replace(c.image.begin(), c.image.end(), '\\', '/');
  config = c;
  configLoaded = true;
  return true;
}

bool State::saveConfig(std::string& err) const {
  std::ostringstream out;
  out << "[system]\n";
  out << "ver=" << config.ver << "\n";
  out << "\n[config]\n";
  out << "key=" << config.key << "\n";
  out << "image=" << config.image << "\n";
  out << "pronum=" << config.pronum << "\n";
  out << "proDynamic=" << config.proDynamic << "\n";
  std::string text = out.str();
  if (!util::atomicWriteFile(path("PhoenixPro.cfg"), Bytes(text.begin(), text.end()))) {
    err = "cannot write PhoenixPro.cfg";
    return false;
  }
  return true;
}

bool State::loadRecords(std::string& err) {
  records.clear();
  Bytes raw;
  if (!util::readFile(path("record.bin"), raw)) {
    err = "cannot read record.bin";
    return false;
  }
  const size_t kRec = 264;
  size_t count = raw.size() / kRec;  // trailing partial record is ignored
  records.reserve(count);
  for (size_t i = 0; i < count; i++) {
    const uint8_t* p = raw.data() + i * kRec;
    DeviceRecord r;
    size_t len = 0;
    while (len < 256 && p[len] != 0) len++;
    r.selector.assign(reinterpret_cast<const char*>(p), len);
    r.num = util::rd32(p + 256);
    util::rd32(p + 260);
    r.state = 0;  // every state is reset to 0 on load
    records.push_back(std::move(r));
  }
  recordsLoaded = true;
  return true;
}

bool State::saveRecords(std::string& err) const {
  const size_t kRec = 264;
  Bytes raw(records.size() * kRec, 0);
  for (size_t i = 0; i < records.size(); i++) {
    uint8_t* p = raw.data() + i * kRec;
    util::putField(p, 256, records[i].selector);
    util::wr32(p + 256, records[i].num);
    util::wr32(p + 260, records[i].state);
  }
  if (!util::writeFile(path("record.bin"), raw)) {
    err = "cannot write record.bin";
    return false;
  }
  return true;
}

DeviceRecord* State::findRecord(const std::string& selector) {
  for (DeviceRecord& r : records)
    if (r.selector == selector) return &r;
  return nullptr;
}

bool State::addRecord(const std::string& selector, uint32_t state, DeviceRecord*& added) {
  added = nullptr;
  if (findRecord(selector)) return false;
  DeviceRecord r;
  r.selector = selector;
  r.num = uint32_t(records.size()) + 1;
  r.state = state;
  records.push_back(r);
  added = &records.back();
  return true;
}

uint32_t State::assignNumber(const std::string& selector, bool& cleared) {
  cleared = false;
  if (records.size() >= 8) {
    records.clear();
    cleared = true;
  }
  DeviceRecord r;
  r.selector = selector;
  r.num = uint32_t(records.size()) + 1;
  r.state = 1;
  records.push_back(r);
  return r.num;
}

void State::recordPort(const std::string& selector, uint32_t num, uint32_t state) {
  DeviceRecord* r = findRecord(selector);
  if (r) {
    r->num = num;
    r->state = state;
    return;
  }
  DeviceRecord n;
  n.selector = selector;
  n.num = num;
  n.state = state;
  records.push_back(n);
}
