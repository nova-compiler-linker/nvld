import pathlib
import subprocess
import sys
import struct
import tempfile
with tempfile.TemporaryDirectory(prefix='nvld-resource-') as temp:
    root=pathlib.Path(temp)
    src=root/'resource.s'
    src.write_text('''
.text
.globl _start
.type _start,@function
_start:
.cfi_startproc
  mov value@GOTPCREL(%rip),%rax
  mov value@GOTPCREL(%rip),%rcx
  mov tlsvalue@GOTTPOFF(%rip),%rax
  data16
  leaq tlsvalue@TLSGD(%rip),%rdi
  data16
  data16
  rex64
  call __tls_get_addr@PLT
  call dispatch
  ret
.cfi_endproc
.type resolver,@function
resolver: ret
.globl dispatch
.type dispatch,@gnu_indirect_function
.set dispatch,resolver
.data
.globl value
.type value,@object
value: .quad 7
.comm shared,64,32
.section .tbss,"awT",@nobits
.globl tlsvalue
.type tlsvalue,@tls_object
tlsvalue: .zero 8
.section .init_array.00200,"aw",@init_array
.p2align 3
.quad _start
.section .init_array.00100,"aw",@init_array
.p2align 3
.quad _start
.section .note.GNU-stack,"",@progbits
''')
    obj=root/'resource.o'
    subprocess.run([sys.argv[1],'--target=x86_64-unknown-linux-gnu','-c',str(src),'-o',str(obj)],check=True)
    subprocess.run([sys.argv[2],str(obj)],check=True)

    data=(root/'nvld-output').read_bytes()
    shoff=struct.unpack_from('<Q',data,40)[0]
    shnum,shstr=struct.unpack_from('<HH',data,60)
    raw=[struct.unpack_from('<IIQQQQIIQQ',data,shoff+i*64) for i in range(shnum)]
    strings=data[raw[shstr][4]:raw[shstr][4]+raw[shstr][5]]
    sections={strings[r[0]:].split(b'\0',1)[0].decode():r for r in raw[1:]}
    sym=sections['.symtab']; st=raw[sym[6]]
    names=data[st[4]:st[4]+st[5]]
    symbols={}
    for offset in range(sym[4],sym[4]+sym[5],24):
        n,info,other,index,value,size=struct.unpack_from('<IBBHQQ',data,offset)
        symbols[names[n:].split(b'\0',1)[0].decode()]=(value,info,index)
    iplt,igot,rela=sections['.iplt'],sections['.igot.plt'],sections['.rela.iplt']
    target,kind,resolver=struct.unpack_from('<QQq',data,rela[4])
    assert target==igot[3] and kind==37 and resolver==symbols['dispatch'][0]
    assert data[iplt[4]:iplt[4]+2]==b'\xff\x25'
    displacement=struct.unpack_from('<i',data,iplt[4]+2)[0]
    assert iplt[3]+6+displacement==igot[3]
    header=sections['.eh_frame_hdr']; frame=sections['.eh_frame']
    assert data[header[4]:header[4]+4]==bytes([1,0x1b,3,0x3b])
    delta,count=struct.unpack_from('<iI',data,header[4]+4)
    assert header[3]+4+delta==frame[3] and count==1
    pc,fde=struct.unpack_from('<ii',data,header[4]+12)
    assert header[3]+pc==symbols['_start'][0]
    fde_offset=header[3]+fde-frame[3]+frame[4]
    cie_distance=struct.unpack_from('<I',data,fde_offset+4)[0]
    assert fde_offset+4-cie_distance==frame[4]
    assert symbols['tlsvalue'][0]==0 and symbols['tlsvalue'][1]&15==6
