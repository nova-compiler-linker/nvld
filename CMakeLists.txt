cmake_minimum_required(VERSION 3.21)
project(nvld VERSION 0.1.1 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(GNUInstallDirs)
option(NVLD_SANITIZE "Enable address and undefined behavior sanitizers" OFF)
option(NVLD_BUILD_BENCHMARKS "Build benchmark helper binaries" OFF)
set(NVLD_VERSION_SUFFIX "-dev" CACHE STRING
    "Suffix appended to the tool version; release builds pass an empty string")
set(NVLD_TOOL_VERSION "${PROJECT_VERSION}${NVLD_VERSION_SUFFIX}")
find_package(Threads REQUIRED)
add_library(nvld_support
  lib/support/Io.cpp
  lib/support/File.cpp
  lib/support/Frame.cpp
  lib/support/TaskExecutor.cpp
  lib/support/Bytes.cpp
  lib/support/Utf8.cpp
  lib/support/JsonSize.cpp
  lib/support/JsonEqual.cpp
  lib/support/Json.cpp
  lib/support/Jcs.cpp
  lib/support/SemVer.cpp
  lib/support/Sha256.cpp
)
target_include_directories(nvld_support PUBLIC include)
target_link_libraries(nvld_support PUBLIC Threads::Threads)
target_compile_options(nvld_support PRIVATE -Wall -Wextra -Wconversion -Wshadow)
if(NVLD_SANITIZE)
  target_compile_options(nvld_support PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(nvld_support PUBLIC -fsanitize=address,undefined)
endif()
include(CTest)
if(BUILD_TESTING)
  add_executable(nvld-support-tests tests/support/primitives.cpp)
  target_link_libraries(nvld-support-tests PRIVATE nvld_support)
  add_test(NAME support.primitives COMMAND nvld-support-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-json-tests tests/support/json.cpp)
  target_link_libraries(nvld-json-tests PRIVATE nvld_support)
  add_test(NAME support.json COMMAND nvld-json-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-io-tests tests/support/io.cpp)
  target_link_libraries(nvld-io-tests PRIVATE nvld_support)
  add_test(NAME support.io COMMAND nvld-io-tests)
endif()

add_library(nvld_algorithms
  lib/algorithms/AlignScan.cpp
  lib/algorithms/Wide.cpp
  lib/algorithms/OrderSearch.cpp
  lib/algorithms/PageCosts.cpp
)
target_link_libraries(nvld_algorithms PUBLIC nvld_support)
target_compile_options(nvld_algorithms PRIVATE -Wall -Wextra -Wconversion -Wshadow)

add_library(nvld_core lib/driver/CompilerLink.cpp lib/nova/Declarations.cpp lib/driver/GnuScript.cpp lib/driver/GnuSdk.cpp lib/nova/ObjectRecord.cpp lib/driver/ObjectBind.cpp lib/input/ObjectWriter.cpp lib/driver/Request.cpp lib/driver/Sdk.cpp lib/input/Snapshot.cpp lib/input/ElfReader.cpp lib/input/ArchiveReader.cpp lib/resolve/Symbols.cpp lib/resolve/Reasons.cpp lib/resolve/Resolution.cpp lib/image/EhFrame.cpp lib/target/amd64/Rules.cpp lib/target/amd64/TlsTransforms.cpp lib/nova/Contracts.cpp lib/nova/Record.cpp lib/nova/Validator.cpp lib/image/AddressMap.cpp lib/image/Patches.cpp lib/image/SectionPolicy.cpp lib/image/Resources.cpp lib/image/Layout.cpp lib/image/SymbolValues.cpp lib/target/amd64/Boundaries.cpp lib/image/Fixups.cpp lib/image/Inspector.cpp lib/image/Writer.cpp lib/algorithms/StartupProfile.cpp lib/algorithms/StartupCost.cpp lib/algorithms/StartupOrder.cpp lib/cache/Shape.cpp lib/cache/Certificate.cpp lib/cache/Replay.cpp lib/cache/Store.cpp lib/driver/Reports.cpp lib/Linker.cpp lib/driver/CommandLine.cpp lib/resolve/Rules.cpp lib/input/Preparation.cpp lib/driver/ProfileImport.cpp lib/driver/SdkInspect.cpp lib/driver/SdkBind.cpp lib/nova/Physical.cpp)
file(GLOB_RECURSE NVLD_ID_SOURCES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h ${CMAKE_CURRENT_SOURCE_DIR}/lib/*.cpp)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${NVLD_ID_SOURCES})
set(NVLD_SOURCE_ID "nvld-policy-1:${CMAKE_CXX_COMPILER_ID}:${CMAKE_CXX_COMPILER_VERSION}:${CMAKE_SYSTEM_NAME}:${CMAKE_BUILD_TYPE}:${NVLD_SANITIZE}")
foreach(NVLD_ID_SOURCE IN LISTS NVLD_ID_SOURCES)
  file(SHA256 "${NVLD_ID_SOURCE}" NVLD_SOURCE_HASH)
  string(APPEND NVLD_SOURCE_ID "${NVLD_SOURCE_HASH}")
endforeach()
string(SHA256 NVLD_BUILD_ID "${NVLD_SOURCE_ID}")
target_compile_definitions(nvld_core PRIVATE NVLD_BUILD_ID="${NVLD_BUILD_ID}"
                                           NVLD_TOOL_VERSION="${NVLD_TOOL_VERSION}")
target_link_libraries(nvld_core PUBLIC nvld_algorithms nvld_support)
target_compile_options(nvld_core PRIVATE -Wall -Wextra -Wconversion -Wshadow)

if(BUILD_TESTING)
  add_executable(nvld-request-tests tests/driver/request.cpp)
  target_link_libraries(nvld-request-tests PRIVATE nvld_core)
  add_test(NAME driver.request COMMAND nvld-request-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-snapshot-tests tests/input/snapshot.cpp)
  target_link_libraries(nvld-snapshot-tests PRIVATE nvld_core)
  add_test(NAME input.snapshot COMMAND nvld-snapshot-tests)
endif()

if(BUILD_TESTING)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  add_executable(nvld-elf-tests tests/input/elf.cpp)
  target_link_libraries(nvld-elf-tests PRIVATE nvld_core)
  add_test(NAME input.elf COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/input/run_elf.py ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-elf-tests>)
endif()

if(BUILD_TESTING)
  find_program(NVLD_LLVM_AR NAMES llvm-ar REQUIRED)
  add_executable(nvld-archive-tests tests/input/archive.cpp)
  target_link_libraries(nvld-archive-tests PRIVATE nvld_core)
  add_test(NAME input.archive COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/input/run_archive.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-archive-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-symbol-tests tests/resolve/symbols.cpp)
  target_link_libraries(nvld-symbol-tests PRIVATE nvld_core)
  add_test(NAME resolve.symbols COMMAND nvld-symbol-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-eh-tests tests/image/eh.cpp)
  target_link_libraries(nvld-eh-tests PRIVATE nvld_core)
  add_test(NAME image.eh COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/image/run_eh.py ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-eh-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-amd64-tests tests/amd64/rules.cpp)
  target_link_libraries(nvld-amd64-tests PRIVATE nvld_core)
  add_test(NAME amd64.rules COMMAND nvld-amd64-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-tls-tests tests/amd64/tls.cpp)
  target_link_libraries(nvld-tls-tests PRIVATE nvld_core)
  add_test(NAME amd64.tls COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/amd64/run_tls.py ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-tls-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-resolution-tests tests/resolve/resolution.cpp)
  target_link_libraries(nvld-resolution-tests PRIVATE nvld_core)
  add_test(NAME resolve.integration COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/resolve/run_resolution.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-resolution-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-record-tests tests/nova/record.cpp)
  target_link_libraries(nvld-record-tests PRIVATE nvld_core)
  add_test(NAME nova.record COMMAND nvld-record-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-validator-tests tests/nova/validator.cpp)
  target_link_libraries(nvld-validator-tests PRIVATE nvld_core)
  add_test(NAME nova.validator COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/nova/run_validator.py ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-validator-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-align-tests tests/algorithms/align.cpp)
  target_link_libraries(nvld-align-tests PRIVATE nvld_core)
  add_test(NAME algorithms.align COMMAND nvld-align-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-mapping-tests tests/image/mapping.cpp)
  target_link_libraries(nvld-mapping-tests PRIVATE nvld_core)
  add_test(NAME image.mapping COMMAND nvld-mapping-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-policy-tests tests/image/policy.cpp)
  target_link_libraries(nvld-policy-tests PRIVATE nvld_core)
  add_test(NAME image.policy COMMAND nvld-policy-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-resource-tests tests/image/resources.cpp)
  target_link_libraries(nvld-resource-tests PRIVATE nvld_core)
  add_test(NAME image.resources COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/image/run_resources.py ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-resource-tests>)
endif()

if(BUILD_TESTING)
  find_program(NVLD_LLD NAMES ld.lld HINTS /opt/homebrew/opt/llvm@18/bin REQUIRED)
  add_executable(nvld-inspector-tests tests/image/inspector.cpp)
  target_link_libraries(nvld-inspector-tests PRIVATE nvld_core)
  add_test(NAME image.inspector COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/image/run_inspector.py ${CMAKE_CXX_COMPILER} ${NVLD_LLD} $<TARGET_FILE:nvld-inspector-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-profile-tests tests/algorithms/profile.cpp)
  target_link_libraries(nvld-profile-tests PRIVATE nvld_core)
  add_test(NAME algorithms.profile COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/algorithms/run_startup.py ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-profile-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-shape-tests tests/cache/shape.cpp)
  target_link_libraries(nvld-shape-tests PRIVATE nvld_core)
  add_test(NAME cache.shape COMMAND nvld-shape-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-certificate-tests tests/cache/certificate.cpp)
  target_link_libraries(nvld-certificate-tests PRIVATE nvld_core)
  add_test(NAME cache.certificate COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cache/run_cache.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-certificate-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-cache-store-tests tests/cache/store.cpp)
  target_link_libraries(nvld-cache-store-tests PRIVATE nvld_core)
  add_test(NAME cache.store COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cache/run_cache.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-cache-store-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-session-tests tests/integration/session.cpp)
  target_link_libraries(nvld-session-tests PRIVATE nvld_core)
  add_test(NAME integration.session COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/run_session.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-session-tests>)
endif()

add_executable(nvld cli/main.cpp)
target_link_libraries(nvld PRIVATE nvld_core)
install(TARGETS nvld RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(BUILD_TESTING)
  add_executable(nvld-command-tests tests/driver/command.cpp)
  target_link_libraries(nvld-command-tests PRIVATE nvld_core)
  add_test(NAME driver.command COMMAND nvld-command-tests)
  add_test(NAME integration.cli COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/run_session.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-session-tests> $<TARGET_FILE:nvld> $<TARGET_FILE:nvld-profile-import> $<TARGET_FILE:nvld-sdk-inspect> $<TARGET_FILE:nvld-sdk-bind> $<TARGET_FILE:nvld-object-bind>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-cache-semantics-tests tests/cache/semantics.cpp)
  target_link_libraries(nvld-cache-semantics-tests PRIVATE nvld_core)
  add_test(NAME cache.semantics COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cache/run_semantics.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-cache-semantics-tests>)
endif()

if(BUILD_TESTING)
  add_executable(nvld-preparation-tests tests/input/preparation.cpp)
  target_link_libraries(nvld-preparation-tests PRIVATE nvld_core)
  add_test(NAME input.preparation COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/cache/run_cache.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-preparation-tests>)
endif()

add_executable(nvld-profile-import cli/profile-import.cpp)
target_link_libraries(nvld-profile-import PRIVATE nvld_core)
install(TARGETS nvld-profile-import RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(BUILD_TESTING)
  add_executable(nvld-import-tests tests/algorithms/import.cpp)
  target_link_libraries(nvld-import-tests PRIVATE nvld_core)
  add_test(NAME algorithms.import COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/algorithms/run_startup.py ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-import-tests>)
endif()

add_executable(nvld-sdk-inspect cli/sdk-inspect.cpp)
target_link_libraries(nvld-sdk-inspect PRIVATE nvld_core)
install(TARGETS nvld-sdk-inspect RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

add_executable(nvld-sdk-bind cli/sdk-bind.cpp)
target_link_libraries(nvld-sdk-bind PRIVATE nvld_core)
install(TARGETS nvld-sdk-bind RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(BUILD_TESTING)
  add_executable(nvld-provider-tests tests/support/providers.cpp)
  target_link_libraries(nvld-provider-tests PRIVATE nvld_support)
  add_test(NAME support.providers COMMAND nvld-provider-tests)
endif()

if(BUILD_TESTING)
  add_subdirectory(adapters/lld)
  add_executable(nvld-lld-align-tests tests/adapters/align.cpp)
  target_link_libraries(nvld-lld-align-tests PRIVATE nvld_lld_n1)
  add_test(NAME adapters.lld-align COMMAND nvld-lld-align-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-physical-tests tests/nova/physical.cpp)
  target_link_libraries(nvld-physical-tests PRIVATE nvld_core)
  add_test(NAME nova.physical COMMAND nvld-physical-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-worklist-tests tests/resolve/worklist.cpp)
  target_link_libraries(nvld-worklist-tests PRIVATE nvld_core)
  add_test(NAME resolve.worklist COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/resolve/run_worklist.py ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} $<TARGET_FILE:nvld-worklist-tests>)
endif()

option(NVLD_FUZZ "Build Clang libFuzzer parser/property harnesses" OFF)
if(NVLD_FUZZ)
  if(NOT NVLD_SANITIZE)
    message(FATAL_ERROR "NVLD_FUZZ requires NVLD_SANITIZE to instrument the core")
  endif()
  if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "NVLD_FUZZ requires Clang libFuzzer")
  endif()
  foreach(NVLD_FUZZ_LIBRARY IN ITEMS nvld_support nvld_algorithms nvld_core)
    target_compile_options(${NVLD_FUZZ_LIBRARY} PRIVATE -fsanitize=fuzzer-no-link)
  endforeach()
  foreach(NVLD_FUZZ_KIND IN ITEMS object archive protocol image eh alignment)
    add_executable(nvld-fuzz-${NVLD_FUZZ_KIND} tests/fuzz/${NVLD_FUZZ_KIND}.cpp)
    target_link_libraries(nvld-fuzz-${NVLD_FUZZ_KIND} PRIVATE nvld_core)
    target_compile_options(nvld-fuzz-${NVLD_FUZZ_KIND} PRIVATE -fsanitize=fuzzer,address,undefined)
    target_link_options(nvld-fuzz-${NVLD_FUZZ_KIND} PRIVATE -fsanitize=fuzzer,address,undefined)
  endforeach()
endif()

if(BUILD_TESTING)
  add_executable(nvld-page-cost-tests tests/algorithms/page-costs.cpp)
  target_link_libraries(nvld-page-cost-tests PRIVATE nvld_algorithms)
  add_test(NAME algorithms.page-costs COMMAND nvld-page-cost-tests)
endif()

if(BUILD_TESTING)
  add_executable(nvld-order-search-tests tests/algorithms/order-search.cpp)
  target_link_libraries(nvld-order-search-tests PRIVATE nvld_algorithms)
  add_test(NAME algorithms.order-search COMMAND nvld-order-search-tests)
endif()

add_executable(nvld-lld-order-search adapters/lld/n3/search.cpp)
target_link_libraries(nvld-lld-order-search PRIVATE nvld_algorithms)
target_compile_options(nvld-lld-order-search PRIVATE -Wall -Wextra -Wconversion -Wshadow)
if(BUILD_TESTING)
  add_test(NAME adapters.lld-order COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/algorithms/run_lld_order.py
    ${CMAKE_CXX_COMPILER} ${NVLD_LLD} $<TARGET_FILE:nvld-lld-order-search>
    ${CMAKE_CURRENT_SOURCE_DIR}/adapters/lld/n3/order.py)
endif()

if(BUILD_TESTING)
  add_executable(nvld-object-writer-tests tests/input/object-writer.cpp)
  target_link_libraries(nvld-object-writer-tests PRIVATE nvld_core)
  add_test(NAME input.object-writer COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/input/run_elf.py ${CMAKE_CXX_COMPILER}
    $<TARGET_FILE:nvld-object-writer-tests>)
endif()

add_executable(nvld-object-bind cli/object-bind.cpp)
target_link_libraries(nvld-object-bind PRIVATE nvld_core)
install(TARGETS nvld-object-bind RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(BUILD_TESTING)
  add_executable(nvld-object-bind-tests tests/nova/object-bind.cpp)
  target_link_libraries(nvld-object-bind-tests PRIVATE nvld_core)
  add_test(NAME nova.object-bind COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/nova/run_object_bind.py ${CMAKE_CXX_COMPILER}
    $<TARGET_FILE:nvld-object-bind-tests> $<TARGET_FILE:nvld-object-bind>)
endif()

if(BUILD_TESTING)
  add_test(NAME adapters.lld-closure COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/lld/check_n2.py
    ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} ${NVLD_LLD}
    ${CMAKE_CURRENT_SOURCE_DIR}/adapters/lld/n2/closure.py)
endif()
if(BUILD_TESTING)
  add_executable(nvld-certificate-codec-tests tests/cache/codec.cpp)
  target_link_libraries(nvld-certificate-codec-tests PRIVATE nvld_core)
  add_test(NAME cache.codec-budget COMMAND nvld-certificate-codec-tests)
endif()
if(BUILD_TESTING)
  add_executable(nvld-gnu-sdk-tests tests/driver/gnu-sdk.cpp)
  target_link_libraries(nvld-gnu-sdk-tests PRIVATE nvld_core)
  add_test(NAME driver.gnu-sdk COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/input/run_elf.py ${CMAKE_CXX_COMPILER}
    $<TARGET_FILE:nvld-gnu-sdk-tests>)
endif()
if(BUILD_TESTING)
  find_program(NVLD_LLVM_NM NAMES llvm-nm HINTS /opt/homebrew/opt/llvm/bin /opt/homebrew/opt/llvm@18/bin REQUIRED)
  add_test(NAME driver.runtime-interface COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/driver/run_runtime_interface.py
    ${CMAKE_CXX_COMPILER} ${NVLD_LLVM_AR} ${NVLD_LLVM_NM}
    $<TARGET_FILE:nvld-sdk-bind> ${CMAKE_CURRENT_SOURCE_DIR}/tools/runtime-interface.py
    $<TARGET_FILE:nvld-object-bind-tests> $<TARGET_FILE:nvld-object-bind>)
endif()
if(BUILD_TESTING)
  add_executable(nvld-json-equal-tests tests/support/json-equal.cpp)
  target_link_libraries(nvld-json-equal-tests PRIVATE nvld_support)
  add_test(NAME support.json-equal COMMAND nvld-json-equal-tests)
endif()
if(BUILD_TESTING)
  add_executable(nvld-declarations-tests tests/nova/declarations.cpp)
  target_link_libraries(nvld-declarations-tests PRIVATE nvld_core)
  add_test(NAME nova.declarations COMMAND nvld-declarations-tests)
endif()

add_executable(nvld-compiler-link cli/compiler-link.cpp)
target_link_libraries(nvld-compiler-link PRIVATE nvld_core)
install(TARGETS nvld-compiler-link RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(BUILD_TESTING)
  add_test(NAME driver.compiler-link COMMAND ${Python3_EXECUTABLE}
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/driver/run_compiler_link.py
    ${CMAKE_CXX_COMPILER} $<TARGET_FILE:nvld-object-bind-tests>
    $<TARGET_FILE:nvld-object-bind> $<TARGET_FILE:nvld-sdk-bind> $<TARGET_FILE:nvld-compiler-link>)
endif()

if(NVLD_BUILD_BENCHMARKS)
  add_executable(nvld-n1-bench benchmarks/n1_bench.cpp)
  target_link_libraries(nvld-n1-bench PRIVATE nvld_algorithms)
  target_compile_options(nvld-n1-bench PRIVATE -Wall -Wextra -Wconversion -Wshadow)
endif()

install(FILES
  README.md
  docs/building.md
  docs/releasing.md
  docs/benchmark-report-2026-12-10.md
  DESTINATION ${CMAKE_INSTALL_DOCDIR}
)
install(DIRECTORY assets/brand DESTINATION ${CMAKE_INSTALL_DOCDIR}/assets)
