// ELF32 little-endian reader, region selection, FESFILE1 conversion and dumps.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "util.h"

struct ElfSection {
  uint32_t nameOff = 0;
  std::string name;
  uint32_t type = 0;
  uint32_t flags = 0;
  uint32_t addr = 0;
  uint32_t offset = 0;
  uint32_t size = 0;
  uint32_t link = 0;
  uint32_t info = 0;
  uint32_t addralign = 0;
  uint32_t entsize = 0;
};

struct ElfProgram {
  uint32_t type = 0;
  uint32_t offset = 0;
  uint32_t vaddr = 0;
  uint32_t paddr = 0;
  uint32_t filesz = 0;
  uint32_t memsz = 0;
  uint32_t flags = 0;
  uint32_t align = 0;
};

struct ElfSymbol {
  std::string name;
  uint32_t value = 0;
  uint32_t size = 0;
  uint8_t info = 0;
  uint8_t other = 0;
  uint16_t shndx = 0;
};

struct ElfFile {
  uint32_t entry = 0;
  uint32_t shoff = 0;
  uint32_t phoff = 0;
  uint16_t phentsize = 0;
  uint16_t phnum = 0;
  uint16_t shentsize = 0;
  uint16_t shnum = 0;
  uint16_t shstrndx = 0;
  std::vector<ElfSection> sections;
  std::vector<ElfProgram> programs;

  // 0 on success, 259 for a bad ELF.
  int parse(const uint8_t* data, size_t len, std::string& err);
  // Index of the section that holds the string table for a symbol table, or -1.
  int symbolTableSection(int index) const;
  std::vector<ElfSymbol> symbols(const uint8_t* data, size_t len, int shIndex) const;
};

struct FesRecord {
  uint32_t type = 0;
  uint32_t addr = 0;
  Bytes data;
};

struct FesFile {
  uint32_t entry = 0;
  std::vector<FesRecord> records;
  uint64_t bytes() const;
};

// Converts ELF bytes into FES regions. Returns 0 or the status code of spec 5.2.
int elfToFes(const Bytes& elf, FesFile& out, std::string& err);

Bytes fesSerialize(const FesFile& fes);

// Result of parsing a FESFILE1 file for fes-dump.
struct FesParsedRecord {
  FesRecord rec;
  bool dataPresent = false;
};
struct FesParsed {
  uint32_t version = 0;
  uint32_t entry = 0;
  uint32_t count = 0;
  std::vector<FesParsedRecord> records;
  bool parse(const Bytes& b, std::string& err);
};

// Converts a program input (ELF bytes or IMAGEWTY image bytes). 0 or code.
int convertProgram(const Bytes& input, FesFile& out, std::string& err);

void elfDump(const std::string& name, const Bytes& data, const std::string& err);
