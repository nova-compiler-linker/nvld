#include "../Test.h"
#include "nvld/driver/Reports.h"
using namespace nvld;
void run(const char *path) {
  InputStore store;
  InputGraph graph;
  auto file = readFile(path);
  CHECK(file);
  auto snapshot = store.adopt(std::move(file.value()));
  CHECK(snapshot);
  graph.occurrences.push_back({{0}, snapshot.value(), InputKind::Object, InputRole::Native});
  graph.nodes.push_back({false, {{0}}});
  auto resolved = resolveInputs(store, graph);
  CHECK(resolved);
  auto checked = nova::validateRawElfForTesting(std::move(resolved.value()));
  CHECK(checked);
  TargetDescriptor target;
  target.minimumOs = parseSemVer("5.0.0").value();
  auto plan = planResources(std::move(checked.value()), target);
  if (!plan)
    throw std::runtime_error(plan.error().diagnostics[0].message);
  CHECK(plan.value().got && plan.value().iplt && plan.value().ehFrame && plan.value().ehHeader);
  CHECK(plan.value().ifuncs.size() == 1);
  CHECK(plan.value().slots.size() == 2);
  CHECK(plan.value().common.size() == 1);
  CHECK(plan.value().eh.size() == 2);
  bool tls = false, arrays = false;
  for (const auto &section : plan.value().sections) {
    if (section.name == ".tbss")
      tls = true;
    if (section.name == ".init_array") {
      arrays = true;
      CHECK(section.chunks.size() == 2);
      CHECK(plan.value().chunk(section.chunks[0]).priority == 100);
      CHECK(plan.value().chunk(section.chunks[1]).priority == 200);
    }
    for (auto id : section.chunks) {
      auto bytes = chunkBytes(plan.value(), plan.value().chunk(id));
      CHECK(bytes);
      CHECK(bytes.value().size() ==
            (section.type == elf::nobits ? 0 : plan.value().chunk(id).size));
    }
  }
  CHECK(tls && arrays);
  algorithms::ScanOptions options;
  options.mode = algorithms::ScanOptions::Mode::Off;
  auto sequential = layoutImage(plan.value(), options, TaskExecutor(1));
  CHECK(sequential);
  options.mode = algorithms::ScanOptions::Mode::On;
  options.blockSize = 1;
  auto scanned = layoutImage(plan.value(), options, TaskExecutor(4));
  CHECK(scanned);
  CHECK(scanned.value().tls && scanned.value().tls->blockSize >= 8);
  CHECK(scanned.value().scan.scanned > 0);
  CHECK(scanned.value().sections.size() == sequential.value().sections.size());
  for (size_t i = 0; i < scanned.value().chunks.size(); ++i) {
    CHECK(scanned.value().chunks[i].address.value == sequential.value().chunks[i].address.value);
    CHECK(scanned.value().chunks[i].offset.value == sequential.value().chunks[i].offset.value);
  }
  CHECK(scanned.value().loadFileEnd == sequential.value().loadFileEnd);
  SymbolValues symbols(plan.value(), scanned.value());
  CHECK(symbols.entry());
  auto table = buildStaticSymbols(plan.value(), scanned.value());
  CHECK(table);
  CHECK(table.value().entries.size() == table.value().symbols.size() * 24);
  bool sawTls = false, sawIfunc = false;
  for (const auto &symbol : table.value().symbols) {
    if (symbol.name == "tlsvalue") {
      sawTls = true;
      CHECK(symbol.value.tls);
      CHECK(symbol.value.value == 0);
      CHECK(symbol.value.tpOffset < 0);
    }
    if (symbol.name == "dispatch") {
      sawIfunc = true;
      auto id = plan.value().resolution().symbols.find("dispatch");
      CHECK(id);
      auto canonical = symbols.get(SymbolKey{true, 0, id->index});
      CHECK(canonical);
      CHECK(canonical.value().value != symbol.value.value);
    }
  }
  CHECK(sawTls && sawIfunc);
  auto patches = planFixups(plan.value(), scanned.value(), scanned.value().loadFileEnd);
  if (!patches)
    throw std::runtime_error(patches.error().diagnostics[0].message);
  CHECK(patches.value().patches().size() > 10);
  auto artifact = buildImage(plan.value(), scanned.value());
  if (!artifact)
    throw std::runtime_error(artifact.error().diagnostics[0].message);
  auto baseline = buildImage(plan.value(), sequential.value());
  CHECK(baseline);
  CHECK(artifact.value().bytes == baseline.value().bytes);
  auto output = std::filesystem::path(path).parent_path() / "nvld-output";
  auto published = publishImage(plan.value(), scanned.value(), artifact.value(), store, output);
  CHECK(published);
  auto reread = readFile(output);
  CHECK(reread && reread.value().digest == artifact.value().digest);
  CHECK(!publishImage(plan.value(), scanned.value(), artifact.value(), store, path));
  CHECK(!buildImage(plan.value(), scanned.value(), 64));
  auto map = buildLinkMap(plan.value(), scanned.value(), artifact.value(), store);
  CHECK(map && canonicalJson(map.value()));
  auto why = explainSymbol("dispatch", plan.value(), scanned.value(), store);
  CHECK(why && why.value().get("canonical"));
  CHECK(!explainSymbol("absent", plan.value(), scanned.value(), store));
  auto mapPath = output.parent_path() / "map.json";
  CHECK(saveJsonArtifact(mapPath, map.value(), output, store));
  CHECK(!verifyAuxiliaryPaths({mapPath, mapPath}, output, store));
  CHECK(!saveJsonArtifact(path, map.value(), output, store));
  TraceRecorder trace;
  {
    TraceRecorder::Scope timing(trace, Phase::Layout);
  }
  CHECK(trace.timings().size() == 1 && trace.json().array().size() == 1);
  CHECK(scanned.value().segments.size() == sequential.value().segments.size());
  for (const auto &segment : scanned.value().segments) {
    CHECK(segment.memorySize >= segment.fileSize);
    if (segment.type == ph::load) {
      CHECK(segment.address % segment.alignment == segment.fileOffset % segment.alignment);
      CHECK((segment.flags & 3) != 3);
    }
  }
}
int main(int argc, char **argv) {
  try {
    CHECK(argc == 2);
    run(argv[1]);
    std::cout << "passed\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
