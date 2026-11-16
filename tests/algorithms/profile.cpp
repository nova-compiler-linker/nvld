#include "ProfileFixture.h"
using namespace nvld::algorithms;
void coupling() {
  const unsigned phases[8][4] = {{0, 2, 0, 2}, {2, 3, 1, 2}, {0, 3, 1, 3}, {2, 3, 0, 3},
                                 {1, 3, 0, 1}, {1, 3, 0, 2}, {2, 3, 0, 1}, {1, 3, 1, 3}};
  const unsigned orders[3][4] = {{0, 1, 2, 3}, {0, 2, 1, 3}, {0, 3, 1, 2}};
  StartupProfile profile;
  for (size_t p = 0; p < 8; ++p) {
    StartupPhase phase{std::to_string(p), 1, 3, {}};
    for (unsigned i = 0; i < 4; ++i)
      phase.accesses.push_back({{{0}, 1 + phases[p][i] + (i >= 2 ? 4u : 0u)}, 0, 2048, i < 2});
    profile.phases.push_back(std::move(phase));
  }
  auto cost = [&](size_t code, size_t data) {
    ImageLayout layout;
    for (unsigned kind = 0; kind < 2; ++kind)
      for (unsigned position = 0; position < 4; ++position) {
        auto symbol = orders[kind ? data : code][position];
        uint64_t base = kind ? 0x410000 : 0x401000;
        CHECK(layout.addresses.addAffine(
            {{0}, 1 + symbol + 4 * kind}, 2048,
            {{kind}, {position * 2048}, {base + position * 2048}, {}, {}}));
      }
    CHECK(layout.addresses.freeze());
    return scoreStartup(profile, layout, 0, 0, StartupOptions{});
  };
  auto independent = cost(1, 1), joint = cost(0, 1);
  CHECK(independent && joint);
  CHECK(independent.value().weightedPages == 24 && independent.value().objective == 27);
  CHECK(joint.value().weightedPages == 25 && joint.value().objective == 26);
}
void run(const char *path) {
  coupling();
  InputStore store;
  auto plan = resourceFixture(store, path);
  CHECK(plan);
  auto json = profileFor(plan.value());
  auto profile = parseStartupProfile(json, plan.value());
  CHECK(profile);
  CHECK(profile.value().accesses == 4 && profile.value().orderable == 4);
  StartupOptions options;
  options.candidateBudget = 256;
  auto ordered = orderStartup(plan.value(), profile.value(), options, TaskExecutor(4));
  if (!ordered)
    throw std::runtime_error(ordered.error().diagnostics[0].message);
  CHECK(ordered.value().improved);
  CancellationToken cancelled;
  cancelled.cancel();
  auto interrupted =
      orderStartup(plan.value(), profile.value(), options, TaskExecutor(1), &cancelled);
  CHECK(!interrupted && interrupted.error().category == FailureClass::Resource);
  CHECK(ordered.value().final.objective < ordered.value().baseline.objective);
  CHECK(ordered.value().evaluated <= options.candidateBudget);
  ScanOptions scan;
  scan.mode = ScanOptions::Mode::On;
  scan.blockSize = 1;
  auto layout = layoutImage(plan.value(), scan, TaskExecutor(2), ordered.value().order);
  CHECK(layout);
  auto artifact = buildImage(plan.value(), layout.value());
  CHECK(artifact);
  auto size = measureImageSize(plan.value(), layout.value());
  CHECK(size && size.value() == artifact.value().bytes.size());
  auto baseLayout = layoutImage(plan.value(), scan, TaskExecutor(1));
  CHECK(baseLayout);
  auto baseSize = measureImageSize(plan.value(), baseLayout.value());
  CHECK(baseSize);
  auto score =
      scoreStartup(profile.value(), layout.value(), baseSize.value(), size.value(), options);
  CHECK(score);
  CHECK(score.value().objective == ordered.value().final.objective);
  auto repeat = orderStartup(plan.value(), profile.value(), options, TaskExecutor(1));
  CHECK(repeat);
  CHECK(repeat.value().order == ordered.value().order);
  CHECK(repeat.value().evaluated == ordered.value().evaluated);
  CHECK(decimal(score.value().objective) != "0");
  options.candidateBudget = 1;
  auto noSearch = orderStartup(plan.value(), profile.value(), options, TaskExecutor(1));
  CHECK(noSearch && !noSearch.value().improved && noSearch.value().evaluated == 1);
  auto encoded = canonicalJson(json);
  CHECK(encoded);
  auto changed = encoded.value();
  auto position = changed.find("sha256:");
  CHECK(position != std::string::npos);
  changed[position + 7] = changed[position + 7] == '0' ? '1' : '0';
  auto parsed = parseJson(changed);
  CHECK(parsed);
  CHECK(!parseStartupProfile(parsed.value(), plan.value()));
  changed = encoded.value();
  position = changed.find("\"length\":2048");
  CHECK(position != std::string::npos);
  changed.replace(position, 13, "\"length\":9000");
  parsed = parseJson(changed);
  CHECK(parsed);
  CHECK(!parseStartupProfile(parsed.value(), plan.value()));
  changed = encoded.value();
  position = changed.find("\"kind\":\"code\"");
  CHECK(position != std::string::npos);
  changed.replace(position, 13, "\"kind\":\"readonly\"");
  parsed = parseJson(changed);
  CHECK(parsed);
  CHECK(!parseStartupProfile(parsed.value(), plan.value()));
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
