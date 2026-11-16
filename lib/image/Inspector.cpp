#include "nvld/image/Inspector.h"
#include "nvld/image/SymbolValues.h"
#include <algorithm>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-IMAGE-INSPECTION", message, FailureClass::Output, Phase::Write);
}
bool covers(uint64_t start, uint64_t size, uint64_t substart, uint64_t subsize) {
  return substart >= start && containsRange(size, substart - start, subsize);
}
class Inspector {
  Bytes bytes_;
  InspectedImage image_;
  uint64_t phoff_ = 0, phnum_ = 0, shnum_ = 0;
  Result<uint64_t> field(uint64_t offset, unsigned width) const {
    auto value = bytes_.integer(offset, width);
    if (!value)
      return bad("truncated ELF structure");
    return value;
  }
  Result<void> header() {
    const uint8_t ident[] = {0x7f, 'E', 'L', 'F', 2, 1, 1};
    if (bytes_.size() < 64 || !std::equal(std::begin(ident), std::end(ident), bytes_.begin()))
      return bad("not a little-endian ELF64 image");
    if (bytes_[7] != 0 && bytes_[7] != 3)
      return bad("unexpected OS ABI");
    for (size_t i = 8; i < 16; ++i)
      if (bytes_[i])
        return bad("unsupported ELF identification fields");
    if (field(16, 2).value() != 2 || field(18, 2).value() != 62 || field(20, 4).value() != 1 ||
        field(48, 4).value() != 0)
      return bad("image is not static AMD64 ET_EXEC");
    if (field(52, 2).value() != 64 || field(54, 2).value() != 56 || field(58, 2).value() != 64)
      return bad("invalid ELF structure sizes");
    image_.entry = field(24, 8).value();
    phoff_ = field(32, 8).value();
    image_.sectionOffset = field(40, 8).value();
    phnum_ = field(56, 2).value();
    shnum_ = field(60, 2).value();
    image_.sectionNames = field(62, 2).value();
    if (!containsRange(bytes_.size(), image_.sectionOffset, 64))
      return bad("section zero outside file");
    if (!shnum_)
      shnum_ = field(image_.sectionOffset + 32, 8).value();
    if (phnum_ == 0xffff)
      phnum_ = field(image_.sectionOffset + 44, 4).value();
    if (image_.sectionNames == elf::shnXindex)
      image_.sectionNames = field(image_.sectionOffset + 40, 4).value();
    auto phsize = checkedMultiply(phnum_, 56), shsize = checkedMultiply(shnum_, 64);
    if (!phsize || !shsize || !phnum_ || !shnum_ || phnum_ > 65535 || shnum_ > UINT32_MAX ||
        !containsRange(bytes_.size(), phoff_, phsize.value()) ||
        !containsRange(bytes_.size(), image_.sectionOffset, shsize.value()) ||
        image_.sectionNames >= shnum_)
      return bad("ELF tables exceed image");
    if (phoff_ < 64 || image_.sectionOffset < phoff_ + phsize.value())
      return bad("ELF tables overlap headers");
    return {};
  }
  Result<void> programs() {
    size_t stack = 0, phdrs = 0, tls = 0, eh = 0, relro = 0;
    std::vector<SegmentPlacement> loads;
    for (uint64_t i = 0; i < phnum_; ++i) {
      uint64_t p = phoff_ + i * 56;
      SegmentPlacement segment;
      segment.type = static_cast<uint32_t>(field(p, 4).value());
      segment.flags = static_cast<uint32_t>(field(p + 4, 4).value());
      segment.fileOffset = field(p + 8, 8).value();
      segment.address = field(p + 16, 8).value();
      if (field(p + 24, 8).value() != segment.address)
        return bad("physical and virtual segment addresses disagree");
      segment.fileSize = field(p + 32, 8).value();
      segment.memorySize = field(p + 40, 8).value();
      segment.alignment = field(p + 48, 8).value();
      if (segment.flags & ~7u || (segment.alignment > 1 && !isPowerOfTwo(segment.alignment)) ||
          !checkedAdd(segment.address, segment.memorySize) ||
          !containsRange(bytes_.size(), segment.fileOffset, segment.fileSize))
        return bad("invalid segment bounds or flags");
      if (segment.type == ph::load) {
        if (segment.fileSize > segment.memorySize || (segment.flags & 3) == 3 ||
            !(segment.flags & 4) || segment.alignment < pageSize ||
            segment.address % segment.alignment != segment.fileOffset % segment.alignment)
          return bad("invalid LOAD permissions, size or congruence");
        loads.push_back(segment);
      } else if (segment.type == ph::gnuStack) {
        ++stack;
        if (segment.flags != 6 || segment.fileSize || segment.memorySize)
          return bad("invalid GNU stack policy");
      } else if (segment.type == ph::phdr) {
        ++phdrs;
        if (segment.flags != 4 || segment.fileOffset != phoff_ || segment.fileSize != phnum_ * 56 ||
            segment.memorySize != segment.fileSize)
          return bad("invalid PHDR mapping");
      } else if (segment.type == ph::tls) {
        ++tls;
        if (segment.flags != 4 || segment.fileSize > segment.memorySize || !segment.alignment ||
            segment.address % segment.alignment)
          return bad("invalid TLS template");
      } else if (segment.type == ph::gnuEhFrame) {
        ++eh;
        if (segment.flags != 4 || segment.fileSize != segment.memorySize)
          return bad("invalid EH segment");
      } else if (segment.type == ph::gnuRelro) {
        ++relro;
        if (segment.flags != 4 || segment.address % pageSize || segment.memorySize % pageSize)
          return bad("invalid RELRO range");
      } else if (segment.type != ph::note && segment.type != ph::gnuProperty)
        return bad("unsupported or dynamic program header");
      image_.segments.push_back(segment);
    }
    if (stack != 1 || phdrs != 1 || tls > 1 || eh > 1 || relro > 1 || loads.empty())
      return bad("missing or repeated required program headers");
    std::sort(loads.begin(), loads.end(), [](auto a, auto b) { return a.address < b.address; });
    uint64_t previousEnd = 0;
    for (const auto &load : loads) {
      if (load.address < previousEnd)
        return bad("LOAD memory ranges overlap");
      auto end = alignUp(load.address + load.memorySize, pageSize);
      if (!end)
        return bad("LOAD endpoint overflows");
      previousEnd = end.value();
    }
    bool entry = false, headers = false;
    for (const auto &load : loads) {
      entry |= (load.flags & 1) && covers(load.address, load.fileSize, image_.entry, 1);
      headers |= covers(load.fileOffset, load.fileSize, 0, phoff_ + phnum_ * 56) &&
                 load.address - load.fileOffset == imageBase;
    }
    if (!entry || !headers)
      return bad("entry or ELF headers are not correctly mapped");
    for (const auto &segment : image_.segments) {
      if (segment.type == ph::load || segment.type == ph::gnuStack)
        continue;
      bool covered = false;
      for (const auto &load : loads) {
        if (!covers(load.address, load.memorySize, segment.address, segment.memorySize))
          continue;
        if (segment.fileSize &&
            (!covers(load.fileOffset, load.fileSize, segment.fileOffset, segment.fileSize) ||
             segment.address - load.address != segment.fileOffset - load.fileOffset))
          continue;
        if ((segment.type == ph::tls || segment.type == ph::gnuRelro) && !(load.flags & 2))
          continue;
        covered = true;
        break;
      }
      if (!covered)
        return bad("auxiliary segment is outside its LOAD");
    }
    return {};
  }
  Result<void> sections() {
    std::vector<uint32_t> names;
    for (uint64_t i = 0; i < shnum_; ++i) {
      uint64_t p = image_.sectionOffset + i * 64;
      names.push_back(static_cast<uint32_t>(field(p, 4).value()));
      elf::Section section;
      section.type = static_cast<uint32_t>(field(p + 4, 4).value());
      section.flags = field(p + 8, 8).value();
      section.address = field(p + 16, 8).value();
      section.offset = field(p + 24, 8).value();
      section.size = field(p + 32, 8).value();
      section.link = static_cast<uint32_t>(field(p + 40, 4).value());
      section.info = static_cast<uint32_t>(field(p + 44, 4).value());
      section.alignment = field(p + 48, 8).value();
      section.entrySize = field(p + 56, 8).value();
      if (i == 0) {
        if (names.back() || section.type || section.flags || section.address || section.offset ||
            section.alignment || section.entrySize)
          return bad("invalid null section");
      } else {
        if (!isPowerOfTwo(section.alignment) || !checkedAdd(section.address, section.size) ||
            (section.type != elf::nobits &&
             !containsRange(bytes_.size(), section.offset, section.size)))
          return bad("invalid section bounds");
        if (section.entrySize && section.size % section.entrySize)
          return bad("section size is not a multiple of entry size");
        if (section.link >= shnum_)
          return bad("section link out of bounds");
      }
      image_.sections.push_back(std::move(section));
    }
    const auto &namesSection = image_.sections[image_.sectionNames];
    if (namesSection.type != elf::strtab || !namesSection.size)
      return bad("missing section-name string table");
    auto strings = bytes_.slice(namesSection.offset, namesSection.size);
    if (!strings)
      return bad("bad section-name string table");
    if (strings.value()[0] || strings.value()[strings.value().size() - 1])
      return bad("unterminated section-name table");
    size_t symtabs = 0;
    for (size_t i = 1; i < image_.sections.size(); ++i) {
      auto &section = image_.sections[i];
      auto name = strings.value().cString(names[i]);
      if (!name)
        return bad("section name offset out of bounds");
      section.name = std::string(name.value());
      if (section.type == elf::symtab) {
        ++symtabs;
        auto validated = symbols(section);
        if (!validated)
          return validated;
      }
      if (section.flags & elf::alloc) {
        if (section.address % section.alignment)
          return bad("allocated section is misaligned");
        bool covered = false;
        for (const auto &load : image_.segments)
          if (load.type == ph::load &&
              covers(load.address, load.memorySize, section.address, section.size)) {
            if (section.writable() != bool(load.flags & 2) ||
                section.executable() != bool(load.flags & 1))
              continue;
            if (section.type != elf::nobits &&
                (!covers(load.fileOffset, load.fileSize, section.offset, section.size) ||
                 section.address - load.address != section.offset - load.fileOffset))
              continue;
            covered = true;
            break;
          }
        if (!covered)
          return bad("allocated section lies outside a compatible LOAD");
        if (section.isTls()) {
          auto tls = std::find_if(image_.segments.begin(), image_.segments.end(),
                                  [](auto s) { return s.type == ph::tls; });
          if (tls == image_.segments.end() ||
              !covers(tls->address, tls->memorySize, section.address, section.size))
            return bad("TLS section outside PT_TLS");
          if (section.type != elf::nobits &&
              !covers(tls->fileOffset, tls->fileSize, section.offset, section.size))
            return bad("TLS data outside file template");
        }
      } else if (section.address)
        return bad("non-allocated section has a virtual address");
    }
    if (symtabs != 1)
      return bad("expected one static symbol table");
    return {};
  }
  Result<void> symbols(const elf::Section &table) {
    if (table.entrySize != 24 || table.size < 24 || table.link >= image_.sections.size() ||
        image_.sections[table.link].type != elf::strtab || table.info > table.size / 24)
      return bad("invalid static symbol table metadata");
    const auto &str = image_.sections[table.link];
    auto strings = bytes_.slice(str.offset, str.size);
    if (!strings || strings.value().empty() || strings.value()[0])
      return bad("invalid symbol strings");
    std::optional<Bytes> extended;
    size_t tableIndex = static_cast<size_t>(&table - image_.sections.data());
    for (const auto &s : image_.sections)
      if (s.type == elf::symtabShndx && s.link == tableIndex) {
        if (extended || s.size / 4 != table.size / 24 || s.entrySize != 4)
          return bad("invalid extended symbol indices");
        auto data = bytes_.slice(s.offset, s.size);
        if (!data)
          return data.error();
        extended = data.value();
      }
    for (uint64_t i = 0; i < table.size / 24; ++i) {
      uint64_t p = table.offset + i * 24;
      auto name = field(p, 4).value();
      auto info = field(p + 4, 1).value();
      uint64_t section = field(p + 6, 2).value();
      if (!strings.value().cString(name))
        return bad("symbol name outside string table");
      if ((i < table.info) != (info >> 4 == elf::local))
        return bad("symbol local/global boundary is invalid");
      if (section == elf::shnXindex) {
        if (!extended)
          return bad("symbol lacks extended section index");
        section = extended->integer(i * 4, 4).value();
      } else if (extended && extended->integer(i * 4, 4).value())
        return bad("unused extended symbol index is nonzero");
      if (section != elf::shnAbs && section >= image_.sections.size())
        return bad("symbol section index out of range");
      if ((info & 15) == elf::tlsType && section != elf::shnAbs && section != elf::shnUndef) {
        if (!(image_.sections[section].flags & elf::tls))
          return bad("TLS symbol names a non-TLS section");
        auto tls = std::find_if(image_.segments.begin(), image_.segments.end(),
                                [](auto s) { return s.type == ph::tls; });
        if (tls == image_.segments.end() || field(p + 8, 8).value() > tls->memorySize)
          return bad("TLS symbol offset exceeds template");
      }
      if (i == 0)
        for (uint64_t j = 0; j < 24; ++j)
          if (bytes_[p + j])
            return bad("null symbol is nonzero");
    }
    return {};
  }

public:
  explicit Inspector(Bytes bytes) : bytes_(bytes) {}
  Result<InspectedImage> run() {
    for (auto action : {&Inspector::header, &Inspector::programs, &Inspector::sections}) {
      auto done = (this->*action)();
      if (!done)
        return done.error();
    }
    return std::move(image_);
  }
};
} // namespace
Result<InspectedImage> inspectImage(Bytes bytes) { return Inspector(bytes).run(); }
Result<void> compareImage(const InspectedImage &actual, const ResourcePlan &resources,
                          const ImageLayout &layout) {
  auto entry = SymbolValues(resources, layout).entry();
  if (!entry)
    return entry.error();
  if (actual.entry != entry.value().value || actual.segments.size() != layout.segments.size())
    return bad("serialized image differs from layout");
  for (size_t i = 0; i < actual.segments.size(); ++i) {
    const auto &a = actual.segments[i], &b = layout.segments[i];
    if (a.type != b.type || a.flags != b.flags || a.fileOffset != b.fileOffset ||
        a.address != b.address || a.fileSize != b.fileSize || a.memorySize != b.memorySize ||
        a.alignment != b.alignment)
      return bad("serialized program header differs from layout");
  }
  for (auto id : layout.order) {
    const auto &placement = layout.section(id);
    if (placement.elfIndex >= actual.sections.size())
      return bad("serialized section is missing");
    const auto &a = actual.sections[placement.elfIndex];
    const auto &b = resources.section(id);
    if (a.name != b.name || a.type != b.type || a.flags != b.flags ||
        a.address != placement.address.value || a.offset != placement.file.value ||
        a.size != placement.size || a.alignment != b.alignment || a.entrySize != b.entrySize)
      return bad("serialized allocated section differs from layout");
  }
  return {};
}
} // namespace nvld
