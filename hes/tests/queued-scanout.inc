// Share the actual descriptor, table and guard types with the DPU replay.
static void queuedProofTests(){
    static Guard q{};
    static uint64_t leaves[Guard::Pages];
    constexpr uint64_t a=0x562000000,b=0x853000000,c=0x920000000,d=0x930000000;
    unsigned seq=0;
    auto issue=[&](uint64_t pa,bool mixed=false,bool ordered=true){
        TestGpu m{{{pa,HalfBytes}}};
        q.begin();
        assert(q.writer(m,true));
        q.checkedManifest();
        q.issued(true,0,++seq,11,false,ordered,mixed);
        return seq;
    };
    auto take=[&](uint64_t pa,unsigned f,unsigned k,unsigned completed,unsigned unknown=0,bool corrupt=false){
        q.promote();
        if(!q.proof || (q.proof->fence!=f && !q.selectWriter(f,11,HalfPages)) ||
           !q.matchesHistory(unknown,seq))return unsigned(Guard::Changed);
        for(unsigned i=0;i<HalfPages;++i)leaves[i]=leafEntry(pa+i*4096ull);
        if(corrupt)leaves[128]^=4096;
        const unsigned progress[]={completed,0};
        auto rc=q.claim(k,leaves,HalfPages,11,seq,completed,progress,&q);
        q.promote();
        return rc;
    };
    auto reset=[&](){
        for(unsigned k=0;k<Guard::Leases;++k)q.release(k);
        q.resetProof();q.begin();
        assert(!q.proof && !q.prior[0].frame && !q.prior[1].frame);
    };
    auto fa=issue(a),fb=issue(b),fc=issue(c);
    assert(take(a,fa,0,0)==Guard::InFlight);
    assert(take(a,fa,0,fa,0,true)==Guard::NotExact);
    assert(take(a,fa,0,fa)==Guard::Accepted);
    assert(take(b,fb,1,fb)==Guard::Accepted);
    assert(take(c,fc,2,fc)==Guard::Accepted);
    const auto key=q.live[0]->key;
    q.begin();TestGpu alias{{{a+4096*43,4096}}};alias.length=4096;
    assert(!q.writer(alias,false) && q.blocked==key && q.busy(key));
    assert(q.release(0) && !q.busy(key));
    reset();
    fa=issue(a);fb=issue(b,true);fc=issue(c,true);
    assert(take(a,fa,0,seq,1)==Guard::Changed);
    assert(take(a,fa,0,seq,2)==Guard::Accepted);
    assert(take(c,fc,1,seq)==Guard::Accepted);
    assert(take(b,fb,2,seq,1)==Guard::Accepted);
    reset();
    fa=issue(a);fb=issue(b);q.begin();assert(q.writer(alias,false));
    q.checkedManifest();q.issued(true,0,++seq,11,false,true);
    assert(take(a,fa,0,seq)!=Guard::Accepted && take(b,fb,1,seq)==Guard::Accepted);
    reset();
    fa=issue(a);fb=issue(b);fc=issue(a);
    assert(take(a,fa,0,seq)!=Guard::Accepted && take(a,fc,0,seq)==Guard::Accepted);
    assert(take(b,fb,1,seq)==Guard::Accepted);
    reset();
    fa=issue(a);++seq;fb=issue(b);
    assert(take(a,fa,0,seq)!=Guard::Accepted);
    issue(c,false,false);assert(take(b,fb,0,seq)!=Guard::Accepted);
    reset();
    fa=issue(a);issue(b);q.begin();assert(q.unknown());
    q.issued(false,0,++seq,11,false,true);
    assert(take(a,fa,0,seq)!=Guard::Accepted);
    reset();
    fa=issue(a);fb=issue(b);fc=issue(c);const auto fd=issue(d);
    assert(take(a,fa,0,seq)!=Guard::Accepted);
    assert(take(d,fd,0,seq)==Guard::Accepted && take(b,fb,1,seq)==Guard::Accepted);
    assert(take(c,fc,2,seq)==Guard::Accepted);
    reset();
}
