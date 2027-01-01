#pragma once
struct Payload {
    uint8_t data[340]{};
    qshpb_writer w;
    Payload(){qshpb_writer_init(&w,data,sizeof data);}
    void id(unsigned field,QshSuid id){
        Payload b;
        qshpb_put_fixed64(&b.w,1,id.low);
        qshpb_put_fixed64(&b.w,2,id.high);
        add(field,b);
    }
    void add(unsigned field,Payload &b){
        assert(b.w.err==QSHPB_OK);
        qshpb_put_bytes(&w,field,b.data,b.w.pos);
        assert(!w.err);
    }
    void event(unsigned code,Payload &b){
        Payload e;
        qshpb_put_fixed32(&e.w,1,code);
        qshpb_put_fixed64(&e.w,2,123);
        e.add(3,b);
        add(2,e);
    }
    size_t ind(uint8_t *out){
        assert(!w.err);
        memset(out,0,12);
        out[0]=4;
        qsh_wr16(out+3,0x21);
        qsh_wr16(out+5,uint16_t(5+w.pos));
        out[7]=2;
        qsh_wr16(out+8,uint16_t(2+w.pos));
        qsh_wr16(out+10,uint16_t(w.pos));
        memcpy(out+12,data,w.pos);
        return w.pos+12;
    }
};
