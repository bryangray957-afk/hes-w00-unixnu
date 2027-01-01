// Appended to NativeMetal’s make_res and build_batch fixture by test-scanout-blit.py.
int main(int argc,char**argv){
 assert(argc==4);
 const bool half=atoi(argv[1]);
 const uint16_t fmt=half?NM_FMT_RGBA16_FLOAT:NM_FMT_BGRA8_UNORM;
 const uint64_t w=1440,h=2304,pitch=w*(half?8:4);
 const uint64_t s=0x52000000+atoi(argv[2])*0x2000000, d=0x58000000+atoi(argv[3])*0x2000000;
 NmCommandRecord op{},bar{},end{};
 op.opcode=NM_CMD_BLIT_COPY_TEXTURE;
 op.flags=NM_CMD_FLAG_SAFE_SPLIT_POINT;
 op.inline_args[0]=s; op.inline_args[1]=d;
 op.inline_args[2]=w|(h<<32);
 op.inline_args[3]=pitch|(pitch<<32);
 op.inline_args[4]=fmt|(uint64_t(fmt)<<16);
 bar.opcode=NM_CMD_BARRIER;
 bar.flags=NM_CMD_FLAG_SAFE_SPLIT_POINT|NM_CMD_FLAG_REQUIRES_CACHE_FLUSH|NM_CMD_FLAG_REQUIRES_CACHE_INVALIDATE;
 bar.inline_args[0]=NM_STAGE_ALL_COMMANDS;
 bar.inline_args[1]=NM_STAGE_BLIT;
 end=bar; end.inline_args[0]=NM_STAGE_BLIT;end.inline_args[1]=NM_STAGE_ALL_COMMANDS;
 auto res=[&](int id,uint64_t va){return make_res(id,NM_RES_TEXTURE_2D,va,h*pitch,1,fmt,w,h,pitch);};
 auto b=build_batch(1,{bar,op,end},{res(1,s),res(2,d)},{{1,0,0,s,1,0},{1,1,0,d,2,0}},{},{});
 NmPm4EmitConfig cfg{4096,256,1024,128,NM_ADRENO840_CHIP_ID,0u};
 NmPm4SegmentedResult r{};
 int st=nm_pm4_a740_emit_batch(b.data(),b.size(),1,&cfg,&r);
 assert(st==NM_EMIT_OK && r.segment_count==1 && r.word_count<=1024 && r.bo_ref_count==2);
 for(unsigned i=0;i<r.word_count;i++)printf("0x%08x,%s",r.words[i],(i%6)==5?"\n":" ");
 nm_pm4_a740_result_free(&r);
}
