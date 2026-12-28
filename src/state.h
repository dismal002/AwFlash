// Working directory, PhoenixPro.cfg, record.bin, serial records and report queue.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

struct PhoenixConfig {
  int ver = 300;
  std::string key = "NULL";
  std::string image = "NULL";
  long pronum = 0;
  long proDynamic = 0;
};

struct DeviceRecord {
  std::string selector;
  uint32_t num = 0;
  uint32_t state = 0;
};

struct ReportItem {
  uint8_t text[128];
  uint32_t id;
};

// 128-byte serial record: counter, five words, upper-case UUID v4, 68 x 'C'.
void buildSerialRecord(uint8_t rec[128], uint32_t counter, const uint32_t words[5]);

// Two in-memory report buffers. The first fills to 128 items, later limits 256.
class ReportQueue {
 public:
  ReportQueue();
  void addText(const std::string& text, uint32_t id);
  void addRecord(const uint8_t rec[128], uint32_t id);

  int currentBuffer() const { return current_; }
  const std::vector<ReportItem>& items(int b) const { return bufs_[b].items; }
  size_t limit(int b) const { return bufs_[b].limit; }
  const std::vector<std::string>& jobs() const { return jobs_; }
  bool idle() const;

 private:
  void addItem(const ReportItem& item);
  struct Buffer {
    std::vector<ReportItem> items;
    size_t limit;
  };
  Buffer bufs_[2];
  int current_;
  std::vector<std::string> jobs_;
};

std::string makeJobName();

class State {
 public:
  // Chooses the working folder: --dir, then PHOENIX_DIR, then the exe folder.
  void resolveDir(const std::string& cliDir);
  const std::string& dir() const { return dir_; }
  std::string path(const std::string& name) const;

  // Creates sync/work/update/product and loads or creates record.bin and PhoenixPro.cfg.
  bool init(std::string& err);

  bool loadConfig(std::string& err);
  bool saveConfig(std::string& err) const;
  bool loadRecords(std::string& err);
  bool saveRecords(std::string& err) const;

  // Returns the record for a selector, or nullptr.
  DeviceRecord* findRecord(const std::string& selector);
  // Adds a record with number count+1 and state 1 (no limit). Returns false if present.
  bool addRecord(const std::string& selector, uint32_t state, DeviceRecord*& added);
  // Automatic numbering for device plug: clears all records when 8 exist.
  uint32_t assignNumber(const std::string& selector, bool& cleared);
  // Records a port under a given number/state (replace or add).
  void recordPort(const std::string& selector, uint32_t num, uint32_t state);

  PhoenixConfig config;
  std::vector<DeviceRecord> records;
  bool configLoaded = false;
  bool recordsLoaded = false;

 private:
  std::string dir_;
};
