#include "usb.h"

#include <libusb-1.0/libusb.h>

#include <algorithm>
#include <cstring>

namespace {

const uint16_t kVendor = 0x1f3a;
const uint16_t kProduct = 0xefe8;
const int kMaxDevices = 32;
const size_t kMaxTransfer = 64 * 1024;
// Command layer chunk limit for FEL/FES reads and writes (64 KiB).
const uint32_t kCmdChunk = 64 * 1024;
const int kTimeoutMs = 60000;

// FES transfer flag byte (byte 13 of the FES frame).
const uint8_t kFesHostToDevice = 0x10u;
const uint8_t kFesDeviceToHost = 0x20u;

bool parseDec(const std::string& s, int& out) {
  if (s.empty()) return false;
  long v = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return false;
    v = v * 10 + (c - '0');
    if (v > 1000000) return false;
  }
  out = int(v);
  return true;
}

// Parses "/dev/bus/usb/BBB/DDD" or "BBB/DDD" style device nodes.
bool parseNode(const std::string& sel, int& bus, int& addr) {
  std::string parts[8];
  int n = 0;
  size_t start = 0;
  while (start <= sel.size() && n < 8) {
    size_t slash = sel.find('/', start);
    if (slash == std::string::npos) slash = sel.size();
    std::string p = sel.substr(start, slash - start);
    if (!p.empty()) parts[n++] = p;
    if (slash == sel.size()) break;
    start = slash + 1;
  }
  if (n < 2) return false;
  return parseDec(parts[n - 2], bus) && parseDec(parts[n - 1], addr);
}

bool parseBusAddr(const std::string& sel, int& bus, int& addr) {
  size_t c = sel.find(':');
  if (c == std::string::npos) return false;
  return parseDec(sel.substr(0, c), bus) && parseDec(sel.substr(c + 1), addr);
}

bool describeDevice(libusb_device* dev, UsbDeviceInfo& info, bool wantSerial) {
  libusb_device_descriptor desc;
  if (libusb_get_device_descriptor(dev, &desc) != 0) return false;
  info = UsbDeviceInfo();
  info.bus = libusb_get_bus_number(dev);
  info.addr = libusb_get_device_address(dev);
  uint8_t ports[8];
  int n = libusb_get_port_numbers(dev, ports, sizeof(ports));
  if (n > 0) {
    std::string p = std::to_string(info.bus);
    for (int i = 0; i < n && i < 8; i++) {
      p += (i == 0 ? "-" : ".");
      p += std::to_string(int(ports[i]));
    }
    info.selector = p;
  }
  info.devPath = info.selector;
  if (info.devPath.empty()) info.devPath = std::to_string(info.bus) + ":" + std::to_string(info.addr);
  if (wantSerial && desc.iSerialNumber != 0) {
    libusb_device_handle* h = nullptr;
    if (libusb_open(dev, &h) == 0 && h) {
      unsigned char buf[256];
      int r = libusb_get_string_descriptor_ascii(h, desc.iSerialNumber, buf, sizeof(buf) - 1);
      libusb_close(h);
      if (r > 0) {
        info.serial.assign(reinterpret_cast<char*>(buf), size_t(r));
        while (!info.serial.empty() && (info.serial.back() == '\0' || info.serial.back() == ' ')) info.serial.pop_back();
      }
    }
  }
  return true;
}

struct Found {
  libusb_device* dev = nullptr;
  UsbDeviceInfo info;
};

std::vector<Found> enumerate(libusb_context* ctx, bool wantSerial) {
  std::vector<Found> out;
  libusb_device** list = nullptr;
  ssize_t n = libusb_get_device_list(ctx, &list);
  if (n < 0) return out;
  for (ssize_t i = 0; i < n && int(out.size()) < kMaxDevices; i++) {
    libusb_device_descriptor desc;
    if (libusb_get_device_descriptor(list[i], &desc) != 0) continue;
    if (desc.idVendor != kVendor || desc.idProduct != kProduct) continue;
    Found f;
    if (!describeDevice(list[i], f.info, wantSerial)) continue;
    f.dev = libusb_ref_device(list[i]);
    out.push_back(f);
  }
  libusb_free_device_list(list, 1);
  return out;
}

void freeFound(std::vector<Found>& v) {
  for (Found& f : v)
    if (f.dev) libusb_unref_device(f.dev);
  v.clear();
}

}  // namespace

bool Usb::selectorMatches(const UsbDeviceInfo& info, const std::string& selector) {
  if (selector.empty()) return false;
  if (!info.selector.empty() && selector == info.selector) return true;
  if (!info.serial.empty() && selector == info.serial) return true;
  if (!info.devPath.empty() && selector == info.devPath) return true;
  int bus = 0, addr = 0;
  if (parseBusAddr(selector, bus, addr) && bus == info.bus && addr == info.addr) return true;
  if (selector.find('/') != std::string::npos && parseNode(selector, bus, addr) && bus == info.bus &&
      addr == info.addr)
    return true;
  return false;
}

std::vector<UsbDeviceInfo> Usb::list() {
  std::vector<UsbDeviceInfo> out;
  libusb_context* ctx = nullptr;
  if (libusb_init(&ctx) != 0) return out;
  std::vector<Found> found = enumerate(ctx, true);
  for (const Found& f : found) out.push_back(f.info);
  freeFound(found);
  libusb_exit(ctx);
  return out;
}

bool Usb::open(const std::string& selector, std::string& err) {
  close();
  libusb_context* ctx = nullptr;
  if (libusb_init(&ctx) != 0) {
    err = "cannot start USB library";
    return false;
  }
  ctx_ = ctx;
  std::vector<Found> found = enumerate(ctx, true);
  libusb_device* target = nullptr;
  for (Found& f : found) {
    if (!target && selectorMatches(f.info, selector)) target = libusb_ref_device(f.dev);
  }
  freeFound(found);
  if (!target) {
    libusb_exit(ctx);
    ctx_ = nullptr;
    err = "no device matches selector: " + selector;
    return false;
  }

  libusb_device_handle* h = nullptr;
  int rc = libusb_open(target, &h);
  if (rc != 0 || !h) {
    libusb_unref_device(target);
    libusb_exit(ctx);
    ctx_ = nullptr;
    err = "cannot open device: " + selector;
    return false;
  }

  // First interface setting that has both a bulk IN and a bulk OUT endpoint.
  int chosenIface = -1, chosenAlt = 0;
  uint8_t inEp = 0, outEp = 0;
  libusb_config_descriptor* cfg = nullptr;
  if (libusb_get_active_config_descriptor(target, &cfg) != 0) cfg = nullptr;
  if (!cfg && libusb_get_config_descriptor(target, 0, &cfg) != 0) cfg = nullptr;
  if (cfg) {
    for (int i = 0; i < cfg->bNumInterfaces && chosenIface < 0; i++) {
      const libusb_interface& ifc = cfg->interface[i];
      for (int a = 0; a < ifc.num_altsetting && chosenIface < 0; a++) {
        const libusb_interface_descriptor& alt = ifc.altsetting[a];
        uint8_t bi = 0, bo = 0;
        for (int e = 0; e < alt.bNumEndpoints; e++) {
          const libusb_endpoint_descriptor& ep = alt.endpoint[e];
          if ((ep.bmAttributes & 0x03) != LIBUSB_TRANSFER_TYPE_BULK) continue;
          if (!bi && (ep.bEndpointAddress & LIBUSB_ENDPOINT_IN)) bi = ep.bEndpointAddress;
          if (!bo && !(ep.bEndpointAddress & LIBUSB_ENDPOINT_IN)) bo = ep.bEndpointAddress;
        }
        if (bi && bo) {
          chosenIface = alt.bInterfaceNumber;
          chosenAlt = alt.bAlternateSetting;
          inEp = bi;
          outEp = bo;
        }
      }
    }
    libusb_free_config_descriptor(cfg);
  }
  libusb_unref_device(target);
  if (chosenIface < 0) {
    libusb_close(h);
    libusb_exit(ctx);
    ctx_ = nullptr;
    err = "device has no interface with bulk IN and OUT endpoints";
    return false;
  }

  if (libusb_has_capability(LIBUSB_CAP_SUPPORTS_DETACH_KERNEL_DRIVER)) {
    libusb_set_auto_detach_kernel_driver(h, 1);
  }
  int active = libusb_kernel_driver_active(h, chosenIface);
  if (active == 1) libusb_detach_kernel_driver(h, chosenIface);

  rc = libusb_claim_interface(h, chosenIface);
  if (rc != 0) {
    libusb_close(h);
    libusb_exit(ctx);
    ctx_ = nullptr;
    err = "cannot claim USB interface (check permissions)";
    return false;
  }
  if (chosenAlt != 0) {
    rc = libusb_set_interface_alt_setting(h, chosenIface, chosenAlt);
    if (rc != 0) {
      libusb_release_interface(h, chosenIface);
      libusb_close(h);
      libusb_exit(ctx);
      ctx_ = nullptr;
      err = "cannot select the interface setting";
      return false;
    }
  }

  handle_ = h;
  iface_ = chosenIface;
  alt_ = chosenAlt;
  epIn_ = inEp;
  epOut_ = outEp;
  return true;
}

void Usb::close() {
  if (handle_) {
    libusb_device_handle* hd = static_cast<libusb_device_handle*>(handle_);
    libusb_release_interface(hd, iface_);
    libusb_close(hd);
    handle_ = nullptr;
  }
  if (ctx_) {
    libusb_exit(static_cast<libusb_context*>(ctx_));
    ctx_ = nullptr;
  }
  iface_ = -1;
  alt_ = 0;
  epIn_ = epOut_ = 0;
}

bool Usb::bulkOut(const uint8_t* data, size_t len, std::string& err) {
  if (!handle_) {
    err = "USB session is closed";
    return false;
  }
  size_t done = 0;
  while (done < len) {
    int chunk = int(std::min<size_t>(kMaxTransfer, len - done));
    int transferred = 0;
    int rc = libusb_bulk_transfer(static_cast<libusb_device_handle*>(handle_), epOut_,
                                  const_cast<unsigned char*>(data + done), chunk, &transferred, kTimeoutMs);
    if (rc != 0 || transferred <= 0) {
      err = "USB write failed";
      failClose();
      return false;
    }
    done += size_t(transferred);
  }
  return true;
}

bool Usb::bulkIn(uint8_t* data, size_t len, std::string& err) {
  if (!handle_) {
    err = "USB session is closed";
    return false;
  }
  size_t done = 0;
  while (done < len) {
    int chunk = int(std::min<size_t>(kMaxTransfer, len - done));
    int transferred = 0;
    int rc = libusb_bulk_transfer(static_cast<libusb_device_handle*>(handle_), epIn_, data + done, chunk, &transferred,
                                  kTimeoutMs);
    if (rc != 0 || transferred <= 0) {
      err = "USB read failed";
      failClose();
      return false;
    }
    done += size_t(transferred);
  }
  return true;
}

bool Usb::statusIn(std::string& err) {
  uint8_t st[13];
  if (!bulkIn(st, sizeof(st), err)) return false;
  if (std::memcmp(st, "AWUS", 4) != 0 || st[12] != 0) {
    err = "bad USB transaction status";
    failClose();
    return false;
  }
  return true;
}

bool Usb::envelopeOut(const uint8_t* data, uint32_t len, std::string& err) {
  uint8_t req[32];
  std::memset(req, 0, sizeof(req));
  std::memcpy(req, "AWUC", 4);
  util::wr32(req + 8, len);
  req[15] = 0x0C;
  req[16] = 0x12;  // host to device
  util::wr32(req + 18, len);
  if (!bulkOut(req, sizeof(req), err)) return false;
  if (len > 0 && !bulkOut(data, len, err)) return false;
  return statusIn(err);
}

bool Usb::envelopeIn(uint8_t* data, uint32_t len, std::string& err) {
  uint8_t req[32];
  std::memset(req, 0, sizeof(req));
  std::memcpy(req, "AWUC", 4);
  util::wr32(req + 8, len);
  req[15] = 0x0C;
  req[16] = 0x11;  // device to host
  util::wr32(req + 18, len);
  if (!bulkOut(req, sizeof(req), err)) return false;
  if (len > 0 && !bulkIn(data, len, err)) return false;
  return statusIn(err);
}

bool Usb::envelopeCommand(uint16_t opcode, uint32_t addr, uint32_t len, uint32_t flags,
                          const uint8_t* dataOut, Bytes* dataIn, std::string& err) {
  // FEL-style command: 16-byte block in an AWUC envelope, data phase in its own
  // envelope, then the 8-byte FEL status in a third envelope (public sunxi-tools).
  uint8_t block[16];
  std::memset(block, 0, sizeof(block));
  util::wr16(block + 0, opcode);
  util::wr16(block + 2, 0);
  util::wr32(block + 4, addr);
  util::wr32(block + 8, len);
  util::wr32(block + 12, flags);
  if (!envelopeOut(block, sizeof(block), err)) return false;
  if (dataOut && len > 0) {
    if (!envelopeOut(dataOut, len, err)) return false;
  }
  if (dataIn) {
    dataIn->assign(len, 0);
    if (len > 0 && !envelopeIn(dataIn->data(), len, err)) return false;
  }
  uint8_t st[8];
  if (!envelopeIn(st, sizeof(st), err)) return false;
  if (st[4] != 0) {
    err = "command failed on device";
    return false;
  }
  return true;
}

void buildFesFrame(uint8_t out[20], uint16_t cmd, uint32_t addr, uint32_t len, uint8_t media,
                   uint8_t flags) {
  std::memset(out, 0, 20);
  util::wr16(out + 0, cmd);
  util::wr16(out + 2, 0);
  util::wr32(out + 4, addr);
  util::wr32(out + 8, len);
  out[12] = media;
  out[13] = flags;
  std::memcpy(out + 16, "AWUC", 4);
}

bool parseIdentifyReply(const uint8_t* r, size_t n, IdentifyReply& reply, std::string& err) {
  if (n < 32) {
    err = "short identify reply";
    return false;
  }
  if (std::memcmp(r, "AWUSBFEX", 8) != 0) {
    err = "bad identify reply magic";
    return false;
  }
  reply = IdentifyReply();
  reply.socId = util::rd32(r + 8);
  reply.firmware = util::rd32(r + 12);
  reply.mode = util::rd16(r + 16);
  reply.dataFlag = r[18];
  reply.log2DataSize = r[19];
  reply.dataAddr = util::rd32(r + 20);
  reply.dataSize = reply.log2DataSize >= 32 ? 0xFFFFFFFFu : (1u << reply.log2DataSize);
  if (reply.mode == 1 || reply.mode == 2) {
    reply.stage = reply.mode;
    return true;
  }
  // Older replies placed the stage word at offset 12. Accept that only when
  // the public mode field is zero, so real devices still use offset 16.
  if (reply.mode == 0) {
    uint16_t legacy = util::rd16(r + 12);
    if (legacy == 1 || legacy == 2) {
      reply.stage = legacy;
      return true;
    }
  }
  err = "unknown device stage";
  return false;
}

bool Usb::identify(IdentifyReply& reply, std::string& err) {
  Bytes r;
  // Verify device uses the FEL-style envelope in both FEL and FES modes.
  if (!envelopeCommand(0x001, 0, 32, 0, nullptr, &r, err)) return false;
  return parseIdentifyReply(r.data(), r.size(), reply, err);
}

bool Usb::readMem(uint32_t addr, uint32_t len, Bytes& out, std::string& err) {
  out.clear();
  out.reserve(len);
  uint32_t done = 0;
  while (done < len) {
    uint32_t n = std::min<uint32_t>(kCmdChunk, len - done);
    Bytes part;
    if (!envelopeCommand(0x103, addr + done, n, 0, nullptr, &part, err)) return false;
    out.insert(out.end(), part.begin(), part.end());
    done += n;
  }
  return true;
}

bool Usb::writeMem(uint32_t addr, const uint8_t* data, uint32_t len, std::string& err) {
  uint32_t done = 0;
  while (done < len) {
    uint32_t n = std::min<uint32_t>(kCmdChunk, len - done);
    if (!envelopeCommand(0x101, addr + done, n, 0, data + done, nullptr, err)) return false;
    done += n;
  }
  return true;
}

bool Usb::execute(uint32_t addr, std::string& err) {
  return envelopeCommand(0x102, addr, 0, 0, nullptr, nullptr, err);
}

bool Usb::fesCommand(uint16_t cmd, uint32_t addr, uint32_t len, uint8_t media, uint8_t flags,
                     const uint8_t* dataOut, Bytes* dataIn, std::string& err) {
  // FES frame: one 20-byte command+params+AWUC, optional data phase, then a
  // single 13-byte AWUS status. No 32-byte envelope and no 8-byte status.
  uint8_t frame[20];
  buildFesFrame(frame, cmd, addr, len, media, flags);
  if (!bulkOut(frame, sizeof(frame), err)) return false;
  if (dataOut && len > 0) {
    if (!bulkOut(dataOut, len, err)) return false;
  }
  if (dataIn) {
    dataIn->assign(len, 0);
    if (len > 0 && !bulkIn(dataIn->data(), len, err)) return false;
  }
  uint8_t st[13];
  if (!bulkIn(st, sizeof(st), err)) return false;
  if (std::memcmp(st, "AWUS", 4) != 0 || st[12] != 0) {
    err = "bad USB transaction status";
    failClose();
    return false;
  }
  return true;
}

bool Usb::readFes(uint32_t addr, uint32_t len, Bytes& out, std::string& err) {
  out.clear();
  out.reserve(len);
  uint32_t done = 0;
  while (done < len) {
    uint32_t n = std::min<uint32_t>(kCmdChunk, len - done);
    Bytes part;
    // Media 0, unit 0, device to host; plain memory transfers set no marks.
    if (!fesCommand(0x201, addr + done, n, 0, kFesDeviceToHost, nullptr, &part, err)) return false;
    out.insert(out.end(), part.begin(), part.end());
    done += n;
  }
  return true;
}

bool Usb::writeFes(uint32_t addr, const uint8_t* data, uint32_t len, std::string& err) {
  uint32_t done = 0;
  while (done < len) {
    uint32_t n = std::min<uint32_t>(kCmdChunk, len - done);
    if (!fesCommand(0x201, addr + done, n, 0, kFesHostToDevice, data + done, nullptr, err)) return false;
    done += n;
  }
  return true;
}

bool Usb::runFes(uint32_t addr, std::string& err) {
  return fesCommand(0x202, addr, 0, 0, 0, nullptr, nullptr, err);
}
