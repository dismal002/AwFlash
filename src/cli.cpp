// phoenix-proc: command-line front end.
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "bringup.h"
#include "elf.h"
#include "flash.h"
#include "image.h"
#include "modules.h"
#include "plugins.h"
#include "private.h"
#include "state.h"
#include "usb.h"
#include "util.h"

namespace {

const char* const kProg = "phoenix-proc";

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

struct CliCtx {
  ReportQueue queue;
  uint32_t serialCounter = 0;
};

void printUsage(FILE* out) {
  std::fprintf(
      out,
      "Usage: phoenix-proc [--dir DIR] <command> [args]\n"
      "\n"
      "Allwinner FEL/FES host tool\n"
      "Limits: no partition or flash writing, and no erase. The erase switch is\n"
      "accepted and reported, but it changes nothing on the device. 'flash' only\n"
      "loads an ELF program into memory and starts it; it does not init DRAM or\n"
      "enter FES. 'bringup' does FEL -> DRAM init -> FES bring-up from an image.\n"
      "\n"
      "Setup and state:\n"
      "  init                              create folders and default files\n"
      "  plugins                           list registered modules\n"
      "  config show                       print the configuration\n"
      "  config set <field> <value>        set ver, key, image, pronum or proDynamic\n"
      "  record list                       list record.bin entries\n"
      "  record add <serial>               add a record (number count+1, state 1)\n"
      "  record remove <serial>            set a record state to 0\n"
      "\n"
      "Devices and flashing:\n"
      "  device list                       list 1f3a:efe8 devices\n"
      "  device info <serial>              identify and print the device reply\n"
      "  device plug <serial>              init, identify and run plug handling\n"
      "  device unplug <serial>            set the record state to 0 (not saved)\n"
      "  bringup <device> <image> [switches]\n"
      "                                    FEL: DRAM init, load FES, verify FES\n"
      "        --gen a|b                   image generation (default auto)\n"
      "        --params <file>             Gen A 180-byte DRAM block or INI file\n"
      "        --timeout <sec>             FES reconnect wait (default 15)\n"
      "        --soc <id>                  expected SoC number (hex or decimal)\n"
      "        --force                     skip or override the SoC check\n"
      "  dram-init <device> <image> [switches]\n"
      "                                    DRAM init only (same switches)\n"
      "  fes-load <device> <image> [switches]\n"
      "                                    load and start the FES stage only\n"
      "  run-tools <serial>                queue a serial report item\n"
      "  flash [switches] <image> <device> [device...]\n"
      "        --erase EA|EP|ED (or =...)  erase setting; no device effect\n"
      "        --show-errcode | --errcode  add error-code lines\n"
      "        --no-errcode                no error-code lines (default)\n"
      "        --multi | --single          multi-device setting (no device effect)\n"
      "\n"
      "Images and programs:\n"
      "  img-list <file>                   list image items\n"
      "  img-decode <file> <item> <key> <out> [chunk]\n"
      "  dump-tools <out>                  extract PXTOOLS  from the configured image\n"
      "  dump-tools64 <out>                extract PXTOOLSB from the configured image\n"
      "  loader-dram <image> <out>         export DRAM configuration items\n"
      "  loader-fes <image> <out>          convert ELF or image to FESFILE1\n"
      "  fes-convert <elf> <out>           convert ELF to FESFILE1\n"
      "  fes-dump <elf>                    dump a FESFILE1 file\n"
      "  elf-dump <file>                   dump an ELF file\n"
      "\n"
      "Data tools:\n"
      "  gen-sn <serial> [counter]         print a generated serial record\n"
      "  encode-run <mode> <key> <in> <out> [--decode]\n"
      "                                    modes: 8 copy, 128 nibble swap, 2048 rotate\n"
      "  private-info <ini>                show provisioning data\n"
      "  private-query <ini> <out>         write one provisioning block\n"
      "  report list                       show report buffers and jobs\n"
      "  report add <text>                 queue a report item\n"
      "\n"
      "Information:\n"
      "  efex-info, img-info, elf-info, fes-info, encode-info, loader-info\n"
      "  help, --help                      show this text\n"
      "\n"
      "Selector forms for <serial>/<device>: port path bus-port[.port...],\n"
      "bus:address, device node, or serial string.\n"
      "Exit status: 0 success, 1 operation failed, 2 usage error.\n");
}

int usageError(const std::string& msg) {
  std::fprintf(stderr, "%s: %s\n", kProg, msg.c_str());
  std::fprintf(stderr, "Try '%s help' for the command list.\n", kProg);
  return 2;
}

bool ensureLoaded(State& st, const std::string& cmd) {
  std::string err;
  if (!st.init(err)) {
    std::printf("%s: fail: %s\n", cmd.c_str(), err.c_str());
    return false;
  }
  return true;
}

std::string serialOrDash(const std::string& s) { return s.empty() ? std::string("-") : s; }

void queueRunTools(CliCtx& ctx, uint32_t privateId) {
  uint8_t rec[128];
  buildSerialRecord(rec, ctx.serialCounter, nullptr);
  ctx.serialCounter++;
  ctx.queue.addRecord(rec, privateId);
}

uint32_t readPrivateIdBestEffort(const std::string& selector) {
  Usb usb;
  std::string err;
  IdentifyReply id;
  if (!usb.open(selector, err)) return 0;
  if (!usb.identify(id, err)) return 0;
  if (id.stage != 2) return 0;
  if (id.dataSize < 256) return 0;
  Bytes blk;
  if (!usb.readFes(id.dataAddr, 256, blk, err)) return 0;
  return util::rd32(blk.data());
}

// ---- setup and state ----------------------------------------------------

int cmdInit(State& st) {
  std::string err;
  if (!st.init(err)) {
    std::printf("init: fail: %s\n", err.c_str());
    return 1;
  }
  std::printf("init: ok dir=%s\n", st.dir().c_str());
  return 0;
}

int cmdPlugins(const Registry& reg) {
  for (const ModuleEntry& m : reg.modules()) {
    std::printf("%s %s %s\n", m.id.c_str(), m.name.c_str(), m.builtin ? "builtin" : "so");
  }
  std::printf("total: %zu\n", reg.modules().size());
  return 0;
}

int cmdConfigShow(State& st) {
  if (!ensureLoaded(st, "config show")) return 1;
  const PhoenixConfig& c = st.config;
  std::printf("ver=%d\n", c.ver);
  std::printf("key=%s\n", c.key.c_str());
  std::printf("image=%s\n", c.image.c_str());
  std::printf("pronum=%ld\n", c.pronum);
  std::printf("proDynamic=%ld\n", c.proDynamic);
  return 0;
}

int cmdConfigSet(State& st, const std::vector<std::string>& args) {
  if (args.size() != 2) return usageError("config set needs <field> <value>");
  const std::string& field = args[0];
  const std::string& value = args[1];
  if (!ensureLoaded(st, "config set")) return 1;
  PhoenixConfig c = st.config;
  if (field == "ver") {
    long v;
    if (!parseLong(value, v)) return usageError("bad ver value");
    c.ver = int(v);
  } else if (field == "key") {
    c.key = value;
  } else if (field == "image") {
    c.image = value;
  } else if (field == "pronum") {
    long v;
    if (!parseLong(value, v)) return usageError("bad pronum value");
    c.pronum = v;
  } else if (field == "proDynamic") {
    long v;
    if (!parseLong(value, v)) return usageError("bad proDynamic value");
    c.proDynamic = v;
  } else {
    return usageError("unknown config field: " + field);
  }
  std::string err;
  PhoenixConfig old = st.config;
  st.config = c;
  if (!st.saveConfig(err)) {
    st.config = old;
    std::printf("config set: fail: %s\n", err.c_str());
    return 1;
  }
  std::printf("config set: ok %s=%s\n", field.c_str(), value.c_str());
  return 0;
}

int cmdRecordList(State& st) {
  if (!ensureLoaded(st, "record list")) return 1;
  std::printf("count: %zu\n", st.records.size());
  for (size_t i = 0; i < st.records.size(); i++) {
    const DeviceRecord& r = st.records[i];
    std::printf("[%zu] num=%u state=%u selector=%s\n", i, r.num, r.state, r.selector.c_str());
  }
  return 0;
}

int cmdRecordAdd(State& st, const std::vector<std::string>& args) {
  if (args.size() != 1 || args[0].empty()) return usageError("record add needs <serial>");
  if (!ensureLoaded(st, "record add")) return 1;
  DeviceRecord* added = nullptr;
  if (!st.addRecord(args[0], 1, added)) {
    DeviceRecord* r = st.findRecord(args[0]);
    std::printf("record add: exists selector=%s num=%u state=%u\n", args[0].c_str(), r ? r->num : 0,
                r ? r->state : 0);
    return 0;
  }
  std::string err;
  if (!st.saveRecords(err)) {
    std::printf("record add: fail: %s\n", err.c_str());
    return 1;
  }
  std::printf("record add: ok num=%u state=1 selector=%s\n", added->num, added->selector.c_str());
  return 0;
}

int cmdRecordRemove(State& st, const std::vector<std::string>& args) {
  if (args.size() != 1 || args[0].empty()) return usageError("record remove needs <serial>");
  if (!ensureLoaded(st, "record remove")) return 1;
  DeviceRecord* r = st.findRecord(args[0]);
  if (!r) {
    std::printf("record remove: not found selector=%s\n", args[0].c_str());
    return 1;
  }
  r->state = 0;
  std::string err;
  if (!st.saveRecords(err)) {
    std::printf("record remove: fail: %s\n", err.c_str());
    return 1;
  }
  std::printf("record remove: ok num=%u state=0 selector=%s\n", r->num, r->selector.c_str());
  return 0;
}

// ---- devices and flashing ----------------------------------------------

int cmdDeviceList() {
  std::vector<UsbDeviceInfo> list = Usb::list();
  std::printf("count: %zu\n", list.size());
  for (size_t i = 0; i < list.size(); i++) {
    const UsbDeviceInfo& d = list[i];
    std::string port = d.selector.empty() ? d.devPath : d.selector;
    std::printf("[%zu] %s devpath=%s bus=%d addr=%d serial=%s\n", i, port.c_str(), d.devPath.c_str(), d.bus, d.addr,
                serialOrDash(d.serial).c_str());
  }
  return 0;
}

int cmdDeviceInfo(const std::vector<std::string>& args) {
  if (args.size() != 1 || args[0].empty()) return usageError("device info needs <serial>");
  Usb usb;
  std::string err;
  IdentifyReply id;
  if (!usb.open(args[0], err)) {
    std::printf("device info: fail: %s\n", err.c_str());
    return 1;
  }
  if (!usb.identify(id, err)) {
    std::printf("device info: fail: %s\n", err.c_str());
    return 1;
  }
  std::printf("device info: stage=%u name=%s soc=0x%08x soc_id=0x%04x firmware=0x%08x mode=%u data_flag=%u "
              "data_log2=%u data_addr=0x%08x data_size=%u\n",
              unsigned(id.stage), id.stage == 1 ? "FEL" : "FES", id.socId, id.socNumber(), id.firmware,
              unsigned(id.mode), unsigned(id.dataFlag), unsigned(id.log2DataSize), id.dataAddr, id.dataSize);
  return 0;
}

bool parseSocValue(const std::string& s, uint16_t& out) {
  uint32_t v = 0;
  std::string t = util::trim(s);
  if (t.empty()) return false;
  if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) {
    if (!util::parseU32(t.substr(2), v, 16)) return false;
  } else {
    if (!util::parseU32(t, v, 10)) return false;
  }
  if (v > 0xFFFFu && (v & 0xFFu) == 0) v = (v >> 8) & 0xFFFFu;
  if (v == 0 || v > 0xFFFFu) return false;
  out = uint16_t(v);
  return true;
}

int parseBringupArgs(const std::vector<std::string>& args, BringupOptions& opt, std::string& device,
                     std::string& image, std::string& err) {
  opt = BringupOptions();
  device.clear();
  image.clear();
  std::vector<std::string> positional;
  for (size_t i = 0; i < args.size(); i++) {
    const std::string& a = args[i];
    auto valueOf = [&](const std::string& name, std::string& val) -> bool {
      if (a == name) {
        if (i + 1 >= args.size()) {
          err = name + " needs a value";
          return false;
        }
        val = args[++i];
        return true;
      }
      if (a.rfind(name + "=", 0) == 0) {
        val = a.substr(name.size() + 1);
        return true;
      }
      return false;
    };
    std::string val;
    if (a == "--") {
      for (size_t k = i + 1; k < args.size(); k++) positional.push_back(args[k]);
      break;
    }
    if (a == "--force") {
      opt.force = true;
      continue;
    }
    if (a == "--gen" || a.rfind("--gen=", 0) == 0) {
      if (!valueOf("--gen", val)) return 2;
      std::string g = util::lower(util::trim(val));
      if (g == "a") {
        opt.gen = Generation::GenA;
      } else if (g == "b") {
        opt.gen = Generation::GenB;
      } else if (g == "auto" || g.empty()) {
        opt.gen = Generation::Auto;
      } else {
        err = "bad --gen value: " + val;
        return 2;
      }
      continue;
    }
    if (a == "--params" || a.rfind("--params=", 0) == 0) {
      if (!valueOf("--params", val)) return 2;
      if (val.empty()) {
        err = "--params needs a non-empty path";
        return 2;
      }
      opt.paramsPath = val;
      continue;
    }
    if (a == "--timeout" || a.rfind("--timeout=", 0) == 0) {
      if (!valueOf("--timeout", val)) return 2;
      uint32_t secs = 0;
      if (!util::parseU32(val, secs) || secs == 0) {
        err = "bad --timeout value: " + val;
        return 2;
      }
      opt.timeoutSec = secs;
      continue;
    }
    if (a == "--soc" || a.rfind("--soc=", 0) == 0) {
      if (!valueOf("--soc", val)) return 2;
      if (!parseSocValue(val, opt.expectedSoc)) {
        err = "bad --soc value: " + val;
        return 2;
      }
      opt.haveExpectedSoc = true;
      continue;
    }
    if (a.rfind("--", 0) == 0) {
      err = "unknown bringup switch: " + a;
      return 2;
    }
    positional.push_back(a);
  }
  if (positional.size() != 2) {
    err = "bringup needs <device> <image>";
    return 2;
  }
  device = positional[0];
  image = positional[1];
  if (device.empty() || image.empty()) {
    err = "bringup needs <device> <image>";
    return 2;
  }
  return 0;
}

int cmdBringup(const std::vector<std::string>& args, BringupMode mode) {
  const char* cmd = mode == BringupMode::DramOnly ? "dram-init"
                    : mode == BringupMode::FesLoadOnly ? "fes-load"
                                                       : "bringup";
  BringupOptions opt;
  std::string device, image, err;
  if (parseBringupArgs(args, opt, device, image, err) != 0) return usageError(err);
  int rc = runBringup(device, image, opt, mode, err);
  if (rc == 2) return usageError(err);
  if (rc != 0) {
    std::printf("%s: fail: %s\n", cmd, err.c_str());
    return 1;
  }
  std::printf("%s: ok\n", cmd);
  return 0;
}

int cmdDevicePlug(State& st, CliCtx& ctx, const std::vector<std::string>& args) {
  if (args.size() != 1 || args[0].empty()) return usageError("device plug needs <serial>");
  const std::string& sel = args[0];
  if (!ensureLoaded(st, "device plug")) return 1;
  Usb usb;
  std::string err;
  IdentifyReply id;
  if (!usb.open(sel, err)) {
    std::printf("device plug: fail rc=1: %s\n", err.c_str());
    return 1;
  }
  if (!usb.identify(id, err)) {
    // The stage cannot be read (code 875).
    std::printf("device plug: fail rc=875\n");
    std::fprintf(stderr, "device plug: %s\n", err.c_str());
    return 1;
  }
  const uint32_t kBlock = 256;
  if (id.dataAddr == 0 || id.dataSize < kBlock) {
    std::printf("device plug: fail: data area is smaller than 256 bytes\n");
    return 1;
  }

  if (id.stage == 1) {
    // FEL stage.
    Bytes blk;
    if (!usb.readMem(id.dataAddr, kBlock, blk, err)) {
      std::printf("device plug: fail rc=1306\n");
      std::fprintf(stderr, "device plug: %s\n", err.c_str());
      return 1;
    }
    uint32_t w0 = util::rd32(blk.data());
    if (w0 != 0xCCCCCCCCu) {
      std::printf("device plug: fail rc=1317: data mismatch\n");
      return 1;
    }
    util::wr32(blk.data(), 0);
    if (!usb.writeMem(id.dataAddr, blk.data(), kBlock, err)) {
      std::printf("device plug: fail rc=1333\n");
      std::fprintf(stderr, "device plug: %s\n", err.c_str());
      return 1;
    }
    // FEL to FES bring-up is not implemented. It always fails.
    std::printf("device plug: fail rc=-1: FEL to FES bring-up is not available\n");
    return 1;
  }

  if (id.stage == 2) {
    // FES stage.
    Bytes blk;
    if (!usb.readFes(id.dataAddr, kBlock, blk, err)) {
      std::printf("device plug: fail rc=1443\n");
      std::fprintf(stderr, "device plug: %s\n", err.c_str());
      return 1;
    }
    uint32_t w0 = util::rd32(blk.data());
    uint32_t w1 = util::rd32(blk.data() + 4);
    if (w0 == 0) {
      bool cleared = false;
      uint32_t num = st.assignNumber(sel, cleared);
      if (cleared) std::printf("device plug: warning: 8 records exist; all records discarded\n");
      util::wr32(blk.data(), num);
      if (!usb.writeFes(id.dataAddr, blk.data(), kBlock, err)) {
        std::printf("device plug: fail rc=1515\n");
        std::fprintf(stderr, "device plug: %s\n", err.c_str());
        return 1;
      }
      std::string serr;
      if (!st.saveRecords(serr)) std::fprintf(stderr, "device plug: %s\n", serr.c_str());
      std::printf("device plug: ok num=%u\n", num);
      // run-tools (6.6): build a serial record and queue it with the private ID.
      queueRunTools(ctx, num);
      return 0;
    }
    if (w1 == 0x1234A5CDu) {
      st.recordPort(sel, w0, 258);
      std::string serr;
      if (!st.saveRecords(serr)) std::fprintf(stderr, "device plug: %s\n", serr.c_str());
      std::printf("device plug: state=258 num=%u\n", w0);
      return 0;
    }
    st.recordPort(sel, w0, 514);
    std::string serr;
    if (!st.saveRecords(serr)) std::fprintf(stderr, "device plug: %s\n", serr.c_str());
    std::printf("device plug: duplicate state=514 num=%u\n", w0);
    return 1;
  }
  std::printf("device plug: fail rc=875\n");
  return 1;
}

int cmdDeviceUnplug(State& st, const std::vector<std::string>& args) {
  if (args.size() != 1 || args[0].empty()) return usageError("device unplug needs <serial>");
  if (!ensureLoaded(st, "device unplug")) return 1;
  DeviceRecord* r = st.findRecord(args[0]);
  if (!r) {
    std::printf("device unplug: not found selector=%s\n", args[0].c_str());
    return 1;
  }
  r->state = 0;
  std::printf("device unplug: ok num=%u state=0 selector=%s\n", r->num, args[0].c_str());
  return 0;
}

int cmdRunTools(State& st, CliCtx& ctx, const std::vector<std::string>& args) {
  if (args.size() != 1 || args[0].empty()) return usageError("run-tools needs <serial>");
  if (!ensureLoaded(st, "run-tools")) return 1;
  uint32_t privateId = readPrivateIdBestEffort(args[0]);
  queueRunTools(ctx, privateId);
  std::printf("run-tools: ok id=%u count=%zu\n", privateId, ctx.queue.items(ctx.queue.currentBuffer()).size());
  return 0;
}

int cmdFlash(const std::vector<std::string>& args) {
  FlashSettings st;
  std::string image, err;
  std::vector<std::string> devices;
  int rc = parseFlashArgs(args, st, image, devices, err);
  if (rc != 0) return usageError(err);
  return runFlash(st, image, devices);
}

// ---- images and programs ------------------------------------------------

int cmdImgList(const std::vector<std::string>& args) {
  if (args.size() != 1) return usageError("img-list needs <file>");
  Image img;
  std::string err;
  if (!img.open(args[0], err)) {
    std::printf("img-list: fail: %s\n", err.c_str());
    return 1;
  }
  const auto& items = img.items();
  std::printf("items: %zu\n", items.size());
  for (size_t i = 0; i < items.size(); i++) {
    const ImageItem& it = items[i];
    std::printf("[%zu] name=%s data_len=%llu file_len=%llu offset=0x%llx key=%s\n", i, it.mainType.c_str(),
                (unsigned long long)it.origLen, (unsigned long long)it.storedLen, (unsigned long long)it.offset,
                util::hex(it.subRaw.data(), 16).c_str());
  }
  return 0;
}

int cmdImgDecode(const std::vector<std::string>& args) {
  if (args.size() < 4 || args.size() > 5) return usageError("img-decode needs <file> <item> <key> <out> [chunk]");
  uint32_t chunk = 32768;
  if (args.size() == 5) {
    if (!util::parseU32(args[4], chunk) || chunk == 0) return usageError("bad chunk size");
  }
  Image img;
  std::string err;
  if (!img.open(args[0], err)) {
    std::printf("img-decode: fail: %s\n", err.c_str());
    return 1;
  }
  int idx = img.find(args[1], args[2]);
  if (idx < 0) {
    std::printf("img-decode: fail: item not found\n");
    return 1;
  }
  Bytes out;
  if (!img.extract(idx, out, err, chunk)) {
    std::printf("img-decode: fail: %s\n", err.c_str());
    return 1;
  }
  if (!util::writeFile(args[3], out)) {
    std::printf("img-decode: fail: cannot write %s\n", args[3].c_str());
    return 1;
  }
  std::printf("img-decode: bytes=%zu\n", out.size());
  return 0;
}

int cmdDumpTools(State& st, bool is64, const std::vector<std::string>& args) {
  const int bump = is64 ? 93 : 0;
  const char* cmd = is64 ? "dump-tools64" : "dump-tools";
  auto fail = [&](int code) {
    std::printf("%s: fail rc=%d\n", cmd, code + bump);
    return 1;
  };
  if (args.empty() || args[0].empty()) return fail(213);
  if (!st.configLoaded) {
    std::string err;
    if (!st.init(err)) return fail(223);
  }
  const std::string& imgPath = st.config.image;
  if (imgPath.empty() || imgPath == "NULL") return fail(223);
  Image img;
  std::string err;
  if (!img.open(imgPath, err)) return fail(223);
  int idx = img.findByMain(is64 ? "PXTOOLSB" : "PXTOOLS ");
  if (idx < 0) return fail(232);
  if (img.items()[size_t(idx)].origLen == 0) return fail(241);
  Bytes out;
  if (!img.extract(idx, out, err)) return fail(291);
  // Write exactly the original length.
  std::ofstream f(args[0], std::ios::binary | std::ios::trunc);
  if (!f) return fail(251);
  if (!out.empty()) f.write(reinterpret_cast<const char*>(out.data()), std::streamsize(out.size()));
  f.flush();
  if (!f) return fail(291);
  std::printf("%s: ok bytes=%zu\n", cmd, out.size());
  return 0;
}

int cmdLoaderDram(const std::vector<std::string>& args) {
  if (args.size() != 2) return usageError("loader-dram needs <image> <out>");
  Image img;
  std::string err;
  if (!img.open(args[0], err)) {
    std::printf("loader-dram: fail: %s\n", err.c_str());
    return 1;
  }
  int req = img.find("COMMON  ", "SYS_CONFIG000000");
  if (req < 0) {
    std::printf("loader-dram: fail: SYS_CONFIG000000 not found\n");
    return 1;
  }
  Bytes out;
  if (!img.extract(req, out, err)) {
    std::printf("loader-dram: fail: %s\n", err.c_str());
    return 1;
  }
  int extra = img.find("COMMON  ", "SYS_CONFIG100000");
  if (extra >= 0) {
    Bytes more;
    if (!img.extract(extra, more, err)) {
      std::printf("loader-dram: fail: %s\n", err.c_str());
      return 1;
    }
    out.insert(out.end(), more.begin(), more.end());
  }
  if (!util::writeFile(args[1], out)) {
    std::printf("loader-dram: fail: cannot write %s\n", args[1].c_str());
    return 1;
  }
  std::printf("loader-dram: ok bytes=%zu\n", out.size());
  return 0;
}

int cmdLoaderFes(const std::vector<std::string>& args) {
  if (args.size() != 2) return usageError("loader-fes needs <image> <out>");
  Bytes input;
  if (!util::readFile(args[0], input)) {
    std::printf("loader-fes: fail rc=72: cannot read %s\n", args[0].c_str());
    return 1;
  }
  FesFile fes;
  std::string err;
  int code = convertProgram(input, fes, err);
  if (code != 0) {
    std::printf("loader-fes: fail rc=%d: %s\n", code, err.c_str());
    return 1;
  }
  if (!util::writeFile(args[1], fesSerialize(fes))) {
    std::printf("loader-fes: fail rc=72: cannot write %s\n", args[1].c_str());
    return 1;
  }
  std::printf("loader-fes: ok records=%zu bytes=%llu\n", fes.records.size(), (unsigned long long)fes.bytes());
  return 0;
}

int cmdFesConvert(const std::vector<std::string>& args) {
  if (args.size() != 2) return usageError("fes-convert needs <elf> <out>");
  Bytes input;
  if (!util::readFile(args[0], input)) {
    std::printf("fes-convert: fail rc=72: cannot read %s\n", args[0].c_str());
    return 1;
  }
  FesFile fes;
  std::string err;
  int code = elfToFes(input, fes, err);
  if (code != 0) {
    std::printf("fes-convert: fail rc=%d: %s\n", code, err.c_str());
    return 1;
  }
  if (!util::writeFile(args[1], fesSerialize(fes))) {
    std::printf("fes-convert: fail rc=72: cannot write %s\n", args[1].c_str());
    return 1;
  }
  std::printf("fes-convert: ok records=%zu bytes=%llu\n", fes.records.size(), (unsigned long long)fes.bytes());
  return 0;
}

int cmdFesDump(const std::vector<std::string>& args) {
  if (args.size() != 1) return usageError("fes-dump needs <file>");
  Bytes b;
  if (!util::readFile(args[0], b)) {
    std::printf("fes-dump: fail: cannot read %s\n", args[0].c_str());
    return 1;
  }
  FesParsed p;
  std::string err;
  bool ok = p.parse(b, err);
  std::printf("file: %s\n", args[0].c_str());
  std::printf("magic=0x20060623\n");
  std::printf("version=%u\n", p.version);
  std::printf("entry=0x%x\n", p.entry);
  std::printf("records=%u\n", p.count);
  std::printf("bytes=%zu\n", b.size());
  if (!ok) {
    std::printf("error: %s\n", err.c_str());
    return 1;
  }
  for (size_t i = 0; i < p.records.size(); i++) {
    const FesParsedRecord& r = p.records[i];
    std::printf("record[%zu]: index=%zu type=%u addr=0x%x size=%zu data=%s\n", i, i, r.rec.type, r.rec.addr,
                r.rec.data.size(), r.dataPresent ? "present" : "missing");
  }
  return 0;
}

int cmdElfDump(const std::vector<std::string>& args) {
  if (args.size() != 1) return usageError("elf-dump needs <file>");
  Bytes b;
  std::string err;
  if (!util::readFile(args[0], b)) err = "cannot read file";
  elfDump(args[0], b, err);
  return err.empty() ? 0 : 1;
}

// ---- data tools ---------------------------------------------------------

int cmdGenSn(const std::vector<std::string>& args) {
  if (args.empty() || args.size() > 2) return usageError("gen-sn needs <serial> [counter]");
  uint32_t counter = 0;
  if (args.size() == 2 && !util::parseU32(args[1], counter)) return usageError("bad counter value");
  uint8_t rec[128];
  buildSerialRecord(rec, counter, nullptr);
  std::string guid(reinterpret_cast<const char*>(rec + 24), 36);
  std::string tail(reinterpret_cast<const char*>(rec + 60), 68);
  std::printf("counter: %u\n", counter);
  std::printf("guid: %s\n", guid.c_str());
  std::printf("tail: %s\n", tail.c_str());
  std::printf("hex tail: %s\n", util::hex(rec + 60, 68).c_str());
  return 0;
}

int cmdEncodeRun(const std::vector<std::string>& args) {
  if (args.size() < 4 || args.size() > 5) {
    return usageError("encode-run needs <mode> <key> <in> <out> [--decode]");
  }
  bool decode = false;
  if (args.size() == 5) {
    if (args[4] != "--decode") return usageError("unknown option: " + args[4]);
    decode = true;
  }
  uint32_t mode;
  if (!util::parseU32(args[0], mode) || (mode != 8 && mode != 128 && mode != 2048)) {
    return usageError("mode must be 8, 128 or 2048");
  }
  Bytes key;
  std::string err;
  if (!parseTransformKey(args[1], key, err)) return usageError(err);
  Bytes data;
  if (!util::readFile(args[2], data)) {
    std::printf("encode-run: fail: cannot read %s\n", args[2].c_str());
    return 1;
  }
  if (data.empty()) {
    std::printf("encode-run: fail: empty input\n");
    return 1;
  }
  transformBytes(int(mode), key, data.data(), data.size(), decode);
  if (!util::writeFile(args[3], data)) {
    std::printf("encode-run: fail: cannot write %s\n", args[3].c_str());
    return 1;
  }
  std::printf("encode-run: ok bytes=%zu\n", data.size());
  return 0;
}

int cmdPrivateInfo(const std::vector<std::string>& args) {
  if (args.size() != 1) return usageError("private-info needs <ini>");
  PrivateData d;
  std::string err;
  if (!d.load(args[0], err)) {
    std::printf("private-info: fail: %s\n", err.c_str());
    return 1;
  }
  std::printf("file: %s\n", d.file.c_str());
  std::printf("rootdir: %s\n", d.rootdir.c_str());
  std::printf("type: %s mode=%d\n", d.type.c_str(), d.mode);
  std::printf("fssize: %s bytes=%llu\n", d.fssizeText.c_str(), (unsigned long long)d.fssizeBytes);
  std::printf("count: %u\n", d.count);
  std::printf("used: %u\n", d.used);
  std::printf("sections: %zu\n", d.fields.size());
  for (const PrivateField& f : d.fields) {
    std::printf("section %s: patterns=%s valid=%s subdir=%s base=%s value=%s\n", f.name.c_str(), f.patterns.c_str(),
                f.valid.c_str(), f.subdir.c_str(), f.base.c_str(), f.value.c_str());
  }
  return 0;
}

int cmdPrivateQuery(const std::vector<std::string>& args) {
  if (args.size() != 2) return usageError("private-query needs <ini> <out>");
  PrivateData d;
  std::string err;
  if (!d.load(args[0], err)) {
    std::printf("private-query: fail: %s\n", err.c_str());
    return 1;
  }
  Bytes block;
  uint32_t newUsed = 0;
  if (!d.buildBlock(block, newUsed, err)) {
    std::printf("private-query: fail: %s\n", err.c_str());
    return 1;
  }
  if (!util::writeFile(args[1], block)) {
    std::printf("private-query: fail: cannot write %s\n", args[1].c_str());
    return 1;
  }
  if (!d.saveUsed(newUsed, err)) {
    std::printf("private-query: fail: %s\n", err.c_str());
    return 1;
  }
  std::printf("private-query: fields=%zu used=%u size=%zu\n", d.fields.size(), newUsed, block.size());
  return 0;
}

int cmdReportList(const CliCtx& ctx) {
  for (int b = 0; b < 2; b++) {
    const auto& items = ctx.queue.items(b);
    std::printf("buffer[%d]: count=%zu limit=%zu\n", b, items.size(), ctx.queue.limit(b));
    for (size_t i = 0; i < items.size(); i++) {
      std::string txt;
      for (int k = 0; k < 64; k++) {
        unsigned char c = items[i].text[k];
        txt.push_back((c >= 0x20 && c < 0x7F) ? char(c) : '.');
      }
      std::printf("  item[%zu]: id=%u text=%s\n", i, items[i].id, txt.c_str());
    }
  }
  const auto& jobs = ctx.queue.jobs();
  std::printf("pending jobs: %zu\n", jobs.size());
  for (size_t i = 0; i < jobs.size(); i++) std::printf("  job[%zu]: %s\n", i, jobs[i].c_str());
  std::printf("idle: %d\n", ctx.queue.idle() ? 1 : 0);
  return 0;
}

int cmdReportAdd(CliCtx& ctx, const std::vector<std::string>& args) {
  if (args.empty()) return usageError("report add needs <text>");
  std::string text;
  for (size_t i = 0; i < args.size(); i++) {
    if (i) text += ' ';
    text += args[i];
  }
  ctx.queue.addText(text, 0);
  std::printf("report add: ok count=%zu buffer=%d\n", ctx.queue.items(ctx.queue.currentBuffer()).size(),
              ctx.queue.currentBuffer());
  return 0;
}

int cmdInfo(const Registry& reg, const std::string& name, bool encodeOps, bool loader) {
  const ModuleEntry* m = reg.findByName(name);
  if (!m) {
    std::printf("%s-info: fail: module not registered\n", name.c_str());
    return 1;
  }
  if (loader)
    printLoaderInfo(*m);
  else
    printModuleInfo(*m, encodeOps);
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args;
  for (int i = 1; i < argc; i++) args.push_back(argv[i]);

  std::string dir;
  size_t i = 0;
  while (i < args.size()) {
    if (args[i] == "--dir") {
      if (i + 1 >= args.size()) return usageError("--dir needs a value");
      dir = args[i + 1];
      i += 2;
      continue;
    }
    break;
  }
  if (i >= args.size()) return usageError("no command");
  std::string cmd = args[i++];
  std::vector<std::string> rest(args.begin() + ptrdiff_t(i), args.end());

  if (cmd == "help" || cmd == "--help") {
    printUsage(stdout);
    return 0;
  }

  // Registry at start-up: built-in modules and every plugin in <dir>/plugins.
  State state;
  state.resolveDir(dir);
  Registry registry;
  registry.loadPlugins(state.path("plugins"));
  CliCtx ctx;

  // ---- setup and state ----
  if (cmd == "init") {
    if (!rest.empty()) return usageError("init takes no arguments");
    return cmdInit(state);
  }
  if (cmd == "plugins") {
    if (!rest.empty()) return usageError("plugins takes no arguments");
    return cmdPlugins(registry);
  }
  if (cmd == "config") {
    if (rest.empty()) return usageError("config needs show or set");
    std::string sub = rest[0];
    std::vector<std::string> subArgs(rest.begin() + 1, rest.end());
    if (sub == "show") {
      if (!subArgs.empty()) return usageError("config show takes no arguments");
      return cmdConfigShow(state);
    }
    if (sub == "set") return cmdConfigSet(state, subArgs);
    return usageError("unknown config command: " + sub);
  }
  if (cmd == "record") {
    if (rest.empty()) return usageError("record needs list, add or remove");
    std::string sub = rest[0];
    std::vector<std::string> subArgs(rest.begin() + 1, rest.end());
    if (sub == "list") {
      if (!subArgs.empty()) return usageError("record list takes no arguments");
      return cmdRecordList(state);
    }
    if (sub == "add") return cmdRecordAdd(state, subArgs);
    if (sub == "remove") return cmdRecordRemove(state, subArgs);
    return usageError("unknown record command: " + sub);
  }

  // ---- devices and flashing ----
  if (cmd == "device") {
    if (rest.empty()) return usageError("device needs list, info, plug or unplug");
    std::string sub = rest[0];
    std::vector<std::string> subArgs(rest.begin() + 1, rest.end());
    if (sub == "list") {
      if (!subArgs.empty()) return usageError("device list takes no arguments");
      return cmdDeviceList();
    }
    if (sub == "info") return cmdDeviceInfo(subArgs);
    if (sub == "plug") return cmdDevicePlug(state, ctx, subArgs);
    if (sub == "unplug") return cmdDeviceUnplug(state, subArgs);
    return usageError("unknown device command: " + sub);
  }
  if (cmd == "bringup") return cmdBringup(rest, BringupMode::Full);
  if (cmd == "dram-init") return cmdBringup(rest, BringupMode::DramOnly);
  if (cmd == "fes-load") return cmdBringup(rest, BringupMode::FesLoadOnly);
  if (cmd == "run-tools") return cmdRunTools(state, ctx, rest);
  if (cmd == "flash") return cmdFlash(rest);

  // ---- images and programs ----
  if (cmd == "img-list") return cmdImgList(rest);
  if (cmd == "img-decode") return cmdImgDecode(rest);
  if (cmd == "dump-tools") return cmdDumpTools(state, false, rest);
  if (cmd == "dump-tools64") return cmdDumpTools(state, true, rest);
  if (cmd == "loader-dram") return cmdLoaderDram(rest);
  if (cmd == "loader-fes") return cmdLoaderFes(rest);
  if (cmd == "fes-convert") return cmdFesConvert(rest);
  if (cmd == "fes-dump") return cmdFesDump(rest);
  if (cmd == "elf-dump") return cmdElfDump(rest);

  // ---- data tools ----
  if (cmd == "gen-sn") return cmdGenSn(rest);
  if (cmd == "encode-run") return cmdEncodeRun(rest);
  if (cmd == "private-info") return cmdPrivateInfo(rest);
  if (cmd == "private-query") return cmdPrivateQuery(rest);
  if (cmd == "report") {
    if (rest.empty()) return usageError("report needs list or add");
    std::string sub = rest[0];
    std::vector<std::string> subArgs(rest.begin() + 1, rest.end());
    if (sub == "list") {
      if (!subArgs.empty()) return usageError("report list takes no arguments");
      return cmdReportList(ctx);
    }
    if (sub == "add") return cmdReportAdd(ctx, subArgs);
    return usageError("unknown report command: " + sub);
  }

  // ---- information ----
  if (cmd == "efex-info") {
    if (!rest.empty()) return usageError("efex-info takes no arguments");
    return cmdInfo(registry, "efex", false, false);
  }
  if (cmd == "img-info") {
    if (!rest.empty()) return usageError("img-info takes no arguments");
    return cmdInfo(registry, "imgDecode", false, false);
  }
  if (cmd == "elf-info") {
    if (!rest.empty()) return usageError("elf-info takes no arguments");
    return cmdInfo(registry, "Phoenix_Elf", false, false);
  }
  if (cmd == "fes-info") {
    if (!rest.empty()) return usageError("fes-info takes no arguments");
    return cmdInfo(registry, "Phoenix_Fes", false, false);
  }
  if (cmd == "encode-info") {
    if (!rest.empty()) return usageError("encode-info takes no arguments");
    return cmdInfo(registry, "encode", true, false);
  }
  if (cmd == "loader-info") {
    if (!rest.empty()) return usageError("loader-info takes no arguments");
    return cmdInfo(registry, "efex-loader", false, true);
  }

  return usageError("unknown command: " + cmd);
}
