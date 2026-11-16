#pragma once
#include "nvld/algorithms/AlignScan.h"
#include "nvld/image/Resources.h"
namespace nvld {
inline constexpr uint64_t imageBase = 0x400000, pageSize = 4096;
namespace ph {
inline constexpr uint32_t load = 1, phdr = 6, note = 4, tls = 7, gnuEhFrame = 0x6474e550,
                          gnuStack = 0x6474e551, gnuRelro = 0x6474e552, gnuProperty = 0x6474e553;
}
struct SegmentPlacement {
  uint32_t type = 0, flags = 0;
  uint64_t fileOffset = 0, address = 0, fileSize = 0, memorySize = 0, alignment = 1;
};
struct OutputSectionPlacement {
  OutputSectionId id;
  uint32_t elfIndex = 0;
  VirtualAddress address;
  FileOffset file;
  uint64_t size = 0;
};
struct ChunkPlacement {
  OutputSectionId output;
  OutputOffset offset;
  VirtualAddress address;
  std::optional<FileOffset> file;
  std::optional<TlsOffset> tls;
};
struct TlsPlacement {
  VirtualAddress address;
  FileOffset file;
  uint64_t fileSize = 0, memorySize = 0, blockSize = 0, alignment = 1;
};
using ChunkOrder = std::map<OutputSectionId, std::vector<ChunkId>>;
struct ImageLayout {
  std::vector<OutputSectionId> order;
  std::vector<OutputSectionPlacement> sections;
  std::vector<ChunkPlacement> chunks;
  std::vector<SegmentPlacement> segments;
  AddressMap addresses;
  std::optional<TlsPlacement> tls;
  uint64_t headerSize = 0, loadFileEnd = 0, memoryEnd = 0, paddingBytes = 0;
  algorithms::ScanMetrics scan;
  const OutputSectionPlacement &section(OutputSectionId id) const { return sections.at(id.index); }
  const ChunkPlacement &chunk(ChunkId id) const { return chunks.at(id.index); }
};
Result<ImageLayout> layoutImage(const ResourcePlan &resources,
                                const algorithms::ScanOptions &options,
                                const TaskExecutor &executor, const ChunkOrder &order = {});
} // namespace nvld
