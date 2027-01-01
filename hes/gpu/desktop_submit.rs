// SPDX-License-Identifier: MIT
// Only the render server starts this clock, from the main-thread finish hook.
// Keep the last eight completed ranges of each phase, regardless of submit
// thread. Never take a queue/device lock from a timing hook.
mod hes_submit_cost {
    use std::sync::{OnceLock,atomic::{AtomicU64,AtomicUsize,Ordering::Relaxed}};
    use std::time::Instant;

    static CLOCK: OnceLock<Instant> = OnceLock::new();
    const BITS:u32=20;
    const MAX:u64=(1<<BITS)-1;
    struct Phase {
        next: AtomicUsize,
        spans: [AtomicU64;8],
    }
    impl Phase {
        const fn new() -> Self {
            Self {next: AtomicUsize::new(0),spans:[const {AtomicU64::new(0)};8]}
        }
        fn close(&self, start:u64, end:u64) {
            if end<=start || end>u64::MAX>>BITS {return;}
            let index=self.next.fetch_add(1,Relaxed)&7;
            self.spans[index].store((end<<BITS)|(end-start).min(MAX),Relaxed);
        }
        // Only completed portions inside the actual drain. A parallel queue
        // may overlap this one. These are worker times, not additive latency.
        fn overlap(&self,begin:u64,end:u64) -> u64 {
            self.spans.iter().map(|x|{
                let stamp=x.load(Relaxed);
                let stop=stamp>>BITS;
                let start=stop.saturating_sub(stamp&MAX);
                stop.min(end).saturating_sub(start.max(begin))
            }).sum()
        }
    }
    static STAGES:[Phase;6]=[const {Phase::new()};6];
    pub(super) struct Submit {
        base: Option<&'static Instant>,
        start:u64, stage:usize,
    }
    impl Submit {
        pub(super) fn begin() -> Self {
            let base=CLOCK.get();
            Self{base,start:base.map_or(0,|b|b.elapsed().as_micros() as u64),stage:0}
        }
        pub(super) fn advance(&mut self,stage:usize) {
            if let Some(base)=self.base {
                let now=base.elapsed().as_micros() as u64;
                STAGES[self.stage].close(self.start,now);
                self.start=now;
                self.stage=stage;
            }
        }
    }
    impl Drop for Submit {
        fn drop(&mut self) {self.advance(0);}
    }
    #[unsafe(no_mangle)]
    pub extern "C" fn nm_hes_begin_drain() -> u64 {
        CLOCK.get_or_init(Instant::now).elapsed().as_micros() as u64
    }
    #[unsafe(no_mangle)]
    pub unsafe extern "C" fn nm_hes_end_drain(begin:u64,out:*mut u16) {
        if out.is_null(){return;}
        let end=nm_hes_begin_drain();
        if end.saturating_sub(begin)<1500{return;}
        for (i,s) in STAGES.iter().enumerate() {
            unsafe{*out.add(i)=(s.overlap(begin,end)/250).min(511) as u16;}
        }
    }
    #[cfg(test)]
    #[test]
    fn clip_to_drain_and_overwrite_old_records() {
        let p=Phase::new();
        p.close(10,100);p.close(210,345);p.close(495,780);
        assert_eq!(p.overlap(100,210),0);
        assert_eq!(p.overlap(50,550),50+135+55);
        assert_eq!(p.overlap(410,380),0);
        for i in 0..8 {p.close(1000+20*i,1010+20*i);}
        assert_eq!(p.overlap(0,1000),0);
        assert_eq!(p.overlap(0,1200),80);
        p.close(1,MAX*2);
        assert_eq!(p.overlap(0,MAX*2),MAX+70);
    }
}
