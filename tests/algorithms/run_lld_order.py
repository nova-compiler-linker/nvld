import hashlib
import json
import os
import pathlib
import subprocess
import sys
import tempfile

clang, lld, search, adapter = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix='nvld-lld-order-test-') as temp:
    root = pathlib.Path(temp)
    source = root / 'start.s'
    lines = ['.section .text.entry,"ax",@progbits', '.globl _start', '.type _start,@function',
             '_start:', 'mov $60,%eax', 'mov $42,%edi', 'syscall', '.size _start,.-_start']
    for kind in ('text', 'rodata'):
        for i in range(6):
            name = f'{kind}_{i}'
            flags = 'ax' if kind == 'text' else 'a'
            size = 1024 if i % 2 == 0 else 4096
            lines += [f'.section .{kind}.{name},"{flags}",@progbits', '.p2align 4',
                      f'.globl {name}', f'.type {name},@' + ('function' if kind == 'text' else 'object'),
                      name + ':', f'.zero {size}', f'.size {name},.-{name}']
    lines += ['.section .note.GNU-stack,"",@progbits']
    source.write_text('\n'.join(lines) + '\n')
    obj = root / 'start.o'
    subprocess.run([clang, '--target=x86_64-unknown-linux-gnu', '-c', str(source), '-o', str(obj)], check=True)
    manifest = dict(schema=1, inputs=[dict(path='start.o', digest='sha256:' + hashlib.sha256(obj.read_bytes()).hexdigest())],
                    phases=[dict(id='startup', weight=2, **{'page-budget': 3}, accesses=[
                        dict(symbol=f'{kind}_{i}', offset=0, length=1024,
                             kind='code' if kind == 'text' else 'readonly')
                        for kind in ('text', 'rodata') for i in (0, 2, 4)])],
                    **{'candidate-budget': 100, 'lambda': 4, 'mu': 0, 'max-growth-bytes': 65536})
    config = root / 'manifest.json'
    output, report = root / 'program', root / 'report.json'
    def invoke(expected=0):
        config.write_text(json.dumps(manifest))
        completed = subprocess.run([sys.executable, adapter, '--lld', lld, '--search', search,
            '--manifest', str(config), '--output', str(output), '--report', str(report)],
            text=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
        assert completed.returncode == expected, (completed.stdout, completed.stderr)
        return json.loads(completed.stdout)
    result = invoke()
    assert result['success'] and result['improved'], result
    evidence = json.loads(report.read_text())
    assert evidence['evaluated'] <= 100
    assert evidence['link-invocations'] == evidence['evaluated'] + 3
    assert int(evidence['final']['objective']) < int(evidence['baseline']['objective'])
    assert evidence['image-digest'] == 'sha256:' + hashlib.sha256(output.read_bytes()).hexdigest()
    assert evidence['final']['phases'][0]['code'] < evidence['baseline']['phases'][0]['code']
    assert evidence['final']['phases'][0]['readonly'] < evidence['baseline']['phases'][0]['readonly']
    assert output.stat().st_mode & 0o111 == 0o111
    assert report.with_suffix('.order').read_text().splitlines() == evidence['symbol-order']
    assert len(evidence['layout']) == len(evidence['items'])
    image = output.read_bytes()
    repeated = invoke()
    assert repeated == result and output.read_bytes() == image
    if sys.platform.startswith('linux') and os.uname().machine == 'x86_64':
        assert subprocess.run([str(output)]).returncode == 42
    # Explicit profile mismatch and changed input preserve the published result.
    manifest['phases'][0]['accesses'][0]['kind'] = 'readonly'
    assert not invoke(2)['success'] and output.read_bytes() == image
    manifest['phases'][0]['accesses'][0]['kind'] = 'code'
    manifest['inputs'][0]['digest'] = 'sha256:' + '0' * 64
    assert not invoke(2)['success'] and output.read_bytes() == image
    manifest['inputs'][0]['digest'] = 'sha256:' + hashlib.sha256(obj.read_bytes()).hexdigest()
    # Identity protection includes hard links, before the first trial.
    report.unlink()
    os.link(obj, report)
    assert not invoke(2)['success'] and report.read_bytes() == obj.read_bytes()
    report.unlink()
    # Inputs without a full-section global anchor cannot be silently approximated.
    source.write_text('.text\n.globl _start\n_start: ret\n.section .note.GNU-stack,"",@progbits\n')
    subprocess.run([clang, '--target=x86_64-unknown-linux-gnu', '-c', str(source), '-o', str(obj)], check=True)
    manifest['inputs'][0]['digest'] = 'sha256:' + hashlib.sha256(obj.read_bytes()).hexdigest()
    assert not invoke(2)['success'] and output.read_bytes() == image
    # Search protocol rejects malformed frames without undefined behavior.
    bad = subprocess.run([search], input='{"schema":1,"schema":1}\n', text=True, capture_output=True)
    assert bad.returncode == 2 and json.loads(bad.stdout)['kind'] == 'error'
print('passed')
