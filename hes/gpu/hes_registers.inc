// Only pure, address-free A840 register writes are eligible. Do not use
// emit_raw_words() for these: it would conservatively dirty all domains.
static inline bool hes_templates_enabled() {
    static const bool off=[] {
        const char *v=std::getenv("HES_DISABLE_A840_PACKETS");
        return v && *v && *v!='0';
    }();
    return !off;
}

#ifdef HES_TEST_PACKETS
static thread_local unsigned hes_template_hits[3]{};
extern "C" unsigned hes_packet_hits(unsigned which) {
    return which<3?hes_template_hits[which]:0;
}
#endif

template<unsigned Kind,unsigned Words,class Key,class Encode>
static inline NmEmitStatus hes_registers(IbWriter &writer,const Key &key,unsigned bucket,Encode encode) {
    struct Entry {
        Key key;
        uint32_t count;
        uint32_t words[Words];
    };
    static thread_local Entry table[8]{};
    auto &e=table[bucket&7u];
    if(e.count && !std::memcmp(&key,&e.key,sizeof(Key)) &&
       writer.hes_replay_registers(e.words,e.count)==NM_EMIT_OK) {
#ifdef HES_TEST_PACKETS
        ++hes_template_hits[Kind];
#endif
        return NM_EMIT_OK;
    }
    const auto begin=writer.word_count();
    const auto status=encode();
    if(status==NM_EMIT_OK) {
        const auto n=writer.hes_copy_registers(begin,e.words,Words);
        if(n){
            std::memcpy(&e.key,&key,sizeof(Key));
            e.count=n;
        }
    }
    return status;
}
