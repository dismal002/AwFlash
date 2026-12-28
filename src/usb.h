// USB transport for Allwinner FEL/FES devices (VID 0x1f3a, PID 0xefe8) over libusb.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

struct UsbDeviceInfo {
  std::string selector;  // port path, bus-port[.port...], empty if not available
  std::string devPath;
  int bus = 0;
  int addr = 0;
  std::string serial;  // empty if none
};

struct IdentifyReply {
  uint16_t stage = 0;       // 1 FEL, 2 FES (from the mode/protocol word)
  uint16_t mode = 0;        // raw mode/protocol word at offset 16
  uint32_t socId = 0;       // raw SoC/board word at offset 8
  uint32_t firmware = 0;    // firmware version at offset 12
  uint8_t dataFlag = 0;     // offset 18
  uint8_t log2DataSize = 0; // offset 19
  uint32_t dataAddr = 0;    // data area / scratch start address at offset 20
  uint32_t dataSize = 0;    // 1 << log2DataSize
  // SoC number as used by sunxi-tools: bits 8..23 of the SoC word.
  uint16_t socNumber() const { return uint16_t((socId >> 8) & 0xFFFF); }
};

// Builds the 20-byte FES frame: cmd, tag 0, 12 parameter bytes, then ASCII AWUC.
// Bytes 4..7 hold addr, 8..11 hold len, byte 12 media, byte 13 flags.
void buildFesFrame(uint8_t out[20], uint16_t cmd, uint32_t addr, uint32_t len, uint8_t media,
                   uint8_t flags);

// Parses the 32-byte verify-device reply. Returns false if the magic or mode is wrong.
bool parseIdentifyReply(const uint8_t* r, size_t n, IdentifyReply& reply, std::string& err);

class Usb {
 public:
  Usb() = default;
  ~Usb() { close(); }
  Usb(const Usb&) = delete;
  Usb& operator=(const Usb&) = delete;

  // Scans up to 32 matching devices.
  static std::vector<UsbDeviceInfo> list();
  // Tells whether a selector refers to a supported device (bus:addr, port path, node, serial).
  static bool selectorMatches(const UsbDeviceInfo& info, const std::string& selector);

  bool open(const std::string& selector, std::string& err);
  void close();
  bool isOpen() const { return handle_ != nullptr; }

  // Verify device. This uses the FEL-style envelope and also works in FES mode.
  bool identify(IdentifyReply& reply, std::string& err);
  // FEL memory and execute commands.
  bool readMem(uint32_t addr, uint32_t len, Bytes& out, std::string& err);
  bool writeMem(uint32_t addr, const uint8_t* data, uint32_t len, std::string& err);
  bool execute(uint32_t addr, std::string& err);
  // FES commands (20-byte FES frame, data phase, 13-byte AWUS status).
  bool readFes(uint32_t addr, uint32_t len, Bytes& out, std::string& err);
  bool writeFes(uint32_t addr, const uint8_t* data, uint32_t len, std::string& err);
  bool runFes(uint32_t addr, std::string& err);

 private:
  bool bulkOut(const uint8_t* data, size_t len, std::string& err);
  bool bulkIn(uint8_t* data, size_t len, std::string& err);
  bool envelopeOut(const uint8_t* data, uint32_t len, std::string& err);
  bool envelopeIn(uint8_t* data, uint32_t len, std::string& err);
  bool statusIn(std::string& err);
  bool envelopeCommand(uint16_t opcode, uint32_t addr, uint32_t len, uint32_t flags,
                       const uint8_t* dataOut, Bytes* dataIn, std::string& err);
  bool fesCommand(uint16_t cmd, uint32_t addr, uint32_t len, uint8_t media, uint8_t flags,
                  const uint8_t* dataOut, Bytes* dataIn, std::string& err);
  void failClose() { close(); }

  void* ctx_ = nullptr;     // libusb_context*
  void* handle_ = nullptr;  // libusb_device_handle*
  int iface_ = -1;
  int alt_ = 0;
  uint8_t epIn_ = 0;
  uint8_t epOut_ = 0;
};
