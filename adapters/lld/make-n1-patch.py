#!/usr/bin/env python3
"""Generate a revision-checked patch; never mutate the LLVM checkout."""
import argparse
import difflib
import hashlib
import json
import pathlib
import sys


def create_patch(llvm_root, nvld_root):
    manifest = json.loads((nvld_root / 'docs/architecture/lld-source-manifest.json').read_text())
    relative = 'lld/ELF/LinkerScript.cpp'
    row = next(item for item in manifest['files'] if item['path'] == relative)
    path = llvm_root / relative
    original = path.read_bytes()
    if hashlib.sha256(original).hexdigest() != row['sha256']:
        raise ValueError(f'{relative} differs from pinned {manifest["commit"]}')
    source = original.decode()
    function = source.index('bool LinkerScript::assignOffsets(OutputSection *sec)')
    begin = source.index('    for (InputSection *isec : sections) {', function)
    modified = source[:begin] + (nvld_root / 'adapters/lld/n1/hook.inc').read_text() + source[begin + len('    for (InputSection *isec : sections) {\n'):]
    modified = modified.replace('#include "LinkerScript.h"\n', '#include "LinkerScript.h"\n#include "nvld-lld/AlignAdapter.h"\n', 1)
    cmake_relative = 'lld/ELF/CMakeLists.txt'
    cmake_bytes = (llvm_root / cmake_relative).read_bytes()
    pin = json.loads((nvld_root / 'adapters/lld/source-pin.json').read_text())
    if hashlib.sha256(cmake_bytes).hexdigest() != pin['files'][cmake_relative]:
        raise ValueError('lldELF CMake file differs from source pin')
    cmake = cmake_bytes.decode()
    if 'add_lld_library(lldELF' not in cmake or 'NVLD_N1_ROOT' in cmake:
        raise ValueError('unexpected or already patched lldELF CMake configuration')
    extra = '''
# Optional NVLD exact alignment experiment; no LLVM dependency in its core.
set(NVLD_N1_ROOT "" CACHE PATH "NVLD source checkout for the N1 experiment")
if(NVLD_N1_ROOT)
  add_subdirectory("${NVLD_N1_ROOT}/adapters/lld" "${CMAKE_CURRENT_BINARY_DIR}/nvld-n1")
  # Embed bridge objects: no extra install/export dependency in upstream LLDTargets.
  target_sources(lldELF PRIVATE $<TARGET_OBJECTS:nvld_lld_n1>)
  target_include_directories(lldELF PRIVATE
    "${NVLD_N1_ROOT}/include" "${NVLD_N1_ROOT}/adapters/lld/n1/include")
  target_link_libraries(lldELF PRIVATE Threads::Threads)
endif()
'''
    # LinkerScript includes the adapter header, so the patched build requires ROOT.
    extra = extra.replace('if(NVLD_N1_ROOT)\n', 'if(NOT NVLD_N1_ROOT)\n  message(FATAL_ERROR "Patched lldELF requires NVLD_N1_ROOT")\nelse()\n')
    output = []
    for name, before, after in [(relative, source, modified), (cmake_relative, cmake, cmake + extra)]:
        output.extend(difflib.unified_diff(before.splitlines(True), after.splitlines(True), fromfile='a/' + name, tofile='b/' + name))
    return ''.join(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--llvm-root', type=pathlib.Path, required=True)
    parser.add_argument('--output', type=pathlib.Path)
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parents[2]
    patch = create_patch(args.llvm_root, root)
    if args.output:
        args.output.write_text(patch)
    else:
        sys.stdout.write(patch)


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, StopIteration) as error:
        sys.exit(str(error))
