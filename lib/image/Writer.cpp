#include "nvld/image/Writer.h"
#include <algorithm>
#include <map>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-WRITER", message, FailureClass::Output, Phase::Write);
}
struct DiskSection {
  std::string name;
  uint32_t type = 0, link = 0, info = 0;
  uint64_t flags = 0, address = 0, offset = 0, size = 0, alignment = 1, entrySize = 0;
};
class Serializer {
  const ResourcePlan &resources_;
  const ImageLayout &layout_;
  uint64_t maxBytes_;
  std::vector<DiskSection> sections_;
  std::vector<std::vector<uint8_t>> buffers_;
  std::vector<WriteExtent> writes_;
  uint64_t cursor_ = 0;
  uint32_t symtab_ = 0, strtab_ = 0, names_ = 0;
  StaticSymbols symbols_;
  Result<void> buffer(uint64_t offset, std::vector<uint8_t> bytes, std::string owner) {
    auto size = bytes.size();
    buffers_.push_back(std::move(bytes));
    writes_.push_back(
        {{offset}, size, ExtentKind::Generated, Bytes(buffers_.back()), 0, std::move(owner)});
    return {};
  }
  Result<uint32_t> metadata(std::string name, uint32_t type, uint64_t alignment, uint64_t entrySize,
                            std::vector<uint8_t> bytes) {
    auto position = alignUp(cursor_, alignment);
    if (!position)
      return position.error();
    auto end = checkedAdd(position.value(), bytes.size());
    if (!end)
      return end.error();
    auto index = checkedIndex(sections_.size());
    if (!index)
      return index.error();
    sections_.push_back(
        {std::move(name), type, 0, 0, 0, 0, position.value(), bytes.size(), alignment, entrySize});
    auto added = buffer(position.value(), std::move(bytes), sections_.back().name);
    if (!added)
      return added.error();
    cursor_ = end.value();
    return index.value();
  }
  Result<void> prepare() {
    auto symbols = buildStaticSymbols(resources_, layout_);
    if (!symbols)
      return symbols.error();
    symbols_ = std::move(symbols.value());
    sections_.push_back({});
    sections_[0].alignment = 0;
    for (auto id : layout_.order) {
      const auto &s = resources_.section(id);
      const auto &p = layout_.section(id);
      if (p.elfIndex != sections_.size())
        return bad("section index differs from frozen layout");
      sections_.push_back({s.name, s.type, 0, 0, s.flags, p.address.value, p.file.value, p.size,
                           s.alignment, s.entrySize});
    }
    cursor_ = layout_.loadFileEnd;
    auto id = metadata(".symtab", elf::symtab, 8, 24, std::move(symbols_.entries));
    if (!id)
      return id.error();
    symtab_ = id.value();
    id = metadata(".strtab", elf::strtab, 1, 0, std::move(symbols_.strings));
    if (!id)
      return id.error();
    strtab_ = id.value();
    sections_[symtab_].link = strtab_;
    sections_[symtab_].info = symbols_.firstGlobal;
    if (!symbols_.extendedIndices.empty()) {
      id = metadata(".symtab_shndx", elf::symtabShndx, 4, 4, std::move(symbols_.extendedIndices));
      if (!id)
        return id.error();
      sections_[id.value()].link = symtab_;
    }
    std::vector<uint8_t> names{0};
    for (const auto &s : sections_)
      if (!s.name.empty()) {
        names.insert(names.end(), s.name.begin(), s.name.end());
        names.push_back(0);
      }
    const std::string own = ".shstrtab";
    names.insert(names.end(), own.begin(), own.end());
    names.push_back(0);
    id = metadata(own, elf::strtab, 1, 0, std::move(names));
    if (!id)
      return id.error();
    names_ = id.value();
    return {};
  }
  Result<void> headers(uint64_t shoff, uint64_t fileSize) {
    auto entry = SymbolValues(resources_, layout_).entry();
    if (!entry)
      return entry.error();
    std::vector<uint8_t> header(static_cast<size_t>(layout_.headerSize));
    auto set = [&](uint64_t offset, uint64_t value, unsigned width) {
      return putInteger(header, offset, value, width);
    };
    const uint8_t ident[] = {0x7f, 'E', 'L', 'F', 2, 1, 1, 0};
    std::copy(std::begin(ident), std::end(ident), header.begin());
    for (auto f : std::vector<std::tuple<uint64_t, uint64_t, unsigned>>{
             {16, 2, 2},
             {18, 62, 2},
             {20, 1, 4},
             {24, entry.value().value, 8},
             {32, 64, 8},
             {40, shoff, 8},
             {52, 64, 2},
             {54, 56, 2},
             {56, layout_.segments.size(), 2},
             {58, 64, 2},
             {60, sections_.size() >= elf::shnLoReserve ? 0 : sections_.size(), 2},
             {62, names_ >= elf::shnLoReserve ? elf::shnXindex : names_, 2}}) {
      auto done = set(std::get<0>(f), std::get<1>(f), std::get<2>(f));
      if (!done)
        return done;
    }
    for (size_t i = 0; i < layout_.segments.size(); ++i) {
      const auto &p = layout_.segments[i];
      uint64_t start = 64 + i * 56;
      for (auto f : std::vector<std::tuple<uint64_t, uint64_t, unsigned>>{{0, p.type, 4},
                                                                          {4, p.flags, 4},
                                                                          {8, p.fileOffset, 8},
                                                                          {16, p.address, 8},
                                                                          {24, p.address, 8},
                                                                          {32, p.fileSize, 8},
                                                                          {40, p.memorySize, 8},
                                                                          {48, p.alignment, 8}}) {
        auto done = set(start + std::get<0>(f), std::get<1>(f), std::get<2>(f));
        if (!done)
          return done;
      }
    }
    auto added = buffer(0, std::move(header), "ELF and program headers");
    if (!added)
      return added;
    std::vector<uint8_t> shdrs(static_cast<size_t>(fileSize - shoff));
    if (sections_.size() >= elf::shnLoReserve)
      sections_[0].size = sections_.size();
    if (names_ >= elf::shnLoReserve)
      sections_[0].link = names_;
    uint64_t name = 0;
    for (size_t i = 0; i < sections_.size(); ++i) {
      const auto &s = sections_[i];
      uint64_t start = i * 64;
      if (i == 1)
        name = 1;
      for (auto f : std::vector<std::tuple<uint64_t, uint64_t, unsigned>>{{0, name, 4},
                                                                          {4, s.type, 4},
                                                                          {8, s.flags, 8},
                                                                          {16, s.address, 8},
                                                                          {24, s.offset, 8},
                                                                          {32, s.size, 8},
                                                                          {40, s.link, 4},
                                                                          {44, s.info, 4},
                                                                          {48, s.alignment, 8},
                                                                          {56, s.entrySize, 8}}) {
        auto done = putInteger(shdrs, start + std::get<0>(f), std::get<1>(f), std::get<2>(f));
        if (!done)
          return done;
      }
      if (i)
        name += s.name.size() + 1;
      if (name > UINT32_MAX)
        return bad("section-name table exceeds ELF limits");
    }
    return buffer(shoff, std::move(shdrs), "section headers");
  }
  Result<void> chunks() {
    for (const auto &chunk : resources_.chunks) {
      const auto &p = layout_.chunk(chunk.id);
      if (!p.file || !chunk.size)
        continue;
      auto source = chunkBytes(resources_, chunk);
      if (!source)
        return source.error();
      if (source.value().size() != chunk.size)
        return bad("frozen chunk source has changed size");
      writes_.push_back(
          {*p.file, chunk.size,
           chunk.source == ChunkSource::Input ? ExtentKind::Copy : ExtentKind::Generated,
           source.value(), 0, "chunk " + std::to_string(chunk.id.index)});
    }
    return {};
  }
  Result<void> fill(ExtentPlan &plan, uint64_t begin, uint64_t end) {
    if (begin == end)
      return {};
    uint64_t cursor = begin;
    for (const auto &segment : layout_.segments)
      if (segment.type == ph::load && (segment.flags & 1)) {
        uint64_t left = std::max(cursor, segment.fileOffset),
                 right = std::min(end, segment.fileOffset + segment.fileSize);
        if (left >= right)
          continue;
        if (left > cursor) {
          auto done = plan.add({{cursor}, left - cursor, ExtentKind::Fill, {}, 0, "zero padding"});
          if (!done)
            return done;
        }
        auto done =
            plan.add({{left}, right - left, ExtentKind::Fill, {}, 0xcc, "executable padding"});
        if (!done)
          return done;
        cursor = right;
      }
    if (cursor < end)
      return plan.add({{cursor}, end - cursor, ExtentKind::Fill, {}, 0, "zero padding"});
    return {};
  }

public:
  Serializer(const ResourcePlan &resources, const ImageLayout &layout, uint64_t maxBytes)
      : resources_(resources), layout_(layout), maxBytes_(maxBytes) {}
  Result<ImageArtifact> run() {
    auto done = prepare();
    if (!done)
      return done.error();
    auto shoff = alignUp(cursor_, 8), shsize = checkedMultiply(sections_.size(), 64);
    if (!shoff || !shsize)
      return bad("section headers overflow");
    auto fileSize = checkedAdd(shoff.value(), shsize.value());
    if (!fileSize || fileSize.value() > maxBytes_ || fileSize.value() > SIZE_MAX ||
        fileSize.value() > PTRDIFF_MAX)
      return fail("NOVA-L-RESOURCE", "image exceeds configured output budget",
                  FailureClass::Resource, Phase::Write);
    done = headers(shoff.value(), fileSize.value());
    if (!done)
      return done.error();
    done = chunks();
    if (!done)
      return done.error();
    ExtentPlan writes(fileSize.value());
    std::stable_sort(writes_.begin(), writes_.end(),
                     [](auto a, auto b) { return a.offset.value < b.offset.value; });
    uint64_t cursor = 0;
    for (const auto &extent : writes_) {
      if (extent.offset.value < cursor)
        return bad("generated and input extents overlap");
      done = fill(writes, cursor, extent.offset.value);
      if (!done)
        return done.error();
      done = writes.add(extent);
      if (!done)
        return done.error();
      cursor = extent.offset.value + extent.size;
    }
    done = fill(writes, cursor, fileSize.value());
    if (!done)
      return done.error();
    done = writes.freeze();
    if (!done)
      return done.error();
    auto patches = planFixups(resources_, layout_, fileSize.value());
    if (!patches)
      return patches.error();
    ImageArtifact artifact;
    artifact.bytes.resize(static_cast<size_t>(fileSize.value()));
    done = writes.materialize(artifact.bytes);
    if (!done)
      return done.error();
    done = patches.value().apply(artifact.bytes);
    if (!done)
      return done.error();
    auto inspected = inspectImage(Bytes(artifact.bytes));
    if (!inspected)
      return inspected.error();
    done = compareImage(inspected.value(), resources_, layout_);
    if (!done)
      return done.error();
    artifact.digest = sha256(Bytes(artifact.bytes));
    artifact.symbolCount = symbols_.symbols.size();
    artifact.patchCount = patches.value().patches().size();
    artifact.sectionHeaderOffset = shoff.value();
    return artifact;
  }
};
} // namespace
Result<ImageArtifact> buildImage(const ResourcePlan &resources, const ImageLayout &layout,
                                 uint64_t maxBytes) {
  return Serializer(resources, layout, maxBytes).run();
}
Result<PublishedImage> publishImage(const ResourcePlan &resources, const ImageLayout &layout,
                                    const ImageArtifact &artifact, const InputStore &inputs,
                                    const std::filesystem::path &output, OutputProvider *provider,
                                    const CancellationToken *cancellation) {
  auto safe = inputs.protectOutput(output);
  if (!safe)
    return safe.error();
  if (sha256(Bytes(artifact.bytes)) != artifact.digest)
    return bad("artifact changed after verification");
  auto file = createOutput(provider, output);
  if (!file)
    return file.error();
  auto done = file.value()->resize(artifact.bytes.size());
  if (!done)
    return done.error();
  done = file.value()->write(0, Bytes(artifact.bytes));
  if (!done)
    return done.error();
  auto reread = file.value()->read(artifact.bytes.size());
  if (!reread)
    return reread.error();
  if (sha256(Bytes(reread.value())) != artifact.digest)
    return bad("written image digest differs from verified artifact");
  auto inspected = inspectImage(Bytes(reread.value()));
  if (!inspected)
    return inspected.error();
  done = compareImage(inspected.value(), resources, layout);
  if (!done)
    return done.error();
  if (cancellation && cancellation->cancelled())
    return fail("NOVA-L-CANCELLED", "publication cancelled", FailureClass::Resource,
                Phase::Publish);
  PublishedImage result{output,
                        artifact.digest,
                        artifact.bytes.size(),
                        {false, "output published; directory sync result unavailable"}};
  try {
    auto published = file.value()->publish(0755);
    if (!published)
      return published.error();
    result.outcome = std::move(published.value());
  } catch (...) {
    if (!file.value()->published())
      throw;
  }
  return result;
}
} // namespace nvld
