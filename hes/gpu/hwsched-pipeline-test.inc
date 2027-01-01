// Leave firmware stopped while three CPU submissions fill the context queue.
struct PipelineModel : RenderModel {
    Pipeline queue{};
    Deferred head{};
    volatile uint32_t page=17;
    unsigned sent=0,read=0,retired=1,expected[4]{},edges[4]{};
    explicit PipelineModel(unsigned cursor=12) {
        assert(adopt()==Ack);
        pages[5]=pages[6]=r.cursor=r.events.consumed=cursor;
    }
    bool dispatch(unsigned mask) {
        assert(mask==4 && pages[6]==r.cursor && sent<4);
        edges[sent++]=r.cursor;
        return true;
    }
    void post(unsigned n=82) {
        const bool follow=head.page;
        const unsigned f=18+sent,w=n*4;
        if(follow){
            assert(queue.open(head,77,true) && !queue.open(head,78,true) && !queue.open(head,77,false));
            assert(queue.canIssue(head,r,f,f,&page,w,false,0));
            assert(!queue.canIssue(head,r,f,f,&page,w,true,0));
            assert(!queue.canIssue(head,r,f,f,&page,w,false,4));
            assert(!queue.canIssue(head,r,f,f,&page,332,false,0));
            assert(!queue.canIssue(head,r,f+1,f,&page,w,false,0));
        } else assert(head.eligible(f,f,&page,r,w,false,0));
        expected[sent]=n;
        words[1]=0x4000+sent*0x1000;
        assert(r.submit(h,*this,words,w,ib,false,0,nullptr,true,follow?&queue.path:nullptr)==Waiting);
        queue.posted(head,r,w,follow).begin(&page,f,r,10+sent,100+sent);
        queue.allow(head,f,77,true);
        assert(queue.path.valid(r.cursor));
    }
    void consume() {
        assert(read<sent);
        auto at=[&](unsigned i){return pages[12+(pages[5]+i)%Render::size];};
        assert(at(3)==read+2 && at(6)==expected[read] && at(7)==0);
        assert(at(8)==0x4000+read*0x1000 && pages[2048]==0xdecaf);
        pages[5]=edges[read++];
    }
    void signal() {
        uint32_t msg[]={0x485,1,++retired,0};
        const unsigned wr=shared[29],next=(wr+4)&1023;
        assert(next!=shared[28]);
        for(unsigned i=0;i<4;++i)shared[2048+((wr+i)&1023)]=msg[i];
        shared[29]=next;
    }
    Result progress(uint64_t now=70) {
        const bool more=queue.path.count>1;
        auto rc=more?queue.sample(head,h,*this,r,now):head.sample(h,*this,r,now);
        if(rc==Ack && more)queue.advance(head);
        return rc;
    }
};
static void checkPipeline() {
    using T=PipelineModel;
    // Queue wrap at all 253 possible aligned start addresses. Neither a
    // consumed packet nor a retire notification alone releases a fence.
    for(unsigned start=0;start<Render::size;start+=4){
        T m(start);
        m.post();m.post();m.post();
        assert(!m.queue.open(m.head,77,true) && m.page==17);
        assert(m.progress()==Waiting);
        m.consume();m.signal();
        assert(m.progress()==Waiting && m.page==17);
        m.s[2]=2;
        assert(m.progress()==Ack && m.page==18 && m.head.number==19);
        m.post(1); // refill only the released credit
        m.consume();m.consume();m.consume();
        m.s[2]=5;
        assert(m.progress()==Waiting && m.page==18);
        m.signal();m.signal();m.signal();
        for(unsigned f=19;f<=21;++f)assert(m.progress()==Ack && m.page==f);
        assert(!m.head.page && m.r.events.retired==5);
    }
    for(unsigned k=0;k<12;++k) {
        T m(1008);
        m.post(1);m.post(2);m.post(3);
        m.consume();m.consume();m.consume();
        m.s[2]=4;
        if(k==0){assert(m.progress(101)==Timeout && m.page==17);continue;}
        if(k==1){m.retired++;m.signal();assert(m.progress()==Unexpected && m.page==17);continue;}
        m.signal();m.signal();m.signal();
        switch(k){
            case 2:m.pages[5]=4;break;
            case 3:m.s[2]=5;break;
            case 4:m.s[2]=0;break;
            case 5:m.queue.pending[1].number++;break;
            case 6:m.queue.pending[0].page=nullptr;break;
            case 7:m.queue.path.starts[1]=m.queue.path.starts[0];break;
            case 8:m.queue.path.count=4;break;
            case 9:m.r.ts++;break;
            case 10:m.table=T::process;break;
            case 11:m.scenario=Failed;break;
        }
        assert(m.progress()==(k>=10?Fault:Invalid) && m.page==17);
    }
    T m;
    m.post(2);m.post(3);m.post(4);
    m.consume();m.consume();m.consume();
    m.s[2]=4;
    m.signal();m.signal();m.signal();
    // A single interrupt may cover every event. Still publish 18,19,20
    // separately, even if the callback runs after the nominal deadline.
    for(unsigned f=18;f<=20;++f)assert(m.progress(199)==Ack && m.page==f);
    puts("HES pipeline: three in flight, 253 wraps, ordered retirement, refill, timeouts and malformed state OK");
}
