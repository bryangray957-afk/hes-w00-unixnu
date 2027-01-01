"""Use BaldurA840Uc's connection lifetime rules on the daily HES GPU."""


def lifetime(src):
    def one(a,b):
        nonlocal src
        if src.count(a)!=1:
            raise ValueError('GPU client lifetime anchor changed: '+a[:72])
        src=src.replace(a,b)

    def section(start,end,new):
        a=src.index(start)
        b=src.index(end,a+len(start))
        one(src[a:b],new)

    # As in BaldurA840Uc.cpp, reject unsupported requests before creating
    # an IOService. An attachment is a *retaining* link in both directions.
    # Merely releasing the creator's reference leaves a child at the GPU.
    section('    /* Only the Adreno plugin\'s open (type NativeAdrenoPluginOpenType)',
            '    /* Every process that runs the Adreno plugin','')
    anchor='    shiftName(native_adreno_metal_diag.opener);'
    one(anchor,'''    const bool gl=owningTask!=kernel_task &&
        (type==NativeAdrenoGlSurfaceOpenType0 || type==NativeAdrenoGlSurfaceOpenType2);
    if(type!=NativeAdrenoPluginOpenType && type!=NativeAdrenoHandoffOpenType && !gl){
        static unsigned refused;
        unsigned n=__atomic_add_fetch(&refused,1u,__ATOMIC_RELAXED);
        native_adreno_metal_diag.foreign_opens=n;
        native_adreno_metal_diag.foreign_type=type;
        if(provider && (n<=4 || !(n&63u))){
            unsigned children=provider->getChildCount(gIOServicePlane);
            hes_health_event(24,0,0,children);
            hes_health_event(25,0,0,n);
            char line[80];
            snprintf(line,sizeof line,"MARK GPU CLIENT refused=%u children=%u",n,children);
            hes_record(line);
        }
        return kIOReturnUnsupported;
    }
    if(!provider)return kIOReturnNotReady;
'''+anchor)
    anchor='    native_adreno_metal_diag.attach_status=attach_state;'
    one(anchor,anchor+'''
    if(attach_state!=1){
        hes_health_event(26,0,attach_state,provider->getChildCount(gIOServicePlane));
        // start() failure already detached above. attach() failure never
        // acquired a registry reference. Neither can return a live client.
        connection->release();
        return kIOReturnNotReady;
    }''')
    one('''    if(refusal) {
        connection->release();''','''    if(refusal) {
        // Start succeeded but no handler was returned to IOKit. Undo the
        // start and both registry links before dropping the allocation.
        connection->stop(provider);
        connection->detach(provider);
        hes_health_event(26,0,4,provider->getChildCount(gIOServicePlane));
        connection->release();''')
    # NativeMetal v14 uses ordinary IOConnect. The backend explicitly
    # rejects a mailbox-only device (3104-byte ABI vs 1792-byte mailbox).
    # Don't hold the render-server connection, map stale pages between
    # successive WindowServers or spawn a poller for that unused protocol.
    section('/* Mailbox: a last-resort','struct GlSurfaceEntry {','namespace {\n')
    section('volatile bool gPollerStarted=false;', 'static IOReturn runCore(AGXDeviceUserClient *,',
            '}\nclass AGXDeviceUserClient;\n')
    one('    friend void nativeAdrenoMailboxPoller(void *,wait_result_t);\n','')
    section('void nativeAdrenoMailboxPoller(void *,wait_result_t)\n{',
            '/* The client log row of name','')
    section('    /* The mailbox page and its poller serve',
            '    const unsigned phase=ok?', '')
    section('    AGXDeviceUserClient *mailbox=nullptr;', '    if(live_) {','')
    one('    if(mailbox)mailbox->release();\n','')
    section('    if(type==NativeAdrenoMailboxType) {','    native_adreno_view_diag[0]=',
            '    if(type==0xC0DE)return kIOReturnUnsupported;\n')
    if 'gMailbox' in src or 'nativeAdrenoMailboxPoller' in src:
        raise ValueError('unused HES mailbox is still linked')
    return src
