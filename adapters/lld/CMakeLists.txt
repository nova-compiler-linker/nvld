# Usable from NVLD tests or from lld/ELF after the source patch.
find_package(Threads REQUIRED)
get_filename_component(NVLD_ADAPTER_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
add_library(nvld_lld_n1 OBJECT
  n1/src/AlignAdapter.cpp
  ${NVLD_ADAPTER_ROOT}/lib/algorithms/AlignScan.cpp
  ${NVLD_ADAPTER_ROOT}/lib/support/TaskExecutor.cpp
)
target_include_directories(nvld_lld_n1 PUBLIC
  ${NVLD_ADAPTER_ROOT}/include
  ${CMAKE_CURRENT_LIST_DIR}/n1/include
)
target_compile_features(nvld_lld_n1 PUBLIC cxx_std_17)
target_link_libraries(nvld_lld_n1 PUBLIC Threads::Threads)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options(nvld_lld_n1 PRIVATE -fexceptions -Wall -Wextra)
endif()
if(NVLD_SANITIZE)
  target_compile_options(nvld_lld_n1 PUBLIC -fsanitize=address,undefined -fno-omit-frame-pointer)
  target_link_options(nvld_lld_n1 PUBLIC -fsanitize=address,undefined)
endif()
