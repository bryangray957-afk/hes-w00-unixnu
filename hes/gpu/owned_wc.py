"""HES v29 BO_MAP opt-in for proven WC user views, never for imports."""

FLAG = '0x48574331'


def client(text):
    def insert(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError('check A840 WC mapping gate: ' + old[:64])
        text = text.replace(old, new)

    # BO_CPU_MAP and IOConnectMapMemory64 have completed. Test the wired
    # backing pages at BO_MAP, not the driver's default or the chip name.
    # Reject the opt-in before a PTE can be installed. Normal BO_MAP and
    # NativeAdrenoMapFlagRequireUncached (host imports) remain unchanged.
    anchor = 'IOReturn NativeAdrenoUserClient::mapBo('
    insert(anchor, 'extern "C" void hes_record(const char *);\n' + anchor)
    anchor = 'params->flags=NativeAdrenoParamsHostImport|'
    insert(anchor, anchor + '(isRenderServer() && systemWriteCombined()?0x40000000u:0u)|')
    anchor = '    const bool require_uncached=(request->reserved==NativeAdrenoMapFlagRequireUncached);'
    insert(anchor, anchor + '\n    const bool hesOwnedWc=request->reserved==' + FLAG + 'u;')
    insert('(request->reserved && !require_uncached)', '(request->reserved && !require_uncached && !hesOwnedWc)')
    anchor = '    const IOReturn status=vm_->map(&entry->memory,0,request->iova,permissions,'
    insert(anchor, '''    if(hesOwnedWc) {
        const auto &m=entry->memory;
        if(!isRenderServer() || !entry->mapping_leases || m.imported() || coherent ||
           request->writeback || request->shareability!=2u || permissions!=3u ||
           m.bytes()<(1u<<20) || !vm_->writeCombinedTrusted())
            return kIOReturnUnsupported;
        const bool system=m.system() && m.descriptor() && m.writeCombined();
        const bool checked=system && NativeAdrenoPagesUncached(m.spans(),m.spanCount());
        if(!checked) {
            static unsigned seen[2];
            if(!__atomic_exchange_n(&seen[system],1u,__ATOMIC_RELAXED))
                hes_record(system?"MARK DPU WCM cached":"MARK DPU WCM backing");
            return kIOReturnUnsupported;
        }
    }
''' + anchor)
    anchor = '    if(entry->memory.imported())submit_->trackImportedSurfaceMap(&entry->memory);'
    insert(anchor, '''    if(hesOwnedWc) {
        static unsigned proven;
        const auto n=__atomic_add_fetch(&proven,1u,__ATOMIC_RELAXED);
        if(n==1 || n==16 || n==128)
            hes_record(n==1?"MARK DPU WCM 1":n==16?"MARK DPU WCM 16":"MARK DPU WCM 128");
    }
''' + anchor)
    return text
