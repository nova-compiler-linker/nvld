#!/usr/bin/env python3
"""Create small valid seeds without downloading a compiler or an SDK."""
import argparse
import hashlib
import json
import pathlib
import re
import struct
import subprocess
import tempfile


def jcs(value):
    # Seed keys are ASCII and numbers are safe integers; this subset is JCS.
    return json.dumps(value, sort_keys=True, separators=(',', ':'), ensure_ascii=False).encode()


def digest(value):
    return 'sha256:' + hashlib.sha256(jcs(value)).hexdigest()


def frame(magic, value):
    data = jcs(value)
    return magic.encode() + struct.pack('<Q', len(data)) + hashlib.sha256(data).digest() + data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--ar', required=True)
    parser.add_argument('--lld', required=True)
    parser.add_argument('--output', type=pathlib.Path, required=True)
    args = parser.parse_args()
    destination = args.output.resolve()
    rows = []

    def write(kind, name, data):
        path = destination / kind / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        rows.append(dict(path=str(path.relative_to(destination)), bytes=len(data), sha256=hashlib.sha256(data).hexdigest()))

    with tempfile.TemporaryDirectory(prefix='nvld-fuzz-seeds-') as temp:
        root = pathlib.Path(temp)
        source = root / 'start.s'
        source.write_text('''.text
.globl _start
.type _start,@function
_start:
.cfi_startproc
mov $60,%eax
mov $42,%edi
syscall
.cfi_endproc
.data
.quad _start
.bss
.zero 32
.section .note.GNU-stack,"",@progbits
''')
        obj = root / 'start.o'
        subprocess.run([args.clang, '--target=x86_64-unknown-linux-gnu', '-c', str(source), '-o', str(obj)], check=True)
        archive = root / 'input.a'
        subprocess.run([args.ar, 'rcs', str(archive), str(obj)], check=True)
        image = root / 'input.elf'
        subprocess.run([args.lld, '-static', '--image-base=0x400000', '-o', str(image), str(obj)], check=True)
        write('object', 'start.o', obj.read_bytes())
        write('archive', 'input.a', archive.read_bytes())
        write('archive', 'empty.a', b'!<arch>\n')
        write('image', 'start.elf', image.read_bytes())
    write('alignment', 'zero-origin', bytes(32))
    write('alignment', 'unaligned-origin', struct.pack('<Q', 1) + bytes([1, 0, 1, 3, 1]))
    runtime = {'family': 'nova-runtime-v1', 'minimum-version': '1.0.0'}
    target = {'profile': 'x86_64-linux-gnu', 'os': 'linux', 'arch': 'x86_64', 'environment': 'gnu', 'cpu-features': [], 'minimum-os': '4.19', 'minimum-libc': '2.36', 'abi': 'nvc-nova-2.0-elf-v1', 'runtime': runtime}
    identity = {'kind': 'function', 'package': 'demo', 'module': 'app', 'owner': None, 'name': 'main', 'execution': 'sync', 'params': []}
    logical = {'mode': 'value', 'type': 'int'}
    contract = {'symbol': '_NV4demo3app4main_vE', 'cc': 'sysv-amd64', 'execution': 'sync', 'receiver': None, 'params': [], 'result': logical, 'physical': {'params': [], 'result': {'type': 'i32', 'attributes': []}}}
    entity = {'id': digest(identity), 'identity': identity, 'contract': contract, 'contract-digest': digest(contract)}
    record = {'schema': 1, 'requires': ['nvc-2.0-static-link'], 'abi': target['abi'], 'target': target, 'runtime': runtime, 'package': {'origin': 'local:fuzz', 'namespace': 'demo', 'name': 'demo', 'version': '1.0.0'}, 'series': 'v1', 'variant': 'default', 'interface-digests': [], 'provides': [entity], 'needs': [], 'initialization': [], 'extensions': {'nvc-2.0-static-link': {'semantic-baseline': 'nova-2.0-2026-10-15', 'triple': 'x86_64-unknown-linux-gnu', 'data-layout': 'e-m:e-p270:32:32-p271:32:32-p272:64:64-i64:64-f80:128-n8:16:32:64-S128', 'module': 'app', 'entry': {'id': entity['id'], 'symbol': contract['symbol'], 'execution': 'sync', 'params': [], 'result': 'int', 'c-adapter': 'main'}, 'uses': []}}}
    write('protocol', 'record.json', jcs(record))
    write('protocol', 'archive-script', b'/* GNU static archive script */ GROUP ( /usr/lib/libm.a AS_NEEDED ( libaux.a ) )')
    declarations = json.loads(jcs(record))
    for row in declarations['provides']:
        row.pop('id'); row.pop('contract-digest')
    declarations['extensions']['nvc-2.0-static-link']['entry']['id'] = identity
    write('protocol', 'declarations.json', jcs(declarations))
    write('protocol', 'record.abi', frame('NOVAABI1', record))
    zero = 'sha256:' + '0' * 64
    file = {'path': 'app.o', 'kind': 'object', 'digest': zero}
    request = {'schema': 1, 'request-id': 'fuzz', 'operation': 'link', 'requires': ['nvc-2.0-static-link'], 'base-dir': '/fuzz', 'target': target, 'product-kind': 'executable', 'abi': target['abi'], 'runtime': runtime, 'inputs': [file], 'exports': [], 'outputs': {'primary': 'program'}, 'extensions': {'nvc-2.0-static-link': {'sdk': {'path': 'sdk.json', 'digest': zero}, 'root-package': 'demo', 'roles': ['application']}}}
    write('protocol', 'request.json', jcs(request))
    sdk = {'schema': 1, 'target': target, 'triple': 'x86_64-unknown-linux-gnu', 'runtime-version': '1.0.0', 'crt-before': [], 'crt-after': [], 'libraries': [], 'provides': [], 'linker-symbols': []}
    write('protocol', 'sdk.json', jcs(sdk))
    repository = pathlib.Path(__file__).resolve().parents[1]
    header = (repository / 'include/nvld/cache/Shape.h').read_text()
    policy = int(re.search(r'policyVersion\s*=\s*(\d+)', header).group(1))
    certificate = {'schema': 1, 'producer-build': 'fuzzer', 'policy-version': policy, 'target-key': zero, 'environment-key': zero, 'coverage': ['ordinary-archive', 'weak', 'common', 'comdat', 'archive-group', 'tls-normalization', 'link-order'], **{key: [] for key in ['input-occurrences', 'object-shapes', 'reads', 'decisions', 'admitted-order', 'group-owners', 'final-bindings', 'reference-origins', 'diagnostic-events']}}
    write('protocol', 'certificate', frame('NVRCERT1', certificate))
    cie_body = bytes([1, ord('z'), ord('R'), 0, 1, 0x78, 16, 1, 0x1b])
    cie = struct.pack('<II', 20, 0) + cie_body + bytes(7)
    fde = struct.pack('<IIII', 20, 28, 0, 4) + bytes(8)
    write('eh', 'frame', cie + fde + bytes(4))
    (destination / 'manifest.json').write_text(json.dumps({'schema': 1, 'seeds': rows}, indent=2) + '\n')
    print(json.dumps({'output': str(destination), 'seeds': len(rows)}))


if __name__ == '__main__':
    main()
