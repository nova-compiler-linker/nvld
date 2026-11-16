#pragma once
#include "nvld/cache/Replay.h"
inline void checkResolutionProperty(const uint8_t *data, size_t size, nvld::InputKind kind) {
  using namespace nvld;
  FileContents file;
  file.path = "/fuzz/input";
  file.identity = {1, 1};
  file.bytes.assign(data, data + size);
  file.digest = sha256(Bytes(file.bytes));
  InputStore store(1 << 20);
  auto snapshot = store.adopt(std::move(file));
  if (!snapshot)
    return;
  InputGraph graph;
  graph.occurrences.push_back({{0}, snapshot.value(), kind, InputRole::Native});
  graph.nodes.push_back({false, {{0}}});
  ResolutionOptions options;
  options.roots.clear();
  options.allowUnresolved = true;
  if (kind == InputKind::Archive) {
    auto archive = readArchive(Bytes(store.get(snapshot.value()).contents.bytes));
    if (!archive || archive.value().symbols.empty())
      return;
    options.roots.push_back(archive.value().symbols.begin()->first);
  }
  auto environment = cache::resolutionEnvironment(store, graph, options, Json("fuzzer"), "fuzzer");
  if (!environment)
    return;
  cache::CertificateRecorder observer(store, graph, environment.value(), "fuzzer");
  auto full = resolveInputs(store, graph, options, &observer);
  if (!full)
    return;
  auto certificate = observer.finish(full.value());
  if (!certificate)
    return;
  auto encoded = cache::encodeCertificate(certificate.value());
  if (!encoded)
    return;
  auto replay = cache::validateAndReplay(certificate.value(), store, graph, options,
                                         environment.value(), "fuzzer");
  if (!replay.link)
    __builtin_trap();
  auto a = canonicalJson(cache::finalBindings(*full.value().data)),
       b = canonicalJson(cache::finalBindings(*replay.link->data));
  if (!a || !b || a.value() != b.value())
    __builtin_trap();
}
