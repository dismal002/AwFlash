// FEL -> DRAM init -> FES bring-up, using the firmware image items.
#pragma once

#include <cstdint>
#include <string>

#include "image.h"
#include "usb.h"

enum class Generation { Auto, GenA, GenB };

enum class BringupMode { DramOnly, FesLoadOnly, Full };

struct BringupOptions {
  Generation gen = Generation::Auto;
  std::string paramsPath;  // Gen A: 180-byte block or an INI file with DRAM keys
  uint32_t timeoutSec = 15;
  bool force = false;       // skip the image SoC id check
  bool haveExpectedSoc = false;
  uint16_t expectedSoc = 0; // override expected SoC number (e.g. 0x1625)
};

// Runs the selected part of the sequence. Returns 0 on success, 1 on an
// operation failure, 2 on a usage error. On failure err holds a message.
int runBringup(const std::string& selector, const std::string& imagePath, const BringupOptions& opt,
               BringupMode mode, std::string& err);

// ---- helpers exposed for the self-test -----------------------------------

// Fills a 180-byte Gen A DRAM parameter block from sys_config-style INI text.
// Unlisted bytes stay zero. anyKey is true if at least one known key was set.
void buildDramParamsFromIni(const std::string& text, uint8_t out[180], bool* anyKey);

// Reads the Gen B DRAM loader header: magic string at 4, result block address
// at 28, load/run address at 32.
bool parseFesLoaderHeader(const Bytes& item, std::string& magic, uint32_t& resultAddr,
                          uint32_t& runAddr, std::string& err);

// Returns the generation that the image items describe. Auto picks GenB when
// FES_1-0000000000 exists, else GenA when the legacy FES items exist.
Generation detectGeneration(const Image& img);

// Looks for a numeric SoC id in the image (loader header platform field or the
// sys_config [platform] chip key). Returns false if the image gives none.
bool imageSocHint(const Image& img, Generation gen, uint16_t& soc, std::string& source);

// Gen B U-Boot second stage: set work mode bit, load at offset 44, write the
// config items at load + 0x200000 offsets, and execute.
int loadFesGenB(Usb& usb, const Image& img, std::string& err);
// Gen A second stage: zero result block, load FES_000000000000 and
// FES_200000000000 with the scratch triple-write pattern, then execute 0x7220.
int loadFesGenA(Usb& usb, const Image& img, std::string& err);
// Gen B DRAM loader (FES_1-0000000000).
int dramInitGenB(Usb& usb, const Image& img, std::string& err);
// Gen A DRAM loaders (FES_1-1000000000, FES_1-2000000000) and 8 KiB memory test.
int dramInitGenA(Usb& usb, const Image& img, const BringupOptions& opt, std::string& err);
