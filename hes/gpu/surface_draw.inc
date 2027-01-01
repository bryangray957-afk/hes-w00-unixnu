// Read only the first-level buffer of an actual submitted WindowServer job.
// A single flat IB may still contain several passes, so never attribute an
// individual draw to an IOSurface from the write manifest alone.
template<class Reader>
static HesDraw hesFirstPass(unsigned count,unsigned words,Reader read){
    HesDraw result{};
    result.words=words;
    if(count!=1 || !words || words>8192){result.status=1;return result;}
    HesIbSummary summary{};
    summary.size=words;
    summary.status=1;
    static uint32_t chunk[1024]; // serialized by the submit lock
    for(unsigned at=0;at<words;){
        const unsigned n=words-at<1024?words-at:1024;
        const auto rc=read(at,chunk,n);
        if(!rc)summary.feed(at,chunk,n);
        __builtin_memset(chunk,0,n*sizeof(*chunk));
        if(rc){result.status=2;return result;}
        if(summary.status>1)break;
        at+=n;
    }
    if(summary.status || summary.seen!=words){result.status=3;return result;}
    result.status=4;
    result.draws=summary.draw;
    result.blits=summary.blit;
    result.groups=summary.group;
    result.mask=summary.target_mask|(summary.clip_mask<<4)|(summary.mix_mask<<8)|
                (summary.indirect?4096u:0u)|(summary.compute?8192u:0u);
    result.info=summary.target_info;
    result.pitch=summary.target_pitch;
    result.tl=summary.window_tl;
    result.br=summary.window_br;
    result.screen=summary.screen_br&0x3fff3fff;
    result.viewport=summary.viewport_br&0x3fff3fff;
    result.rb=summary.rb_control;
    result.sp=summary.sp_control;
    result.factors=summary.blend_factors;
    result.psWords=summary.ps_words;
    return result;
}
