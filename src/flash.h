// The `flash` command: convert the program, then flash each device in turn.
#pragma once

#include <string>
#include <vector>

#include "elf.h"

struct FlashSettings {
  std::string eraseToken = "ED";  // EA, EP or ED
  int eraseValue = 0;             // 18, 1 or 0
  bool showErrCode = false;
  bool multi = false;
  int ports = 0;
};

// Parses switches and positional arguments after the flash command.
// Returns 0 on success or 2 on a usage error (err holds the reason).
int parseFlashArgs(const std::vector<std::string>& args, FlashSettings& st, std::string& image,
                   std::vector<std::string>& devices, std::string& err);

// Runs the whole flash sequence and returns the process exit status.
int runFlash(const FlashSettings& st, const std::string& image, const std::vector<std::string>& devices);
