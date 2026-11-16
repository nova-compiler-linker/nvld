cmake_minimum_required(VERSION 3.21)
project(nvld VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
option(NVLD_SANITIZE "Enable address and undefined behavior sanitizers" OFF)
find_package(Threads REQUIRED)
add_library(nvld_support
  lib/support/File.cpp
  lib/support/Frame.cpp
  lib/support/TaskExecutor.cpp
  lib/support/Bytes.cpp
  lib/support/Utf8.cpp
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

add_library(nvld_core lib/driver/Request.cpp lib/driver/Sdk.cpp lib/input/Snapshot.cpp lib/input/ElfReader.cpp lib/input/ArchiveReader.cpp lib/resolve/Symbols.cpp lib/resolve/Reasons.cpp lib/resolve/Resolution.cpp lib/image/EhFrame.cpp lib/target/amd64/Rules.cpp lib/target/amd64/TlsTransforms.cpp lib/nova/Contracts.cpp lib/nova/Record.cpp lib/nova/Validator.cpp lib/algorithms/AlignScan.cpp lib/image/AddressMap.cpp lib/image/Patches.cpp lib/image/SectionPolicy.cpp lib/image/Resources.cpp lib/image/Layout.cpp lib/image/SymbolValues.cpp lib/target/amd64/Boundaries.cpp lib/image/Fixups.cpp lib/image/Inspector.cpp lib/image/Writer.cpp lib/algorithms/StartupProfile.cpp lib/algorithms/StartupCost.cpp lib/algorithms/StartupOrder.cpp lib/cache/Shape.cpp lib/cache/Certificate.cpp lib/cache/Replay.cpp)
target_link_libraries(nvld_core PUBLIC nvld_support)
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
