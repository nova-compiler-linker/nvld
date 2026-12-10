#include "nvld/Linker.h"
#include "nvld/input/Preparation.h"
#include <new>
#ifndef NVLD_TOOL_VERSION
#define NVLD_TOOL_VERSION "0.1.0-dev"
#endif
namespace nvld {
namespace {
Diagnostic warning(std::string code, std::string message, Phase phase) {
  Diagnostic result;
  result.code = std::move(code);
  result.message = std::move(message);
  result.phase = phase;
  result.severity = Severity::Warning;
  return result;
}
class Session {
  LinkOptions options_;
  LinkResult result_;
  TraceRecorder trace_;
  Phase phase_ = Phase::Request;
  bool auxiliaryPathsReady_ = false;
  std::optional<LoadedRequest> loaded_;
  std::optional<SnapshottedInputs> inputs_;
  std::unique_ptr<PreparedInputs> preparation_;
  std::optional<std::filesystem::path> cachePath_;
  std::optional<cache::Certificate> certificate_;
  std::optional<cache::CertificateRecorder> recorder_;
  Json environment_;
  Result<void> checkpoint(Phase phase) {
    phase_ = phase;
    if (options_.cancellation && options_.cancellation->cancelled())
      return fail("NOVA-L-CANCELLED", "link cancelled", FailureClass::Resource, phase);
    return {};
  }
  void auxiliaryWarning(const Failure &error) {
    for (auto d : error.diagnostics) {
      d.severity = Severity::Warning;
      result_.diagnostics.push_back(std::move(d));
    }
  }
  Result<void> load(const std::filesystem::path &path) {
    auto ready = checkpoint(Phase::Request);
    if (!ready)
      return ready;
    TraceRecorder::Scope timer(trace_, Phase::Request);
    std::error_code error;
    auto absolute = std::filesystem::absolute(path, error);
    if (error)
      return fail("NOVA-L-PATH", error.message(), FailureClass::Request, Phase::Request);
    auto file = readInput(options_.inputs, absolute.lexically_normal(), 16 * 1024 * 1024);
    if (!file) {
      auto failure = file.error();
      if (failure.category != FailureClass::Resource)
        failure.category = FailureClass::Request;
      return failure;
    }
    auto json = parseJson(Bytes(file.value().bytes).text());
    if (!json) {
      auto failure = json.error();
      if (failure.category != FailureClass::Resource)
        failure.category = FailureClass::Request;
      return failure;
    }
    auto id = json.value().get("request-id");
    if (id && id->isString())
      result_.requestId = id->string();
    auto request = loadRequestJson(json.value(), options_.inputs);
    if (!request)
      return request.error();
    request.value().requestSnapshot = std::move(file.value());
    loaded_ = std::move(request.value());
    return {};
  }
  Result<void> snapshots() {
    auto ready = checkpoint(Phase::Snapshot);
    if (!ready)
      return ready;
    TraceRecorder::Scope timer(trace_, Phase::Snapshot);
    auto valid = validateSdk(loaded_->request, loaded_->sdk);
    if (!valid)
      return valid;
    auto inputs = snapshotInputs(*loaded_, options_.inputBudget, options_.inputs);
    if (!inputs)
      return inputs.error();
    inputs_ = std::move(inputs.value());
    const auto &request = loaded_->request;
    result_.statistics.inputBytes = inputs_->store.totalBytes();
    result_.statistics.inputFiles = inputs_->store.size();
    ResolutionOptions resolution;
    resolution.boundaries = loaded_->sdk.boundaries;
    Json context(Json::Object{{"target", targetJson(request.target)},
                              {"abi", Json(request.abi)},
                              {"runtime-version", Json(loaded_->sdk.runtimeVersion.text())}});
    auto environment = cache::resolutionEnvironment(inputs_->store, inputs_->graph, resolution,
                                                    context, producerBuild());
    if (!environment)
      return environment.error();
    environment_ = std::move(environment.value());
    std::vector<std::filesystem::path> auxiliary;
    if (request.optimizations.cache != CacheMode::Off) {
      auto path = cache::certificatePath(request.optimizations.cacheDirectory, environment_);
      if (!path)
        return path.error();
      cachePath_ = std::move(path.value());
      auxiliary.push_back(*cachePath_);
    }
    if (options_.mapPath)
      auxiliary.push_back(*options_.mapPath);
    if (options_.tracePath)
      auxiliary.push_back(*options_.tracePath);
    auto safe = verifyAuxiliaryPaths(auxiliary, request.output, inputs_->store);
    if (!safe)
      return safe;
    auxiliaryPathsReady_ = true;
    return {};
  }
  Result<ResolvedLink> resolution() {
    auto ready = checkpoint(Phase::Resolve);
    if (!ready)
      return ready.error();
    TraceRecorder::Scope timer(trace_, Phase::Resolve);
    const auto &request = loaded_->request;
    ResolutionOptions options;
    options.cancellation = options_.cancellation;
    options.boundaries = loaded_->sdk.boundaries;
    if (cachePath_) {
      result_.statistics.cacheStatus = "miss";
      if (request.optimizations.cache != CacheMode::Refresh) {
        const bool allowFast = std::getenv("NVLD_CERT_NO_FAST") == nullptr;
        if (allowFast) if (auto fast = cache::loadFastCertificate(*cachePath_)) {
          auto replay = cache::replayFast(*fast, inputs_->store, inputs_->graph, options,
                                          environment_, producerBuild(), preparation_.get());
          result_.statistics.cacheReason = replay.reason;
          if (replay.link) {
            result_.statistics.cacheStatus = "hit";
            result_.statistics.cacheSkipped = replay.skippedSelections;
            return std::move(*replay.link);
          }
        }
        auto snapshot = cache::loadCertificate(*cachePath_);
        result_.statistics.certificateBytes = snapshot.bytes;
        result_.statistics.cacheReason =
            snapshot.status + (snapshot.detail.empty() ? "" : ": " + snapshot.detail);
        for (auto &d : snapshot.warnings)
          result_.diagnostics.push_back(std::move(d));
        if (snapshot.certificate) {
          auto replay =
              cache::validateAndReplay(*snapshot.certificate, inputs_->store, inputs_->graph,
                                       options, environment_, producerBuild(), preparation_.get());
          result_.statistics.cacheReads = replay.checkedReads;
          result_.statistics.cacheShapes = replay.shapeObjects;
          result_.statistics.cacheSkipped = replay.skippedSelections;
          result_.statistics.cacheReason = replay.reason;
          if (replay.link) {
            result_.statistics.cacheStatus = "hit";
            certificate_ = std::move(snapshot.certificate);
            return std::move(*replay.link);
          }
        }
      } else
        result_.statistics.cacheReason = "refresh";
      recorder_.emplace(inputs_->store, inputs_->graph, environment_, producerBuild(),
                        preparation_.get());
    }
    auto resolved = resolveInputs(inputs_->store, inputs_->graph, options,
                                  recorder_ ? &*recorder_ : nullptr, preparation_.get());
    if (!resolved)
      return resolved.error();
    if (recorder_) {
      auto certificate = recorder_->finish(resolved.value());
      if (certificate)
        certificate_ = std::move(certificate.value());
      else if (certificate.error().diagnostics[0].code == "NOVA-L-CACHE-NOT-APPLICABLE") {
        result_.statistics.cacheStatus = "not-applicable";
        result_.statistics.cacheReason = certificate.error().diagnostics[0].message;
      } else
        auxiliaryWarning(certificate.error());
    }
    return resolved;
  }
  Result<void> pipeline() {
    auto done = snapshots();
    if (!done)
      return done;
    done = checkpoint(Phase::Prepare);
    if (!done)
      return done;
    {
      TraceRecorder::Scope timer(trace_, Phase::Prepare);
      auto prepared = prepareInputs(inputs_->store, inputs_->graph, TaskExecutor(options_.threads),
                                    options_.cancellation);
      if (!prepared)
        return prepared.error();
      preparation_ = std::move(prepared.value());
    }
    auto resolved = resolution();
    if (!resolved)
      return resolved.error();
    result_.statistics.preparation = preparation_->statistics();
    result_.statistics.resolution = resolved.value().data->statistics;
    result_.statistics.objects = resolved.value().data->objects.size();
    for (const auto &object : resolved.value().data->objects) {
      if (object.key.member)
        ++result_.statistics.archiveMembers;
      for (bool kept : object.keptSections)
        result_.statistics.keptSections += kept;
    }
    done = checkpoint(Phase::Abi);
    if (!done)
      return done;
    auto program = [&]() {
      TraceRecorder::Scope timer(trace_, Phase::Abi);
      return nova::validateNova(std::move(resolved.value()), inputs_->store, loaded_->request,
                                loaded_->sdk);
    }();
    if (!program)
      return program.error();
    done = checkpoint(Phase::Resources);
    if (!done)
      return done;
    auto resources = [&]() {
      TraceRecorder::Scope timer(trace_, Phase::Resources);
      return planResources(std::move(program.value()), loaded_->request.target);
    }();
    if (!resources)
      return resources.error();
    for (const auto &d : resources.value().warnings)
      result_.diagnostics.push_back(d);
    TaskExecutor executor(options_.threads);
    ChunkOrder order;
    const auto &optimization = loaded_->request.optimizations;
    if (optimization.profile) {
      done = checkpoint(Phase::Order);
      if (!done)
        return done;
      TraceRecorder::Scope timer(trace_, Phase::Order);
      if (!inputs_->graph.profile)
        return fail("NOVA-L-INTERNAL", "profile lacks a snapshot", FailureClass::Internal,
                    Phase::Order);
      auto json =
          parseJson(Bytes(inputs_->store.get(*inputs_->graph.profile).contents.bytes).text());
      if (!json)
        return json.error();
      auto profile = algorithms::parseStartupProfile(json.value(), resources.value());
      if (!profile)
        return profile.error();
      algorithms::StartupOptions options{optimization.candidateBudget, optimization.lambda,
                                         optimization.mu, optimization.maxGrowthBytes};
      auto ordered = algorithms::orderStartup(resources.value(), profile.value(), options, executor,
                                              options_.cancellation);
      if (!ordered)
        return ordered.error();
      order = ordered.value().order;
      result_.statistics.startup = std::move(ordered.value());
    }
    done = checkpoint(Phase::Layout);
    if (!done)
      return done;
    algorithms::ScanOptions scan;
    scan.mode = optimization.scan == ScanMode::Off  ? algorithms::ScanOptions::Mode::Off
                : optimization.scan == ScanMode::On ? algorithms::ScanOptions::Mode::On
                                                    : algorithms::ScanOptions::Mode::Auto;
    scan.cancellation = options_.cancellation;
    scan.blockSize = optimization.blockSize;
    scan.minSections = optimization.minSections;
    auto image = [&]() {
      TraceRecorder::Scope timer(trace_, Phase::Layout);
      return layoutImage(resources.value(), scan, executor, order);
    }();
    if (!image)
      return image.error();
    result_.statistics.scan = image.value().scan;
    if (result_.statistics.startup) {
      algorithms::ScanOptions off;
      off.mode = algorithms::ScanOptions::Mode::Off;
      auto baseline = layoutImage(resources.value(), off, executor);
      if (!baseline)
        return baseline.error();
      auto baseSize = algorithms::measureImageSize(resources.value(), baseline.value());
      if (!baseSize)
        return baseSize.error();
      auto size = algorithms::measureImageSize(resources.value(), image.value());
      if (!size)
        return size.error();
      auto json =
          parseJson(Bytes(inputs_->store.get(*inputs_->graph.profile).contents.bytes).text());
      if (!json)
        return json.error();
      auto profile = algorithms::parseStartupProfile(json.value(), resources.value());
      if (!profile)
        return profile.error();
      auto cost =
          algorithms::scoreStartup(profile.value(), image.value(), baseSize.value(), size.value(),
                                   {optimization.candidateBudget, optimization.lambda,
                                    optimization.mu, optimization.maxGrowthBytes});
      if (!cost)
        return cost.error();
      if (cost.value().objective != result_.statistics.startup->final.objective)
        return fail("NOVA-L-INTERNAL", "formal layout disagrees with startup trial",
                    FailureClass::Internal, Phase::Layout);
    }
    done = checkpoint(Phase::Write);
    if (!done)
      return done;
    auto artifact = [&]() {
      TraceRecorder::Scope timer(trace_, Phase::Write);
      return buildImage(resources.value(), image.value(), options_.outputBudget);
    }();
    if (!artifact)
      return artifact.error();
    result_.statistics.outputBytes = artifact.value().bytes.size();
    result_.statistics.symbols = artifact.value().symbolCount;
    result_.statistics.patches = artifact.value().patchCount;
    std::optional<Json> map;
    if (options_.mapPath) {
      auto document =
          buildLinkMap(resources.value(), image.value(), artifact.value(), inputs_->store);
      if (!document)
        return document.error();
      map = std::move(document.value());
    }
    Json::Array explanations;
    for (const auto &name : options_.explain) {
      auto explanation = explainSymbol(name, resources.value(), image.value(), inputs_->store);
      if (!explanation)
        return explanation.error();
      explanations.push_back(std::move(explanation.value()));
    }
    done = checkpoint(Phase::Publish);
    if (!done)
      return done;
    {
      TraceRecorder::Scope timer(trace_, Phase::Publish);
      auto published =
          publishImage(resources.value(), image.value(), artifact.value(), inputs_->store,
                       loaded_->request.output, options_.outputs, options_.cancellation);
      if (!published)
        return published.error();
      result_.primary = std::move(published.value());
    }
    if (!result_.primary->outcome.directorySynced)
      result_.diagnostics.push_back(
          warning("NOVA-L-PUBLISH-DURABILITY", result_.primary->outcome.warning, Phase::Publish));
    // Publication is the commit point. Auxiliary failures remain warnings.
    if (certificate_ && cachePath_ &&
        (optimization.cache == CacheMode::ReadWrite || optimization.cache == CacheMode::Refresh)) {
      auto saved =
          cache::saveCertificate(*cachePath_, *certificate_, inputs_->store,
                                 loaded_->request.output, &result_.statistics.certificateBytes);
      if (!saved)
        auxiliaryWarning(saved.error());
      else if (!saved.value().directorySynced)
        result_.diagnostics.push_back(
            warning("NOVA-L-CACHE-DURABILITY", saved.value().warning, Phase::Publish));
    }
    if (map) {
      auto saved =
          saveJsonArtifact(*options_.mapPath, *map, loaded_->request.output, inputs_->store,
                           JsonLimits{uint64_t{256} << 20, 8000000, uint64_t{16} << 20, 128});
      if (!saved)
        auxiliaryWarning(saved.error());
    }
    result_.statistics.peakRssBytes = peakResidentBytes();
    result_.trace = Json(Json::Object{{"schema", Json(int64_t{1})},
                                      {"producer-build", Json(producerBuild())},
                                      {"request-id", Json(loaded_->request.requestId)},
                                      {"timings", trace_.json()},
                                      {"timings-complete", Json(trace_.complete())},
                                      {"statistics", result_.statistics.json()},
                                      {"explanations", Json(std::move(explanations))}});
    if (options_.tracePath) {
      auto saved = saveJsonArtifact(*options_.tracePath, result_.trace, loaded_->request.output,
                                    inputs_->store);
      if (!saved)
        auxiliaryWarning(saved.error());
    }
    return {};
  }
  void failureTrace() noexcept {
    if (!result_.failure)
      return;
    try {
      Json::Array diagnostics;
      for (const auto &diagnostic : result_.diagnostics)
        diagnostics.push_back(diagnosticJson(diagnostic));
      result_.trace =
          Json(Json::Object{{"schema", int64_t{1}},
                            {"status", "error"},
                            {"published", false},
                            {"producer-build", producerBuild()},
                            {"request-id", result_.requestId ? Json(*result_.requestId) : Json()},
                            {"failed-phase", phaseName(phase_)},
                            {"exit-code", int64_t(result_.exitCode())},
                            {"diagnostics", Json(std::move(diagnostics))},
                            {"timings", trace_.json()},
                            {"timings-complete", trace_.complete()},
                            {"statistics", result_.statistics.json()},
                            {"explanations", Json::Array{}}});
      if (auxiliaryPathsReady_ && options_.tracePath && inputs_ && loaded_) {
        auto saved = saveJsonArtifact(*options_.tracePath, result_.trace, loaded_->request.output,
                                      inputs_->store);
        if (!saved)
          auxiliaryWarning(saved.error());
        else if (!saved.value().directorySynced)
          result_.diagnostics.push_back(
              warning("NOVA-L-TRACE-DURABILITY", saved.value().warning, phase_));
      }
    } catch (...) {
      // Best-effort diagnostics must never replace the original failure,
      // particularly when that failure already reports exhausted resources.
    }
  }
  LinkResult complete(Result<void> outcome) {
    if (!outcome) {
      result_.failure = outcome.error();
      for (const auto &d : outcome.error().diagnostics)
        result_.diagnostics.push_back(d);
    }
    result_.statistics.peakRssBytes = peakResidentBytes();
    failureTrace();
    return std::move(result_);
  }

public:
  explicit Session(const LinkOptions &options) : options_(options) {}
  LinkResult run(const std::optional<std::filesystem::path> &path,
                 std::optional<LoadedRequest> request) {
    try {
      if (path) {
        auto loaded = load(*path);
        if (!loaded)
          return complete(loaded);
      } else {
        loaded_ = std::move(request);
        result_.requestId = loaded_->request.requestId;
      }
      return complete(pipeline());
    } catch (const std::bad_alloc &) {
      if (result_.primary) {
        result_.failure.reset();
        return std::move(result_);
      }
      return complete(
          fail("NOVA-L-RESOURCE", "memory allocation failed", FailureClass::Resource, phase_));
    } catch (const std::exception &exception) {
      if (result_.primary) {
        result_.diagnostics.push_back(warning("NOVA-L-AUXILIARY", exception.what(), phase_));
        return std::move(result_);
      }
      return complete(fail("NOVA-L-INTERNAL", exception.what(), FailureClass::Internal, phase_));
    }
  }
};
} // namespace
std::string producerBuild() {
#ifdef NVLD_BUILD_ID
  return NVLD_BUILD_ID;
#else
  return "unidentified-development-build";
#endif
}
Json capabilities() {
  return Json(Json::Object{
      {"schema", Json(int64_t{1})},
      {"tool", Json("nvld")},
      {"version", Json(NVLD_TOOL_VERSION)},
      {"operations", Json(Json::Array{Json("link")})},
      {"targets", Json(Json::Array{Json(targetTriple)})},
      {"abi", Json(Json::Array{Json(novaAbi)})},
      {"runtime", Json(Json::Array{Json(runtimeFamily)})},
      {"extensions", Json(Json::Array{Json("nvc-2.0-static-link"), Json("nvld-align-scan-v1"),
                                      Json("nvld-resolution-certificate-v1"),
                                      Json("nvld-joint-startup-order-v1")})}});
}
Json LinkResult::response() const {
  if (primary && !failure)
    return successResponse(requestId.value_or(""), *primary, diagnostics);
  auto error = failure.value_or(
      fail("NOVA-L-INTERNAL", "link ended without a product", FailureClass::Internal));
  error.diagnostics = diagnostics;
  return failureResponse(error, requestId);
}
LinkResult link(const std::filesystem::path &path, const LinkOptions &options) {
  return Session(options).run(path, {});
}
LinkResult linkLoaded(LoadedRequest request, const LinkOptions &options) {
  return Session(options).run({}, std::move(request));
}
} // namespace nvld
