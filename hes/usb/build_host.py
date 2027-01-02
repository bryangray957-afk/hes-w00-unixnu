# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Bind the HES host subclass to 26C5035r only. No XDCI or foreign board objects."""
from pathlib import Path
import json

here=Path(__file__).resolve().parent
pkg=here.parents[1]/'iceland/package'

def build(env):
    out=env['out']/'usb-host'
    out.mkdir(exist_ok=True)
    require=env['require']
    abi=json.loads((pkg/'usb-xhci-26C5035r.json').read_text())
    slide=env['slide']
    require(abi['kernelcache_sha256']==env['abi']['kernelcache_sha256'] and
            int(abi['collection_slide'],16)==slide and int(abi['pure_target'],16)==env['PURE_TARGET'],
            'HES xHCI collection mismatch')
    slots=[(int(t,16),int(d,16)) for t,d in abi['slots']]
    require(len(slots)==427 and abi['base_slots']==272 and
            abi['macros']=={'292':'XHCI_DESIRED_POWER','419':'XHCI_READ64','421':'XHCI_WRITE64'},
            'HES AppleUSBXHCI ABI changed')
    # Iceland leaves this method opaque. Both 26C5035r Sheng and Baldur
    # describe the same 32-bit MMIO accessor. Check its original address,
    # type and slot before using their declaration in the HES copy only.
    require(slots[420]==(0xfffffe000b46c778,0xcf44) and
            abi['methods']['420']==dict(name='opaque420_269576',returns='void',parameters=''),
            'HES xHCI write32 declaration changed')
    abi['methods']['420']=dict(name='opaque420_100041',returns='void',parameters='void *,uint32_t,uint32_t')
    abi['macros']['420']='XHCI_WRITE32'
    # Reuse the IOKit override list of the same macOS build. Read only
    # interface declarations, not the OnePlus board, PHY or role code.
    ref=(pkg/'usb/build_usb.py').read_text()
    begin=ref.index(' void free() override;',ref.index('class AppleUSBXHCI :'))
    end=ref.index("'''",begin)
    declarations=ref[begin:end]
    require(declarations.count('override;')==24 and '{' not in declarations,'xHCI base overrides')
    methods=abi['methods']
    size=abi['instance_size']
    head=['#pragma once','#include <IOKit/IOService.h>']
    for i,name in abi['macros'].items():
        head.append('#define '+name+' '+methods[i]['name'])
    head.extend(['class AppleUSBXHCI : public IOService {','OSDeclareAbstractStructors(AppleUSBXHCI)',
                 'unsigned char originalPrivate['+size+'-sizeof(IOService)];','public:',declarations])
    for i in range(abi['base_slots'],len(slots)):
        m=methods[str(i)]
        head.append('virtual {returns} {name}({parameters});'.format(**m))
    head+=['};','static_assert(sizeof(AppleUSBXHCI)=='+size+',"26C5035r xHCI size");']
    (out/'OriginalUsbXhciABI.h').write_text('\n'.join(head)+'\n')
    obj=out/'HesHost.o'
    env['compile_cpp'](here/'HesHost.cpp',obj,('-I',str(out),'-DXNU_TARGET_OS_OSX=1'))
    raw=obj.read_bytes()
    names=env['object_symbols'](raw)
    entries=env['object_vtable'](raw,names,'__ZTV11HesDwc3Xhci',len(slots))
    require(len(entries)==len(slots) and all(entries),'incomplete HES xHCI vtable')
    targets={s:int(v,16)+slide for s,v in abi['bindings'].items()}
    patched=[]
    for i,(symbol,word) in enumerate(entries):
        addr,diversity=slots[i]
        require(word>>63==1 and (word>>48)&7==1 and (word>>32)&65535==diversity,
                f'HES xHCI slot {i} signature ({symbol})')
        if '12AppleUSBXHCI' in symbol:
            require(addr!=env['PURE_TARGET'] and targets.setdefault(symbol,addr+slide)==addr+slide,
                    f'HES xHCI conflicting method {symbol}')
        elif i>=abi['base_slots']:
            require(symbol.startswith('__ZN11HesDwc3Xhci'),f'unexpected xHCI override {symbol}')
            patched.append(i)
    require(patched==[292,419,420,421],f'HES xHCI hooks {patched}')
    for sym,_,kind in names:
        if kind!=1 or '12AppleUSBXHCI' not in sym or sym in targets:continue
        div=env['discriminator'](sym[1:])
        matches={t for t,d in slots if d==div}
        require(len(matches)==1 and env['PURE_TARGET'] not in matches,f'unknown AppleUSBXHCI symbol {sym}')
        targets[sym]=matches.pop()+slide
    definitions=[]
    thunks=['.text','.p2align 2']
    for name,addr in sorted(targets.items()):
        symbol=name
        if name not in ('__ZN12AppleUSBXHCI10gMetaClassE','__ZTV12AppleUSBXHCI'):
            symbol+='.original'
            thunks.extend([f'.globl {name}',name+':',' bti c',' b '+symbol])
        definitions.extend(['.globl '+symbol,f'.set {symbol}, {addr:#x}'])
    late=out/'HesHost.late.o'
    env['make_late'](env['objcopy'],obj,late,'HesHost.cpp')
    result=[late]
    for label,body in [('bindings',thunks),('addresses',definitions)]:
        path=out/('hes-host-'+label+'.S')
        path.write_text('\n'.join(body)+'\n')
        env['assemble'](path,path.with_suffix('.o'))
        result.append(path.with_suffix('.o'))
    print('HES AppleUSBXHCI 26C5035r verified',len(slots),'slots,',len(targets),'bindings')
    return result
