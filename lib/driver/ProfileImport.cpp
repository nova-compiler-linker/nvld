#include "nvld/driver/ProfileImport.h"
#include <algorithm>
#include <set>
namespace nvld {
namespace {
Json number(uint64_t value) {
  if (value > uint64_t(Json::maxInteger))
    return Json(cache::unsignedHex(value));
  return Json(static_cast<int64_t>(value));
}
Failure bad(const std::string &message) {
  return fail("NOVA-L-PROFILE-IMPORT", message, FailureClass::Input, Phase::Order);
}
Result<uint64_t> nonnegative(const Json &value, std::string_view key) {
  auto number = jsonInteger(value, key);
  if (!number || number.value() < 0)
    return bad("expected non-negative integer " + std::string(key));
  return static_cast<uint64_t>(number.value());
}
Result<uint64_t> hex(const Json &value, std::string_view key) {
  auto text = jsonString(value, key);
  if (!text)
    return bad("expected u64 string " + std::string(key));
  return cache::parseUnsignedHex(text.value());
}
Result<const Json::Array *> array(const Json &value, std::string_view key) {
  auto row = value.get(key);
  if (!row || !row->isArray())
    return bad("expected array " + std::string(key));
  return &row->array();
}
struct Object {
  std::string key, digest;
  Json::Array sections;
};
struct Interval {
  uint64_t begin = 0, end = 0, inputOffset = 0;
  size_t object = 0;
  uint32_t section = 0;
  bool code = false, orderable = false;
};
struct AccessKey {
  size_t object;
  uint32_t section;
  bool code;
  bool operator<(const AccessKey &other) const {
    if (object != other.object)
      return object < other.object;
    if (section != other.section)
      return section < other.section;
    return code < other.code;
  }
};
class Importer {
  const Json &map_, &samples_;
  std::vector<Object> objects_;
  std::vector<Interval> intervals_;
  ImportedProfile result_;
  Result<void> map() {
    auto schema = nonnegative(map_, "schema");
    auto target = jsonString(map_, "target");
    auto objects = array(map_, "objects");
    auto image = map_.get("image");
    if (!schema || schema.value() != 1 || !target || target.value() != targetTriple || !objects ||
        !image)
      return bad("unsupported link map");
    auto actual = jsonString(*image, "digest"), expected = jsonString(samples_, "image-digest");
    if (!actual || !expected || !parseDigest(actual.value()) || actual.value() != expected.value())
      return bad("samples do not match link map image digest");
    std::set<std::string> keys;
    for (const auto &object : *objects.value()) {
      auto key = jsonString(object, "key"), digest = jsonString(object, "digest");
      auto sections = array(object, "sections");
      if (!key || !digest || !sections || !parseDigest(digest.value()) ||
          !keys.insert(key.value()).second)
        return bad("invalid map object identity");
      Object out{key.value(), digest.value(), {}};
      size_t objectIndex = objects_.size();
      std::set<uint64_t> indices;
      for (const auto &section : *sections.value()) {
        auto index = nonnegative(section, "elf-index"), size = hex(section, "size"),
             alignment = hex(section, "alignment"), flags = hex(section, "flags"),
             type = nonnegative(section, "type");
        auto name = jsonString(section, "name");
        auto kept = section.get("kept");
        auto placements = array(section, "placements");
        if (!index || !index.value() || index.value() >= UINT32_MAX || !size ||
            size.value() > uint64_t(Json::maxInteger) || !alignment ||
            !isPowerOfTwo(alignment.value()) || alignment.value() > uint64_t(Json::maxInteger) ||
            !flags || !type || !name || !kept || !kept->isBool() || !placements ||
            !indices.insert(index.value()).second)
          return bad("invalid map section");
        out.sections.emplace_back(Json::Object{{"elf-index", number(index.value())},
                                               {"size", number(size.value())},
                                               {"alignment", number(alignment.value())}});
        if (!kept->boolean() || type.value() != elf::progbits || !(flags.value() & elf::alloc) ||
            (flags.value() & (elf::write | elf::tls)) || name.value() == ".eh_frame" ||
            name.value() == ".eh_frame_hdr")
          continue;
        for (const auto &placement : *placements.value()) {
          auto address = hex(placement, "address"), offset = hex(placement, "input-offset"),
               inputSize = hex(placement, "input-size"), outputSize = hex(placement, "size");
          auto orderable = placement.get("orderable");
          if (!address || !offset || !inputSize || !outputSize || !orderable ||
              !orderable->isBool() || inputSize.value() != outputSize.value() ||
              !containsRange(size.value(), offset.value(), inputSize.value()))
            return bad("map placement is not an affine input interval");
          auto end = checkedAdd(address.value(), inputSize.value());
          if (!end)
            return bad("map interval overflows");
          if (inputSize.value())
            intervals_.push_back({address.value(), end.value(), offset.value(), objectIndex,
                                  static_cast<uint32_t>(index.value()),
                                  bool(flags.value() & elf::exec), orderable->boolean()});
        }
      }
      objects_.push_back(std::move(out));
    }
    std::sort(intervals_.begin(), intervals_.end(),
              [](const auto &a, const auto &b) { return a.begin < b.begin; });
    uint64_t end = 0;
    for (const auto &interval : intervals_) {
      if (interval.begin < end)
        return bad("map contains ambiguous overlapping input intervals");
      end = interval.end;
    }
    return {};
  }
  Result<Json::Array> phases() {
    auto rows = array(samples_, "phases");
    if (!rows || rows.value()->empty() || rows.value()->size() > 4096)
      return bad("invalid phase count");
    Json::Array phases;
    std::set<std::string> phaseIds;
    for (const auto &phase : *rows.value()) {
      auto fields = rejectUnknownKeys(phase, {"id", "weight", "page-budget", "samples"});
      auto id = jsonString(phase, "id");
      auto weight = nonnegative(phase, "weight"), budget = nonnegative(phase, "page-budget");
      auto samples = array(phase, "samples");
      if (!fields || !id || id.value().empty() || !phaseIds.insert(id.value()).second || !weight ||
          !weight.value() || !budget || !samples || samples.value()->size() > 1000000 ||
          result_.statistics.samples + samples.value()->size() > 4000000)
        return bad("invalid phase or sample budget");
      std::map<AccessKey, std::vector<std::pair<uint64_t, uint64_t>>> accesses;
      for (const auto &sample : *samples.value()) {
        fields = rejectUnknownKeys(sample, {"address", "length", "kind"});
        auto address = hex(sample, "address");
        auto length = nonnegative(sample, "length");
        auto kind = jsonString(sample, "kind");
        if (!fields || !address || !length || !kind ||
            (kind.value() != "code" && kind.value() != "readonly"))
          return bad("invalid address sample");
        auto end = checkedAdd(address.value(), length.value());
        if (!end)
          return bad("sample address overflows");
        ++result_.statistics.samples;
        uint64_t mapped = 0;
        bool orderable = false;
        auto interval =
            std::lower_bound(intervals_.begin(), intervals_.end(), address.value(),
                             [](const auto &entry, uint64_t point) { return entry.end <= point; });
        for (; interval != intervals_.end() && interval->begin < end.value(); ++interval) {
          uint64_t begin = std::max(interval->begin, address.value()),
                   last = std::min(interval->end, end.value());
          if (begin >= last)
            continue;
          if (interval->code != (kind.value() == "code"))
            return bad("sample kind disagrees with mapped permissions");
          uint64_t offset = interval->inputOffset + begin - interval->begin;
          accesses[{interval->object, interval->section, interval->code}].emplace_back(
              offset, offset + last - begin);
          mapped += last - begin;
          orderable |= interval->orderable;
        }
        if (mapped)
          ++result_.statistics.mappedSamples;
        if (mapped < length.value())
          ++result_.statistics.unmappedSamples;
        if (orderable)
          ++result_.statistics.orderableSamples;
        auto total = checkedAdd(result_.statistics.mappedBytes, mapped);
        if (!total)
          return bad("mapped sample byte count overflows");
        result_.statistics.mappedBytes = total.value();
        total = checkedAdd(result_.statistics.unmappedBytes, length.value() - mapped);
        if (!total)
          return bad("unmapped byte count overflows");
        result_.statistics.unmappedBytes = total.value();
      }
      Json::Array output;
      for (auto &entry : accesses) {
        auto &ranges = entry.second;
        std::sort(ranges.begin(), ranges.end());
        uint64_t begin = 0, end = 0;
        bool active = false;
        auto flush = [&]() {
          if (!active)
            return;
          output.emplace_back(Json::Object{{"object", Json(objects_[entry.first.object].key)},
                                           {"section", number(entry.first.section)},
                                           {"offset", number(begin)},
                                           {"length", number(end - begin)},
                                           {"kind", Json(entry.first.code ? "code" : "readonly")}});
          ++result_.statistics.outputIntervals;
        };
        for (auto range : ranges) {
          if (!active || range.first > end) {
            flush();
            begin = range.first;
            end = range.second;
            active = true;
          } else
            end = std::max(end, range.second);
        }
        flush();
      }
      phases.emplace_back(Json::Object{{"id", Json(id.value())},
                                       {"weight", number(weight.value())},
                                       {"page-budget", number(budget.value())},
                                       {"accesses", Json(std::move(output))}});
    }
    if (!result_.statistics.orderableSamples)
      return bad("no mapped sample belongs to an orderable input chunk");
    return phases;
  }

public:
  Importer(const Json &map, const Json &samples) : map_(map), samples_(samples) {}
  Result<ImportedProfile> run() {
    auto fields = rejectUnknownKeys(samples_, {"schema", "target", "image-digest", "phases"});
    auto schema = nonnegative(samples_, "schema");
    auto target = jsonString(samples_, "target");
    if (!fields || !schema || schema.value() != 1 || !target || target.value() != targetTriple)
      return bad("unsupported sample format");
    auto parsed = map();
    if (!parsed)
      return parsed.error();
    auto mapped = phases();
    if (!mapped)
      return mapped.error();
    Json::Array objects;
    for (auto &object : objects_)
      objects.emplace_back(Json::Object{{"key", Json(object.key)},
                                        {"digest", Json(object.digest)},
                                        {"sections", Json(std::move(object.sections))}});
    result_.profile = Json(Json::Object{{"schema", number(1)},
                                        {"target", Json(targetTriple)},
                                        {"page-size", number(pageSize)},
                                        {"objects", Json(std::move(objects))},
                                        {"phases", Json(std::move(mapped.value()))}});
    return std::move(result_);
  }
};
} // namespace
Json ProfileImportStatistics::json() const {
  return Json(Json::Object{{"samples", number(samples)},
                           {"mapped-samples", number(mappedSamples)},
                           {"unmapped-samples", number(unmappedSamples)},
                           {"mapped-bytes", number(mappedBytes)},
                           {"unmapped-bytes", number(unmappedBytes)},
                           {"output-intervals", number(outputIntervals)},
                           {"orderable-samples", number(orderableSamples)}});
}
Result<ImportedProfile> importStartupSamples(const Json &linkMap, const Json &samples) {
  return Importer(linkMap, samples).run();
}
} // namespace nvld
