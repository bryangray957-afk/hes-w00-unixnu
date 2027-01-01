// Run both the actual DCS command engine and the daily keyboard timer.
#define HES_DCS_REPLAY
#include "daily-io.cpp"
static void start(){
    daily=DailyIO{};
    daily.started=true;
    daily.online=true;
    daily.light.confirmed();
    hes_panel_dark=hes_panel_request=0;
    defers=waits=0;
}
static void ticks(unsigned a,unsigned b){
    for(unsigned i=a;i<=b;i+=4)daily.tick(i);
}
int main(){
    start();
    daily.online=false;
    hes_panel_request=HesBlank;
    ticks(0,32);
    assert(!daily.light.dark && !hes_panel_dark && !daily.blankIssued);
    start();
    auto &b=daily.bus;
    // CTL becomes busy immediately after page completion. No level sent.
    b.stall=1;
    hes_panel_request=hes::fineCommand(3700,90);
    ticks(0,640);
    assert(!b.sent && !daily.commandFailed && defers==1 && !waits && !daily.pending.bytes);
    b.regs[2]=0;
    ticks(644,1400);
    assert(b.sent && b.last==daily.light.target() && !daily.light.dirty);
    start();
    // A level in flight is superseded by a slider move in the other direction.
    b.postpone=2;
    hes_panel_request=hes::fineCommand(3900,72);
    ticks(0,8);
    assert(daily.pending.bytes==8);
    unsigned written=b.writes;
    b.ours=false;b.regs[2]=0;
    hes_panel_request=hes::fineCommand(1000,100);
    ticks(12,44);assert(b.writes==written);
    b.ours=true;daily.tick(48);
    assert(!daily.pending.bytes && daily.ramp.start==b.last && daily.ramp.end==daily.light.target());
    ticks(52,2000);
    assert(!daily.light.dirty && b.last==daily.light.target());
    for(unsigned lost=0;lost<2;++lost){
        start();b.postpone=2;b.lose=lost?2:0;
        hes_panel_request=HesBlank;ticks(0,8);
        assert(!b.last && hes_panel_dark && daily.blankIssued && daily.pending.bytes==8);
        daily.request(hes::Wake,12);ticks(12,28);
        assert(!daily.light.dark && daily.light.dirty && hes_panel_dark);
        b.regs[2]=0;ticks(32,1600);
        assert(!daily.pending.bytes && !daily.blankIssued && !hes_panel_dark && !daily.light.dirty);
        assert(b.last && b.last==daily.light.target() && b.sent==2);
        assert(waits==lost);
    }
    start();
    b.postpone=1;
    hes_panel_request=HesBlank;ticks(0,540);
    assert(!b.sent && !hes_panel_dark && daily.pending.bytes==4);
    const auto old=b.writes;
    daily.stop();assert(daily.bus.writes==0 && old);
    // The timer always sees busy. One short idle interval after a
    // confirmed latch suffices, without sleeping for DMA on that path.
    start();b.ours=false;hes_panel_request=HesBlank;
    ticks(0,8);assert(!b.sent && daily.retry && hes_panel_dark);
    const auto keys=daily.keysDue;
    daily.afterLatch(9);assert(!b.writes);
    b.ours=true;b.regs[2]=5;daily.afterLatch(9);assert(!b.writes);
    b.regs[2]=0;
    hes_panel_request=1;daily.afterLatch(9);assert(!hes_panel_request && !daily.retry);
    daily.afterLatch(10);
    assert(daily.keysDue==keys && b.last==0 && b.sent==1 && b.delay==2);
    assert(!daily.pending.bytes && !daily.retry && daily.blankIssued);
    for(unsigned n=0;n<1000;n++)daily.afterLatch(11+n);
    assert(b.sent==1 && b.delay==2);
    start();b.ours=false;hes_panel_request=HesBlank;daily.tick(0);
    b.ours=true;b.lose=1;daily.afterLatch(1);
    assert(b.delay==64 && !b.sent && daily.pending.bytes==4 && daily.retry);
    b.regs[0x110/4]|=1;daily.tick(4);
    assert(b.sent==1 && b.last==0 && !daily.pending.bytes);
    // A key wake cannot report success until the level packet itself retires.
    b.ours=false;daily.request(hes::Wake,12);daily.tick(12);
    assert(daily.retry && hes_panel_dark && daily.delay()==1);
    b.ours=true;b.lose=b.triggered+2;
    const auto before=b.delay;
    daily.afterLatch(13);
    assert(b.delay==before+1 && daily.pending.bytes==8 && hes_panel_dark);
    b.regs[0x110/4]|=1;daily.afterLatch(15);
    assert(!daily.pending.bytes && !hes_panel_dark && b.sent==2);
    start();b.postpone=2;
    hes_panel_request=HesBlank;ticks(0,600);
    assert(daily.light.dark && daily.blankIssued && hes_panel_dark && !daily.retry);
    b.regs[2]=0;ticks(604,912);
    assert(daily.light.dark && !daily.light.dirty && hes_panel_dark && b.sent==1);
    daily.request(hes::Wake,920);ticks(920,1400);
    assert(!daily.light.dark && !hes_panel_dark && b.sent==2);
    puts("HES latched DCS retries, deferred DONE, timer cadence and ownership guards OK");
    puts("DCS + daily timer: busy after page, superseded DBV, wake before DONE, lost DONE and stop OK");
}
