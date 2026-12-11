#!/usr/bin/env python3
"""Design evidence only: algebra checks and unmodified LLD ELF probes.

No NVLD implementation or patched LLD performance claims are made here.
Requires Python 3 and LLVM clang, ld.lld, llvm-ar. Outputs JSON to stdout.
"""

import argparse
import hashlib
import itertools
import json
from pathlib import Path
import random
import shutil
import struct
import subprocess
import tempfile


def align(x, a):
    return (x + a - 1) // a * a


def compose(f, g):
    a, b, c = f
    d, e, h = g
    if a >= d:
        result = a, b, align(c + e, d) + h
    else:
        result = d, b + align(c + e, a), h
    a, b, c = result
    return a, b % a, c + b // a * a


def evaluate(f, x):
    a, b, c = f
    return align(x + b, a) + c


def summarize(seq):
    f = (1, 0, 0)
    for a, size in seq:
        f = compose(f, (a, 0, size))
    return f


def sequential(seq, x):
    addresses = []
    for a, size in seq:
        x = align(x, a)
        addresses.append(x)
        x += size
    return addresses, x


def algebra():
    items = list(itertools.product((1, 2, 4, 8), (0, 1, 3, 8)))
    sequences = checks = 0
    for length in range(5):
        for seq in itertools.product(items, repeat=length):
            f = summarize(seq)
            for start in range(16):
                assert evaluate(f, start) == sequential(seq, start)[1]
                checks += 1
            sequences += 1
    rng = random.Random(20261116)
    for _ in range(20000):
        fs = [summarize([(1 << rng.randrange(32), rng.randrange(1 << 32))
                         for _ in range(rng.randrange(20))]) for j in range(3)]
        f, g, h = fs
        assert compose(compose(f, g), h) == compose(f, compose(g, h))
    # Aligning an entire group to its maximum alignment adds avoidable padding.
    seq = [(1, 1), (8, 1)]
    exact = sequential(seq, 1)[1]
    rounded_group = align(1, 8) + sequential(seq, 0)[1]
    assert (exact, rounded_group) == (9, 17)
    return dict(sequences=sequences, start_checks=checks,
                associativity_checks=20000, seed=20261116,
                group_example=dict(start=1, exact_end=exact,
                                   rounded_group_end=rounded_group))


def command(args, cwd=None):
    return subprocess.run([str(x) for x in args], cwd=cwd, check=True,
                          text=True, stdout=subprocess.PIPE,
                          stderr=subprocess.PIPE).stdout


def elf(path):
    """Read only ELF64-LE symtab and program headers for generated fixtures."""
    data = path.read_bytes()
    assert data[:6] == b'\x7fELF\x02\x01'
    hdr = struct.unpack_from('<16sHHIQQQIHHHHHH', data)
    sections = [struct.unpack_from('<IIQQQQIIQQ', data, hdr[6] + i * hdr[11])
                for i in range(hdr[12])]
    symbols = {}
    for sh in sections:
        if sh[1] != 2:
            continue
        st = sections[sh[6]]
        strings = data[st[4]:st[4] + st[5]]
        for off in range(sh[4], sh[4] + sh[5], sh[9]):
            name, info, other, ndx, value, size = struct.unpack_from('<IBBHQQ', data, off)
            if name and ndx:
                end = strings.index(b'\0', name)
                symbols[strings[name:end].decode()] = (value, size, ndx)
    loads = []
    for i in range(hdr[10]):
        ph = struct.unpack_from('<IIQQQQQQ', data, hdr[5] + i * hdr[9])
        if ph[0] == 1:
            loads.append(dict(flags=ph[1], address=ph[3], size=ph[6]))
        assert ph[0] not in (2, 3), 'unexpected dynamic segment or interpreter'
    return symbols, loads


def assemble(clang, root, name, source):
    src = root / (name + '.s')
    obj = root / (name + '.o')
    src.write_text(source + '\n.section .note.GNU-stack,"",@progbits\n')
    command([clang, '--target=x86_64-unknown-linux-gnu', '-c', src, '-o', obj])
    return obj


def alignment_elf(clang, lld, root):
    rng = random.Random(20261116)
    seq = [(1 << rng.randrange(9), rng.randrange(1, 65)) for _ in range(1024)]
    source = []
    for i, (a, size) in enumerate(seq):
        source += [f'.section .text.scan.{i},"ax",@progbits', f'.balign {a}',
                   f'.globl scan{i}', f'scan{i}:', f'.space {size}, 0x90']
    obj = assemble(clang, root, 'alignment', '\n'.join(source))
    script = root / 'alignment.ld'
    script.write_text('SECTIONS { . = 0x401000; .text : { *(.text.scan.*) } }\n')
    out = root / 'alignment.elf'
    command([lld, '-static', '-e', 'scan0', '-T', script, obj, '-o', out])
    symbols, _ = elf(out)
    expected, end = sequential(seq, 0x401000)
    for i, address in enumerate(expected):
        assert symbols[f'scan{i}'][0] == address
    # Exercise differing block boundaries against actual LLD addresses.
    for block_size in (1, 7, 64, 257, 1024):
        cursor = 0x401000
        for i in range(0, len(seq), block_size):
            block = seq[i:i + block_size]
            addresses, stop = sequential(block, cursor)
            assert addresses == expected[i:i + block_size]
            assert evaluate(summarize(block), cursor) == stop
            cursor = stop
        assert cursor == end
    return dict(sections=1024, matching_addresses=1024,
                block_sizes=[1, 7, 64, 257, 1024], end=end)


def archive_change(clang, lld, ar, root):
    app = assemble(clang, root, 'app',
                   '.text\n.globl _start\n_start:\ncall selected\n'
                   'mov %eax,%edi\nmov $60,%eax\nsyscall')
    a = assemble(clang, root, 'a', '.text\n.globl unused\nunused: ret')
    b = assemble(clang, root, 'b', '.text\n.globl selected\nselected: mov $42,%eax\nret')
    command([ar, 'rcs', root / 'A.a', a])
    command([ar, 'rcs', root / 'B.a', b])
    old_digest = hashlib.sha256((root / 'B.a').read_bytes()).hexdigest()
    def link(name):
        log = root / (name + '.why')
        command([lld, '-static', '--build-id=none', '-e', '_start',
                 '--why-extract=' + str(log), app, root / 'A.a', root / 'B.a',
                 '-o', root / (name + '.elf')])
        text = log.read_text()
        assert 'selected' in text
        return text
    before = link('before')
    assert 'B.a(b.o)' in before
    a = assemble(clang, root, 'a', '.text\n.globl selected\nselected: mov $7,%eax\nret')
    command([ar, 'rcs', root / 'A.a', a])
    after = link('after')
    assert 'A.a(a.o)' in after
    assert hashlib.sha256((root / 'B.a').read_bytes()).hexdigest() == old_digest
    return dict(old_provider='B.a(b.o)', new_provider='A.a(a.o)',
                old_provider_archive_unchanged=True,
                purpose='negative-lookup counterexample, no cache implementation')


PHASES = [((0, 2), (0, 2)), ((2, 3), (1, 2)), ((0, 3), (1, 3)),
          ((2, 3), (0, 3)), ((1, 3), (0, 1)), ((1, 3), (0, 2)),
          ((2, 3), (0, 1)), ((1, 3), (1, 3))]
PAIRINGS = [((0, 1), (2, 3)), ((0, 2), (1, 3)), ((0, 3), (1, 2))]


def joint_layout(clang, lld, root):
    source = []
    for prefix, kind, flags in [('c', '.text', 'ax'), ('d', '.rodata', 'a')]:
        for i in range(4):
            source += [f'.section {kind}.{prefix}{i},"{flags}",@progbits',
                       '.balign 2048', f'.globl {prefix}{i}', f'{prefix}{i}:',
                       f'.size {prefix}{i},2048', '.space 2048,0x90']
    obj = assemble(clang, root, 'joint', '\n'.join(source))
    counts = {}
    for ci, cp in enumerate(PAIRINGS):
        for di, dp in enumerate(PAIRINGS):
            order = root / 'order.txt'
            order.write_text(''.join(f'{prefix}{i}\n' for prefix, pairs in [('c', cp), ('d', dp)]
                                     for pair in pairs for i in pair))
            out = root / f'joint-{ci}-{di}.elf'
            command([lld, '-static', '-e', 'c0', '--build-id=none',
                     '--section-start=.text=0x401000',
                     '--section-start=.rodata=0x410000',
                     '--symbol-ordering-file=' + str(order), obj, '-o', out])
            symbols, loads = elf(out)
            assert not any(p['flags'] & 1 and p['flags'] & 2 for p in loads)
            for prefix, pairs in [('c', cp), ('d', dp)]:
                actual = sorted(range(4), key=lambda i: symbols[f'{prefix}{i}'][0])
                assert actual == [i for pair in pairs for i in pair]
                for i in range(4):
                    address, size, _ = symbols[f'{prefix}{i}']
                    assert address // 4096 == (address + size - 1) // 4096
                    expected_flags = 5 if prefix == 'c' else 4
                    assert any(p['flags'] == expected_flags and p['address'] <= address
                               and address + size <= p['address'] + p['size'] for p in loads)
            cs = [len({symbols[f'c{i}'][0] // 4096 for i in phase[0]}) for phase in PHASES]
            ds = [len({symbols[f'd{i}'][0] // 4096 for i in phase[1]}) for phase in PHASES]
            counts[ci, di] = cs, ds
    # Each side has a unique minimum for its own total phase page touches.
    ctot = [sum(counts[i, 0][0]) for i in range(3)]
    dtot = [sum(counts[0, i][1]) for i in range(3)]
    assert ctot.count(min(ctot)) == dtot.count(min(dtot)) == 1
    separate = ctot.index(min(ctot)), dtot.index(min(dtot))
    def score(pair):
        cs, ds = counts[pair]
        return sum(max(0, c + d - 3) ** 2 for c, d in zip(cs, ds))
    def objective(pair):
        return sum(map(sum, counts[pair])) + score(pair)
    best = min(counts, key=lambda pair: (objective(pair), pair))
    assert separate == (1, 1) and score(separate) == 3
    assert best == (0, 1) and score(best) == 1
    assert objective(separate) == 27 and objective(best) == 26
    return dict(page_size=4096, section_size=2048, phases=PHASES,
                code_independent_totals=ctot, data_independent_totals=dtot,
                independent_pair=separate, independent_penalty=score(separate),
                joint_pair=best, joint_penalty=score(best),
                independent_objective=objective(separate), joint_objective=objective(best),
                independent_total_touches=sum(map(sum, counts[separate])),
                joint_total_touches=sum(map(sum, counts[best])),
                independent_counts=counts[separate], joint_counts=counts[best],
                elf_layouts_checked=len(counts), rx_r_permissions_verified=True,
                purpose='objective non-separability; no runtime latency claim')


def find_tool(name):
    candidate = shutil.which(name)
    if candidate:
        return candidate
    for directory in ('/opt/homebrew/opt/llvm@18/bin', '/opt/homebrew/opt/llvm/bin'):
        path = Path(directory) / name
        if path.exists():
            return str(path)
    raise RuntimeError(f'{name} not found; pass its explicit path')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('clang', 'lld', 'ar'):
        parser.add_argument('--' + name)
    args = parser.parse_args()
    clang = args.clang or find_tool('clang')
    lld = args.lld or find_tool('ld.lld')
    ar = args.ar or find_tool('llvm-ar')
    with tempfile.TemporaryDirectory(prefix='nvld-novelty-') as temp:
        root = Path(temp)
        result = dict(
            evidence_level='models and unmodified LLD only; this probe does not exercise NVLD or patched LLD',
            tools={name: command([tool, '--version']).splitlines()[0]
                   for name, tool in [('clang', clang), ('lld', lld), ('ar', ar)]},
            n1_algebra=algebra(), n1_elf=alignment_elf(clang, lld, root),
            n2_archive=archive_change(clang, lld, ar, root),
            n3_joint=joint_layout(clang, lld, root))
    print(json.dumps(result, indent=2, ensure_ascii=False))


if __name__ == '__main__':
    main()
