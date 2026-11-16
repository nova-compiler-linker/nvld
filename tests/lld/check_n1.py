#!/usr/bin/env python3
"""Correctness checks against two real pinned LLD builds; no timing claims."""
import argparse
import hashlib
import json
import os
import pathlib
import random
import subprocess
import tempfile


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--modified-lld', required=True)
    parser.add_argument('--baseline-lld', required=True)
    parser.add_argument('--record', type=pathlib.Path)
    args = parser.parse_args()
    clang, modified, baseline = map(lambda p: pathlib.Path(p).absolute(), (args.clang, args.modified_lld, args.baseline_lld))
    randoms = random.Random(20261116)
    checks = []
    with tempfile.TemporaryDirectory(prefix='nvld-lld-n1-') as temp:
        root = pathlib.Path(temp)
        lines = ['.text', '.globl _start', '.type _start,@function', '_start:',
                 'mov $60,%eax', 'mov $42,%edi', 'syscall', '.size _start,.-_start']
        for i in range(17000):
            lines += [f'.section .text.n{i:05d},"ax",@progbits',
                      '.p2align ' + str(randoms.randrange(0, 9)),
                      '.zero ' + str(randoms.randrange(0, 33))]
        lines += ['.section .rodata.constant,"a",@progbits', '.p2align 13', '.zero 33',
                  '.section .data.variable,"aw",@progbits', '.p2align 6', '.quad 123',
                  '.section .bss.memory,"aw",@nobits', '.p2align 7', '.zero 143',
                  '.section .tdata.tls,"awT",@progbits', '.p2align 5', '.long 3',
                  '.section .tbss.tlszero,"awT",@nobits', '.p2align 6', '.zero 17',
                  '.section .note.GNU-stack,"",@progbits']
        source = root/'many.s'
        source.write_text('\n'.join(lines)+'\n')
        obj = root/'many.o'
        subprocess.run([str(clang),'--target=x86_64-unknown-linux-gnu','-c',str(source),'-o',str(obj)],check=True)
        def link(tool, output, mode='off', block=4096, threads=1, script=None):
            environment = dict(os.environ)
            for name in ['NVLD_LLD_N1','NVLD_LLD_N1_TRACE','NVLD_LLD_N1_BLOCK','NVLD_LLD_N1_MIN']:
                environment.pop(name, None)
            environment.update(NVLD_LLD_N1=mode, NVLD_LLD_N1_TRACE='1', NVLD_LLD_N1_BLOCK=str(block))
            command = [str(tool),'-static','--build-id=none','--threads='+str(threads),'-o',str(output),str(obj)]
            if script:
                command += ['-T',str(script)]
            result = subprocess.run(command,env=environment,text=True,capture_output=True,timeout=60)
            assert result.returncode==0,(result.stdout,result.stderr)
            events = [json.loads(line[len('NVLD_N1 '):]) for line in result.stderr.splitlines() if line.startswith('NVLD_N1 ')]
            return output.read_bytes(), events
        reference, _ = link(baseline, root/'baseline')
        for mode, block, threads in [('off',4096,1),('on',1,1),('on',7,4),('on',4096,4),('auto',4096,4)]:
            data, events = link(modified,root/'modified',mode,block,threads)
            assert data==reference,(mode,block,threads)
            scanned = sum(e['scanned'] for e in events)
            if mode=='off':
                assert not events
            else:
                assert scanned>=17000,(mode,events)
                assert any(e['applied'] for e in events)
            checks.append(dict(mode=mode,block=block,threads=threads,**{'byte-equal':True,'scanned-sections':scanned,'runs':len(events)}))
        script = root/'layout.ld'
        script.write_text('ENTRY(_start)\nSECTIONS { . = 0x400000; .text : { *(.text*) } .rodata : { *(.rodata*) } .data : { *(.data*) } .tdata : { *(.tdata*) } .tbss : { *(.tbss*) } .bss : { *(.bss*) } /DISCARD/ : { *(.note.GNU-stack) } }\n')
        scripted, _ = link(baseline,root/'scripted-baseline',script=script)
        data, events = link(modified,root/'scripted-modified','on',1,4,script)
        assert data==scripted and not events
        checks.append({'mode':'on-with-SECTIONS','byte-equal':True,'scanned-sections':0})
        evidence = {'schema':1,'scope':'pinned-lld-n1-correctness-not-performance',
            'upstream-commit':'8345985565b9c9eb8bc9199eac2242dc5af1acbc',
            'clang-version':subprocess.check_output([str(clang),'--version'],text=True).splitlines()[0],
            'modified-lld-version':subprocess.check_output([str(modified),'--version'],text=True).strip(),
            'baseline-lld-version':subprocess.check_output([str(baseline),'--version'],text=True).strip(),
            'modified-lld-sha256':sha(modified),'baseline-lld-sha256':sha(baseline),
            'object-sha256':sha(obj),'image-sha256':hashlib.sha256(reference).hexdigest(),
            'target-execution':False,'checks':checks}
        if args.record:
            args.record.write_text(json.dumps(evidence,indent=2)+'\n')
        print(json.dumps(evidence,indent=2))


if __name__=='__main__':
    main()
