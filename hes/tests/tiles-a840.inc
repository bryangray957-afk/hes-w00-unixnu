    // SPDX-License-Identifier: BSD-2-Clause-Patent
    // End of the NativeMetal scissor test, with the HES panel sizes.
    const bool old = std::getenv("HES_DISABLE_A840_TILE_BOUNDS") != nullptr;
    const S draw{Step::Draw};
    for (uint32_t w : {1440u, 2304u}) {
        Cfg cfg{};
        cfg.w = w;
        cfg.h = (w == 1440u ? 2304u : 1440u);
        cfg.fmt = NM_FMT_RGBA16_FLOAT;
        NmA740GmemTilePlan plan{};
        cfg.steps = {{Step::Scissor, 0, 0, 99, 81}, draw,
                     {Step::Scissor, cfg.w - 117, cfg.h - 105, 117, 105}, draw};
        // Exercise more than the planner's 16-draw linear fast path.
        for (int i = 0; i < 15; ++i) cfg.steps.push_back(draw);
        const auto s = run(cfg, desk, plan);
        assert(plan.total_tiles == 2 && s.tiles == 2 && s.ops.size() == 4);
        uint64_t bytes = 0;
        for (unsigned i = 0; i < 4; ++i) {
            const auto &op = s.ops[i];
            const unsigned tx = (i/2) % plan.tile_count_x, ty = (i/2) / plan.tile_count_x;
            const uint32_t x0 = tx * plan.bin_w, y0 = ty * plan.bin_h;
            assert(op.x0 == (!old && i >= 2 ? w - 128 : 0u));
            assert(op.y0 == (!old && i >= 2 ? cfg.h - 108 : 0u));
            assert(op.x2 + 1 == (!old && i < 2 ? 112u : w));
            assert(op.y2 + 1 == (!old && i < 2 ? 84u : cfg.h));
            const uint32_t x1 = std::min(x0 + plan.bin_w, op.x2 + 1);
            const uint32_t y1 = std::min(y0 + plan.bin_h, op.y2 + 1);
            assert(x1 > std::max(x0, op.x0) && y1 > std::max(y0, op.y0));
            bytes += 8ull * (x1 - std::max(x0, op.x0)) * (y1 - std::max(y0, op.y0));
        }
        assert(bytes == 16ull * (old ? w * cfg.h : 112 * 84 + 128 * 108));
        std::printf("A840 %ux%u FP16 disjoint scissors, LOAD+STORE bounds %llu bytes (%s)\n",
                    w, cfg.h, static_cast<unsigned long long>(bytes), old ? "control" : "per tile");
        // Full damage, partial information and clear/store must keep full bounds.
        for (int mode = 0; mode < 3; ++mode) {
            auto fb = cfg;
            if (mode == 0) {
                fb.steps.push_back({Step::Scissor, 0, 0, w, cfg.h});
                fb.steps.push_back(draw);
            }
            if (mode == 1) fb.steps.insert(fb.steps.begin(), draw);
            if (mode == 2) fb.load = NM_LOAD_ACTION_CLEAR;
            const auto a = run(fb, desk, plan);
            assert(a.tiles == 2 && !a.ops.empty());
            for (const auto &op : a.ops)
                assert(!op.x0 && !op.y0 && op.x2 + 1 == w && op.y2 + 1 == cfg.h);
        }
        cfg.load = NM_LOAD_ACTION_DONT_CARE;
        cfg.steps = {{Step::Scissor, 0, 0, w, cfg.h}, draw};
        const auto post = run(cfg, desk, plan);
        assert(post.tiles == (old ? 2u : 0u));
        desk.prefer_gmem_1x = true;
        assert(run(cfg, desk, plan).tiles == 2);
        desk.prefer_gmem_1x = false;
    }
    Cfg small{};
    small.w = 256; small.h = 192;
    small.fmt = NM_FMT_RGBA16_FLOAT;
    small.steps = {{Step::Scissor, 0, 0, 256, 192}, draw, draw, draw};
    NmA740GmemTilePlan p{};
    assert(run(small, desk, p).tiles == (old ? 1u : 0u));
    small.h += 4;
    small.steps[0] = {Step::Scissor, 0, 0, small.w, small.h};
    assert(run(small, desk, p).tiles == 1);
#ifdef HES_TEST_UI
    const bool enabled = std::getenv("HES_TEST_WS") && !old &&
        !std::getenv("HES_DISABLE_A840_UI_PASSES") && !std::getenv("BALDUR_WS_ROUTE");
    for (bool rotated : {false,true}) {
        Cfg ui{};
        ui.w = rotated ? 1440 : 2304; ui.h = rotated ? 2304 : 1440;
        ui.fmt = NM_FMT_RGBA16_FLOAT; ui.feedback = true;
        ui.steps = {{Step::Scissor,0,0,ui.w,ui.h},draw};
        uint16_t counts[10]{};
        hes_a840_work_take(counts);
        const auto got = run(ui,desk,p);
        hes_a840_work_take(counts);
        assert(counts[3] == unsigned(enabled) && counts[6] == unsigned(!enabled));
#ifdef HES_TEST_WIDE
        assert(counts[7]==unsigned(!enabled) && counts[8]==unsigned(!enabled) && !counts[9]);
        const bool wide = enabled && !std::getenv("HES_DISABLE_A840_WIDE_PASSES");
        {
            Cfg layer=ui;
            layer.feedback=false;
            layer.steps.push_back(draw);
            layer.steps.push_back(draw);
            auto out=run(layer,desk,p);
            hes_a840_work_take(counts);
            std::printf("A840 %ux%u wide=%d GMEM=%u SYSMEM=%u BLITs=%zu new=%u\n",
                        ui.w,ui.h,wide,counts[0],counts[1],out.ops.size(),counts[9]);
            assert(counts[9]==unsigned(wide) && counts[1]==unsigned(wide));
            assert(out.tiles==(wide?0u:2u) && out.ops.size()==(wide?0u:4u));
            layer.uav=true;
            assert(run(layer,desk,p).tiles==2);
            layer.uav=false;
            layer.load=NM_LOAD_ACTION_CLEAR;
            assert(run(layer,desk,p).tiles==2);
            layer.load=NM_LOAD_ACTION_LOAD;
            layer.steps.push_back(draw);
            layer.steps.push_back(draw);
            assert(run(layer,desk,p).tiles==2);
            layer=ui;
            layer.steps={{Step::Scissor,0,0,128,128},draw,{Step::Barrier},draw};
            hes_a840_work_take(counts);
            out=run(layer,desk,p);
            hes_a840_work_take(counts);
            assert(counts[9]==unsigned(wide) && counts[3]==unsigned(wide));
            assert(out.tiles==(wide?0u:1u));
            layer.steps.push_back({Step::Barrier});
            layer.steps.push_back(draw);
            assert(run(layer,desk,p).tiles==1);
        }
#else
        assert(counts[7] == unsigned(enabled));
#endif
        assert(got.tiles==(enabled?0u:2u));
        assert(enabled ? got.ops.empty() : got.ops.size()==4);
        desk.prefer_gmem_1x = true;
        assert(run(ui,desk,p).tiles==2);
        desk.prefer_gmem_1x = false;
        ui.steps.push_back(draw);
        assert(run(ui,desk,p).tiles==2);
#ifdef HES_TEST_SLICE
        const bool local = std::getenv("HES_TEST_WS") && !old &&
            !std::getenv("HES_DISABLE_A840_UI_PASSES") &&
            !std::getenv("HES_DISABLE_A840_SLICE_FENCE") &&
            !std::getenv("NATIVE_METAL_SPLIT_ALL_BARRIERS");
#ifdef HES_TEST_TURNIP
        {
            const bool ylp=wide && !std::getenv("HES_DISABLE_A840_TURNIP_PASSES");
#ifdef HES_TEST_COST
            const bool cost=ylp && !std::getenv("HES_DISABLE_A840_PASS_COST");
            uint16_t choice[6]{};
            hes_a840_cost_take(choice);
#ifdef HES_TEST_DISPLAY_LISTS
            uint16_t lists[2]{};
            hes_a840_lists_take(lists);
            if(cost){
                auto big=ui;
                big.w=rotated?2560:4096;big.h=rotated?4096:2560;
                big.layout=NM_LAYOUT_LINEAR;
                big.steps={{Step::Scissor,0,0,96,80},draw,
                           {Step::Barrier},{Step::Scissor,big.w-128,big.h-96,128,96},draw};
                auto result=run(big,desk,p);
                std::printf("A840 large %ux%u tiles=%u kept=%u\n",
                            big.w,big.h,p.total_tiles,unsigned(result.tiles));
                assert(p.total_tiles>4 && p.total_tiles<=16 && result.tiles==2);
                hes_a840_lists_take(lists);
                assert(!lists[0] && lists[1]==p.total_tiles-2u);
                assert(result.ops.size()==4 && result.ops[0].x2==95 && result.ops[0].y2==79 &&
                       result.ops[3].x0==big.w-128 && result.ops[3].y0==big.h-96);
                big.steps.push_back({Step::Scissor,0,0,big.w,big.h});
                big.steps.push_back(draw);
                assert(run(big,desk,p).tiles==p.total_tiles);
                hes_a840_cost_take(choice);
            }
#endif
            auto split=ui;
            split.steps={{Step::Scissor,0,0,ui.w,ui.h/2},draw,
                         {Step::Scissor,0,ui.h/2,ui.w,ui.h/2},draw};
            for (auto layout:{NM_LAYOUT_LINEAR,NM_LAYOUT_UBWC_4,NM_LAYOUT_TILED_6_3}) {
                split.layout=layout;
                auto direct=run(split,desk,p);
                hes_a840_cost_take(choice);
                std::printf("A840 cost enabled=%d layout=%u early_fetch=%u tiles=%u waits=%u\n",
                            cost,unsigned(layout),choice[1],unsigned(direct.tiles),waits);
                assert(choice[1]==unsigned(cost));
                assert(cost ? !direct.tiles && direct.ops.empty() : direct.tiles>0);
#ifdef HES_TEST_DISPLAY_LISTS
                uint16_t routes[2]{};
                hes_a840_route_take(routes);
                auto sparse=split;
                sparse.synthetic=true;
                sparse.steps={{Step::Scissor,0,0,ui.w,ui.h/8},draw,{Step::Barrier},
                              {Step::Scissor,0,ui.h*7/8,ui.w,ui.h/8},draw};
                const bool route=cost && !std::getenv("HES_DISABLE_A840_SPARSE_FEEDBACK");
                auto sparseResult=run(sparse,desk,p);
                hes_a840_route_take(routes);
                std::printf("A840 sparse route=%u layout=%u direct=%u tiles=%u waits=%u\n",
                    unsigned(route),unsigned(layout),routes[0],unsigned(sparseResult.tiles),waits);
                assert(routes[0]==unsigned(route));
                if(route)assert(!sparseResult.tiles && sparseResult.ops.empty() && waits);
                else assert(sparseResult.tiles==2u);
                // Explicit dependencies, missing geometry, and genuine overdraw
                // may never take the shortcut. Count actual clipped tile area.
                sparse.synthetic=false;
                assert(run(sparse,desk,p).tiles==2u);
                hes_a840_route_take(routes);
                assert(!routes[0]);
                sparse.synthetic=true;
                sparse.steps[0]=sparse.steps[3]={Step::Scissor,0,0,ui.w,ui.h};
                for(unsigned k=0;k<2;++k)assert(run(sparse,desk,p).tiles==2u);
                hes_a840_route_take(routes);
                assert(!routes[0]);
                if(cost)assert(routes[1]==((uint64_t(ui.w)*ui.h*2)>>22));
                hes_a840_cost_take(choice);
                auto post=split;
                post.feedback=false;
                post.load=NM_LOAD_ACTION_DONT_CARE;
                post.steps={{Step::Scissor,0,0,ui.w,ui.h},{Step::Plain},draw};
                const auto one=run(post,desk,p);
                hes_a840_cost_take(choice);
                if(cost)assert(!one.tiles && one.ops.empty());
                post.load=NM_LOAD_ACTION_CLEAR;
                run(post,desk,p);
                hes_a840_cost_take(choice);
                assert(!choice[0] && !choice[1]);
                // Slightly overlapping antialiased rows are color only.
                // Do not generalize the same estimate to a feedback pass.
                auto rows=post;
                rows.load=NM_LOAD_ACTION_LOAD;
                for(unsigned overlap : {2u,20u}) {
                    rows.steps.clear();
                    for(unsigned i=0;i<16;++i){
                        const uint32_t y=ui.h*i/16, end=ui.h*(i+1)/16;
                        rows.steps.push_back({Step::Scissor,0,y,ui.w,end-y+(i<15?overlap:0u)});
                        rows.steps.push_back(draw);
                    }
                    const auto drawn=run(rows,desk,p);
                    hes_a840_cost_take(choice);
                    assert(choice[0]==unsigned(cost && overlap==2));
                    if(choice[0])assert(!drawn.tiles && drawn.ops.empty());
                    auto reads=rows;reads.feedback=true;
                    run(reads,desk,p);
                    hes_a840_cost_take(choice);
                    assert(!choice[1]);
                }
                for (unsigned lines:{9u,16u,64u,65u}) {
                    auto list=split;
                    list.steps.clear();
                    for(unsigned i=0;i<lines;++i){
                        uint32_t y=ui.h*i/lines, h=ui.h*(i+1)/lines-y;
                        list.steps.push_back({Step::Scissor,0,y,ui.w,h});
                        list.steps.push_back(draw);
                    }
                    auto result=run(list,desk,p);
                    hes_a840_cost_take(choice);
                    assert(choice[1]==unsigned(cost && lines<=64u));
                    hes_a840_lists_take(lists);
                    assert(lists[0]==choice[1]);
                    if(choice[1])assert(!result.tiles && result.ops.empty());
                    if(lines==16u && cost)
                        std::printf("A840 list %ux%u layout=%u rows=%u tiles=%u\n",
                                    ui.w,ui.h,unsigned(layout),lines,unsigned(result.tiles));
                    // Destroy the proof only on the last row. The total
                    // number of pixels still satisfies the old cost test.
                    list.steps[list.steps.size()-2]={Step::Scissor,0,0,ui.w,ui.h/lines};
                    run(list,desk,p);
                    hes_a840_cost_take(choice);
                    assert(!choice[1]);
                    hes_a840_lists_take(lists);
                    assert(!lists[0]);
                }
#endif
            }
            // Two full overlapping draws use twice the colour bandwidth.
            assert(run(ui,desk,p).tiles==2);
            hes_a840_cost_take(choice);
            assert(!choice[1]);
            split.layout=NM_LAYOUT_LINEAR;
            split.steps.insert(split.steps.begin()+2,{Step::Barrier});
            assert(run(split,desk,p).tiles==2);
            hes_a840_cost_take(choice);
            assert(!choice[1]);
            split.steps.erase(split.steps.begin()+2);
            split.uav=true;
            assert(run(split,desk,p).tiles==2);
            hes_a840_cost_take(choice);
            assert(!choice[1]);
            split.uav=false;
            split.load=NM_LOAD_ACTION_DONT_CARE;
            split.steps={{Step::Scissor,2,2,64,64},draw,draw};
            auto patch=run(split,desk,p);
            hes_a840_cost_take(choice);
#ifdef HES_TEST_ORDER
            assert(!choice[2] && patch.tiles==(cost?1u:2u));
#else
            assert(cost ? choice[2]==1u && patch.tiles==1u : !choice[2] && patch.tiles==2u);
#endif
            split.load=NM_LOAD_ACTION_CLEAR;
            assert(run(split,desk,p).tiles==2u);
            hes_a840_cost_take(choice);
            assert(!choice[2] && !choice[1]);
#endif
            uint16_t stats[3]{};
            hes_a840_turnip_take(stats);
            auto f=ui;
            f.synthetic=true;
            for(unsigned k=0;k<6;++k){
                f.steps.push_back({Step::Barrier});
                f.steps.push_back(draw);
            }
            auto result=run(f,desk,p);
            hes_a840_turnip_take(stats);
            std::printf("A840 Turnip feedback active=%d tiles=%u ordered=%u fences=%u waits=%u eligible=%u\n",
                        local && ylp,unsigned(result.tiles),ordered,slices,waits,stats[2]);
            assert(result.tiles==2 && !!ordered==(ylp && local));
            assert(stats[2]==(ylp && local?12u:0u));
            const auto grouped=slices;
#ifdef HES_TEST_DISPLAY_LISTS
            for(auto layout : {NM_LAYOUT_LINEAR,NM_LAYOUT_TILED_6_3,NM_LAYOUT_UBWC_4}){
                auto pair=f;
                pair.layout=layout;
                pair.p2_steps=pair.steps;
                const bool join=local && cost && !std::getenv("HES_DISABLE_A840_FB_PAIR") &&
                    !std::getenv("HES_DISABLE_A840_PASS_CHAIN") &&
                    (layout==NM_LAYOUT_LINEAR || !std::getenv("HES_DISABLE_A840_TILE_ORDER"));
                uint16_t merges[2]{};
                const auto check_pair=[&](const Cfg &cfg,bool want){
                    hes_a840_pairs_take(merges);
                    hes_a840_work_take(counts);
                    auto result=run(cfg,desk,p);
                    hes_a840_pairs_take(merges);
                    hes_a840_work_take(counts);
                    std::printf("A840 fetch pair active=%u layout=%u candidates=%u joins=%u passes=%u tiles=%u fences=%u waits=%u\n",
                        unsigned(want),unsigned(layout),merges[0],merges[1],counts[0],unsigned(result.tiles),slices,waits);
                    assert(merges[1]==unsigned(want) && merges[0]>=merges[1]);
                    assert(result.tiles==(want?2u:4u) && counts[0]==(want?1u:2u));
                    if(want)assert(ordered==1 && slices==4 && runTrace=="+FFFF");
                };
                check_pair(pair,join);
                auto bad=pair;
                bad.synthetic=false;
                check_pair(bad,false);
                bad=pair;bad.gap=true;
                check_pair(bad,false);
                bad=pair;bad.uav=true;
                check_pair(bad,false);
                bad=pair;bad.p2_steps.insert(bad.p2_steps.begin(),{Step::Wait});
                check_pair(bad,false);
                bad=pair;bad.steps.push_back({Step::Signal});
                check_pair(bad,false);
                bad=pair;bad.p2_steps.push_back({Step::Plain});
                bad.p2_steps.push_back(draw);
                check_pair(bad,false);
            }
#endif
#ifdef HES_TEST_ORDER
            const bool on=cost && local && !std::getenv("HES_DISABLE_A840_TILE_ORDER");
            for(auto layout:{NM_LAYOUT_TILED_6_3,NM_LAYOUT_UBWC_4}){
                auto tile=f;
                tile.layout=layout;
                hes_a840_cost_take(choice);
                auto image=run(tile,desk,p);
                hes_a840_cost_take(choice);
                std::printf("A840 tiled order=%u layout=%u tiles=%u ordered=%u fences=%u saved=%u\n",
                    unsigned(on),unsigned(layout),unsigned(image.tiles),ordered,slices,choice[2]);
                assert(image.tiles==2 && !!ordered==on && choice[2]==(on?12u:0u));
                const auto shortCount=slices;
                tile.synthetic=false;
                assert(run(tile,desk,p).tiles==2 && !ordered && slices==shortCount+(on?12u:0u));
                tile.synthetic=true;tile.uav=true;
                assert(run(tile,desk,p).tiles==2 && !ordered);
                tile.uav=false;
                tile.steps={{Step::Scissor,0,0,tile.w,tile.h},{Step::Plain},draw,
                            {Step::Barrier},{Step::Reader},draw,{Step::Barrier},draw};
                hes_a840_cost_take(choice);
                image=run(tile,desk,p);
                hes_a840_cost_take(choice);
#ifdef HES_TEST_PREFIX
                const bool prefix=on && !std::getenv("HES_DISABLE_A840_FETCH_RUNS") &&
                    !std::getenv("HES_DISABLE_A840_ORDERED_PREFIX");
                std::printf("A840 prefix enabled=%u layout=%u order=%u edges=%u extra=%u slice=%u wait=%u trace=%s\n",
                    unsigned(prefix),unsigned(layout),ordered,choice[2],choice[4],slices,waits,runTrace.c_str());
                assert(choice[4]==(prefix?2u:0u));
#else
                const bool prefix=false,compact=false;
#endif
                assert(image.tiles==2 && !!ordered==on && choice[2]==(on?(prefix?4u:2u):0u));
                if(on)assert(slices==shortCount+(prefix?0u:2u));
#ifdef HES_TEST_PREFIX
                // The preamble covers both IB2 replays. Never suppress
                // a real barrier or infer a missing first dependency.
                if(prefix)assert(ordered==1 && runTrace=="+FF" && shortCount==2);
#ifdef HES_TEST_DISPLAY_LISTS
                const bool compact=prefix && !std::getenv("HES_DISABLE_A840_SHORT_FEEDBACK");
                for(unsigned n : {1u,2u,7u,8u,9u}){
                    auto shortPass=tile;
                    shortPass.steps.resize(shortPass.steps.size()-2);
                    shortPass.steps.insert(shortPass.steps.begin()+2,n-1,draw);
                    hes_a840_short_take();
                    // Its only dependency already doubles as the tile
                    // load fence. Do not introduce a new wait or mode.
                    assert(run(shortPass,desk,p).tiles==2 && !ordered && !hes_a840_short_take());
                    shortPass.steps.insert(shortPass.steps.end(),{{Step::Plain},draw,
                        {Step::Reader},{Step::Barrier},draw});
                    image=run(shortPass,desk,p);
                    const auto groupedTiles=hes_a840_short_take();
                    const bool used=compact && n<8;
                    assert(image.tiles==2 && !!ordered==used && groupedTiles==(used?2u:0u));
                    if(used)assert(runTrace=="+FF" && slices==2u);
                    if(local && !used)assert(slices==4u);
                    std::printf("A840 short feedback n=%u layout=%u enabled=%u tiles=%u trace=%s\n",
                                n,unsigned(layout),unsigned(used),groupedTiles,runTrace.c_str());
                    shortPass.synthetic=false;
                    assert(run(shortPass,desk,p).tiles==2 && !ordered && !hes_a840_short_take());
                }
#else
                const bool compact=false;
#endif
                for(unsigned i=0;i<3;++i){
                    auto bad=tile;
                    if(i==0)bad.synthetic=false;
                    if(i==1)bad.steps.resize(bad.steps.size()-2);
                    if(i==2)bad.steps.erase(bad.steps.begin()+3);
                    run(bad,desk,p);hes_a840_cost_take(choice);
                    assert(!choice[4]);
                }
#endif
                tile.steps.push_back({Step::Plain});
                tile.steps.push_back(draw);
#ifdef HES_TEST_RUNS
                const bool runs=on && !std::getenv("HES_DISABLE_A840_FETCH_RUNS");
                hes_a840_cost_take(choice);
                image=run(tile,desk,p);
                hes_a840_cost_take(choice);
#ifdef HES_TEST_PREFIX
                assert(image.tiles==2 && !!ordered==runs && choice[2]==(runs?2u:0u) && !choice[4]);
#else
                assert(image.tiles==2 && !!ordered==runs && choice[4]==(runs?2u:0u));
#endif
                // Two runs, two real transitions. Deliberately place one
                // barrier before the reader bind and one after it.
                tile.steps.insert(tile.steps.end(),{draw,{Step::Reader},{Step::Barrier},draw,
                    {Step::Barrier},draw,{Step::Barrier},draw});
                image=run(tile,desk,p);
                hes_a840_cost_take(choice);
                std::printf("A840 fetch runs=%u layout=%u tiles=%u ordered=%u saved=%u trace=%s\n",
                    unsigned(runs),unsigned(layout),unsigned(image.tiles),ordered,choice[4],runTrace.c_str());
                assert(image.tiles==2 && ordered==(compact?1u:runs?4u:0u));
                assert(choice[2]==(compact?10u:runs?6u:0u));
#ifdef HES_TEST_PREFIX
                assert(!choice[4]);
#else
                assert(choice[4]==choice[2]);
#endif
                if(compact)assert(runTrace=="+FF");
                else if(runs)assert(runTrace=="F+-F+-F+-F+-");
                else if(local)assert(runTrace=="FFFFFFFFFF");
                auto reject=[&](auto bad){
                    assert(run(bad,desk,p).tiles==2 && !ordered);
                    hes_a840_cost_take(choice);
                    assert(!choice[4]);
                };
                auto bad=tile;bad.synthetic=false;reject(bad);
                bad=tile;bad.uav=true;reject(bad);
                bad=tile;bad.steps.erase(bad.steps.begin()+3);reject(bad);
                bad=tile;bad.steps.push_back({Step::Barrier});reject(bad);
                bad=tile;bad.steps.insert(bad.steps.begin()+3,{Step::Barrier});reject(bad);
#else
                assert(run(tile,desk,p).tiles==2 && !ordered);
#endif
                tile.steps={{Step::Scissor,0,0,96,80},draw,
                     {Step::Scissor,tile.w-128,tile.h-96,128,96},draw};
                for(int i=0;i<16;++i) tile.steps.push_back(draw);
                hes_a840_cost_take(choice);
                image=run(tile,desk,p);
                hes_a840_cost_take(choice);
                assert(image.tiles==2 && choice[3]==(cost && !std::getenv("HES_DISABLE_A840_TILE_ORDER")?2u:0u));
            }
            hes_a840_turnip_take(stats);
#endif
            f.synthetic=false;
            assert(run(f,desk,p).tiles==2 && !ordered);
            hes_a840_turnip_take(stats);
            assert(!stats[2] && slices==grouped+(ylp && local?12u:0u));
            f.synthetic=true;f.uav=true;
            assert(run(f,desk,p).tiles==2 && !ordered);
            hes_a840_turnip_take(stats);
            assert(!stats[2]);
            for(unsigned i=1;i<=3;i++){
                auto x=ui;
                x.extra=i;
                for(unsigned j=0;j<16;j++) x.steps.push_back(draw);
                const auto o=run(x,desk,p);
                hes_a840_turnip_take(stats);
                std::printf("A840 Turnip attachment active=%d case=%u tiles=%u omitted=%u\n",
                            ylp,i,unsigned(o.tiles),stats[0]);
                assert(stats[0]==unsigned(ylp && i==1));
                if(ylp && i==1)assert(o.tiles==2 && o.ops.size()==4);
            }
            auto disjoint=ui;
            disjoint.w=2880;disjoint.h=2304;
            disjoint.steps={{Step::Scissor,0,0,64,64},draw,
                            {Step::Scissor,2816,2240,64,64},draw};
            for(unsigned i=0;i<16;i++) disjoint.steps.push_back(draw);
            result=run(disjoint,desk,p);
            hes_a840_turnip_take(stats);
            std::printf("A840 Turnip empty tiles active=%d drawn=%u skipped=%u\n",
                        ylp,unsigned(result.tiles),stats[1]);
            assert(ylp ? (stats[1] && result.tiles==2) : (!stats[1] && result.tiles>2));
            disjoint.steps.push_back({Step::Scissor,0,0,2880,2304});
            disjoint.steps.push_back(draw);
            assert(run(disjoint,desk,p).tiles>2);
            hes_a840_turnip_take(stats);
            assert(!stats[1]);
        }
#endif
        hes_a840_work_take(counts);
        ui.steps.push_back({Step::Barrier});
        ui.steps.push_back(draw);
        assert(run(ui,desk,p).tiles==2);
        hes_a840_work_take(counts);
        std::printf("A840 WS GMEM feedback active=%d fences=%u waits=%u tile=%u body=%u\n",
                    local,slices,waits,counts[4],counts[5]);
        assert(slices==(local?4u:0u) && counts[4]==(local?2u:0u));
#ifdef HES_TEST_CHAIN
        assert(!counts[5]);
#else
        assert(counts[5]==unsigned(local));
#endif
        assert(waits==(local?8u:14u));
#ifdef HES_TEST_CHAIN
        ui.p2_steps=ui.steps;
        const bool chain=local && !std::getenv("HES_DISABLE_A840_PASS_CHAIN");
        const auto both=run(ui,desk,p);
        hes_a840_work_take(counts);
        std::printf("A840 WS chain active=%d passes=%u tiles=%u fences=%u waits=%u joins=%u\n",
                    chain,counts[0],unsigned(both.tiles),slices,waits,counts[5]);
        assert(both.tiles==4 && counts[0]==2 && counts[5]==unsigned(chain));
        assert(slices==(local?8u:0u));
        assert(layouts==(chain?1u:2u) && waits==(chain?12u:local?14u:26u));
#ifdef HES_TEST_WIDE
        auto ordered=ui;
        ordered.steps.push_back({Step::Signal});
        ordered.p2_steps.insert(ordered.p2_steps.begin(),{Step::Wait});
        assert(run(ordered,desk,p).tiles==4);
        hes_a840_work_take(counts);
        assert(counts[5]==unsigned(chain && !std::getenv("HES_DISABLE_A840_WIDE_PASSES")));
        assert(layouts==(counts[5]?1u:2u));
#endif
        ui.gap=true;
        assert(run(ui,desk,p).tiles==4 && layouts==2);
        hes_a840_work_take(counts);
        assert(!counts[5]);
        ui.gap=false;
        // A single fetch draw routes to SYSMEM when the WS shortcut is on.
        ui.p2_steps={ui.steps.front(),draw};
        assert(run(ui,desk,p).tiles==(enabled?2u:4u));
        hes_a840_work_take(counts);
        assert(enabled?(!counts[5] && counts[1]==1):!counts[1]);
        ui.p2_steps=ui.steps;
        auto narrow=desk;
        narrow.max_dwords_per_ib=16384;
        ui.repeat=23;
        const auto split=run(ui,narrow,p);
        hes_a840_work_take(counts);
        std::printf("A840 chain segments=%u switches=%u joins=%u tiles=%u\n",
                    segments,layouts,counts[5],unsigned(split.tiles));
        assert(segments>1 && split.tiles==48 && layouts>=segments);
        assert(layouts+counts[5]==24 && (chain?counts[5]>0:counts[5]==0));
        ui.repeat=1;
        ui.p2_steps.clear();
#endif
        ui.uav=true;
        assert(run(ui,desk,p).tiles==2 && slices==0);
        ui.uav=false;
#endif
        ui.steps = {{Step::Scissor,0,0,128,128},draw,draw};
        assert(run(ui,desk,p).tiles==(enabled?0u:1u));
        ui.load = NM_LOAD_ACTION_CLEAR;
        assert(run(ui,desk,p).tiles==2);
    }
    std::printf("A840 FP16 color(0) routing, opt-out, overlap and load/store checks OK, active=%d\n",enabled);
#endif
    std::printf("A840 layout, full update, missing scissor, clear, preference and size checks passed\n");
}
