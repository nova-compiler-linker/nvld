#!/usr/bin/env python3
"""Run the shared N3 search with real LLD trial links and checked ELF layouts."""
import argparse
import hashlib
import json
import os
import pathlib
import struct
import shutil
import subprocess
import tempfile
import time


class InvalidLayout(ValueError):
    pass


def require(condition, message):
    if not condition:
        raise InvalidLayout(message)


def integer(value, maximum=(1 << 53) - 1):
    require(type(value) is int and 0 <= value <= maximum, 'invalid unsigned integer')
    return value


def load_json(path):
    def pairs(rows):
        result = {}
        for key, value in rows:
            require(key not in result, 'duplicate JSON key: ' + key)
            result[key] = value
        return result
    return json.loads(path.read_text(), object_pairs_hook=pairs)


def digest(data):
    return 'sha256:' + hashlib.sha256(data).hexdigest()


class Elf:
    def __init__(self, data, expected_type):
        self.data = data
        require(len(data) >= 64 and data[:7] == b'\x7fELF\x02\x01\x01', 'expected ELF64 LE')
        require(self.unpack('<HHI', 16) == (expected_type, 62, 1), 'wrong ELF type or target')
        offset = self.unpack('<Q', 40)[0]
        stride, count, names = self.unpack('<HHH', 58)
        require(stride == 64 and count > 0 and names < count, 'extended or invalid section table')
        self.sections = []
        for index in range(count):
            fields = self.unpack('<IIQQQQIIQQ', offset + index * 64)
            name, kind, flags, address, start, size, link, info, align, entsize = fields
            require(not align or align & (align - 1) == 0, 'invalid section alignment')
            if kind != 8:
                self.slice(start, size)
            self.sections.append(dict(index=index, name_offset=name, kind=kind, flags=flags,
                address=address, start=start, size=size, link=link, info=info,
                alignment=align or 1, entsize=entsize))
        strings = self.sections[names]
        table = self.slice(strings['start'], strings['size'])
        for section in self.sections:
            section['name'] = self.string(table, section['name_offset'])
        self.symbols = []
        tables = [s for s in self.sections if s['kind'] == 2]
        require(len(tables) == 1, 'one static symbol table required')
        symtab = tables[0]
        require(symtab['entsize'] == 24 and symtab['size'] % 24 == 0 and
                symtab['link'] < count, 'invalid symbol table')
        strings = self.sections[symtab['link']]
        table = self.slice(strings['start'], strings['size'])
        for offset in range(symtab['start'], symtab['start'] + symtab['size'], 24):
            name, info, other, section, value, size = self.unpack('<IBBHQQ', offset)
            require(section != 0xffff, 'extended symbol index outside adapter coverage')
            self.symbols.append(dict(name=self.string(table, name), binding=info >> 4,
                type=info & 15, visibility=other & 3, section=section, value=value, size=size))
        if expected_type == 2:
            phoff = self.unpack('<Q', 32)[0]
            stride, count = self.unpack('<HH', 54)
            require(stride == 56 and 0 < count < 0xffff, 'invalid program headers')
            self.loads = []
            for index in range(count):
                kind, flags, start, va, _, filesz, memsz, align = self.unpack('<IIQQQQQQ', phoff + index * stride)
                require(kind not in (2, 3), 'dynamic or interpreted image outside coverage')
                if kind == 1:
                    self.slice(start, filesz)
                    require(filesz <= memsz and not (flags & 2 and flags & 1), 'invalid LOAD permissions')
                    require(align <= 1 or (align & (align - 1) == 0 and va % align == start % align), 'invalid LOAD alignment')
                    self.loads.append((va, va + memsz, flags))
            entry = self.unpack('<Q', 24)[0]
            require(any(a <= entry < b and flags & 1 for a, b, flags in self.loads), 'entry is not executable')

    def slice(self, offset, size):
        require(0 <= offset <= len(self.data) and 0 <= size <= len(self.data) - offset, 'ELF range outside file')
        return self.data[offset:offset + size]

    def unpack(self, fmt, offset):
        return struct.unpack(fmt, self.slice(offset, struct.calcsize(fmt)))

    @staticmethod
    def string(table, offset):
        require(offset < len(table), 'string index outside table')
        end = table.find(b'\0', offset)
        require(end >= 0, 'unterminated ELF name')
        return table[offset:end].decode('utf-8')


def union_pages(ranges):
    result = 0
    end = 0
    for left, right in sorted(ranges):
        result += max(0, right - max(left, end))
        end = max(end, right)
    return result


def write_atomic(path, data, mode):
    fd, temporary = tempfile.mkstemp(prefix='.nvld-n3-', dir=path.parent)
    try:
        with os.fdopen(fd, 'wb') as stream:
            stream.write(data)
            stream.flush()
            os.fchmod(stream.fileno(), mode)
            os.fsync(stream.fileno())
        os.replace(temporary, path)
    finally:
        if os.path.exists(temporary):
            os.unlink(temporary)


class Adapter:
    def __init__(self, manifest, base, lld, search, entry, temporary):
        require(manifest['schema'] == 1, 'unknown manifest schema')
        self.manifest, self.lld, self.search, self.entry = manifest, lld, search, entry
        self.root = temporary
        self.inputs, self.identities, self.items = [], [], []
        names = set()
        for descriptor in manifest['inputs']:
            source = (base / descriptor['path']).resolve()
            data = source.read_bytes()
            require(digest(data) == descriptor['digest'], 'input digest mismatch: ' + str(source))
            # Private copies bind every trial to the same bytes even if the build edits originals.
            path = temporary / ('input-' + str(len(self.inputs)) + '.o')
            path.write_bytes(data)
            self.inputs.append(path)
            self.identities.append(dict(path=str(source), digest=digest(data)))
            obj = Elf(data, 1)
            require(not any(s['kind'] == 17 for s in obj.sections), 'COMDAT outside external adapter coverage')
            for symbol in obj.symbols:
                if symbol['section'] and symbol['binding']:
                    require(symbol['binding'] == 1 and symbol['type'] != 10, 'weak, unique or IFUNC outside coverage')
                    require(symbol['name'] not in names, 'ambiguous global symbol: ' + symbol['name'])
                    names.add(symbol['name'])
            for section in obj.sections:
                if not section['flags'] & 2 or not section['size']:
                    continue
                flags = section['flags']
                require(not flags & (0x10 | 0x20 | 0x80 | 0x200 | 0x400 | 0x800), 'special allocated section outside coverage')
                require(not (flags & 1 and flags & 4), 'writable executable input')
                if flags & 1:
                    require(section['name'] in ('.data', '.bss') or section['name'].startswith(('.data.', '.bss.')), 'special RW section outside coverage')
                    continue
                code = bool(flags & 4)
                family = '.text' if code else '.rodata'
                require(section['kind'] == 1 and (section['name'] == family or section['name'].startswith(family + '.')), 'unsupported reorderable section')
                anchors = [s for s in obj.symbols if s['section'] == section['index'] and s['binding'] == 1]
                require(len(anchors) == 1 and anchors[0]['value'] == 0 and anchors[0]['size'] == section['size'], 'one full-section global anchor required')
                anchor = anchors[0]
                require(anchor['name'] and not any(c.isspace() or c == '\0' for c in anchor['name']), 'unrepresentable ordering symbol')
                self.items.append(dict(id=len(self.items), symbol=anchor['name'], size=section['size'],
                    alignment=section['alignment'], code=code, output=family,
                    object=len(self.inputs) - 1, section=section['index']))
        require(self.items, 'no orderable sections')
        self.by_name = {item['symbol']: item for item in self.items}
        self.phases = []
        heat = {item['id']: [False, 0, 0] for item in self.items}
        phase_names = set()
        for p, phase in enumerate(manifest['phases']):
            require(isinstance(phase['id'], str) and phase['id'] not in phase_names, 'invalid phase identity')
            phase_names.add(phase['id'])
            weight, budget = integer(phase['weight']), integer(phase['page-budget'])
            require(weight > 0, 'phase weight must be positive')
            accesses = []
            for access in phase['accesses']:
                item = self.by_name[access['symbol']]
                offset, length = integer(access['offset']), integer(access['length'])
                require(offset <= item['size'] and length <= item['size'] - offset, 'access outside input section')
                require(access['kind'] == ('code' if item['code'] else 'readonly'), 'profile permission mismatch')
                if not length:
                    continue
                accesses.append((item['id'], offset, length, item['code']))
                h = heat[item['id']]
                if not h[0]:
                    h[1] = p
                h[0], h[2] = True, integer(h[2] + weight)
            self.phases.append((weight, budget, accesses))
        require(any(h[0] for h in heat.values()), 'profile has no accesses')
        self.heat = heat
        self.baseline_size = None
        self.links = 0
        self.link_ns = 0
        self.budget = integer(manifest.get('candidate-budget', 64), 1000000)
        self.growth_limit = integer(manifest.get('max-growth-bytes', 65536))
        self.lambda_ = integer(manifest.get('lambda', 1))
        self.mu = integer(manifest.get('mu', 0))

    def layout(self, order=None):
        image = self.root / 'trial.elf'
        command = [self.lld, '-static', '--no-gc-sections', '--icf=none', '--no-relax',
            '--build-id=none', '--fatal-warnings', '-e', self.entry, '-o', str(image)]
        if order is not None:
            symbols = [self.items[i]['symbol'] for output in order for i in output['items']]
            ordering = self.root / 'symbols.order'
            ordering.write_text('\n'.join(symbols) + '\n')
            command += ['--symbol-ordering-file=' + str(ordering)]
        command += [str(path) for path in self.inputs]
        start = time.perf_counter_ns()
        completed = subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
        self.link_ns += time.perf_counter_ns() - start
        self.links += 1
        require(completed.returncode == 0, 'LLD rejected trial: ' + completed.stderr.decode(errors='replace')[:2048])
        data = image.read_bytes()
        elf = Elf(data, 2)
        symbols = {s['name']: s for s in elf.symbols if s['binding'] == 1 and s['section']}
        addresses, outputs, intervals = {}, {}, []
        for item in self.items:
            require(item['symbol'] in symbols, 'LLD omitted ordering anchor')
            symbol = symbols[item['symbol']]
            require(symbol['section'] < len(elf.sections), 'invalid final symbol section')
            section = elf.sections[symbol['section']]
            a, n = symbol['value'], item['size']
            require(section['name'] == item['output'] and symbol['size'] == n, 'LLD changed the expected section unit')
            require(a % item['alignment'] == 0 and section['address'] <= a and a + n <= section['address'] + section['size'], 'invalid final item interval')
            require(any(lo <= a and a + n <= hi and bool(flags & 1) == item['code'] and not flags & 2
                        for lo, hi, flags in elf.loads), 'final item permission mismatch')
            addresses[item['id']] = a
            outputs.setdefault(symbol['section'], []).append(item['id'])
            intervals.append((a, a + n))
        intervals.sort()
        require(all(a[1] <= b[0] for a, b in zip(intervals, intervals[1:])), 'overlapping final item ranges')
        actual = [dict(output=key, items=sorted(items, key=addresses.get)) for key, items in sorted(outputs.items())]
        if order is not None:
            require(actual == order, 'symbol ordering did not preserve the proposed domains')
        return data, addresses, actual

    def evaluate(self, order):
        try:
            data, addresses, _ = self.layout(order)
            growth = max(0, len(data) - self.baseline_size)
            require(growth <= self.growth_limit, 'file growth cap exceeded')
        except InvalidLayout:
            return dict(valid=False)
        phases = []
        for weight, budget, accesses in self.phases:
            ranges = {False: [], True: []}
            for item, offset, length, code in accesses:
                start = addresses[item] + offset
                ranges[code].append((start // 4096, (start + length - 1) // 4096 + 1))
            phases.append(dict(code=union_pages(ranges[True]), readonly=union_pages(ranges[False]), weight=weight, budget=budget))
        return dict(valid=True, growth=growth, phases=phases,
            addresses=[dict(id=i, address=hex(a)) for i, a in sorted(addresses.items())])

    def run(self):
        data, _, initial = self.layout()
        self.baseline_size = len(data)
        # Verify that a complete ordering file can reproduce the natural layout first.
        ordered, _, _ = self.layout(initial)
        require(ordered == data, 'explicit baseline ordering differs from natural LLD output')
        domains = [dict(output=o['output'], begin=0, end=len(o['items'])) for o in initial if len(o['items']) > 1]
        problem = dict(schema=1, initial=initial, domains=domains, seeds=[],
            items=[dict(id=i, hot=h[0], **{'first-phase': h[1]}, heat=h[2]) for i, h in sorted(self.heat.items())],
            **{'candidate-budget': self.budget, 'lambda': self.lambda_, 'mu': self.mu})
        process = subprocess.Popen([self.search], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        def send(value):
            process.stdin.write(json.dumps(value, separators=(',', ':')) + '\n')
            process.stdin.flush()
        try:
            send(problem)
            while True:
                line = process.stdout.readline(4 * 1024 * 1024 + 1)
                require(line.endswith('\n') and len(line) <= 4 * 1024 * 1024, 'search helper closed or exceeded frame limit')
                message = json.loads(line)
                if message['kind'] == 'evaluate':
                    send(self.evaluate(message['order']))
                else:
                    require(message['kind'] == 'result', 'search failed: ' + message.get('message', 'invalid response'))
                    report = message
                    break
            process.stdin.close()
            require(process.wait(timeout=10) == 0, 'search helper failed after result')
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
        # Re-link the winner and compare every cost component with its trial score.
        response = self.evaluate(report['order'])
        require(response['valid'], 'final order failed revalidation')
        weighted = sum(p['weight'] * (p['code'] + p['readonly']) for p in response['phases'])
        excess = sum(p['weight'] * max(0, p['code'] + p['readonly'] - p['budget']) ** 2 for p in response['phases'])
        objective = weighted + self.lambda_ * excess + self.mu * response['growth']
        require(str(objective) == report['final']['objective'] and str(weighted) == report['final']['weighted-pages']
                and str(excess) == report['final']['weighted-excess-squared'] and response['growth'] == report['final']['growth'] and
                [dict(code=p['code'], readonly=p['readonly']) for p in response['phases']] == report['final']['phases'], 'final cost differs from trial')
        image = (self.root / 'trial.elf').read_bytes()
        report.update(inputs=self.identities, items=self.items, layout=response['addresses'], **{'image-digest': digest(image),
            'lld-binary-digest': digest(pathlib.Path(self.lld).read_bytes()),
            'search-binary-digest': digest(pathlib.Path(self.search).read_bytes()),
            'link-options': ['-static', '--no-gc-sections', '--icf=none', '--no-relax', '--build-id=none', '--fatal-warnings'],
            'lld-version': subprocess.check_output([self.lld, '--version'], text=True).strip(),
            'link-invocations': self.links, 'trial-link-nanoseconds': str(self.link_ns),
            'coverage': 'explicit-objects-unique-full-section-global-anchors',
            'symbol-order': [self.items[i]['symbol'] for o in report['order'] for i in o['items']]})
        return image, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('lld', 'search', 'manifest', 'output', 'report'):
        parser.add_argument('--' + name, required=True)
    parser.add_argument('--entry', default='_start')
    parser.add_argument('--order-file')
    args = parser.parse_args()
    manifest = pathlib.Path(args.manifest).resolve()
    output, report_path = pathlib.Path(args.output).resolve(), pathlib.Path(args.report).resolve()
    order_path = pathlib.Path(args.order_file).resolve() if args.order_file else report_path.with_suffix('.order')
    args.lld, args.search = (str(pathlib.Path(shutil.which(value) or value).absolute()) for value in (args.lld, args.search))
    descriptor = load_json(manifest)
    protected = [manifest] + [(manifest.parent / x['path']).resolve() for x in descriptor['inputs']]
    def aliases(a, b):
        return a == b or (a.exists() and b.exists() and os.path.samefile(a, b))
    destinations = (output, report_path, order_path)
    require(all(not aliases(a, b) for i, a in enumerate(destinations) for b in destinations[i + 1:]), 'output artifacts alias')
    require(all(not aliases(path, source) for path in destinations for source in protected), 'output aliases an input')
    with tempfile.TemporaryDirectory(prefix='nvld-lld-n3-') as temporary:
        adapter = Adapter(descriptor, manifest.parent, args.lld, args.search, args.entry, pathlib.Path(temporary))
        image, report = adapter.run()
        report['manifest-digest'] = digest(manifest.read_bytes())
        encoded = (json.dumps(report, indent=2) + '\n').encode()
        write_atomic(output, image, 0o755)
        try:
            write_atomic(order_path, ('\n'.join(report['symbol-order']) + '\n').encode(), 0o644)
            write_atomic(report_path, encoded, 0o644)
        except OSError as error:
            print(json.dumps(dict(success=True, warning='image published; auxiliary artifact failed: ' + str(error), digest=report['image-digest'])))
            return
        print(json.dumps(dict(success=True, digest=report['image-digest'], evaluated=report['evaluated'], improved=report['improved'])))


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.SubprocessError) as error:
        print(json.dumps(dict(success=False, error=str(error))))
        raise SystemExit(2)
