#!/usr/bin/env python3
"""Conservative full-lazy-shape certificate and closed-object replay for LLD."""
import argparse
import hashlib
import importlib.util
import json
import os
import pathlib
import shutil
import struct
import subprocess
import sys
import tempfile
import time

_HELPER = pathlib.Path(__file__).resolve().parents[1] / 'n3' / 'order.py'
_spec = importlib.util.spec_from_file_location('nvld_lld_layout', _HELPER)
_layout = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(_layout)
Elf, require, InvalidLayout = _layout.Elf, _layout.require, _layout.InvalidLayout


def sha(data):
    return 'sha256:' + hashlib.sha256(data).hexdigest()


def canonical(value):
    # All object keys are protocol-owned ASCII; identities occur only as values.
    return json.dumps(value, sort_keys=True, separators=(',', ':'), ensure_ascii=False).encode()


def digest_text(value):
    return isinstance(value, str) and len(value) == 71 and value.startswith('sha256:') and all(c in '0123456789abcdef' for c in value[7:])


def object_shape(data):
    obj = Elf(data, 1)
    require(not any(s['name'] in ('.deplibs', '.llvm.dependent-libraries', '.llvm.dyndbg') or
                    s['kind'] in (0x6fff4c04, 0x6fff4c0b) for s in obj.sections), 'dependent libraries or dynamic debugging outside coverage')
    require(not any('@' in s['name'] for s in obj.symbols), 'versioned symbols outside coverage')
    control = bytearray(data)
    for section in obj.sections:
        # Everything except ordinary allocated contents is validated byte for byte:
        # all headers, symbol declarations/values, relocations, strings, groups,
        # notes, EH, archive directory entries and negative lazy candidates.
        if section['kind'] == 1 and section['flags'] & 2 and section['name'] != '.eh_frame':
            begin, size = section['start'], section['size']
            control[begin:begin + size] = bytes(size)
    return sha(control), control


def archive_members(data):
    require(data.startswith(b'!<arch>\n'), 'not a regular GNU archive')
    cursor, long_names = 8, b''
    result = []
    names = set()
    while cursor < len(data):
        require(cursor + 60 <= len(data) and data[cursor + 58:cursor + 60] == b'`\n', 'invalid archive header')
        field = data[cursor:cursor + 16].decode('ascii').rstrip()
        size_text = data[cursor + 48:cursor + 58].decode('ascii').strip()
        require(size_text.isdecimal(), 'invalid archive size')
        size, begin = int(size_text), cursor + 60
        end = begin + size
        require(end <= len(data), 'archive member outside file')
        if field == '//':
            long_names = data[begin:end]
        elif field not in ('/', '/SYM64/'):
            if field.startswith('/'):
                require(field[1:].isdecimal(), 'unsupported archive name format')
                offset = int(field[1:])
                require(offset < len(long_names), 'archive long-name offset outside table')
                stop = long_names.find(b'/\n', offset)
                require(stop >= 0, 'unterminated archive long name')
                name = long_names[offset:stop].decode('utf-8')
            else:
                require(field.endswith('/') and not field.startswith('#1/'), 'BSD archive outside coverage')
                name = field[:-1]
            require(name and name not in names and '\n' not in name and '(' not in name and ')' not in name,
                    'duplicate or unrepresentable archive member name')
            names.add(name)
            result.append((name, begin, end))
        cursor = end + (size & 1)
        if size & 1:
            require(end < len(data) and data[end:end + 1] == b'\n', 'invalid archive padding')
    require(cursor == len(data), 'archive trailing bytes')
    return result


def frame_certificate(payload):
    encoded = canonical(payload)
    require(len(encoded) <= 64 * 1024 * 1024, 'certificate exceeds adapter budget')
    return b'LLDCERT1' + struct.pack('<Q', len(encoded)) + hashlib.sha256(encoded).digest() + encoded


def load_certificate(path):
    try:
        with path.open('rb') as source:
            data = source.read(64 * 1024 * 1024 + 49)
        require(48 <= len(data) <= 64 * 1024 * 1024 + 48 and data[:8] == b'LLDCERT1', 'invalid certificate header')
        require(struct.unpack_from('<Q', data, 8)[0] == len(data) - 48, 'invalid certificate length')
        require(hashlib.sha256(data[48:]).digest() == data[16:48], 'invalid certificate digest')
        def pairs(rows):
            result = {}
            for key, value in rows:
                require(key not in result, 'duplicate certificate key')
                result[key] = value
            return result
        payload = json.loads(data[48:], object_pairs_hook=pairs)
        require(canonical(payload) == data[48:], 'noncanonical certificate')
        return payload, len(data), ''
    except (OSError, ValueError, UnicodeError, struct.error) as error:
        return None, 0, str(error)


class Closure:
    def __init__(self, descriptor, base, lld, entry, temporary):
        require(descriptor['schema'] == 1, 'unknown closure manifest schema')
        require(set(descriptor) <= {'schema', 'inputs', 'undefined'}, 'unknown closure manifest key')
        self.root, self.lld, self.entry = temporary, lld, entry
        self.inputs, self.identities, self.shapes, self.objects, self.trace_keys = [], [], [], {}, {}
        self.explicit = []
        self.reason = ''
        self.link_count, self.link_ns = 0, 0
        roots = descriptor.get('undefined', [])
        require(isinstance(roots, list) and all(isinstance(r, str) and r and '\0' not in r for r in roots), 'invalid undefined roots')
        self.flags = ['-static', '--build-id=none', '--no-gc-sections', '--icf=none', '--no-relax', '--fatal-warnings', '-e', entry]
        for root in roots:
            self.flags += ['--undefined=' + root]
        shape_start = time.perf_counter_ns()
        for occurrence, item in enumerate(descriptor['inputs']):
            require(set(item) == {'path', 'digest'}, 'invalid input descriptor')
            source = (base / item['path']).resolve()
            data = source.read_bytes()
            require(sha(data) == item['digest'], 'input digest mismatch: ' + str(source))
            archive = data.startswith(b'!<arch>\n')
            path = temporary / ('input-' + str(occurrence) + ('.a' if archive else '.o'))
            path.write_bytes(data)
            self.inputs.append(path)
            self.identities.append(dict(path=str(source), digest=sha(data)))
            key = str(occurrence)
            try:
                if archive:
                    control = bytearray(data)
                    members = []
                    for ordinal, (name, begin, end) in enumerate(archive_members(data)):
                        member = data[begin:end]
                        shape, masked = object_shape(member)
                        member_key = key + ':' + str(ordinal)
                        member_path = temporary / ('member-' + key + '-' + str(ordinal) + '.o')
                        member_path.write_bytes(member)
                        self.objects[member_key] = member_path
                        self.trace_keys[str(path) + '(' + name + ')'] = member_key
                        control[begin:end] = masked
                        members.append(dict(key=member_key, name=name, shape=shape))
                    self.shapes.append(dict(key=key, kind='archive', shape=sha(control), members=members))
                else:
                    shape, _ = object_shape(data)
                    self.objects[key] = path
                    self.trace_keys[str(path)] = key
                    self.explicit.append(key)
                    self.shapes.append(dict(key=key, kind='object', shape=shape))
            except (ValueError, UnicodeError, struct.error) as error:
                self.reason = str(error)
        self.shape_ns = time.perf_counter_ns() - shape_start
        self.environment = sha(canonical(dict(schema=1, policy=1, lld=sha(pathlib.Path(lld).read_bytes()),
            adapter=sha(pathlib.Path(__file__).read_bytes()), reader=sha(_HELPER.read_bytes()),
            paths=[i['path'] for i in self.identities], flags=self.flags)))

    def link(self, selected=None):
        output = self.root / 'trial.elf'
        inputs = self.inputs if selected is None else [self.objects[key] for key in selected]
        command = [self.lld, *self.flags, '--trace', '-o', str(output), *map(str, inputs)]
        begin = time.perf_counter_ns()
        result = subprocess.run(command, capture_output=True, text=True, timeout=120)
        self.link_count += 1
        self.link_ns += time.perf_counter_ns() - begin
        require(result.returncode == 0, 'LLD link failed: ' + result.stderr[:4096])
        data = output.read_bytes()
        Elf(data, 2)
        return data, result.stdout.splitlines()

    def validate(self, payload):
        require(isinstance(payload, dict) and set(payload) == {'schema', 'policy', 'environment', 'shapes', 'source-digests', 'selected', 'proof'}, 'invalid certificate schema')
        require(type(payload['schema']) is int and payload['schema'] == 1 and type(payload['policy']) is int and payload['policy'] == 1, 'unknown certificate policy')
        require(payload['environment'] == self.environment, 'environment changed')
        require(payload['shapes'] == self.shapes, 'current lazy control shape changed')
        digests = payload['source-digests']
        require(isinstance(digests, list) and len(digests) == len(self.identities) and all(digest_text(d) for d in digests), 'invalid source digest table')
        plan = payload['selected']
        require(isinstance(plan, list) and len(plan) == len(set(plan)) and all(isinstance(key, str) and key in self.objects for key in plan), 'invalid admission plan')
        require(all(key in plan for key in self.explicit), 'plan omitted an explicit object')
        proof = payload['proof']
        require(isinstance(proof, dict) and set(proof) == {'native-image', 'closed-image'} and
                digest_text(proof['native-image']) and proof['native-image'] == proof['closed-image'], 'missing native/closed byte equality proof')
        return plan

    def run(self, certificate, mode, verify_hit=False):
        old, old_size, miss = load_certificate(certificate) if mode != 'refresh' else (None, 0, 'refresh requested')
        payload, status, selected = None, 'miss', None
        if self.reason:
            status, miss = 'not-applicable', self.reason
        elif old is not None:
            try:
                selected = self.validate(old)
                status, miss = 'hit', ''
            except (ValueError, TypeError, KeyError) as error:
                miss = str(error)
        verified = False
        if status == 'hit':
            try:
                image, _ = self.link(selected)
                if old['source-digests'] == [item['digest'] for item in self.identities]:
                    require(sha(image) == old['proof']['closed-image'], 'unchanged-input replay digest differs from proof')
                if verify_hit:
                    native, _ = self.link()
                    require(native == image, 'explicit native audit differs from replay')
                    verified = True
            except InvalidLayout as error:
                status, miss, selected = 'miss', 'closed replay failed: ' + str(error), None
        if status != 'hit':
            image, trace = self.link()
            if not self.reason:
                try:
                    selected = [self.trace_keys[line] for line in trace]
                    require(len(selected) == len(set(selected)) and all(k in selected for k in self.explicit), 'trace does not describe a unique complete admission order')
                    closed, _ = self.link(selected)
                    require(closed == image, 'closed-object replay differs from native LLD bytes')
                    payload = dict(schema=1, policy=1, environment=self.environment, shapes=self.shapes,
                        **{'source-digests': [item['digest'] for item in self.identities]}, selected=selected, proof={'native-image': sha(image), 'closed-image': sha(closed)})
                    self.validate(payload)
                except (ValueError, KeyError) as error:
                    status, miss, selected = 'not-applicable', str(error), None
        report = dict(schema=1, status=status, reason=miss, inputs=self.identities,
            **{'policy':'full-lazy-control-shape-v1', 'environment':self.environment,
               'shape-nanoseconds':str(self.shape_ns), 'link-nanoseconds':str(self.link_ns),
               'link-invocations':self.link_count, 'explicit-native-audit':verified, 'shape-objects':len(self.objects),
               'selected-objects':len(selected) if selected is not None else None,
               'skipped-lazy-objects':len(self.objects)-len(selected) if selected is not None else 0,
               'certificate-bytes':old_size if status=='hit' else 0, 'image-digest':sha(image),
               'lld-version':subprocess.check_output([self.lld,'--version'],text=True).strip(),
               'coverage':'explicit-objects-and-regular-GNU-archives; no dependent libraries, versions, scripts or LTO',
               'target-execution':False})
        return image, payload, report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ['lld', 'manifest', 'output', 'certificate', 'report']:
        parser.add_argument('--' + name, required=True)
    parser.add_argument('--entry', default='_start')
    parser.add_argument('--verify-hit', action='store_true')
    parser.add_argument('--mode', choices=['read-only', 'read-write', 'refresh'], default='read-write')
    args = parser.parse_args()
    manifest = pathlib.Path(args.manifest).resolve()
    descriptor = _layout.load_json(manifest)
    outputs = [pathlib.Path(value).resolve() for value in [args.output, args.certificate, args.report]]
    lld = str(pathlib.Path(shutil.which(args.lld) or args.lld).absolute())
    protected = [manifest, pathlib.Path(lld)] + [(manifest.parent / x['path']).resolve() for x in descriptor['inputs']]
    def aliases(a, b):
        return a == b or (a.exists() and b.exists() and os.path.samefile(a, b))
    require(all(not aliases(a, b) for i, a in enumerate(outputs) for b in outputs[i + 1:]), 'output artifacts alias')
    require(all(not aliases(a, b) for a in outputs for b in protected), 'output aliases an input')
    with tempfile.TemporaryDirectory(prefix='nvld-lld-n2-') as temp:
        session = Closure(descriptor, manifest.parent, lld, args.entry, pathlib.Path(temp))
        image, payload, report = session.run(outputs[1], args.mode, args.verify_hit)
        encoded = frame_certificate(payload) if payload is not None and args.mode != 'read-only' else None
        if encoded:
            report['certificate-bytes'] = len(encoded)
        _layout.write_atomic(outputs[0], image, 0o755)
        warnings = []
        if encoded:
            try:
                _layout.write_atomic(outputs[1], encoded, 0o644)
            except OSError as error:
                warnings.append('image published; certificate save failed: ' + str(error))
        try:
            _layout.write_atomic(outputs[2], (json.dumps(report, indent=2) + '\n').encode(), 0o644)
        except OSError as error:
            warnings.append('image published; report save failed: ' + str(error))
        print(json.dumps(dict(success=True, status=report['status'], reason=report['reason'],
            digest=report['image-digest'], warnings=warnings)))


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, TypeError, OSError, subprocess.SubprocessError) as error:
        print(json.dumps(dict(success=False, error=str(error))))
        raise SystemExit(2)
