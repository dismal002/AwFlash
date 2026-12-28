#include "flash.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "usb.h"
#include "util.h"

namespace {

bool parseEraseValue(const std::string& raw, std::string& token, int& value) {
  std::string t = util::lower(util::trim(raw));
  if (t.empty() || t == "ed" || t == "0") {
    token = "ED";
    value = 0;
    return true;
  }
  if (t == "ep" || t == "1") {
    token = "EP";
    value = 1;
    return true;
  }
  if (t == "ea" || t == "18") {
    token = "EA";
    value = 18;
    return true;
  }
  return false;
}

}  // namespace

int parseFlashArgs(const std::vector<std::string>& args, FlashSettings& st, std::string& image,
                   std::vector<std::string>& devices, std::string& err) {
  st = FlashSettings();
  image.clear();
  devices.clear();
  std::vector<std::string> positional;
  bool multiGiven = false;
  bool multiValue = false;
  for (size_t i = 0; i < args.size(); i++) {
    const std::string& a = args[i];
    if (a == "--") {
      // Treat the rest as positional arguments.
      for (size_t k = i + 1; k < args.size(); k++) positional.push_back(args[k]);
      break;
    }
    if (a.rfind("--", 0) == 0) {
      if (a == "--erase") {
        if (i + 1 >= args.size()) {
          err = "--erase needs a value";
          return 2;
        }
        if (!parseEraseValue(args[++i], st.eraseToken, st.eraseValue)) {
          err = "bad --erase value: " + args[i];
          return 2;
        }
      } else if (a.rfind("--erase=", 0) == 0) {
        if (!parseEraseValue(a.substr(8), st.eraseToken, st.eraseValue)) {
          err = "bad --erase value: " + a.substr(8);
          return 2;
        }
      } else if (a == "--show-errcode" || a == "--errcode") {
        st.showErrCode = true;
      } else if (a == "--no-errcode") {
        st.showErrCode = false;
      } else if (a == "--multi") {
        multiGiven = true;
        multiValue = true;
      } else if (a == "--single") {
        multiGiven = true;
        multiValue = false;
      } else {
        err = "unknown flash switch: " + a;
        return 2;
      }
      continue;
    }
    positional.push_back(a);
  }
  if (positional.empty()) {
    err = "flash needs an image";
    return 2;
  }
  image = positional[0];
  if (positional.size() < 2) {
    err = "flash needs at least one device";
    return 2;
  }
  for (size_t i = 1; i < positional.size(); i++) devices.push_back(positional[i]);
  if (devices.size() > 8) {
    err = "flash takes at most 8 devices";
    return 2;
  }
  st.ports = int(devices.size());
  st.multi = multiGiven ? multiValue : (devices.size() > 1);
  return 0;
}

int runFlash(const FlashSettings& st, const std::string& image, const std::vector<std::string>& devices) {
  const int total = int(devices.size());
  FesFile fes;
  std::string err;
  int code = 0;
  Bytes input;
  if (!util::readFile(image, input)) {
    err = "cannot read image: " + image;
    code = 72;
  } else {
    code = convertProgram(input, fes, err);
  }
  if (code != 0) {
    std::printf("flash: convert failed rc=%d\n", code);
    if (st.showErrCode) std::printf("[errcode] convert failed code=%d\n", code);
    std::printf("flash: 0/%d ports ok\n", total);
    return 1;
  }

  const uint64_t totalBytes = fes.bytes();
  std::printf("flash: image records=%zu bytes=%llu\n", fes.records.size(), (unsigned long long)totalBytes);
  std::printf("flash: erase=%s (%d) showErrCode=%d multi=%d ports=%d\n", st.eraseToken.c_str(), st.eraseValue,
              st.showErrCode ? 1 : 0, st.multi ? 1 : 0, total);

  int ok = 0;
  for (int i = 0; i < total; i++) {
    const std::string& sel = devices[size_t(i)];
    std::printf("[device id: %d] %s 0%%\n", i, sel.c_str());
    int rc = 0;
    Usb usb;
    std::string uerr;
    IdentifyReply id;
    if (!usb.open(sel, uerr)) {
      rc = 1403;
    } else if (!usb.identify(id, uerr)) {
      rc = 1404;
    } else if (id.stage != 1 && id.stage != 2) {
      rc = 1405;
    } else {
      // Step 4: write each region in order.
      for (const FesRecord& r : fes.records) {
        bool good = (id.stage == 1) ? usb.writeMem(r.addr, r.data.data(), uint32_t(r.data.size()), uerr)
                                    : usb.writeFes(r.addr, r.data.data(), uint32_t(r.data.size()), uerr);
        if (!good) {
          rc = 1406;
          break;
        }
      }
      // Step 5: start the program at the entry address when it is not 0.
      if (rc == 0 && fes.entry != 0) {
        bool good =
            (id.stage == 1) ? usb.execute(fes.entry, uerr) : usb.runFes(fes.entry, uerr);
        if (!good) rc = 1408;
      }
      // Step 6: close. A transport error already closes the session.
      usb.close();
    }
    if (rc == 0) {
      ok++;
      std::printf("[device id: %d] Burn Finish;\n", i);
      std::printf("port %s: ok writes=%zu bytes=%llu\n", sel.c_str(), fes.records.size(),
                  (unsigned long long)totalBytes);
    } else {
      std::printf("[device id: %d] Error!!!: rc=%d\n", i, rc);
      std::printf("port %s: fail rc=%d writes=0 bytes=0\n", sel.c_str(), rc);
      if (st.showErrCode) std::printf("[errcode] device id=%d code=%d\n", i, rc);
      if (!uerr.empty()) std::fprintf(stderr, "device %s: %s\n", sel.c_str(), uerr.c_str());
    }
  }
  std::printf("flash: %d/%d ports ok\n", ok, total);
  return ok == total ? 0 : 1;
}
