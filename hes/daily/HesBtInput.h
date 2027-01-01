// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
static void bt_tty_fifo_put(uint8_t *,uint32_t,uint32_t *,const uint8_t *,uint32_t);
// Baldur R159 uses a 64 KiB queue with a 16 KiB LE scan reserve. Hamilton
// receives arbitrary UART spans. Assemble one H4 frame in unpublished ring
// space, so neither wrap nor a split header can turn data into a new event.
// Five extra bytes fit the largest legal ACL frame. Round to a cache line.
#define HES_BT_RING (65536u+64u)
#define HES_BT_RESERVE 16384u
struct hes_bt_input {
    uint8_t hdr[5];
    unsigned staged,header,bytes,skip;
    unsigned events,advertisements,shed,full,acl,other;
    int (*local_reply)(const uint8_t *);
};

static inline void hes_bt_flush(struct hes_bt_input *p){
    // The old prefix is no longer visible in the FIFO. Consume just the
    // remainder of this packet when it next arrives, even across reopen.
    if(p->staged)p->skip=1;
}

static inline void hes_bt_input_down(struct hes_bt_input *p){
    // No old packet can continue past BT_EN reset. An ordinary tty
    // close instead uses hes_bt_flush and drains the rest of the frame.
    p->header=p->staged=p->bytes=p->skip=0;
}

static inline unsigned hes_bt_hdr(const struct hes_bt_input *p){
    switch(p->hdr[0]){
        case 1:case 3:return 4;
        case 2:case 5:return 5;
        case 4: // Also collect the subevent for a nonempty LE meta event.
            return p->header>=3 && p->hdr[1]==0x3e && p->hdr[2]?4:3;
        default:return 1;
    }
}
static inline unsigned hes_bt_len(const uint8_t *h){
    switch(h[0]){
        case 1:case 3:return 4u+h[3];
        case 2:return 5u+h[3]+((unsigned)h[4]<<8);
        case 5:return 5u+h[3]+((unsigned)(h[4]&63)<<8);
        case 4:return 3u+h[2];
        default:return 1;
    }
}
// Caller holds the tty lock. len counts only complete frames. A user read
// moves head by the same amount it subtracts from len, preserving the tail.
static inline unsigned hes_bt_receive(struct hes_bt_input *p,uint8_t *fifo,unsigned head,
        unsigned *len,const uint8_t *src,unsigned n,unsigned accepting,uint64_t *dropped){
    unsigned done=0;
    while(done<n){
        // H4 packet types are 1..5. In particular ROM wake/sleep
        // indications and idle padding must never enter cu.BLTH as
        // standalone packets. Values inside frames are opaque.
        if(!p->staged && (src[done]<1 || src[done]>5)){
            ++done;++*dropped;
            continue;
        }
        if(!accepting)p->skip=1;
        if(!p->bytes){
            p->hdr[p->header++]=src[done];
            if(p->header<hes_bt_hdr(p)){
                ++done;++p->staged;
                continue;
            }
            const unsigned frame=hes_bt_len(p->hdr),room=HES_BT_RING-*len;
            const unsigned adv=p->hdr[0]==4 && p->header==4 && (p->hdr[3]==2 || p->hdr[3]==13);
            if(adv && !p->skip && room<frame+HES_BT_RESERVE){
                ++p->shed;p->skip=1;
            }
            if(!p->skip && frame>room){
                // The owner retains the last header byte plus all body
                // bytes. Once space is available it offers them again.
                --p->header;++p->full;
                return done;
            }
            p->bytes=frame;
            ++done;++p->staged;
            if(!p->skip){
                unsigned tail=*len;
                bt_tty_fifo_put(fifo,head,&tail,p->hdr,p->header);
            }
        }
        unsigned take=p->bytes-p->staged;
        if(take>n-done)take=n-done;
        if(take && !p->skip){
            unsigned tail=*len+p->staged;
            bt_tty_fifo_put(fifo,head,&tail,src+done,take);
        }
        done+=take;
        p->staged+=take;
        if(p->staged==p->bytes){
            // Only a full H4 Command Status/Complete frame may belong
            // to the radio worker. The staged tail is still unpublished,
            // including when this seven-byte event wraps around the ring.
            if(!p->skip && p->local_reply && p->bytes==7 && p->hdr[0]==4 &&
               (p->hdr[1]==14 || p->hdr[1]==15)){
                uint8_t event[7];
                for(unsigned i=0;i<7;i++)event[i]=fifo[(head+*len+i)%HES_BT_RING];
                if(p->local_reply(event)){
                    p->header=p->staged=p->bytes=p->skip=0;
                    continue;
                }
            }
            if(p->skip)*dropped+=p->bytes;
            else {
                *len+=p->bytes;
                if(p->hdr[0]==4){
                    ++p->events;
                    if(p->header==4 && (p->hdr[3]==2 || p->hdr[3]==13))++p->advertisements;
                }else if(p->hdr[0]==2)++p->acl;
                else ++p->other;
            }
            p->header=p->staged=p->bytes=p->skip=0;
        }
    }
    return done;
}
