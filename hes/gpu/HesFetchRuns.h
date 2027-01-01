// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

namespace nm::pm4 {
// Follow the YLP Turnip draw ordering rule for A840 desktop passes.
// Inspect the *draws*, not the number or order of intervening binds.
// A dependency can precede a bind of the pipeline that consumes it.
struct HesFetchRuns {
    uint32_t draws=0, entries=0, repeated=0, writers=0;
    bool previous=false, pending=false, invalid=false, plain=false;

    void barrier(){
        if(!draws || pending)invalid=true;
        pending=true;
    }
    void draw(bool reads){
        if(pending && !reads)invalid=true;
        if(reads && draws){
            if(previous){
                if(pending)++repeated;
            }else{
                // A run after ordinary colour writes must enter through
                // a real GMEM dependency. Never synthesize one by guessing.
                if(!pending)invalid=true;
                ++entries;
            }
        }
        plain|=!reads;
        writers+=!reads;
        previous=reads;
        pending=false;
        ++draws;
    }
    template<class Facts> bool eligible(const Facts &f) const {
        return !invalid && !pending && repeated && repeated>=entries && plain && f.fb_mask==1 &&
               f.draws==draws && f.fb_barriers==entries+repeated &&
               f.fb_barriers==f.ylp.autoEdges && f.ylp.trusted &&
               !f.general_barrier && !f.indirect;
    }
    // For a short feedback chain, ordering the whole pass avoids switching
    // GRAS_SC_CNTL around each run and waiting at every writer -> reader
    // transition in every tile. Require a real planner edge at *each*
    // such transition. A lone writer->reader fence can already double as
    // the tile load fence, so do not move that wait into the preamble.
    // The caller keeps the tile load fence and the final store/epilogue.
    template<class Facts> bool compact(const Facts &f) const {
        return !invalid && !pending && previous && entries && writers<=8 &&
               (f.fb_before_barrier || f.fb_barriers>1) &&
               draws<=32 && draws==f.draws && f.fb_mask==1 && f.has_pipe_bind &&
               f.fb_barriers==entries+repeated && f.fb_barriers==f.ylp.autoEdges &&
               f.fb_barriers<draws && f.ylp.trusted && !f.general_barrier && !f.indirect;
    }
};
} // namespace nm::pm4
