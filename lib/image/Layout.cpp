#include "nvld/image/Layout.h"
#include "nvld/support/Checked.h"
#include <algorithm>
#include <set>
namespace nvld {
namespace {
Failure bad(const std::string &message) {
  return fail("NOVA-L-LAYOUT", message, FailureClass::Input, Phase::Layout);
}
Result<uint64_t> sum(uint64_t a, uint64_t b) {
  auto result = checkedAdd(a, b);
  if (!result)
    return bad("image coordinate overflow");
  return result;
}
Result<uint64_t> aligned(uint64_t value, uint64_t alignment) {
  auto result = alignUp(value, alignment);
  if (!result)
    return bad("image alignment overflow");
  return result;
}
class Layouter {
  const ResourcePlan &resources_;
  const algorithms::ScanOptions &options_;
  const TaskExecutor &executor_;
  const ChunkOrder &requested_;
  ImageLayout image_;
  ChunkOrder order_;
  uint64_t file_ = 0, va_ = imageBase;
  bool rx_ = false, rw_ = false, relro_ = false, notes_ = false, properties_ = false, tls_ = false;
  uint64_t tlsAlignment_ = 1;
  Result<void> prepare() {
    image_.sections.resize(resources_.sections.size());
    image_.chunks.resize(resources_.chunks.size());
    for (const auto &section : resources_.sections) {
      image_.order.push_back(section.id);
      order_[section.id] = section.chunks;
      rx_ |= section.segment == SegmentClass::Executable;
      rw_ |=
          section.segment != SegmentClass::ReadOnly && section.segment != SegmentClass::Executable;
      relro_ |= section.segment == SegmentClass::Relro;
      notes_ |= section.type == elf::note;
      properties_ |= section.name == ".note.gnu.property";
      if (section.segment == SegmentClass::TlsData || section.segment == SegmentClass::TlsBss) {
        tls_ = true;
        tlsAlignment_ = std::max(tlsAlignment_, section.alignment);
      }
    }
    std::stable_sort(image_.order.begin(), image_.order.end(), [&](auto a, auto b) {
      const auto &x = resources_.section(a), &y = resources_.section(b);
      if (x.rank != y.rank)
        return x.rank < y.rank;
      if (x.name != y.name)
        return x.name < y.name;
      if (x.type != y.type)
        return x.type < y.type;
      return x.flags < y.flags;
    });
    for (const auto &entry : requested_) {
      if (entry.first.index >= resources_.sections.size())
        return bad("unknown output section in requested order");
      const auto &original = resources_.section(entry.first).chunks;
      if (original.size() != entry.second.size())
        return bad("requested order changes chunk count");
      auto a = original, b = entry.second;
      std::sort(a.begin(), a.end());
      std::sort(b.begin(), b.end());
      if (a != b)
        return bad("requested order is not a permutation");
      for (size_t i = 0; i < original.size(); ++i)
        if (!resources_.chunk(original[i]).orderable && original[i] != entry.second[i])
          return bad("requested order moves a fixed chunk");
      order_[entry.first] = entry.second;
    }
    // Metadata with SHF_LINK_ORDER follows its associated target's logical order.
    std::map<ChunkId, uint64_t> ordinal;
    uint64_t next = 0;
    for (auto id : image_.order)
      for (auto chunk : order_[id])
        ordinal[chunk] = next++;
    for (auto id : image_.order) {
      auto &chunks = order_[id];
      std::vector<size_t> slots;
      std::vector<ChunkId> associated;
      for (size_t i = 0; i < chunks.size(); ++i) {
        const auto &chunk = resources_.chunk(chunks[i]);
        if (!chunk.input)
          continue;
        const auto &s = resources_.resolution()
                            .objects[chunk.input->object.index]
                            .object->sections[chunk.input->section];
        if (s.flags & elf::linkOrder) {
          slots.push_back(i);
          associated.push_back(chunks[i]);
        }
      }
      auto targetOrdinal = [&](ChunkId chunk) {
        auto ref = *resources_.chunk(chunk).input;
        const auto &s =
            resources_.resolution().objects[ref.object.index].object->sections[ref.section];
        return ordinal.at(resources_.inputs.at({ref.object, s.link})[0]);
      };
      std::stable_sort(associated.begin(), associated.end(),
                       [&](auto a, auto b) { return targetOrdinal(a) < targetOrdinal(b); });
      for (size_t i = 0; i < slots.size(); ++i)
        chunks[slots[i]] = associated[i];
    }
    size_t count = 3 + (rx_ ? 1 : 0) + (rw_ ? 1 : 0) + (relro_ ? 1 : 0) + (notes_ ? 1 : 0) +
                   (properties_ ? 1 : 0) + (tls_ ? 1 : 0) + (resources_.ehHeader ? 1 : 0);
    if (count > UINT16_MAX)
      return bad("too many program headers");
    image_.headerSize = 64 + count * 56;
    file_ = image_.headerSize;
    va_ = imageBase + file_;
    image_.segments.push_back({ph::phdr, 4, 64, imageBase + 64, count * 56, count * 56, 8});
    return {};
  }
  void metrics(const algorithms::ScanMetrics &m) {
    image_.scan.eligible += m.eligible;
    image_.scan.scanned += m.scanned;
    image_.scan.fallback += m.fallback;
    image_.scan.blocks += m.blocks;
    image_.scan.scratchBytes = std::max(image_.scan.scratchBytes, m.scratchBytes);
    image_.scan.reduceNanos += m.reduceNanos;
    image_.scan.prefixNanos += m.prefixNanos;
    image_.scan.fillNanos += m.fillNanos;
    if (!m.fallbackReason.empty())
      image_.scan.fallbackReason = m.fallbackReason;
  }
  Result<void> section(OutputSectionId id) {
    const auto &section = resources_.section(id);
    uint64_t alignment = section.alignment;
    bool startsTls =
        (section.segment == SegmentClass::TlsData || section.segment == SegmentClass::TlsBss) &&
        !image_.tls;
    if (startsTls)
      alignment = std::max(alignment, tlsAlignment_);
    auto address = aligned(va_, alignment);
    if (!address)
      return address.error();
    uint64_t padding = address.value() - va_;
    va_ = address.value();
    image_.paddingBytes += padding;
    if (section.type != elf::nobits) {
      auto end = sum(file_, padding);
      if (!end)
        return end.error();
      file_ = end.value();
    }
    if (startsTls) {
      auto templateFile = aligned(file_, tlsAlignment_);
      if (!templateFile)
        return templateFile.error();
      image_.tls = TlsPlacement{{va_}, {templateFile.value()}, 0, 0, 0, tlsAlignment_};
    }
    auto &placement = image_.sections[id.index];
    placement.id = id;
    placement.address = {va_};
    placement.file = {file_};
    uint64_t cursor = 0;
    const auto &chunks = order_.at(id);
    size_t begin = 0;
    while (begin < chunks.size()) {
      bool barrier = resources_.chunk(chunks[begin]).barrier;
      size_t end = begin + 1;
      if (!barrier)
        while (end < chunks.size() && !resources_.chunk(chunks[end]).barrier)
          ++end;
      algorithms::LayoutRun run;
      run.output = id;
      run.initialOffset = cursor;
      for (size_t i = begin; i < end; ++i) {
        const auto &chunk = resources_.chunk(chunks[i]);
        run.items.push_back({{chunks[i].index}, chunk.alignment, chunk.size});
      }
      auto positions = barrier ? algorithms::sequentialRun(run, options_.cancellation)
                               : algorithms::scanRun(run, options_, executor_);
      if (!positions)
        return positions.error();
      if (!barrier)
        metrics(positions.value().metrics);
      for (size_t i = begin; i < end; ++i) {
        auto chunkId = chunks[i];
        const auto &chunk = resources_.chunk(chunkId);
        uint64_t offset = positions.value().inputOffsets[i - begin];
        auto va = sum(placement.address.value, offset), file = sum(placement.file.value, offset);
        if (!va || !file)
          return bad("chunk coordinate overflow");
        ChunkPlacement cp{id, {offset}, {va.value()}, {}, {}};
        if (section.type != elf::nobits)
          cp.file = FileOffset{file.value()};
        if (section.flags & elf::tls)
          cp.tls = TlsOffset{va.value() - image_.tls->address.value};
        image_.chunks[chunkId.index] = cp;
        image_.paddingBytes += offset - cursor;
        cursor = offset + chunk.size;
      }
      cursor = positions.value().endOffset;
      begin = end;
    }
    placement.size = cursor;
    auto end = sum(va_, cursor);
    if (!end)
      return end.error();
    va_ = end.value();
    if (section.type != elf::nobits) {
      end = sum(file_, cursor);
      if (!end)
        return end.error();
      file_ = end.value();
    }
    if (section.flags & elf::tls) {
      image_.tls->memorySize = va_ - image_.tls->address.value;
      if (section.type != elf::nobits)
        image_.tls->fileSize = file_ - image_.tls->file.value;
    }
    return {};
  }
  Result<void> load(uint32_t flags, const std::vector<OutputSectionId> &sections, bool first) {
    uint64_t alignment = pageSize;
    for (auto id : sections)
      alignment = std::max(alignment, resources_.section(id).alignment);
    if (first && imageBase % alignment)
      return bad("first LOAD alignment is incompatible with fixed image base");
    uint64_t startFile = 0, startVa = imageBase;
    if (!first) {
      auto file = aligned(file_, alignment), va = aligned(va_, alignment);
      if (!file || !va)
        return bad("LOAD alignment overflow");
      image_.paddingBytes += file.value() - file_;
      file_ = file.value();
      va_ = va.value();
      startFile = file_;
      startVa = va_;
    }
    uint64_t relroEnd = 0;
    bool hadRelro = false, nobits = false;
    for (auto id : sections) {
      const auto &recipe = resources_.section(id);
      if (hadRelro && recipe.segment != SegmentClass::Relro && !relroEnd) {
        auto end = aligned(va_, pageSize);
        if (!end)
          return end.error();
        uint64_t padding = end.value() - va_;
        va_ = end.value();
        auto file = sum(file_, padding);
        if (!file)
          return file.error();
        file_ = file.value();
        image_.paddingBytes += padding;
        relroEnd = va_;
      }
      if (nobits && recipe.type != elf::nobits)
        return bad("file-backed section follows NOBITS in LOAD");
      nobits |= recipe.type == elf::nobits;
      hadRelro |= recipe.segment == SegmentClass::Relro;
      auto done = section(id);
      if (!done)
        return done;
    }
    if (hadRelro && !relroEnd) {
      auto end = aligned(va_, pageSize);
      if (!end)
        return end.error();
      auto file = sum(file_, end.value() - va_);
      if (!file)
        return file.error();
      image_.paddingBytes += end.value() - va_;
      file_ = file.value();
      va_ = end.value();
      relroEnd = va_;
    }
    image_.segments.push_back(
        {ph::load, flags, startFile, startVa, file_ - startFile, va_ - startVa, alignment});
    if (relroEnd)
      image_.segments.push_back(
          {ph::gnuRelro, 4, startFile, startVa, relroEnd - startVa, relroEnd - startVa, 1});
    return {};
  }
  Result<void> maps() {
    for (const auto &entry : resources_.inputs) {
      const auto &object = *resources_.resolution().objects[entry.first.object.index].object;
      const auto &section = object.sections[entry.first.section];
      bool eh = section.name == ".eh_frame";
      auto location = [&](ChunkId id) {
        const auto &c = image_.chunk(id);
        return MappedLocation{c.output, c.offset, c.address, c.file, c.tls};
      };
      Result<void> added;
      if (!eh) {
        if (entry.second.size() != 1)
          return bad("ordinary section split unexpectedly");
        added = image_.addresses.addAffine(entry.first, section.size, location(entry.second[0]));
      } else {
        std::vector<MappingRange> ranges;
        for (auto id : entry.second) {
          const auto &c = resources_.chunk(id);
          ranges.push_back({c.inputOffset, c.inputSize, location(id)});
        }
        added = image_.addresses.addRewritten(entry.first, section.size, std::move(ranges));
      }
      if (!added)
        return added;
    }
    return image_.addresses.freeze();
  }

public:
  Layouter(const ResourcePlan &resources, const algorithms::ScanOptions &options,
           const TaskExecutor &executor, const ChunkOrder &order)
      : resources_(resources), options_(options), executor_(executor), requested_(order) {}
  Result<ImageLayout> run() {
    auto prepared = prepare();
    if (!prepared)
      return prepared.error();
    std::vector<OutputSectionId> ro, rx, rw;
    uint32_t index = 1;
    for (auto id : image_.order) {
      image_.sections[id.index].elfIndex = index++;
      auto segment = resources_.section(id).segment;
      (segment == SegmentClass::ReadOnly     ? ro
       : segment == SegmentClass::Executable ? rx
                                             : rw)
          .push_back(id);
    }
    auto done = load(4, ro, true);
    if (!done)
      return done.error();
    if (rx_) {
      done = load(5, rx, false);
      if (!done)
        return done.error();
    }
    if (rw_) {
      done = load(6, rw, false);
      if (!done)
        return done.error();
    }
    image_.segments.push_back({ph::gnuStack, 6, 0, 0, 0, 0, 16});
    if (image_.tls) {
      auto &tls = *image_.tls;
      auto block = aligned(tls.memorySize, tls.alignment);
      if (!block)
        return block.error();
      tls.blockSize = block.value();
      if (tls.blockSize > INT64_MAX)
        return bad("TLS block exceeds signed TP-relative range");
      image_.segments.push_back({ph::tls, 4, tls.file.value, tls.address.value, tls.fileSize,
                                 tls.memorySize, tls.alignment});
    }
    if (resources_.ehHeader) {
      const auto &s = image_.section(*resources_.ehHeader);
      image_.segments.push_back(
          {ph::gnuEhFrame, 4, s.file.value, s.address.value, s.size, s.size, 4});
    }
    if (notes_) {
      uint64_t firstFile = UINT64_MAX, firstVa = 0, end = 0;
      for (auto id : ro)
        if (resources_.section(id).type == elf::note) {
          const auto &s = image_.section(id);
          if (s.file.value < firstFile) {
            firstFile = s.file.value;
            firstVa = s.address.value;
          }
          end = std::max(end, s.file.value + s.size);
        }
      image_.segments.push_back(
          {ph::note, 4, firstFile, firstVa, end - firstFile, end - firstFile, 4});
    }
    if (properties_)
      for (auto id : ro)
        if (resources_.section(id).name == ".note.gnu.property") {
          const auto &s = image_.section(id);
          image_.segments.push_back(
              {ph::gnuProperty, 4, s.file.value, s.address.value, s.size, s.size, 8});
        }
    if (64 + image_.segments.size() * 56 != image_.headerSize)
      return bad("program header count changed during layout");
    image_.loadFileEnd = file_;
    image_.memoryEnd = va_;
    done = maps();
    if (!done)
      return done.error();
    return std::move(image_);
  }
};
} // namespace
Result<ImageLayout> layoutImage(const ResourcePlan &resources,
                                const algorithms::ScanOptions &options,
                                const TaskExecutor &executor, const ChunkOrder &order) {
  return Layouter(resources, options, executor, order).run();
}
} // namespace nvld
