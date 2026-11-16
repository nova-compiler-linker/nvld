import copy
import hashlib
import json
import pathlib
import subprocess
import sys
import shutil
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-session-') as temp:
    root=pathlib.Path(temp)
    subprocess.run([sys.argv[3],'emit',str(root)],check=True)
    def obj(name,body,record=None):
        source=body+'\n.section .note.GNU-stack,"",@progbits\n'
        if record and len(sys.argv)<=8:
            source+='\n.section .nova.abi,"",@progbits\n.incbin "'+str(root/record)+'"\n'
        src=root/(name+'.s');src.write_text(source)
        out=root/(name+'.o')
        raw=out.with_suffix('.raw.o') if record and len(sys.argv)>8 else out
        subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(raw)],check=True)
        if record and len(sys.argv)>8:
            payload=root/(record+'.json')
            payload.write_bytes((root/record).read_bytes()[48:])
            result=subprocess.run([sys.argv[8],str(raw),str(payload),str(out)],capture_output=True,text=True)
            assert result.returncode==0,(result.stdout,result.stderr)
        return out
    obj('crt','.text\n.globl _start\n.type _start,@function\n_start: call main\nmov %eax,%edi\nmov $60,%eax\nsyscall')
    obj('app','.section .text.main,"ax",@progbits\n.globl main,_NV4demo3app4main_vE\n.type main,@function\n.type _NV4demo3app4main_vE,@function\nmain: jmp _NV4demo3app4main_vE\n_NV4demo3app4main_vE: call _NV4demo3lib4help_vE\nadd hotword(%rip),%eax\nret\n.section .rodata.hotword,"a",@progbits\n.globl hotword\nhotword: .long 0','app.abi')
    body='.text\n.globl _NV4demo3lib4help_vE\n.type _NV4demo3lib4help_vE,@function\n_NV4demo3lib4help_vE: jmp native_host'
    obj('lib',body,'lib.abi');obj('lib-bad',body,'lib-bad.abi')
    shutil.copyfile(root/'lib.o',root/'lib-good.o')
    host=obj('host','.text\n.globl native_host\n.type native_host,@function\nnative_host: mov $42,%eax\nret')
    subprocess.run([sys.argv[2],'rcs',str(root/'native.a'),str(host)],check=True)
    def digest(name):
        return 'sha256:'+hashlib.sha256((root/name).read_bytes()).hexdigest()
    def file(name):
        return dict(path=name,digest=digest(name))
    target={'profile':'x86_64-linux-gnu','os':'linux','arch':'x86_64','environment':'gnu','cpu-features':[],'minimum-os':'4.19','minimum-libc':'2.36','abi':'nvc-nova-2.0-elf-v1','runtime':{'family':'nova-runtime-v1','minimum-version':'1.0.0'}}
    sdk=dict(schema=1,target=target,triple='x86_64-unknown-linux-gnu',**{'runtime-version':'1.0.0','crt-before':[file('crt.o')],'crt-after':[],'libraries':[file('native.a')],'provides':[],'linker-symbols':[]})
    (root/'sdk.json').write_text(json.dumps(sdk))
    request=dict(schema=1,**{'request-id':'session','operation':'link','requires':['nvc-2.0-static-link'],'base-dir':str(root),'target':target,'product-kind':'executable','abi':target['abi'],'runtime':target['runtime'],'inputs':[dict(kind='object',**file('app.o')),dict(kind='object',**file('lib.o'))],'exports':[],'outputs':{'primary':'program'},'extensions':{'nvc-2.0-static-link':{'sdk':file('sdk.json'),'root-package':'demo','roles':['application','package'],'optimizations':{'alignment-scan':{'mode':'on','block-size':1},'resolution-cache':{'mode':'read-write','directory':'cache'}}}}})
    def write(name,value):
        (root/name).write_text(json.dumps(value))
    write('request.json',request)
    off=copy.deepcopy(request);off['outputs']['primary']='program-off';off['extensions']['nvc-2.0-static-link']['optimizations']={'alignment-scan':{'mode':'off'}};write('request-off.json',off)
    alias=copy.deepcopy(request);alias['outputs']['primary']='app.o';write('request-alias.json',alias)
    bad=copy.deepcopy(request);bad['inputs'][1]['digest']=digest('lib-bad.o');write('request-badabi.json',bad)
    # Bind a profile directly to app.o's current ELF section table.
    import struct
    data=(root/'app.o').read_bytes();shoff=struct.unpack_from('<Q',data,40)[0];n,shstr=struct.unpack_from('<HH',data,60)
    sections=[struct.unpack_from('<IIQQQQIIQQ',data,shoff+i*64) for i in range(n)]
    names=data[sections[shstr][4]:sections[shstr][4]+sections[shstr][5]]
    rows=[];accesses=[]
    for i,s in enumerate(sections[1:],1):
        name=names[s[0]:].split(b'\0',1)[0].decode();rows.append({'elf-index':i,'size':s[5],'alignment':max(1,s[8])})
        if name in ['.text.main','.rodata.hotword']:
            accesses.append({'object':'o1','section':i,'offset':0,'length':s[5],'kind':'code' if name=='.text.main' else 'readonly'})
    profile={'schema':1,'target':sdk['triple'],'page-size':4096,'objects':[{'key':'o1','digest':digest('app.o'),'sections':rows}],'phases':[{'id':'startup','weight':1,'page-budget':2,'accesses':accesses}]}
    write('profile.json',profile)
    joint=copy.deepcopy(request);joint['outputs']['primary']='program-joint';joint['extensions']['nvc-2.0-static-link']['optimizations']['startup-order']={'mode':'joint','profile':file('profile.json'),'candidate-budget':32};write('request-joint.json',joint)
    subprocess.run([sys.argv[3],'run',str(root)],check=True)
    if sys.platform.startswith('linux'):
        assert subprocess.run([str(root/'program')]).returncode==42

    if len(sys.argv)>4:
        shutil.copyfile(root/'lib-good.o',root/'lib.o')
        executable=sys.argv[4]
        def cli(args,code=0):
            run=subprocess.run([executable,*args],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            assert run.returncode==code,(run.returncode,run.stdout,run.stderr)
            assert len(run.stdout.splitlines())==1
            return json.loads(run.stdout)
        caps=cli(['--capabilities'])
        assert caps['tool']=='nvld' and 'nvld-joint-startup-order-v1' in caps['extensions']
        result=cli(['--request',str(root/'request.json'),'--trace',str(root/'cli-trace.json'),'--map',str(root/'cli-map.json')])
        assert result['status']=='ok' and result['request-id']=='session'
        assert result['outputs'][0]['digest']==digest('program')
        assert json.loads((root/'cli-trace.json').read_text())['statistics']['n2']['status']=='hit'
        assert cli(['--bad-flag'],2)['status']=='error'
        assert cli(['--request',str(root/'absent.json')],2)['request-id'] is None
        write('malformed.json',{'request-id':'retained-id','schema':999})
        assert cli(['--request',str(root/'malformed.json')],2)['request-id']=='retained-id'

        if len(sys.argv)>5:
            mapping=json.loads((root/'cli-map.json').read_text())
            samples=[]
            for object in mapping['objects']:
                for section in object['sections']:
                    for placement in section['placements']:
                        if placement['orderable'] and int(placement['input-size'],16):
                            samples.append({'address':placement['address'],'length':int(placement['input-size'],16),'kind':'code' if int(section['flags'],16)&4 else 'readonly'})
            write('samples.json',{'schema':1,'target':sdk['triple'],'image-digest':mapping['image']['digest'],'phases':[{'id':'startup','weight':1,'page-budget':3,'samples':samples}]})
            importer=subprocess.run([sys.argv[5],str(root/'cli-map.json'),str(root/'samples.json'),str(root/'imported-profile.json')],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            assert importer.returncode==0,(importer.stdout,importer.stderr)
            assert json.loads(importer.stdout)['statistics']['mapped-samples']>0
            imported=copy.deepcopy(request);imported['outputs']['primary']='program-imported'
            imported['extensions']['nvc-2.0-static-link']['optimizations']['startup-order']={'mode':'joint','profile':file('imported-profile.json'),'candidate-budget':32}
            write('request-imported.json',imported)
            assert cli(['--request',str(root/'request-imported.json')])['status']=='ok'
            before=digest('samples.json')
            alias=subprocess.run([sys.argv[5],str(root/'cli-map.json'),str(root/'samples.json'),str(root/'samples.json')],stdout=subprocess.PIPE,text=True)
            assert alias.returncode==2 and digest('samples.json')==before

        if len(sys.argv)>6:
            inventory=subprocess.run([sys.argv[6],str(root/'sdk.json'),str(root/'cli-map.json')],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            assert inventory.returncode==0,(inventory.stdout,inventory.stderr)
            report=json.loads(inventory.stdout)
            assert report['summary']['objects']==2 and report['summary']['unsupported-inputs']==0
            assert sum(row['selected'] for row in report['objects'])==2

            (root/'unused.txt').write_text('unsupported unused member')
            subprocess.run([sys.argv[2],'rcs',str(root/'audit.a'),str(root/'host.o'),str(root/'unused.txt')],check=True)
            audit_sdk=copy.deepcopy(sdk);audit_sdk['libraries']=[file('audit.a')];write('audit-sdk.json',audit_sdk)
            audit_request=copy.deepcopy(request);audit_request['extensions']['nvc-2.0-static-link']['sdk']=file('audit-sdk.json');audit_request['outputs']['primary']='program-audit';write('request-audit.json',audit_request)
            assert cli(['--request',str(root/'request-audit.json'),'--map',str(root/'audit-map.json')])['status']=='ok'
            audit=subprocess.run([sys.argv[6],str(root/'audit-sdk.json'),str(root/'audit-map.json')],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            assert audit.returncode==0,(audit.stdout,audit.stderr)
            report=json.loads(audit.stdout)
            assert report['summary']['objects']==3 and report['summary']['unsupported-inputs']==1
            assert report['summary']['selected-objects-with-unsupported-input']==0

        if len(sys.argv)>7:
            template=copy.deepcopy(sdk)
            for key in ['crt-before','crt-after']:
                for entry in template[key]:
                    entry.pop('digest')
            for entry in template['libraries']:
                entry.pop('digest')
            write('sdk-template.json',template)
            bound_dir=root/'bound';bound_dir.mkdir()
            binder=subprocess.run([sys.argv[7],str(root/'sdk-template.json'),str(bound_dir/'sdk.json')],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
            assert binder.returncode==0,(binder.stdout,binder.stderr)
            bound=json.loads((bound_dir/'sdk.json').read_text())
            assert pathlib.Path(bound['crt-before'][0]['path']).is_absolute()
            assert bound['libraries'][0]['digest']==digest('native.a')
            bound_request=copy.deepcopy(request);bound_request['extensions']['nvc-2.0-static-link']['sdk']=file('bound/sdk.json');bound_request['outputs']['primary']='program-bound';write('request-bound.json',bound_request)
            assert cli(['--request',str(root/'request-bound.json')])['status']=='ok'
            before=digest('sdk-template.json')
            alias=subprocess.run([sys.argv[7],str(root/'sdk-template.json'),str(root/'sdk-template.json')],stdout=subprocess.PIPE,text=True)
            assert alias.returncode==2 and digest('sdk-template.json')==before
