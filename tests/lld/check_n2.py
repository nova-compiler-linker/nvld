import hashlib
import json
import os
import pathlib
import subprocess
import sys
import struct
import tempfile
clang, ar, lld, adapter = sys.argv[1:]
with tempfile.TemporaryDirectory(prefix='nvld-lld-closure-test-') as temp:
    root = pathlib.Path(temp)
    def obj(name, body):
        source = root/(name+'.s')
        source.write_text('.file "'+name+'.s"\n'+body+'\n.section .note.GNU-stack,"",@progbits\n')
        path = root/(name+'.o')
        subprocess.run([clang,'--target=x86_64-unknown-linux-gnu','-c',str(source),'-o',str(path)],check=True)
        return path
    app = obj('app','.text\n.globl _start\n.type _start,@function\n_start: call provider\nmov %eax,%edi\nmov $60,%eax\nsyscall')
    first = obj('first','.text\n.globl unused\nunused: ret')
    second_body = '.text\n.globl provider\n.type provider,@function\nprovider: mov ${},%eax\nret'
    second = obj('second',second_body.format(42))
    liba, libb = root/'a.a', root/'b.a'
    def archive(path, members):
        if path.exists():path.unlink()
        subprocess.run([ar,'rcs',str(path),*map(str,members)],check=True)
    archive(liba,[first]);archive(libb,[second])
    inputs = [app,liba,libb]
    manifest, certificate, output, report = (root/x for x in ['manifest.json','cache.cert','program','report.json'])
    def invocation(expected=0, mode='read-write', destination=output, verify=False):
        manifest.write_text(json.dumps(dict(schema=1,inputs=[dict(path=p.name,digest='sha256:'+hashlib.sha256(p.read_bytes()).hexdigest()) for p in inputs])))
        result=subprocess.run([sys.executable,adapter,'--lld',lld,'--manifest',str(manifest),'--output',str(destination),
            '--certificate',str(certificate),'--report',str(report),'--mode',mode]+(['--verify-hit'] if verify else []),text=True,capture_output=True,timeout=60)
        assert result.returncode==expected,(result.stdout,result.stderr)
        return json.loads(result.stdout)
    cold=invocation()
    assert cold['success'] and cold['status']=='miss',cold
    evidence=json.loads(report.read_text())
    assert evidence['link-invocations']==2 and evidence['selected-objects']==2
    assert certificate.read_bytes()[:8]==b'LLDCERT1'
    original=output.read_bytes()
    hit=invocation()
    assert hit['status']=='hit' and output.read_bytes()==original,hit
    assert json.loads(report.read_text())['link-invocations']==1
    assert invocation(verify=True)['status']=='hit'
    assert json.loads(report.read_text())['explicit-native-audit']
    assert json.loads(report.read_text())['link-invocations']==2
    # A structurally valid but incomplete plan cannot make a valid link fail.
    data=certificate.read_bytes();payload=json.loads(data[48:])
    payload['selected']=[key for key in payload['selected'] if ':' not in key]
    encoded=json.dumps(payload,sort_keys=True,separators=(',',':'),ensure_ascii=False).encode()
    certificate.write_bytes(b'LLDCERT1'+struct.pack('<Q',len(encoded))+hashlib.sha256(encoded).digest()+encoded)
    assert invocation()['status']=='miss'
    # Same-size code edit reuses the selection while LLD consumes current bytes.
    second=obj('second',second_body.format(43));archive(libb,[second])
    changed=invocation()
    assert changed['status']=='hit' and output.read_bytes()!=original,changed
    native=root/'native'
    subprocess.run([lld,'-static','--build-id=none','--no-gc-sections','--icf=none','--no-relax','--fatal-warnings','-e','_start','-o',str(native),*map(str,inputs)],check=True)
    assert output.read_bytes()==native.read_bytes()
    # Adding an earlier candidate invalidates even though B is byte-identical.
    second_digest=hashlib.sha256(libb.read_bytes()).hexdigest()
    earlier=obj('earlier',second_body.format(44));archive(liba,[first,earlier])
    changed=invocation()
    assert changed['status']=='miss' and hashlib.sha256(libb.read_bytes()).hexdigest()==second_digest,changed
    subprocess.run([lld,'-static','--build-id=none','--no-gc-sections','--icf=none','--no-relax','--fatal-warnings','-e','_start','-o',str(native),*map(str,inputs)],check=True)
    assert output.read_bytes()==native.read_bytes()
    # Corruption falls back, refresh never claims a hit, read-only never creates cache.
    certificate.write_bytes(b'corrupt')
    assert invocation()['status']=='miss'
    assert invocation(mode='refresh')['status']=='miss'
    certificate.unlink()
    assert invocation(mode='read-only')['status']=='miss' and not certificate.exists()
    # Output aliases are rejected before replacing inputs or old output.
    alias=root/'alias.o';os.link(app,alias)
    before=app.read_bytes()
    assert not invocation(expected=2,destination=alias)['success'] and app.read_bytes()==before
    # A current unresolved input still fails; the old executable remains intact.
    old=output.read_bytes()
    first=obj('first','.text\n.globl unused\nunused: ret')
    archive(liba,[first]);archive(libb,[first])
    assert not invocation(expected=2)['success'] and output.read_bytes()==old
print('passed')
