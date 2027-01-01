"""Simplify the staged HES desktop driver without changing shared Adreno sources."""
from pathlib import Path


def one(src, old, new):
    if src.count(old) != 1:
        raise ValueError('HES submit source changed at '+old[:80])
    return src.replace(old, new)


def index_entries(src, method, ref, loops):
    begin = src.index('NativeAdrenoVm::'+method)
    end = src.index('\n}', begin)
    block = src[begin:end]
    scan = 'for(uint32_t ei=0;ei<'+ref+'count;++ei) {'
    if block.count(scan) != loops or block.count('if('+ref+'entries[ei].vm_handle!=m.handle') != loops:
        raise ValueError('HES manifest handle lookup changed in '+method)
    # Insert after all non-scoped exits, outside the mapping loop.
    pos = block.rindex('\n    for(size_t i=0;i<care_count_;++i) {', 0, block.index(scan))
    arg = '*resolved' if ref=='resolved->' else 'manifest'
    block = block[:pos]+'\n    const HesManifestIndex byHandle('+arg+',care_count_);'+block[pos:]
    block = block.replace(scan, 'for(uint32_t ei=byHandle.first(m.handle);ei<'+ref+
                          'count;ei=byHandle.next(ei)) {')
    return src[:begin]+block+src[end:]


def scoped_work(src):
    # Only the scoped portions of these four methods are touched. Incomplete
    # manifests still select the driver's conservative whole-VM path.
    def edit(name, transform):
        nonlocal src
        a=src.index('NativeAdrenoVm::'+name+'(const NativeAdrenoSubmitManifest ')
        b=src.index('\n}',a)
        src=src[:a]+transform(src[a:b])+src[b:]

    def needed(s):
        # The VM already has a handle index. For a yes/no question, inspect
        # only submitted writes instead of walking every mapped resource.
        a=s.rindex('    for(size_t i=0;i<care_count_;++i) {')
        b=s.index('    return false;',a)
        if 'if(lo<hi)return true;' not in s[a:b]:
            raise ValueError('HES acquire predicate changed')
        return s[:a]+'''    for(uint32_t i=0;i<manifest.count;++i) {
        const auto &e=manifest.entries[i];
        if(!(e.access&2u) || !e.page_count)continue;
        const Mapping *m=find(e.vm_handle);
        if(!m || !(m->work&WorkComplete) || m->care>=care_count_ || &mappings_[care_[m->care]]!=m)continue;
        if((uint64_t(e.offset_pages)<<12)<m->memory->bytes() && m->memory->needsAcquireDeviceWrites())return true;
    }
'''+s[b:]

    def collect(s):
        # A non-coherent acquire can overflow the batch. Stage the first
        # matching entry for each coherent mapping in a 24-byte bitset and
        # commit only after every item fits, just like the original pins.
        s=one(s,'    uint64_t skipped=0;', '''    uint64_t inlineWrites[(NativeAdrenoAbiMaxManifestFlexAccesses+63)/64]={};''')
        s=one(s,'        bool matched=false;', '        bool matched=false;uint32_t first=0;')
        s=one(s,'                matched=true;', '''                if(!matched)first=ei;
                matched=true;''')
        s=one(s,'''        if(!matched || max_hi<=min_lo) {++skipped;continue;}
        if(!m.memory->needsAcquireDeviceWrites())continue;''','''        if(!matched || max_hi<=min_lo)continue;
        if(!m.memory->needsAcquireDeviceWrites()){
            if(m.gpu_write_jobs)inlineWrites[first/64]|=1ull<<(first&63);
            continue;
        }''')
        a=s.index('    /* Job fits cleanly:')
        b=s.index('    for(size_t i=0;i<local;++i)',a)
        if 'if(m.gpu_write_jobs)--m.gpu_write_jobs;break;' not in s[a:b]:
            raise ValueError('HES inline acquire accounting changed')
        return s[:a]+'''    for(unsigned w=0;w<sizeof(inlineWrites)/sizeof(*inlineWrites);++w) {
        for(auto bits=inlineWrites[w];bits;bits&=bits-1) {
            const auto &e=manifest.entries[64*w+__builtin_ctzll(bits)];
            Mapping *m=find(e.vm_handle);
            if(m && m->gpu_write_jobs)--m->gpu_write_jobs;
        }
    }
'''+s[b:]

    def release_stats(s):
        # These counters feed only the omitted KIND/WALK/OBS3 rows.
        # Keep all range tracking, CPU dirty tags, pins and maintenance.
        a=s.index('    native_adreno_coherent_skips[')
        b=s.index('    return kIOReturnSuccess;',a)
        if 'native_adreno_obs3_stats[' not in s[a:b] or 'm.memory->' in s[a:b]:
            raise ValueError('HES scope accounting changed')
        s=s[:a]+s[b:]
        return ''.join(l for l in s.splitlines(True) if not l.strip().startswith((
            'native_adreno_maint_walk[','noteKind(m.kind,','uint64_t skipped=0',
            '++skipped;','++seed_skip_calls;','seed_skip_bytes+=')))

    edit('needsAcquireWork',needed)
    edit('collectAcquireScoped',collect)
    edit('publishMappedScoped',release_stats)
    edit('acquireImportedScoped',release_stats)
    return src


def vm(src):
    # obs3AuditSubmit also resolves the actual manifest. Retain resolution,
    # self-alias widening, peer propagation and the conservative fallback.
    a = src.index('void NativeAdrenoVm::obs3AuditSubmit(')
    b = src.index('    /* Walk care_[] once for baseline', a)
    c = src.index('    if(alias_degraded_ || imported_aliases_owned_>0)', b)
    d = src.index('    uint64_t scoped_submit_bytes=', c)
    e = src.index('void NativeAdrenoVm::obs3AuditComplete(', d)
    f = src.index('static bool extractWriteTarget(', e)
    if not all(k in src[d:e] for k in ('scoped_wholebo_bytes','bump(0);','bump(1);')):
        raise ValueError('unexpected OBS3 projection')
    resolve = src[a:b] + src[c:d]
    resolve = one(resolve, '    memset(resolved,0,sizeof(*resolved));\n    if(in) {',
                  '    (void)owner_pid; (void)is_ws;\n    if(in) {')
    resolve = one(resolve, '        resolved->has_manifest=false;',
                  '        memset(resolved,0,sizeof(*resolved));\n        resolved->has_manifest=false;')
    resolve = one(resolve, '    uint64_t alias_merged=0;', '    bool peers=false;')
    resolve = one(resolve, '            if(src->alias_flags&AliasSelf) {',
                  '            peers|=src->alias_peers!=0;\n            if(src->alias_flags&AliasSelf) {')
    resolve = one(resolve, '        for(uint32_t ei=0;ei<orig_count && resolved->complete;++ei) {',
                  '        if(!peers)return;\n        for(uint32_t ei=0;ei<orig_count && resolved->complete;++ei) {')
    if resolve.count('++alias_merged;') != 4:
        raise ValueError('unexpected OBS3 alias bookkeeping')
    resolve = ''.join(line for line in resolve.splitlines(True) if line.strip()!='++alias_merged;')
    src = src[:a]+resolve+'}\n'+src[f:]
    include = Path(__file__).with_name('HesManifestIndex.h').resolve()
    point = 'IOReturn NativeAdrenoVm::publishMappedScoped(const NativeAdrenoSubmitManifest *resolved,bool is_ws)'
    src = one(src, point, f'#include "{include}"\n'+point)
    src = scoped_work(src)
    for method, ref, loops in (
        ('publishMappedScoped(const NativeAdrenoSubmitManifest *', 'resolved->', 1),
        ('acquireImportedScoped(const NativeAdrenoSubmitManifest &', 'manifest.', 1),
        ('collectAcquireScoped(const NativeAdrenoSubmitManifest &', 'manifest.', 1),
    ):
        src = index_entries(src, method, ref, loops)
    return src


def submit(src):
    # acquireImportedScoped and the batch retirement paths own the real work.
    return one(src, '    if(!job.scoped_imports)vm->obs3AuditComplete(job.manifest,job.is_ws);\n', '')
