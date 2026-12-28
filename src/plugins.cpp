#include "plugins.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace fs = std::filesystem;

namespace {

const char* const kCopyright = "Copyright (c) 2026 dismal002";

bool isSharedLibrary(const fs::path& p) {
  std::string ext = p.extension().string();
#ifdef _WIN32
  return ext == ".dll";
#elif defined(__APPLE__)
  return ext == ".dylib" || ext == ".so";
#else
  return ext == ".so";
#endif
}

void* libOpen(const std::string& path) {
#ifdef _WIN32
  std::wstring w(path.begin(), path.end());
  return reinterpret_cast<void*>(LoadLibraryW(w.c_str()));
#else
  return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void* libSymbol(void* h, const char* name) {
#ifdef _WIN32
  return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(h), name));
#else
  return dlsym(h, name);
#endif
}

void libClose(void* h) {
#ifdef _WIN32
  FreeLibrary(reinterpret_cast<HMODULE>(h));
#else
  dlclose(h);
#endif
}

}  // namespace

Registry::Registry() {
  // Table order is the registry order of spec 8.6.
  addBuiltin("cd1bc3b8-afea-403e-bca0-016e4afd92a6", "config", 0);
  addBuiltin("6259c834-4c9b-4384-a85f-9adbc816b972", "idfactory", 0);
  addBuiltin("0047670F-EA5B-46CD-83EF-202D7528D539", "strings", 0);
  addBuiltin("4742cf3f-4748-4e8d-8ebb-4f99f02d18f7", "strings-image", 0);
  addBuiltin("f3e88841-bb99-42a0-aff4-385e1f5c8f3a", "efex", 114);
  addBuiltin("A336E328-2BDB-425e-8B34-5385B5747264", "tools", 0);
  addBuiltin("571a0639-251e-445f-8a71-05b7ee2758c5", "imgDecode", 175);
  addBuiltin("5CFB3DD2-1272-4b65-81AF-FB81B861A07A", "private", 0);
  addBuiltin("4f3e92aa-8d7d-4537-a541-21b011b8e52a", "encode", 88);
  addBuiltin("123650de-e40d-4bc3-83ab-4de5e4ba8eec", "Phoenix_Elf", 163);
  addBuiltin("d4363f86-98ed-4132-aee7-2458e4c07590", "Phoenix_Fes", 130);
  addBuiltin("73412bc5-1cea-4116-857e-d6c545a8d5ec", "efex-loader", 64);
}

Registry::~Registry() {
  for (void* h : handles_) libClose(h);
  handles_.clear();
}

void Registry::addBuiltin(const char* id, const char* name, int mismatch) {
  ModuleEntry m;
  m.id = id;
  m.name = name;
  m.mismatch = mismatch;
  m.builtin = true;
  m.iface.identifier = nullptr;
  m.iface.name = nullptr;
  m.iface.version = 256;
  m.iface.copyright = nullptr;
  m.iface.operations = 0;
  m.hasTable = true;
  modules_.push_back(m);
}

int Registry::loadPlugins(const std::string& dir) {
  int loaded = 0;
  std::error_code ec;
  if (!fs::is_directory(fs::path(dir), ec)) return 0;
  std::vector<fs::path> files;
  for (const auto& entry : fs::directory_iterator(fs::path(dir), ec)) {
    if (ec) break;
    if (entry.is_regular_file(ec) && isSharedLibrary(entry.path())) files.push_back(entry.path());
  }
  std::sort(files.begin(), files.end());
  for (const fs::path& p : files) {
    void* h = libOpen(p.string());
    if (!h) continue;
    auto fn = reinterpret_cast<PhoenixGetInterfaceFn>(libSymbol(h, "GetInterface"));
    if (!fn) {
      libClose(h);
      continue;
    }
    const PhoenixPluginModule* list = fn();
    if (!list) {
      libClose(h);
      continue;
    }
    handles_.push_back(h);
    bool any = false;
    for (const PhoenixPluginModule* m = list; m->identifier && m->identifier[0]; m++) {
      if (!m->name) continue;
      ModuleEntry e;
      e.id = m->identifier;
      e.name = m->name;
      e.mismatch = 0;
      e.builtin = false;
      e.hasTable = m->interface != nullptr;
      if (m->interface) {
        const PhoenixPluginInterface* pi = static_cast<const PhoenixPluginInterface*>(m->interface);
        e.iface = *pi;
        if (!e.iface.identifier) e.iface.identifier = e.id.c_str();
        if (!e.iface.name) e.iface.name = e.name.c_str();
        if (!e.iface.copyright) e.iface.copyright = kCopyright;
        if (e.iface.version == 0) e.iface.version = 256;
      } else {
        e.iface.identifier = nullptr;
        e.iface.version = 256;
      }
      modules_.push_back(e);
      any = true;
    }
    if (any) loaded++;
  }
  return loaded;
}

const ModuleEntry* Registry::find(const std::string& id) const {
  for (const ModuleEntry& m : modules_)
    if (m.id == id) return &m;
  return nullptr;
}

const ModuleEntry* Registry::findByName(const std::string& name) const {
  for (const ModuleEntry& m : modules_)
    if (m.name == name) return &m;
  return nullptr;
}
