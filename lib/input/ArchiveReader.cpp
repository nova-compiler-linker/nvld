#include "nvld/input/Archive.h"
#include <algorithm>
#include <optional>
namespace nvld {
namespace {
Failure archiveError(std::string message, uint64_t offset = 0) {
  auto e = fail("NOVA-L-ARCHIVE", std::move(message));
  e.diagnostics[0].origin.offset = offset;
  return e;
}
std::string_view trim(std::string_view s) {
  while (!s.empty() && s.back() == ' ')
    s.remove_suffix(1);
  return s;
}
Result<uint64_t> decimal(std::string_view text) {
  text = trim(text);
  if (text.empty())
    return archiveError("empty archive numeric field");
  uint64_t value = 0;
  for (char c : text) {
    if (c < '0' || c > '9')
      return archiveError("invalid archive numeric field");
    unsigned digit = static_cast<unsigned>(c - '0');
    if (value > (UINT64_MAX - digit) / 10)
      return archiveError("archive numeric overflow");
    value = value * 10 + digit;
  }
  return value;
}
} // namespace
const std::vector<uint32_t> &ArchiveIndex::candidates(std::string_view name) const {
  static const std::vector<uint32_t> empty;
  auto found = symbols.find(std::string(name));
  return found == symbols.end() ? empty : found->second;
}
Result<Bytes> ArchiveIndex::memberData(uint32_t ordinal) const {
  if (ordinal >= members.size())
    return archiveError("archive member out of range");
  const auto &m = members[ordinal];
  return bytes.slice(m.contentOffset, m.size);
}
Result<ArchiveIndex> readArchive(Bytes bytes) {
  if (bytes.text().substr(0, 8) == "!<thin>\n")
    return archiveError("thin archives are unsupported");
  if (bytes.text().substr(0, 8) != "!<arch>\n")
    return archiveError("not a GNU/SysV archive");
  ArchiveIndex result;
  result.bytes = bytes;
  std::optional<Bytes> index, longNames;
  bool wide = false;
  std::vector<std::string> rawNames;
  std::map<uint64_t, uint32_t> headerToMember;
  for (uint64_t pos = 8; pos < bytes.size();) {
    auto header = bytes.slice(pos, 60);
    if (!header)
      return archiveError("truncated archive member header", pos);
    auto h = header.value().text();
    if (h.substr(58, 2) != "`\n")
      return archiveError("invalid archive member trailer", pos);
    auto size = decimal(h.substr(48, 10));
    if (!size)
      return size.error();
    auto data = bytes.slice(pos + 60, size.value());
    if (!data)
      return archiveError("archive member exceeds input", pos);
    std::string name(trim(h.substr(0, 16)));
    if (name.empty())
      return archiveError("empty archive member name", pos);
    if (name == "/" || name == "/SYM64/") {
      if (index)
        return archiveError("duplicate archive symbol index", pos);
      index = data.value();
      wide = name == "/SYM64/";
    } else if (name == "//") {
      if (longNames)
        return archiveError("duplicate long filename table", pos);
      longNames = data.value();
    } else {
      if (name.rfind("#1/", 0) == 0 || name.rfind("__.SYMDEF", 0) == 0)
        return archiveError("BSD archive format is unsupported", pos);
      auto ordinal = checkedIndex(result.members.size());
      if (!ordinal)
        return ordinal.error();
      headerToMember[pos] = ordinal.value();
      result.members.push_back({{}, ordinal.value(), pos, pos + 60, size.value()});
      rawNames.push_back(name);
    }
    uint64_t next = pos + 60 + size.value();
    if (next & 1) {
      if (next >= bytes.size() || bytes[static_cast<size_t>(next)] != '\n')
        return archiveError("missing archive alignment byte", next);
      ++next;
    }
    pos = next;
  }
  std::map<uint64_t, std::string> names;
  if (longNames) {
    auto text = longNames->text();
    size_t pos = 0;
    while (pos < text.size()) {
      if ((pos & 1) && pos + 1 == text.size() && text[pos] == '\n')
        break;
      auto end = text.find("/\n", pos);
      if (end == std::string_view::npos)
        return archiveError("unterminated GNU long filename");
      if (end == pos || text.substr(pos, end - pos).find('\0') != std::string_view::npos)
        return archiveError("invalid long filename");
      names[pos] = std::string(text.substr(pos, end - pos));
      pos = end + 2;
    }
  }
  for (size_t i = 0; i < result.members.size(); ++i) {
    std::string_view raw = rawNames[i];
    if (raw.front() == '/') {
      auto offset = decimal(raw.substr(1));
      if (!offset)
        return offset.error();
      auto found = names.find(offset.value());
      if (found == names.end())
        return archiveError("invalid long filename offset", result.members[i].headerOffset);
      result.members[i].name = found->second;
    } else {
      if (raw.back() != '/')
        return archiveError("GNU member name lacks trailing slash", result.members[i].headerOffset);
      raw.remove_suffix(1);
      if (raw.empty() || raw.find('\0') != std::string_view::npos)
        return archiveError("invalid short member name");
      result.members[i].name = std::string(raw);
    }
  }
  if (!index) {
    if (!result.members.empty())
      return archiveError("archive lacks symbol index; rebuild with ar rcs");
    return result;
  }
  unsigned width = wide ? 8 : 4;
  auto count = index->integer(0, width, false);
  if (!count)
    return archiveError("truncated archive index count");
  if (count.value() >= UINT32_MAX)
    return archiveError("archive index exceeds domain capacity");
  auto offsetsSize = checkedMultiply(count.value(), width);
  if (!offsetsSize)
    return offsetsSize.error();
  auto namesOffset = checkedAdd(width, offsetsSize.value());
  if (!namesOffset || namesOffset.value() > index->size())
    return archiveError("truncated archive index offsets");
  uint64_t cursor = namesOffset.value();
  for (uint64_t i = 0; i < count.value(); ++i) {
    auto offset = index->integer(width + i * width, width, false);
    if (!offset)
      return offset.error();
    auto member = headerToMember.find(offset.value());
    if (member == headerToMember.end())
      return archiveError("symbol index does not point to a member header", offset.value());
    auto name = index->cString(cursor);
    if (!name || name.value().empty())
      return archiveError("invalid archive symbol name", cursor);
    cursor += name.value().size() + 1;
    result.symbols[std::string(name.value())].push_back(member->second);
  }
  for (; cursor < index->size(); ++cursor)
    if ((*index)[static_cast<size_t>(cursor)] != 0)
      return archiveError("unexpected bytes after archive symbol index", cursor);
  for (auto &item : result.symbols) {
    auto &members = item.second;
    std::sort(members.begin(), members.end());
    members.erase(std::unique(members.begin(), members.end()), members.end());
  }
  return result;
}
} // namespace nvld
