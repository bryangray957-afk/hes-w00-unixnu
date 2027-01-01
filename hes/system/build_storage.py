from pathlib import Path

def volatile_ram_source(source):
    # The large SeedDisk branch can only read until a persistent store attaches.
    # Keep its seed digest, then use upstream ramSparseIO and its normal teardown.
    anchor = '    memory=nullptr;\n  }else{\n  if(sparse.pages){'
    if (source.count(anchor) != 1 or source.count('#include "DirectDisk.h"') != 1 or
            not source.index('seedIdentity(big,') < source.index(anchor) < source.index('memcpy(native_ram_block_seed_sha256,')):
        raise ValueError('Review NativeRamBlock seed import before building HES')
    setup = '''    struct VolatileIndex {
      void *zero(size_t n) { return IOMallocZero(n); }
      void release(void *p, size_t n) { IOFree(p, n); }
    } indexOps;
    if (!hesVolatileData(big, sparse, indexOps)) return false;
    isBig = false;
    IOLog("HES writable RAM Data ready\\n");
'''
    return source.replace('#include "DirectDisk.h"', '#include "DirectDisk.h"\n#include "volatile_data.h"').replace(anchor, setup + anchor)

def pooled_ram_source(source):
    """Apply only after volatile_ram_source, with the read-only store probe."""
    def replace(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError('Review HES RAM disk integration at ' + old[:70])
        source = source.replace(old, new)

    replace('#include "volatile_data.h"', '''#include "ram_pages.h"
extern "C" void hes_record(const char *);
extern "C" void hes_data_map_report(void);
extern "C" uint32_t hesVmMode __asm__("_vm_compressor_mode");
extern "C" unsigned int hes_upl_4k[2];''')
    # Share the read-only zero page across the digest, seed read and write paths.
    for following in ('\n    for(uint64_t i=0;i<logical/4096;', '\n      uint64_t done=0,offset=block*512;'):
        replace('static const uint8_t zero[4096]={};' + following,
                'const uint8_t *zero=hesRamZero;' + following)
    decl = '  IOReturn doAsyncReadWrite(IOMemoryDescriptor *'
    replace(decl, '#include "ram_device.inc"\n' + decl)
    # The sparse seed transfers ownership to the single writable index.
    replace('if(!big.index||!big.page||!seedImportSparse(big,memory,bytes,ops))return false;',
            '''ramPages.enabled = (logical == (1ULL << 34));
      if (!big.index || !big.page) return false;
      if (ramPages.enabled) {
        if (!seedImportSparse(big, memory, bytes, ramPages)) return false;
      } else if (!seedImportSparse(big, memory, bytes, ops)) return false;''')
    anchor = '    isBig = false;'
    replace(anchor, anchor + '''
    if (ramPages.enabled) {
      OSDictionary *features = OSDictionary::withCapacity(1);
      if (features && features->setObject(kIOStorageFeatureUnmap, kOSBooleanTrue))
        setProperty(kIOStorageFeaturesKey, features);
      OSSafeReleaseNULL(features);
      hes_data_map_report();
      reportPages(true);
    }''')
    # The persistent loader owns individual pages. Never let it mix those
    # pages into a pooled disk, even if the store provider changes later.
    replace('    if (mode && (sparse.pages || isBig)', '    if (!ramPages.enabled && mode && (sparse.pages || isBig)')
    io = '    actual=ramSparseIO(sparse,write,block*512,bytes,ops,noMemory);'
    replace(io, '''    if (ramPages.enabled && write) {
      actual = ramPages.write(sparse, block*512, bytes, ops, noMemory);
      reportPages();
    } else {
    ''' + io + '\n    }')
    replace('  if (isBig) {\n    for (uint64_t k = 0; k < big.count; ++k)',
            '  ramPages.clear(big, sparse);\n  if (isBig || big.index || big.page) {\n    if (!ramPages.enabled) for (uint64_t k = 0; k < big.count; ++k)')
    loop = '    for(uint64_t i=0;i<sparse.bytes/4096;++i)if(sparse.pages[i])'
    replace(loop, '    if (!ramPages.enabled) ' + loop.lstrip())
    return source

def persistent_ram_source(source):
    """Keep the immutable seed for direct reads and the original RAM fallback."""
    def change(old,new):
        nonlocal source
        if source.count(old)!=1:
            raise ValueError('Review direct Data integration at '+old[:72])
        source=source.replace(old,new)
    change('#include "ram_pages.h"', '#include "ram_pages.h"\nextern "C" uint8_t *hesDataStage(unsigned);')
    # No reset, restore loop or writes into seed pages. Only the exact HES
    # overlay in mode 2 may attach, before a media client sees the disk.
    change('if (!ramPages.enabled && mode && (sparse.pages || isBig)',
           'if (ramPages.enabled && mode == 2 && sparse.pages && !isBig')
    change('overlay.open(ops, pages, seedHash, mode == 1, overlayBits, discardRequested())',
           'overlay.open(ops, pages, seedHash, false, overlayBits, false)')
    change('stage = static_cast<uint8_t *>(IOMallocZero(kStagePages * persist::kBlock));',
           'stage = hesDataStage(0);')
    change('uint8_t *buffer = static_cast<uint8_t *>(IOMallocZero(kStagePages * persist::kBlock));',
           'uint8_t *buffer = hesDataStage(stageCount);')
    change('for (unsigned k = 1; k < stageCount; ++k) { IOFree(stagePool[k], kStagePages * persist::kBlock); stagePool[k] = nullptr; }',
           'for (unsigned k = 0; k < stageCount; ++k) stagePool[k] = nullptr;')
    change('if (stage) { IOFree(stage, kStagePages * persist::kBlock); stage = nullptr; }',
           'stage = nullptr; // prepared descriptors belong to the UFS domain')
    change('if (direct) {\n          stagePool[0]', 'if (direct) {\n          static_assert(kStagePool==16 && kStagePages==64);\n          stagePool[0]')
    start=source.index('      OSDictionary *features = OSDictionary::withCapacity(1);')
    end=source.index('      hes_data_map_report();',start)
    features=source[start:end]
    source=source[:start]+source[end:]
    change('  online = true;', '  attachStore();\n  if (ramPages.enabled && !direct) {\n'+features+'''  }
  char dataMode[100];
  snprintf(dataMode,sizeof dataMode,"MARK DATA ACTIVE direct=%u cache=%u stages=%u state=%u",
           unsigned(direct),unsigned(writeBack),stageCount,unsigned(native_data_persist_state));
  hes_record(dataMode);
  online = true;''')
    change('const_cast<char *>("Owned RAM block storage")',
           'const_cast<char *>(direct?"HES UFS Data":"Owned RAM block storage")')
    change('const_cast<char *>("volatile storage; no persistent trust claim")',
           'const_cast<char *>(direct?"HES Data overlay":"volatile storage; no persistent trust claim")')
    # Either the ordinary RAM branch or the direct UFS branch owns the disk.
    # A failed direct write cannot be reported as a successful cache sync.
    change('    if (!writeBack) return kIOReturnSuccess;',
           '    if (direct && __atomic_load_n(&directFailed, __ATOMIC_ACQUIRE)) return kIOReturnIOError;\n    if (!writeBack) return kIOReturnSuccess;')
    if not source.index('memcpy(native_ram_block_seed_sha256,')<source.index('  attachStore();')<source.index('  registerService();'):
        raise ValueError('HES Data attachment order')
    return source

def build(tree,out,pkg,compile_cpp,make_late,objcopy):
    import runpy
    checkout=Path(__file__).resolve().parents[2]
    feed=runpy.run_path(str(checkout/'hes/package/recipe.py'))['pinned_feed']
    storage=feed(checkout,tree,'IOStorageFamily')
    headers_inc=tree/'build/storage-abi/include'
    osx_hdr = out / 'macos-target.h'
    osx_hdr.write_text(
        '/* Generated: macOS IOStorageFamily ABI on the iOS-triple arm64e kernel. */\n'
        '#include <TargetConditionals.h>\n'
        '#undef TARGET_OS_OSX\n'
        '#define TARGET_OS_OSX 1\n'
    )

    # Patch IOBlockStorageDevice.cpp to register late as "UniXNUBlockStorageDevice" under Apple's IOBlockStorageDevice
    base_cpp = out / 'IOBlockStorageDevice.cpp'
    original = (storage / 'IOBlockStorageDevice.cpp').read_text()
    macro = 'OSDefineMetaClassAndAbstractStructors(IOBlockStorageDevice,IOService)'
    if original.count(macro) != 1:
        raise SystemExit('IOBlockStorageDevice.cpp registration macro mismatch')
    base_cpp.write_text(original.replace(macro, '''
extern "C" const OSMetaClass *native_source_storage_parent(void);
extern "C" const uint32_t iceland_expected_ioblockstoragedevice_size = sizeof(IOBlockStorageDevice);
OSDefineMetaClassWithInit(IOBlockStorageDevice, IOService, )
IOBlockStorageDevice::MetaClass::MetaClass()
    : OSMetaClass("UniXNUBlockStorageDevice", native_source_storage_parent(), sizeof(IOBlockStorageDevice)) {}
OSDefineAbstractStructors(IOBlockStorageDevice, IOService)
OSDefineOperatorMethods(IOBlockStorageDevice)
'''))


    import runpy
    runpy.run_path(str(pkg.parent.parent/'hes/system/page_hashes.py'))['generate'](out/'PagePins.inc')
    result=[]
    import os
    sources=[base_cpp,pkg.parent.parent/'hes/system/HesWindow.cpp']
    flags=[]
    if os.getenv('HES_DATA_ROOT')=='1':
        ram=pkg.parent.parent/'upstream/drivers/RamBlock/NativeRamBlock.cpp'
        flags=['-DHES_DATA_ROOT=1','-I',str(ram.parent),'-I',str(tree/'.cache/xnu-work/osfmk')]
        if os.getenv('HES_DESKTOP')=='1' and os.getenv('HES_METAL')=='1':
            generated=out/ram.name
            source=volatile_ram_source(ram.read_text())
            if os.getenv('HES_STORE_PROBE')=='1':
                source=pooled_ram_source(source)
                if os.getenv('HES_UFS_DATA')=='1':
                    assert all(os.getenv(k)=='1' for k in ('HES_UFS_WIDE','HES_UFS_MCQ','HES_EXTERNAL_SEED',
                                                          'HES_REUSE_M6','HES_BALDUR_DESKTOP'))
                    source=persistent_ram_source(source)
                    flags.append('-DHES_UFS_DATA=1')
                if os.getenv('HES_EXTERNAL_SEED')=='1':
                    assert source.count('  uint64_t logical=bytes;')==1
                    source=('#include "external_seed.h"\nextern "C" bool hesReadExternal(uint64_t,unsigned,uint8_t *);\n'
                            'extern "C" unsigned hesReadLimit();\n'+source)
                    if os.getenv('HES_REUSE_M6')=='1' and os.getenv('HES_WIFI_PERSONAL')=='1':
                        source='#define HES_M6_WIFI 1\n'+source
                    source=source.replace('  uint64_t logical=bytes;', '#include "external_ram.inc"\n  uint64_t logical=bytes;')
                    source=source.replace('  uint32_t release = 0;', '  bytes=loaderBytes;\n  uint32_t release = 0;')
                    assert 'bytes=loaderBytes;' in source
            generated.write_text(source)
            ram=generated
            flags+=['-I',str(pkg.parent.parent/'hes/system')]
        sources.append(ram)
    if os.getenv('HES_ROOT_STAGE')=='1':
        assert os.getenv('HES_UFS_DATA')=='0' and os.getenv('HES_UFS_WIDE')=='1'
        flags.append('-DHES_ROOT_STAGE=1')
    if os.getenv('HES_STAGE_MEDIUM')=='1':flags.append('-DHES_STAGE_MEDIUM=1')
    if os.getenv('HES_STAGE_TOUCH')=='1':flags.append('-DHES_STAGE_TOUCH=1')
    if os.getenv('HES_READ_METER')=='1':flags.append('-DHES_READ_METER=1')
    if os.getenv('HES_BALANCED_DVFS')=='1':flags.append('-DHES_BALANCED_DVFS=1')
    if os.getenv('HES_STAGE_STREAM')=='1':flags.append('-DHES_STAGE_STREAM=1')
    if os.getenv('HES_UFS_WIDE')=='1':flags.append('-DHES_UFS_WIDE=1')
    if os.getenv('HES_DESKTOP')=='1':flags.append('-DHES_DESKTOP=1')
    if os.getenv('HES_STORE_PROBE')=='1':
        assert all(os.getenv(k)=='1' for k in ('HES_DESKTOP','HES_DATA_ROOT','HES_METAL','HES_PERSONA_DIAG'))
        flags.append('-DHES_STORE_PROBE=1')
    for src in sources:
        obj=out/(src.stem+'.o')
        late=out/(src.stem+'.late.o')
        compile_cpp(src,obj,flags+['-I',str(out),'-I',str(headers_inc),'-include',str(osx_hdr),'-Wno-error'])
        make_late(objcopy,obj,late,src.name)
        result.append(late)
    return result
