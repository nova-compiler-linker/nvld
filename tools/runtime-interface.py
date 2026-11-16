#!/usr/bin/env python3
"""Derive fixed SysV Runtime contracts from the shared C declarations, without LLVM libraries."""
import argparse
import hashlib
import json
import os
import pathlib
import re
import subprocess
import tempfile


def require(condition, message):
    if not condition:
        raise ValueError(message)


def canonical(value):
    # All keys are protocol-owned ASCII; C ABI descriptors have no user-defined keys.
    return json.dumps(value, sort_keys=True, separators=(',', ':'), ensure_ascii=False).encode()


def digest(data):
    return 'sha256:' + hashlib.sha256(data).hexdigest()


def write_atomic(path, data):
    handle, temporary = tempfile.mkstemp(prefix='.nvld-interface-', dir=path.parent)
    try:
        with os.fdopen(handle, 'wb') as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary): os.unlink(temporary)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['include-root', 'cxx', 'nm', 'archive', 'output']:
        parser.add_argument('--' + name, required=True)
    args = parser.parse_args()
    header = pathlib.Path(args.include_root).resolve()/'nvc/runtime/ABI.h'
    archive, output = pathlib.Path(args.archive).resolve(), pathlib.Path(args.output).resolve()
    source = pathlib.Path(__file__).with_suffix('.cpp.in')
    for protected in [header, archive, source]:
        require(output != protected and not (output.exists() and os.path.samefile(output, protected)), 'output aliases a source')
    header_bytes, archive_bytes = header.read_bytes(), archive.read_bytes()
    require(archive_bytes.startswith(b'!<arch>\n'), 'expected regular Runtime archive')
    text = header_bytes.decode('utf-8')
    # Only identifiers inside the extern-C declaration block are enumerated. C++
    # decltype then provides the actual types, not a second handwritten signature table.
    block = text[text.index('extern "C"'):]
    names = ['__nova_rt_v1_' + name for name in re.findall(r'NOVA_RUNTIME_NAME\(([A-Za-z_][A-Za-z_0-9]*)\)', block)]
    names += re.findall(r'\b(__nova_[A-Za-z_0-9]+)\s*\(', block)
    require(names and len(names) == len(set(names)), 'duplicate or absent Runtime declarations')
    require('#define NOVA_RUNTIME_NAME(name) __nova_rt_v1_##name' in text, 'unsupported Runtime naming policy')
    template = source.read_text()
    generated = template.replace('@DECLARATIONS@', '\n'.join('  DECLARE_RUNTIME(' + name + ');' for name in names))
    require('@DECLARATIONS@' not in generated, 'unexpanded Runtime declarations')
    with tempfile.TemporaryDirectory(prefix='nvld-runtime-interface-') as temporary:
        root = pathlib.Path(temporary)
        include = root/'include/nvc/runtime';include.mkdir(parents=True)
        (include/'ABI.h').write_bytes(header_bytes)
        code, executable, snapshot = root/'interface.cpp', root/'interface', root/'runtime.a'
        code.write_text(generated);snapshot.write_bytes(archive_bytes)
        subprocess.run([args.cxx, '-std=c++17', '-O2', '-I'+str(root/'include'), str(code), '-o', str(executable)],check=True,timeout=60)
        reflected = json.loads(subprocess.check_output([str(executable)],text=True,timeout=10))
        nm = subprocess.check_output([args.nm, '--defined-only', '--extern-only', '--format=posix', str(snapshot)],text=True,timeout=30)
    definitions = {}
    for line in nm.splitlines():
        fields = line.split()
        if fields and fields[0].startswith('__nova_'):
            require(len(fields) >= 2 and fields[1] == 'T', 'Runtime ABI definition must be a strong function: ' + fields[0])
            require(fields[0] not in definitions, 'multiple Runtime ABI definitions: ' + fields[0])
            definitions[fields[0]] = True
    require(set(definitions) == set(names), 'Runtime declarations and archive ABI definitions differ: ' + repr(sorted(set(definitions) ^ set(names))))
    entities = []
    for function in reflected:
        identity = dict(kind='runtime', package='nova', module='runtime', owner=None,
            name=function['symbol'], execution='sync', params=function['params'])
        contract = dict(symbol=function['symbol'], cc='sysv-amd64', execution='sync', receiver=None,
            params=function['params'], result=function['result'], physical=function['physical'])
        entities.append(dict(id=digest(canonical(identity)), identity=identity, contract=contract,
            **{'contract-digest':digest(canonical(contract)), 'archive':str(archive)}))
    result = {'schema':1, 'target':'x86_64-unknown-linux-gnu', 'abi-family':'nova-runtime-v1',
        'logical-type-policy':'native-c-abi-v1', 'header-digest':digest(header_bytes),
        'archive-digest':digest(archive_bytes), 'provides':entities}
    write_atomic(output, canonical(result) + b'\n')
    print(json.dumps(dict(success=True, entities=len(entities), digest=digest(output.read_bytes()))))


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        print(json.dumps(dict(success=False, error=str(error))))
        raise SystemExit(2)
