#include "modules.h"

#include <cstdint>
#include <cstdio>

namespace {

const char* const kCopyright = "Copyright (c) 2026 dismal002";

// Interface query: 0 when the identifier matches, else the module's mismatch code.
int queryInterface(const ModuleEntry& m, const std::string& identifier) {
  if (identifier == m.id) return 0;
  return m.mismatch != 0 ? m.mismatch : -1;
}

}  // namespace

void printModuleInfo(const ModuleEntry& m, bool encodeOps) {
  const char* name = (m.iface.name && m.iface.name[0]) ? m.iface.name : m.name.c_str();
  uint32_t version = m.iface.version ? m.iface.version : 256;
  const char* copyright = (m.iface.copyright && m.iface.copyright[0]) ? m.iface.copyright : kCopyright;
  std::printf("type: %s\n", m.id.c_str());
  std::printf("name: %s\n", name);
  std::printf("version: %u\n", version);
  std::printf("copyright: %s\n", copyright);
  int self = queryInterface(m, m.id);
  int other = queryInterface(m, "other");
  std::printf("query %s: %d\n", m.id.c_str(), self);
  std::printf("query other: %d\n", other);
  std::printf("table: %s\n", self == 0 ? "table" : "null");
  std::printf("other table: %s\n", other == 0 ? "table" : "null");
  if (encodeOps) {
    std::printf("operations: 2\n");
    std::printf("op[0]: transform\n");
    std::printf("op[1]: stub (placeholder)\n");
  }
}

void printLoaderInfo(const ModuleEntry& m) {
  const char* name = (m.iface.name && m.iface.name[0]) ? m.iface.name : m.name.c_str();
  uint32_t version = m.iface.version ? m.iface.version : 256;
  std::printf("type: %s\n", m.id.c_str());
  std::printf("name: %s\n", name);
  std::printf("version: %u\n", version);
  std::printf("owner: %s\n", kCopyright);
  std::printf("operations: 5\n");
  std::printf("dram-export: works\n");
  std::printf("parser: placeholder\n");
  std::printf("release: works\n");
  std::printf("fes-thread: unavailable\n");
  std::printf("fel-entry: unavailable\n");
}
