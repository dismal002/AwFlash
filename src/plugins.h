// Module registry: built-in modules and dynamic plugins from <dir>/plugins.
#pragma once

#include <string>
#include <vector>

#include "phoenix_plugin.h"

struct ModuleEntry {
  std::string id;
  std::string name;
  int mismatch = 0;  // 0 means no mismatch code is assigned
  bool builtin = true;
  PhoenixPluginInterface iface{};  // copy of the interface table
  bool hasTable = false;
};

class Registry {
 public:
  Registry();
  ~Registry();
  Registry(const Registry&) = delete;
  Registry& operator=(const Registry&) = delete;

  // Loads every shared library in dir that exports GetInterface.
  int loadPlugins(const std::string& dir);
  const std::vector<ModuleEntry>& modules() const { return modules_; }
  const ModuleEntry* find(const std::string& id) const;
  const ModuleEntry* findByName(const std::string& name) const;

 private:
  void addBuiltin(const char* id, const char* name, int mismatch);
  std::vector<ModuleEntry> modules_;
  std::vector<void*> handles_;
};
