// The input contains two table groups of generated data and their SHA-256
// digests. No disk service, physical device, or OS volume is involved.
int main(int argc,char **argv){
    assert(argc==2 && (image=fopen(argv[1],"rb")));
    constexpr unsigned base=57510656;
    constexpr Spec s{base,base+1024,base+1024};
    Completion completion{nullptr,nullptr,finish};
    limit=28;tableBase=s.table;
    for(bool useIndex:{false,true}){
        Window w{s,1024*8};
        cacheHeld=&w.cacheLock_;
        HesTableIndex lookup{};
        w.index_=useIndex?&lookup:nullptr;
        w.slots_=1; // force replacement on every group transition
        std::vector<unsigned char> scratch(Window::capacity_*4096);
        w.scratch_=scratch.data();
        auto check=[&](unsigned block,unsigned blocks,unsigned mode,unsigned pairs,bool ok=true){
            const auto len=blocks*512;
            Buffer b{std::vector<unsigned char>(len+128,0xa5)};
            clientMode=mode;
            const unsigned oldCalls=calls,oldPairs=clientPairs;
            assert(!w.run(&b,block,blocks,&completion));
            assert(calls==oldCalls+1 && !w.cacheLock_ && !w.scratchBusy_);
            assert(!outstanding && !busy[0] && !busy[1] && !tablePending);
            if(oldPairs+pairs!=clientPairs)fprintf(stderr,"block %u blocks %u mode %u pairs %u actual %u\n",block,blocks,mode,pairs,clientPairs-oldPairs);
            assert(oldPairs+pairs==clientPairs);
            assert(done==(ok?len:0u) && status==(ok?0:kIOReturnIOError));
            for(unsigned i=0;i<128;i++)assert(b.data[len+i]==0xa5);
            if(ok){
                std::vector<unsigned char> ref(len);
                readImage(UInt64(base-57510400)*4096+block*512,ref.data(),len);
                if(mode<5)assert(!memcmp(b.data.data(),ref.data(),len));
            }else if(mode){
                assert(integrityFailure==base+block/8);
                for(unsigned k=0;k<len;k++)assert(b.data[k]==0);
            }
        };
        // Two adjacent cold digest tables, but only for a cross-group request.
        // A bad second table invalidates the loan before either tag is installed.
        w.slots_=2;
        auto cold=[&](){
            lookup={};w.tag_[0]=w.tag_[1]=w.nextSlot_=0;
        };
        for(int direct:{0,1}){
            rootDirect=direct;
            const unsigned pairs=tablePairs,singles=tableSingles;
            cold();
            corrupt=s.table+7;
            check(504*8,16*8,0,0,false);
            assert(integrityFailure==s.table+4 && !w.tag_[0] && !w.tag_[1] && !lookup.used);
            corrupt=integrityFailure=0;
            check(504*8,16*8,0,0);
            assert(tablePairs==pairs+2 && tableSingles==singles && w.tag_[0]==1 && w.tag_[1]==2);
            cold();
            rejectTablePair=true;
            check(504*8,16*8,0,0);
            rejectTablePair=false;
            assert(tablePairs==pairs+2 && tableSingles==singles+2);
            cold();
            check(504*8,8*8,0,0); // Exactly up to the boundary.
            assert(tableSingles==singles+3 && !w.tag_[1]);
            cold();
            check(512*8,8,0,0);
            check(504*8+1,16*8-2,0,0); // Second table is already hot.
            assert(tableSingles==singles+5 && tablePairs==pairs+2);
        }
        cold();rootDirect=0;w.slots_=1;
        // Deny the wide staging allocation. Cross a digest boundary
        // with an unaligned start and tail using only 16 KiB of scratch.
        w.scratch_=nullptr;
        maxAllocation=16384;
        const auto priorAlloc=allocations;
        corrupt=s.table;
        check(0,8,0,0,false);
        assert(!w.tag_[0] && integrityFailure==s.table && !lookup.used);
        corrupt=integrityFailure=0;
        check(504*8+1,21*8-2,0,0);
        assert(allocations==priorAlloc+4);
        maxAllocation=~size_t(0);
        w.scratch_=scratch.data();
        check(0,8,0,0);
        unsigned cost=0;
        for(unsigned n=29;n<=56;++n){
            auto prior=clientCompleted;
            check((512-n)*8,n*8,1,1);
            assert(clientCompleted==prior+1);
            cost+=clientCompleted-prior;
            check(8,n*8,4,1); // only the first slice was transferred
            assert(clientCompleted==prior+((n>=33 && n<=42)?2:3));
            check(8,n*8,2,1,false);
            check(8,n*8,3,1,false);
            check(8,n*8,5,1);
            check(8,n*8,6,1,false);
            check(8,n*8-1,1,0); // last page incomplete
            check(9,n*8,1,0); // first page starts partway through
            check(8,n*8,0,0); // no direct DMA, same bytes via staging
        }
        assert(cost==28);
        check(484*8,32*8,1,0); // cannot use one tag across a digest group
        assert(w.tag_[0]==2);
        check(512*8,32*8,1,1);
        check(0,8,0,0);
        assert(w.tag_[0]==1);
        check(456*8,56*8,1,1);
#ifdef HES_ROOT_STAGE
        // Hit a resident table, verify the entire 1 MiB before copying.
        rootResult=1;
        const auto callsBefore=rootCount,pagesBefore=rootPages;
        for(auto n:{5u,28u,65u,129u,256u,512u})check(0,n*8,0,0);
        assert(rootCount-callsBefore==7 && rootPages-pagesBefore==995 && !rootHeld);
        check(0,4*8,0,0);
        check(0,28*8-1,0,0);
        assert(rootCount-callsBefore==7);
        corrupt=base+255;
        Buffer bad{std::vector<unsigned char>(256*4096,0xa5)};
        assert(!w.run(&bad,0,256*8,&completion) && status==kIOReturnIOError && !done);
        for(auto b:bad.data)assert(b==0xa5);
        assert(!rootHeld && integrityFailure==base);
        corrupt=integrityFailure=0;
        shortWriteAt=64*4096;
        check(0,256*8,0,0,false);
        shortWriteAt=~0u;
        assert(!rootHeld && !integrityFailure);
        rootResult=-1;
        unsigned beforeFailure=reads;
        check(0,256*8,0,0,false);
        assert(reads==beforeFailure && !rootHeld);
        // Full-page clients must bypass both staging and writeBytes, even
        // when the table isn't resident. Every failure stays transactional.
        rootDirect=1;
        unsigned copies=rootCopies,submits=directCalls,previous=directPages;
        unsigned completed=clientCompleted,overlap=directOverlap;
        for(auto n:{5u,28u,56u,57u,63u,64u,65u,128u,129u,192u,193u,255u,256u,512u})
            check(0,n*8,0,0);
        check(384*8,256*8,0,0);
        assert(directCalls==submits+17 && clientCompleted==completed+17);
        assert(directPages==previous+2259 && directOverlap==overlap+1);
        assert(rootCopies==copies && !rootHeld);
        checkedProofs=checkedRetries=0;
        testPolicy=hesufs::RootRead::Scratch::Test;
        check(0,256*8,0,0);
        assert(checkedProofs==1 && checkedRetries==0);
        testPolicy=hesufs::RootRead::Scratch::Fast;
        emulateStale=true;
        check(0,256*8,0,0);
        emulateStale=false;
        assert(checkedProofs==1 && checkedRetries==1 && rootCopies==copies);
        for(auto invalid:{base+512,base+767,s.table}){
            unsigned pos=invalid==s.table?0:512;
            corrupt=invalid;
            memset(bad.data.data(),0xa5,bad.data.size());
            assert(!w.run(&bad,pos*8,256*8,&completion) && status==kIOReturnIOError && !done);
            assert(!rootHeld && !tablePending && integrityFailure==invalid && rootCopies==copies);
            for(auto v:bad.data)assert(!v);
            corrupt=integrityFailure=0;
        }
        // A bad table never authorizes a cache retry. Corrupt pages
        // still fail closed after one full, no-resubmission recheck.
        assert(checkedRetries==3 && checkedProofs==1);
        testPolicy=0;
        rootDirect=-2;check(0,256*8,0,0,false);
        assert(!rootHeld && !tablePending && rootCopies==copies);
        rootDirect=-1;
        auto beforePoison=calls;
        assert(!w.run(&bad,512*8,256*8,&completion) && beforePoison==calls);
        assert(!w.scratchBusy_ && !rootHeld && !tablePending && rootCopies==copies);
        // More than one full rotation, followed by errors. An empty
        // stream must never remain locked out of background publication.
        {
            std::vector<unsigned char> ahead(w.streamCount_*Window::capacity_*4096);
            w.ahead_=ahead.data();
            w.clock_=~0u;rootResult=1;
            for(int method:{1,0,-2}){
                rootDirect=method;
                for(unsigned j=0;j<2*w.streamCount_;++j){
                    check(((j*31)%480)*8,28*8,0,0,method>=0);
                    for(const auto &st:w.streams_)assert(st.count || !st.stamp);
                }
            }
            rootDirect=1;corrupt=base;
            check(0,28*8,0,0,false);
            corrupt=integrityFailure=0;
            for(const auto &st:w.streams_)assert(st.count || !st.stamp);
            w.ahead_=nullptr;for(auto &st:w.streams_)st={};
        }
        rootResult=rootDirect=0;
#endif
        Buffer shortCopy{std::vector<unsigned char>(32*4096-1)};
        unsigned before=calls;
        assert(w.run(&shortCopy,0,32*8,&completion)==kIOReturnBadArgument && before==calls);
        // An existing prediction in the tail must be used, not overwritten.
        std::vector<unsigned char> ahead(32*Window::capacity_*4096);
        w.ahead_=ahead.data();
        // Make the prediction the nominal LRU victim for the first
        // slice. A naive victim selection will read these four pages twice.
        w.clock_=40;
        for(auto &stream:w.streams_)stream.stamp=35;
        w.streams_[0].start=28;
        w.streams_[0].count=4;
        w.streams_[0].stamp=1;
        readImage(UInt64(base-57510400+28)*4096,ahead.data(),4*4096);
        const auto beforeHits=hesCachePages;
        check(0,32*8,1,0);
        assert(hesCachePages-beforeHits==4);
        // Replicate short cold metadata runs after earlier lookahead missed.
        // Same demand, same scratch and digest checks, one DMA per miss.
        for(unsigned span:{1u,2u,4u}){
            for(unsigned cap:{512u,128u}){
                for(auto &stream:w.streams_)stream={};
                ceiling=cap;w.aheadDebt_=8*limit;
                const unsigned startReads=reads,extra=hesAheadPages;
                for(unsigned j=0;j<12;j++)
                    for(unsigned k=0;k<3;k++)
                        check((j*32+k*span)*8,span*8,0,0);
                assert(reads-startReads==36);
                assert(hesAheadPages-extra==12*(cap==128?span:14-span));
                // The first request after a useful probe hits. The next
                // miss on a continuing run regains full width.
                const unsigned next=11*32+3*span;
                check(next*8,span*8,0,0);
                assert(reads-startReads==36);
                if(cap==128){
                    check((next+span)*8,span*8,0,0);
                    assert(lastPages==28 && reads-startReads==37);
                }
            }
        }
        // No extra pages or worker jobs on sparse triples once prior reads
        // have gone unused. The next sustained stream needs no idle timeout.
        ceiling=Window::capacity_;
        enableAhead=true;
        for(unsigned span:{1u,2u,4u,8u}){
            for(auto &stream:w.streams_)stream={};
            w.aheadDebt_=8*limit;
            const unsigned extra=hesAheadPages, startReads=reads;
            for(unsigned j=0;j<12;j++){
                for(unsigned k=0;k<3;k++)check((j*32+k*span)*8,span*8,0,0);
                assert(!queued);
            }
            assert(reads-startReads==36 && hesAheadPages==extra);
            for(unsigned k=3;k<6;k++)check((11*32+k*span)*8,span*8,0,0);
            assert(!queued && reads-startReads==38 && lastPages==28);
        }
        w.backgroundDebt_=512;
        for(unsigned cap:{128u,28u}){
            ceiling=cap;
            w.trackBegin(0,8);
            w.nextRead_=192;w.sequential_=3;w.covered_=0;
            w.runPages_=cap==128?63:127;
            w.trackEnd(w.generation_,192*8,true);
            assert(!queued && w.refs==1);
            ++w.runPages_;
            w.trackEnd(w.generation_,192*8,true);
            assert(queued && w.target_==192+28 && w.refs==2);
            // An unrelated demand invalidates the callback before submission.
            w.trackBegin(8,8);
            const unsigned prior=reads;
            drainAhead();
            assert(prior==reads && w.refs==1);
        }
        enableAhead=false;hesAheadCall=nullptr;ceiling=512;
    }
    fclose(image);
    printf("Synthetic HES read loop: %u completions, direct 5..256 pages, cold table overlap, partial/corrupt tails, LRU and fallback OK\n",calls);
}
