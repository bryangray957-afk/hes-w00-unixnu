// Inspect the actual packet stream. Count both executions of a reused
// indirect buffer, but only follow a link with its corresponding IB2 patch.
#ifdef HES_TEST_PACKETS
if(const auto *path=std::getenv("HES_PACKET_FILE")){
    auto *stream=std::fopen(path,"ab");
    assert(stream);
    auto dump=[&](const auto &words){
        const uint64_t n=words.size();
        assert(std::fwrite(&n,sizeof(n),1,stream)==1);
        if(n)assert(std::fwrite(words.data(),sizeof(words[0]),n,stream)==n);
    };
    dump(b.words);
    dump(b.ib2_words);
    for(const auto &s:b.segments){
        const uint32_t info[]={s.ib_index,s.word_offset,s.word_count};
        assert(std::fwrite(info,sizeof(info),1,stream)==1);
    }
    for(const auto &p:b.ib2_patches){
        const uint32_t info[]={p.segment_index,p.ib1_word_offset,p.ib2_word_offset,p.ib2_word_count};
        assert(std::fwrite(info,sizeof(info),1,stream)==1);
    }
    assert(!std::fclose(stream));
}
#endif
slices=waits=0;
#ifdef HES_TEST_TURNIP
ordered=0;
#ifdef HES_TEST_RUNS
runTrace.clear();
#endif
#endif
auto decode=[&](const uint32_t *words,size_t size,unsigned segment,bool primary,auto &&self)->void {
#ifdef HES_TEST_CHAIN
    bool inGmem=false;
#endif
    for(size_t i=0;i<size;){
        const auto h=words[i], type=h>>28;
        const unsigned n=type==7?h&0x7fffu:h&0x7fu;
        assert((type==7 || type==4) && i+n<size);
        const auto opcode=(h>>16)&127;
#ifdef HES_TEST_TURNIP
        if(type==4){
            const unsigned base=(h>>8)&0x3ffff;
            const auto reg=GRAS_SC_CNTL(A8XX, .dword=0).reg;
            const auto mask=GRAS_SC_CNTL(A8XX, .single_prim_mode=FLUSH_PER_OVERLAP_AND_OVERWRITE).value;
            if(base<=reg && reg-base<n && (words[i+1+reg-base]&mask)==mask) ++ordered;
#ifdef HES_TEST_RUNS
            if(base<=reg && reg-base<n){
                if((words[i+1+reg-base]&mask)==mask)runTrace+='+';
                else if(!runTrace.empty() && runTrace.back()=='+')runTrace+='-';
            }
#endif
        }
#endif
#ifdef HES_TEST_CHAIN
        if(type==4 && ((h>>8)&0x3ffff)==0x88e5){
            assert(primary && n==1);
            assert(words[i+1]==0x0fccd14c || words[i+1]==0xced00ff0);
            inGmem=words[i+1]==0x0fccd14c;
            layouts+=inGmem;
        }
#endif
        if(type==7 && opcode==CP_WAIT_FOR_IDLE)++waits;
        if(type==7 && opcode==CP_EVENT_WRITE7 && n && (words[i+1]&63)==SUBPASS_SLICE_FENCE){
            assert(n==1 && i>=2 && i+3<size);
            assert(words[i-2]==h && words[i+2]==h);
            assert(words[i-1]==DEBUG_LABEL && words[i+3]==DEBUG_LABEL);
            assert(words[i+1]==SUBPASS_SLICE_FENCE);
            ++slices;
#ifdef HES_TEST_RUNS
            runTrace+='F';
#endif
        }
        if(type==7 && opcode==CP_INDIRECT_BUFFER){
            assert(primary && n==3);
            const NmPm4Ib2Patch *p=nullptr;
            for(const auto &patch:b.ib2_patches)if(patch.segment_index==segment && patch.ib1_word_offset==i+1){
                assert(!p);
                p=&patch;
            }
            assert(p && p->ib2_word_count==words[i+3] &&
                   uint64_t(p->ib2_word_offset)+p->ib2_word_count<=b.ib2_words.size());
            self(b.ib2_words.data()+p->ib2_word_offset,p->ib2_word_count,segment,false,self);
        }
        i+=n+1;
    }
#ifdef HES_TEST_CHAIN
    assert(!inGmem);
#endif
};
#ifdef HES_TEST_CHAIN
layouts=0;
segments=unsigned(b.segments.size());
#endif
for(const auto &seg:b.segments){
    assert(uint64_t(seg.word_offset)+seg.word_count<=b.words.size());
    decode(b.words.data()+seg.word_offset,seg.word_count,seg.ib_index,true,decode);
}
return scan(b);
