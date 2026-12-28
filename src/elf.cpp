#include "elf.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "image.h"

namespace {

const uint32_t SHT_PROGBITS = 1;
const uint32_t SHT_SYMTAB = 2;
const uint32_t SHT_STRTAB = 3;
const uint32_t SHT_NOBITS = 8;
const uint32_t SHT_NOTE = 7;
const uint32_t SHT_DYNSYM = 11;

const uint32_t SHF_WRITE = 1;
const uint32_t SHF_ALLOC = 2;
const uint32_t SHF_EXECINSTR = 4;

const uint32_t PT_LOAD = 1;

bool startsWithElf(const uint8_t* p, size_t n) {
  return n >= 4 && p[0] == 0x7F && p[1] == 'E' && p[2] == 'L' && p[3] == 'F';
}

uint64_t strOffset(const uint8_t* data, size_t len, uint32_t tabOff, uint32_t tabSize, uint32_t off) {
  if (off >= tabSize || uint64_t(tabOff) + tabSize > len) return UINT64_MAX;
  (void)data;
  return uint64_t(tabOff) + off;
}

std::string readCString(const uint8_t* data, size_t len, uint64_t pos) {
  if (pos == UINT64_MAX || pos >= len) return std::string();
  std::string s;
  while (pos < len && data[pos] != 0 && s.size() < 4096) s.push_back(char(data[pos++]));
  return s;
}

std::string sectionName(const uint8_t* data, size_t len, const ElfSection& strtab, const ElfSection& s) {
  if (strtab.type != SHT_STRTAB) return std::string();
  if (uint64_t(strtab.offset) + strtab.size > len) return std::string();
  uint64_t pos = strOffset(data, len, strtab.offset, strtab.size, s.nameOff);
  return readCString(data, len, pos);
}

}  // namespace

int ElfFile::parse(const uint8_t* data, size_t len, std::string& err) {
  sections.clear();
  programs.clear();
  entry = shoff = phoff = 0;
  phentsize = phnum = shentsize = shnum = shstrndx = 0;
  if (len < 52) {
    err = "file is too short for an ELF header";
    return 259;
  }
  if (!startsWithElf(data, len)) {
    err = "bad ELF magic";
    return 259;
  }
  if (data[4] != 1) {
    err = "not ELF32";
    return 259;
  }
  if (data[5] != 1) {
    err = "not little-endian";
    return 259;
  }
  if (data[6] != 1) {
    err = "bad ELF ident version";
    return 259;
  }
  entry = util::rd32(data + 0x18);
  phoff = util::rd32(data + 0x1C);
  shoff = util::rd32(data + 0x20);
  phentsize = util::rd16(data + 0x2A);
  phnum = util::rd16(data + 0x2C);
  shentsize = util::rd16(data + 0x2E);
  shnum = util::rd16(data + 0x30);
  shstrndx = util::rd16(data + 0x32);

  if (phnum > 0) {
    if (phentsize < 32) {
      err = "program header entry size too small";
      return 259;
    }
    if (uint64_t(phoff) + uint64_t(phnum) * phentsize > len) {
      err = "program header table out of range";
      return 259;
    }
  }
  if (shnum > 0) {
    if (shentsize < 40) {
      err = "section header entry size too small";
      return 259;
    }
    if (uint64_t(shoff) + uint64_t(shnum) * shentsize > len) {
      err = "section header table out of range";
      return 259;
    }
  }

  programs.reserve(phnum);
  for (uint16_t i = 0; i < phnum; i++) {
    const uint8_t* p = data + phoff + size_t(i) * phentsize;
    ElfProgram ph;
    ph.type = util::rd32(p + 0);
    ph.offset = util::rd32(p + 4);
    ph.vaddr = util::rd32(p + 8);
    ph.paddr = util::rd32(p + 12);
    ph.filesz = util::rd32(p + 16);
    ph.memsz = util::rd32(p + 20);
    ph.flags = util::rd32(p + 24);
    ph.align = util::rd32(p + 28);
    programs.push_back(ph);
  }

  sections.reserve(shnum);
  for (uint16_t i = 0; i < shnum; i++) {
    const uint8_t* p = data + shoff + size_t(i) * shentsize;
    ElfSection s;
    s.nameOff = util::rd32(p + 0);
    s.type = util::rd32(p + 4);
    s.flags = util::rd32(p + 8);
    s.addr = util::rd32(p + 12);
    s.offset = util::rd32(p + 16);
    s.size = util::rd32(p + 20);
    s.link = util::rd32(p + 24);
    s.info = util::rd32(p + 28);
    s.addralign = util::rd32(p + 32);
    s.entsize = util::rd32(p + 36);
    sections.push_back(s);
  }

  // Section names come from the section header string table.
  if (!sections.empty()) {
    if (shstrndx == 0xFFFF) {
      err = "extended section string table index is not supported";
      return 259;
    }
    if (shstrndx < sections.size()) {
      const ElfSection& strtab = sections[shstrndx];
      if (strtab.type != SHT_STRTAB || uint64_t(strtab.offset) + strtab.size > len) {
        err = "section string table out of range";
        return 259;
      }
      for (ElfSection& s : sections) s.name = sectionName(data, len, strtab, s);
    }
  }
  return 0;
}

int ElfFile::symbolTableSection(int index) const {
  if (index < 0 || size_t(index) >= sections.size()) return -1;
  return sections[size_t(index)].type == SHT_SYMTAB || sections[size_t(index)].type == SHT_DYNSYM ? index : -1;
}

std::vector<ElfSymbol> ElfFile::symbols(const uint8_t* data, size_t len, int shIndex) const {
  std::vector<ElfSymbol> out;
  if (shIndex < 0 || size_t(shIndex) >= sections.size()) return out;
  const ElfSection& s = sections[size_t(shIndex)];
  if (uint64_t(s.offset) + s.size > len) return out;
  uint32_t ent = s.entsize ? s.entsize : 16;
  if (ent < 16) return out;
  const ElfSection* strtab = (s.link < sections.size()) ? &sections[s.link] : nullptr;
  size_t count = s.size / ent;
  out.reserve(count);
  for (size_t i = 0; i < count; i++) {
    const uint8_t* p = data + s.offset + i * ent;
    ElfSymbol sym;
    sym.value = util::rd32(p + 4);
    sym.size = util::rd32(p + 8);
    sym.info = p[12];
    sym.other = p[13];
    sym.shndx = util::rd16(p + 14);
    uint32_t nameOff = util::rd32(p + 0);
    if (strtab && strtab->type == SHT_STRTAB && uint64_t(strtab->offset) + strtab->size <= len) {
      uint64_t pos = strOffset(data, len, strtab->offset, strtab->size, nameOff);
      sym.name = readCString(data, len, pos);
    }
    out.push_back(std::move(sym));
  }
  return out;
}

int elfToFes(const Bytes& elf, FesFile& out, std::string& err) {
  out = FesFile();
  ElfFile f;
  int rc = f.parse(elf.data(), elf.size(), err);
  if (rc != 0) return rc;
  if (f.shnum > 256) {
    err = "too many sections";
    return 86;
  }
  if (f.shnum == 0 || f.sections.empty()) {
    err = "no sections";
    return 172;
  }
  bool haveExec = false;
  for (const ElfSection& s : f.sections) {
    if (s.size == 0) continue;
    int type = 0;
    if (s.type == SHT_PROGBITS && (s.flags & SHF_ALLOC) && (s.flags & SHF_EXECINSTR)) {
      type = 1;
      haveExec = true;
    } else if (s.type == SHT_PROGBITS && (s.flags & SHF_ALLOC) && (s.flags & SHF_WRITE) &&
               !(s.flags & SHF_EXECINSTR)) {
      type = 2;
    } else if (s.type == SHT_NOBITS && (s.flags & SHF_ALLOC) && (s.flags & SHF_WRITE)) {
      type = 8;
    } else {
      continue;
    }
    FesRecord r;
    r.type = uint32_t(type);
    r.addr = s.addr;
    if (type == 8) {
      r.data.assign(size_t(s.size), 0);
    } else {
      if (uint64_t(s.offset) + s.size > elf.size()) {
        err = "section data out of range for section " + s.name;
        return 259;
      }
      r.data.assign(elf.begin() + s.offset, elf.begin() + s.offset + s.size);
    }
    out.records.push_back(std::move(r));
  }
  if (out.records.size() > 8) {
    err = "more than 8 selected regions";
    return 89;
  }
  if (out.records.empty()) {
    err = "no region selected";
    return 172;
  }
  if (!haveExec) {
    err = "no executable region";
    return 183;
  }
  out.entry = f.entry;
  return 0;
}

uint64_t FesFile::bytes() const {
  uint64_t n = 0;
  for (const FesRecord& r : records) n += r.data.size();
  return n;
}

Bytes fesSerialize(const FesFile& fes) {
  Bytes b(24, 0);
  std::memcpy(b.data(), "FESFILE1", 8);
  util::wr32(b.data() + 8, 256);
  util::wr32(b.data() + 12, fes.entry);
  util::wr32(b.data() + 16, uint32_t(fes.records.size()));
  util::wr32(b.data() + 20, 0);
  for (const FesRecord& r : fes.records) {
    uint8_t h[12];
    util::wr32(h + 0, r.type);
    util::wr32(h + 4, r.addr);
    util::wr32(h + 8, uint32_t(r.data.size()));
    b.insert(b.end(), h, h + 12);
    b.insert(b.end(), r.data.begin(), r.data.end());
  }
  return b;
}

bool FesParsed::parse(const Bytes& b, std::string& err) {
  records.clear();
  if (b.size() < 24 || std::memcmp(b.data(), "FESFILE1", 8) != 0) {
    err = "not a FESFILE1 file";
    return false;
  }
  version = util::rd32(b.data() + 8);
  entry = util::rd32(b.data() + 12);
  count = util::rd32(b.data() + 16);
  if (version != 256) {
    err = "unsupported FESFILE1 version";
    return false;
  }
  uint64_t pos = 24;
  for (uint32_t i = 0; i < count; i++) {
    if (pos + 12 > b.size()) {
      err = "truncated FESFILE1 record header";
      return false;
    }
    FesParsedRecord pr;
    pr.rec.type = util::rd32(b.data() + pos + 0);
    pr.rec.addr = util::rd32(b.data() + pos + 4);
    uint32_t size = util::rd32(b.data() + pos + 8);
    pos += 12;
    uint64_t avail = b.size() - pos;
    uint64_t take = std::min<uint64_t>(size, avail);
    pr.rec.data.assign(b.begin() + ptrdiff_t(pos), b.begin() + ptrdiff_t(pos + take));
    pr.dataPresent = (take == size);
    pos += take;
    records.push_back(std::move(pr));
    if (!records.back().dataPresent) {
      // Further records cannot be located; stop here.
      break;
    }
  }
  return true;
}

int convertProgram(const Bytes& input, FesFile& out, std::string& err) {
  out = FesFile();
  if (input.size() >= 8 && std::memcmp(input.data(), "IMAGEWTY", 8) == 0) {
    Image img;
    if (!img.openMemory(input, err)) return 240;
    const uint64_t kMax = 64ull * 1024 * 1024;
    for (size_t i = 0; i < img.items().size(); i++) {
      const ImageItem& it = img.items()[i];
      if (it.origLen == 0 || it.origLen > kMax) continue;
      Bytes content;
      if (!img.extract(int(i), content, err)) continue;
      if (!startsWithElf(content.data(), content.size())) continue;
      return elfToFes(content, out, err);
    }
    err = "image holds no ELF item";
    return 240;
  }
  return elfToFes(input, out, err);
}

void elfDump(const std::string& name, const Bytes& data, const std::string& err) {
  std::printf("file: %s\n", name.c_str());
  std::printf("length: %zu\n", data.size());
  ElfFile f;
  std::string perr;
  int rc = f.parse(data.data(), data.size(), perr);
  if (rc != 0) {
    std::printf("valid: 0\n");
    std::printf("error: %s\n", (perr.empty() ? err : perr).c_str());
    return;
  }
  std::printf("valid: 1\n");
  std::printf("entry: 0x%08x\n", f.entry);
  std::printf("sections: %u\n", unsigned(f.shnum));
  std::printf("program headers: %u\n", unsigned(f.phnum));
  std::printf("shstrndx: %u\n", unsigned(f.shstrndx));
  std::printf("section table: offset=0x%x entsize=%u count=%u size=%llu\n", f.shoff, unsigned(f.shentsize),
              unsigned(f.shnum), (unsigned long long)f.shoff + (unsigned long long)f.shnum * f.shentsize);
  std::printf("program table: offset=0x%x entsize=%u count=%u size=%llu\n", f.phoff, unsigned(f.phentsize),
              unsigned(f.phnum), (unsigned long long)f.phoff + (unsigned long long)f.phnum * f.phentsize);

  for (size_t i = 0; i < f.sections.size(); i++) {
    const ElfSection& s = f.sections[i];
    std::string tags;
    if (s.flags & SHF_EXECINSTR) tags += " exec";
    if ((s.flags & SHF_ALLOC) && (s.flags & SHF_WRITE) && !(s.flags & SHF_EXECINSTR)) tags += " data";
    if (s.type == SHT_NOBITS) tags += " bss";
    if (i == f.shstrndx) tags += " shstrtab";
    if (s.type == SHT_SYMTAB) tags += " symtab";
    if (s.type == SHT_STRTAB && i != f.shstrndx) tags += " strtab";
    if (s.type == SHT_NOTE) tags += " note";
    if (s.name == ".comment") tags += " comment";
    uint32_t shownSize = (s.type == SHT_NOBITS) ? 0 : s.size;
    std::printf("section[%zu]: name=%s type=%u flags=0x%x addr=0x%x offset=0x%x size=%u raw=%u link=%u info=%u "
                "align=%u entsize=%u",
                i, s.name.c_str(), s.type, s.flags, s.addr, s.offset, shownSize, s.size, s.link, s.info, s.addralign,
                s.entsize);
    if (!tags.empty()) std::printf(" tags=%s", util::trim(tags).c_str());
    std::printf("\n");
  }
  for (size_t i = 0; i < f.programs.size(); i++) {
    const ElfProgram& p = f.programs[i];
    std::printf("program[%zu]: type=0x%x offset=0x%x vaddr=0x%x paddr=0x%x filesz=%u memsz=%u flags=0x%x align=0x%x\n",
                i, p.type, p.offset, p.vaddr, p.paddr, p.filesz, p.memsz, p.flags, p.align);
  }
  for (size_t i = 0; i < f.sections.size(); i++) {
    const ElfSection& s = f.sections[i];
    if (s.type != SHT_SYMTAB && s.type != SHT_DYNSYM) continue;
    std::printf("symtab[%zu]: name=%s count=%zu\n", i, s.name.c_str(), size_t(s.size / (s.entsize ? s.entsize : 16)));
    std::vector<ElfSymbol> syms = f.symbols(data.data(), data.size(), int(i));
    for (size_t k = 0; k < syms.size(); k++) {
      const ElfSymbol& sym = syms[k];
      const char* kind = "other";
      switch (sym.info & 0xF) {
        case 0: kind = "notype"; break;
        case 1: kind = "object"; break;
        case 2: kind = "func"; break;
        case 3: kind = "section"; break;
        case 4: kind = "file"; break;
        case 5: kind = "common"; break;
        case 6: kind = "tls"; break;
        default: kind = "other"; break;
      }
      std::printf("  symbol[%zu]: name=%s value=0x%x size=%u info=0x%x other=0x%x shndx=%u kind=%s\n", k,
                  sym.name.c_str(), sym.value, sym.size, sym.info, sym.other, sym.shndx, kind);
    }
  }
}
