#include "nvld/image/SectionPolicy.h"
#include "nvld/support/Checked.h"
#include <algorithm>
#include <charconv>
namespace nvld {
namespace {
bool starts(std::string_view value, std::string_view prefix) {
  return value.substr(0, prefix.size()) == prefix;
}
bool family(std::string_view value, std::string_view name) {
  return value == name ||
         (starts(value, name) && value.size() > name.size() && value[name.size()] == '.');
}
Failure policyError(const std::string &message) {
  return fail("NOVA-L-SECTION-POLICY", message, FailureClass::Input, Phase::Resources);
}
Failure noteError(const std::string &message) {
  return fail("NOVA-L-NOTE", message, FailureClass::Input, Phase::Resources);
}
Result<uint32_t> priority(std::string_view name, std::string_view prefix) {
  if (name == prefix)
    return uint32_t{65535};
  auto suffix = name.substr(prefix.size() + 1);
  uint32_t number = 0;
  auto parsed = std::from_chars(suffix.data(), suffix.data() + suffix.size(), number);
  if (suffix.empty() || parsed.ec != std::errc{} || parsed.ptr != suffix.data() + suffix.size() ||
      number > 65535)
    return policyError("invalid initialization priority in " + std::string(name));
  return number;
}
Result<void> append(std::vector<uint8_t> &out, uint64_t value, uint8_t width) {
  return appendInteger(out, value, width);
}
} // namespace
Result<SectionPolicy> classifySection(const elf::Section &s) {
  SectionPolicy p;
  p.name = s.name;
  p.type = s.type;
  p.flags = s.flags & (elf::alloc | elf::write | elf::exec | elf::tls);
  p.entrySize = s.entrySize;
  if (s.name == ".note.GNU-stack") {
    if (s.executable())
      return policyError("executable stack is outside the target policy");
    p.action = SectionAction::Discard;
    return p;
  }
  if (starts(s.name, ".gnu.warning.")) {
    if (s.allocated() || s.type != elf::progbits)
      return policyError("warning metadata must be non-allocated PROGBITS");
    p.action = SectionAction::Warning;
    return p;
  }
  if (s.type == elf::null || s.type == elf::symtab || s.type == elf::strtab ||
      s.type == elf::rela || s.type == elf::group || s.type == elf::symtabShndx ||
      s.name == ".nova.abi" || s.name == ".comment" || s.name == ".llvm_addrsig" ||
      starts(s.name, ".debug") || starts(s.name, ".zdebug")) {
    p.action = SectionAction::Discard;
    return p;
  }
  if (family(s.name, ".gnu.linkonce") || family(s.name, ".gnu.lto") ||
      starts(s.name, ".llvm.lto") || s.name == ".deplibs" ||
      s.name == ".llvm.dependent-libraries" ||
      ((family(s.name, ".ctors") || family(s.name, ".dtors")) && s.size))
    return policyError("unsupported legacy or compiler input section " + s.name);
  if (!s.allocated()) {
    if (s.type == elf::progbits || s.type == elf::nobits || s.type == elf::note) {
      p.action = SectionAction::Discard;
      return p;
    }
    return policyError("unrecognized non-allocated section " + s.name);
  }
  constexpr uint64_t understood = elf::write | elf::alloc | elf::exec | elf::merge | elf::strings |
                                  elf::infoLink | elf::linkOrder | elf::groupFlag | elf::tls |
                                  elf::retain;
  if (s.flags & ~understood)
    return policyError("unsupported allocated section flags in " + s.name);
  if (s.executable() && s.writable())
    return policyError("writable executable input section " + s.name);
  if ((s.flags & elf::strings) && !(s.flags & elf::merge))
    return policyError("SHF_STRINGS requires SHF_MERGE");
  if ((s.flags & elf::merge) && (!s.entrySize || s.size % s.entrySize))
    return policyError("invalid merge element size");
  if (s.isTls() && (!s.writable() || s.executable()))
    return policyError("TLS section must be writable and non-executable");
  if (s.type != elf::progbits && s.type != elf::nobits && s.type != elf::note &&
      s.type != elf::preinitArray && s.type != elf::initArray && s.type != elf::finiArray &&
      s.type != elf::amd64Unwind)
    return policyError("unsupported allocated section type in " + s.name);
  if (s.type == elf::note) {
    if (s.writable() || s.executable() || s.isTls())
      return policyError("allocated note has invalid permissions");
    p.action = s.name == ".note.gnu.property" ? SectionAction::Properties : SectionAction::Notes;
    return p;
  }
  if (s.isTls()) {
    p.name = s.type == elf::nobits ? ".tbss" : ".tdata";
    p.segment = s.type == elf::nobits ? SegmentClass::TlsBss : SegmentClass::TlsData;
    p.rank = s.type == elf::nobits ? 710 : 700;
    p.entrySize = 0;
    return p;
  }
  if (s.name == ".eh_frame_hdr")
    return policyError("input .eh_frame_hdr must be rebuilt from relocatable EH records");
  if (s.name == ".eh_frame") {
    if ((s.type != elf::progbits && s.type != elf::amd64Unwind) || s.writable() || s.executable())
      return policyError(".eh_frame has invalid type or permissions");
    p.action = SectionAction::EhFrame;
    p.rank = 140;
    p.entrySize = 0;
    return p;
  }
  if (s.type == elf::amd64Unwind)
    return policyError("AMD64 unwind type requires .eh_frame");
  const char *arrayName = s.type == elf::preinitArray ? ".preinit_array"
                          : s.type == elf::initArray  ? ".init_array"
                          : s.type == elf::finiArray  ? ".fini_array"
                                                      : nullptr;
  if (arrayName) {
    if (!s.writable() || s.executable() || !family(s.name, arrayName) || s.size % 8 ||
        (s.entrySize != 0 && s.entrySize != 8))
      return policyError("invalid initialization array " + s.name);
    auto value = priority(s.name, arrayName);
    if (!value)
      return value.error();
    p.name = arrayName;
    p.entrySize = 8;
    p.priority = value.value();
    p.rank = s.type == elf::preinitArray ? 410 : s.type == elf::initArray ? 420 : 430;
    p.segment = SegmentClass::Relro;
    return p;
  }
  if (family(s.name, ".preinit_array") || family(s.name, ".init_array") ||
      family(s.name, ".fini_array"))
    return policyError("array name requires the corresponding ELF array type");
  if (s.name == ".init" || s.name == ".fini" || family(s.name, ".text")) {
    if (s.type != elf::progbits || !s.executable() || s.writable())
      return policyError("code section has invalid type or permissions");
    p.name = s.name == ".init" || s.name == ".fini" ? s.name : ".text";
    p.rank = p.name == ".init" ? 200 : p.name == ".fini" ? 290 : 220;
    p.segment = SegmentClass::Executable;
    p.orderable = p.name == ".text" && !(s.flags & elf::linkOrder);
  } else if (family(s.name, ".rodata")) {
    if (s.type != elf::progbits || s.writable() || s.executable())
      return policyError("read-only data has invalid type or permissions");
    p.name = ".rodata";
    p.rank = 100;
    p.orderable = !(s.flags & elf::linkOrder);
  } else if (family(s.name, ".data.rel.ro")) {
    if (s.type != elf::progbits || !s.writable() || s.executable())
      return policyError("RELRO input has invalid type or permissions");
    p.name = ".data.rel.ro";
    p.rank = 400;
    p.segment = SegmentClass::Relro;
  } else if (family(s.name, ".data") || family(s.name, ".bss")) {
    bool bss = family(s.name, ".bss");
    if (!s.writable() || s.executable() || s.type != (bss ? elf::nobits : elf::progbits))
      return policyError("mutable data has invalid type or permissions");
    p.name = bss ? ".bss" : ".data";
    p.rank = bss ? 800 : 600;
    p.segment = bss ? SegmentClass::Bss : SegmentClass::Writable;
  } else {
    p.segment = s.type == elf::nobits ? SegmentClass::Bss
                : s.executable()      ? SegmentClass::Executable
                : s.writable()        ? SegmentClass::Writable
                                      : SegmentClass::ReadOnly;
    p.rank = s.type == elf::nobits ? 810 : s.executable() ? 240 : s.writable() ? 620 : 120;
    if (s.type == elf::nobits && !s.writable())
      return policyError("read-only NOBITS is outside the target layout policy");
  }
  p.entrySize = 0; // Concatenation preserves bytes, without advertising actual merging.
  return p;
}
Result<std::vector<NoteRecord>> decodeNotes(Bytes bytes, uint64_t alignment) {
  if (alignment != 4 && alignment != 8)
    return noteError("note alignment must be four or eight");
  std::vector<NoteRecord> result;
  uint64_t cursor = 0;
  while (cursor < bytes.size()) {
    auto names = bytes.integer(cursor, 4), descriptions = bytes.integer(cursor + 4, 4),
         type = bytes.integer(cursor + 8, 4);
    if (!names || !descriptions || !type || !names.value())
      return noteError("truncated note header or empty owner");
    cursor += 12;
    auto owner = bytes.slice(cursor, names.value());
    if (!owner || owner.value().data()[names.value() - 1] != 0)
      return noteError("truncated or unterminated note owner");
    std::string name(reinterpret_cast<const char *>(owner.value().data()),
                     static_cast<size_t>(names.value() - 1));
    if (name.find('\0') != std::string::npos)
      return noteError("embedded NUL in note owner");
    auto descStart = alignUp(cursor + names.value(), alignment);
    if (!descStart)
      return noteError("note owner overflow");
    auto desc = bytes.slice(descStart.value(), descriptions.value());
    if (!desc)
      return noteError("truncated note description");
    auto end = alignUp(descStart.value() + descriptions.value(), alignment);
    if (!end || end.value() > bytes.size())
      return noteError("truncated note padding");
    result.push_back(
        {std::move(name), static_cast<uint32_t>(type.value()),
         std::vector<uint8_t>(desc.value().data(), desc.value().data() + desc.value().size())});
    cursor = end.value();
  }
  return result;
}
Result<std::vector<uint8_t>> encodeNotes(const std::vector<NoteRecord> &notes, uint64_t alignment) {
  if (alignment != 4 && alignment != 8)
    return noteError("invalid note alignment");
  std::vector<uint8_t> out;
  for (const auto &note : notes) {
    if (note.owner.empty() || note.owner.find('\0') != std::string::npos ||
        note.owner.size() >= UINT32_MAX || note.description.size() > UINT32_MAX)
      return noteError("note cannot be encoded");
    for (auto value : {static_cast<uint32_t>(note.owner.size() + 1),
                       static_cast<uint32_t>(note.description.size()), note.type}) {
      auto added = append(out, value, 4);
      if (!added)
        return added.error();
    }
    out.insert(out.end(), note.owner.begin(), note.owner.end());
    out.push_back(0);
    auto end = alignUp(out.size(), alignment);
    if (!end)
      return end.error();
    out.resize(static_cast<size_t>(end.value()));
    out.insert(out.end(), note.description.begin(), note.description.end());
    end = alignUp(out.size(), alignment);
    if (!end)
      return end.error();
    out.resize(static_cast<size_t>(end.value()));
  }
  return out;
}
Result<void> NoteMerger::add(Bytes bytes, bool properties) {
  auto notes = decodeNotes(bytes, properties ? 8 : 4);
  if (!notes)
    return notes.error();
  for (const auto &note : notes.value()) {
    if (properties && (note.owner != "GNU" || note.type != 5))
      return noteError("GNU property section contains a different note kind");
    if (note.owner == "GNU" && note.type == 3)
      continue;
    if (note.owner == "GNU" && note.type == 1) {
      if (note.description.size() != 16)
        return noteError("invalid GNU ABI tag size");
      Bytes desc(note.description);
      if (desc.integer(0, 4).value() != 0)
        return noteError("GNU ABI tag requires another OS");
      SemVer version;
      version.major = desc.integer(4, 4).value();
      version.minor = desc.integer(8, 4).value();
      version.patch = desc.integer(12, 4).value();
      if (!abiMinimum_ || compare(*abiMinimum_, version) < 0)
        abiMinimum_ = version;
    } else if (note.owner == "GNU" && note.type == 5) {
      Bytes desc(note.description);
      uint64_t cursor = 0;
      uint32_t previous = 0;
      bool first = true;
      while (cursor < desc.size()) {
        auto type = desc.integer(cursor, 4), size = desc.integer(cursor + 4, 4);
        if (!type || !size || (!first && type.value() <= previous))
          return noteError("invalid or unordered GNU properties");
        first = false;
        previous = static_cast<uint32_t>(type.value());
        cursor += 8;
        auto data = desc.slice(cursor, size.value());
        if (!data)
          return noteError("truncated GNU property");
        if (type.value() == 0xc0008002u) {
          if (size.value() != 4)
            return noteError("invalid ISA-needed property");
          auto needed = data.value().integer(0, 4).value();
          if (needed & ~uint64_t{1})
            return noteError("input requires ISA above x86-64-v1");
          isaNeeded_ |= static_cast<uint32_t>(needed);
        } else if (type.value() == 1) {
          if (size.value() != 8)
            return noteError("invalid stack-size property");
          stackSize_ = std::max(stackSize_, data.value().integer(0, 8).value());
        } else if (type.value() == 0xc0000002u || type.value() == 0xc0010002u) {
          if (size.value() != 4)
            return noteError("invalid feature property");
          // Feature-AND and ISA-used are intentionally not output guarantees.
        } else
          return noteError("unsupported GNU property type " + std::to_string(type.value()));
        auto end = alignUp(cursor + size.value(), 8);
        if (!end || end.value() > desc.size())
          return noteError("truncated GNU property padding");
        cursor = end.value();
      }
    } else
      ordinary_.push_back(note);
  }
  return {};
}
Result<std::vector<uint8_t>> NoteMerger::ordinary(const SemVer &minimumKernel) const {
  auto notes = ordinary_;
  if (abiMinimum_) {
    if (compare(*abiMinimum_, minimumKernel) > 0)
      return noteError("GNU ABI tag exceeds requested kernel baseline");
    NoteRecord tag{"GNU", 1, {}};
    for (auto value : {uint64_t{0}, abiMinimum_->major, abiMinimum_->minor, abiMinimum_->patch}) {
      auto added = append(tag.description, value, 4);
      if (!added)
        return added.error();
    }
    notes.push_back(std::move(tag));
  }
  return encodeNotes(notes);
}
Result<std::vector<uint8_t>> NoteMerger::properties() const {
  NoteRecord note{"GNU", 5, {}};
  auto property = [&](uint32_t type, uint64_t value, uint8_t width) -> Result<void> {
    auto a = append(note.description, type, 4);
    if (!a)
      return a;
    a = append(note.description, width, 4);
    if (!a)
      return a;
    a = append(note.description, value, width);
    if (!a)
      return a;
    auto end = alignUp(note.description.size(), 8);
    if (!end)
      return end.error();
    note.description.resize(static_cast<size_t>(end.value()));
    return {};
  };
  if (stackSize_) {
    auto a = property(1, stackSize_, 8);
    if (!a)
      return a.error();
  }
  if (isaNeeded_) {
    auto a = property(0xc0008002u, isaNeeded_, 4);
    if (!a)
      return a.error();
  }
  if (note.description.empty())
    return std::vector<uint8_t>{};
  return encodeNotes({note}, 8);
}
} // namespace nvld
