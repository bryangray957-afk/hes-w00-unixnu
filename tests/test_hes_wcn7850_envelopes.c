/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Deterministic host-only envelope mutation checks. No hardware callbacks. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "HesWcn7850Qmi.h"
#include "HesWcn7850BtFw.h"

static uint32_t rng = 0x68392971U;
static uint32_t sample(void) {
    rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
    return rng;
}
static void le16(uint8_t *p, uint16_t n) { p[0]=(uint8_t)n; p[1]=(uint8_t)(n>>8); }
static void le32(uint8_t *p, uint32_t n) {
    for (unsigned j=0;j<4;++j) p[j]=(uint8_t)(n>>(8*j));
}
int main(void) {
    uint8_t payload[1024], datagram[1100], image[1028], edl[260];
    uint8_t fixed_patch[32]={0},fixed_nvm[37]={0};
    le32(fixed_patch,(28U<<8)|1U); le32(fixed_patch+4,28); le32(fixed_patch+8,4);
    fixed_patch[14]=3;
    /* Combined setup now requires expected BD_ADDR metadata. These six
     * synthetic bytes are only a test fixture, not a device identity. */
    le32(fixed_nvm,(33U<<8)|2U); le16(fixed_nvm+4,17); le16(fixed_nvm+6,3);
    fixed_nvm[17]=0x0e;
    le16(fixed_nvm+19,2); le16(fixed_nvm+21,6);
    for (unsigned j=0;j<6;++j) fixed_nvm[31+j]=(uint8_t)(0x11U*(j+1));
    unsigned pairs=0;
    const uint16_t ids[] = {0x20,0x22,0x23,0x24,0x25,0x35,0x36,0x37,0x38,0x3c};
    unsigned decoded=0, images=0;
    for (unsigned round=0;round<30000;++round) {
        size_t len=sample()%sizeof(payload);
        for (size_t j=0;j<len;++j) payload[j]=(uint8_t)sample();
        if (len>=14) {
            payload[0]=(round%3==0)?0:(round%3==1)?2:4;
            le16(payload+1,(round%5==0)?0:1);
            le16(payload+3,ids[round%(sizeof(ids)/sizeof(ids[0]))]);
            le16(payload+5,(uint16_t)(len-7));
            payload[7]=2; le16(payload+8,4); memset(payload+10,0,4);
            if (round%7==0) len=14;
            if (round%7==0) le16(payload+5,7);
        }
        struct hes_wcn_qrtr packet={.type=HES_QRTR_DATA,.src_node=3,.src_port=4,
            .dst_node=1,.dst_port=2,.payload=payload,.len=len};
        size_t n=hes_wcn_qrtr_encode(datagram,sizeof(datagram),&packet);
        if(n) {
            if(round%4==0) datagram[sample()%n]^=(uint8_t)(1U<<(sample()%8));
            struct hes_wcn_qmi_msg msg;
            decoded+=hes_wcn_qmi_decode(datagram,n,&msg);
            for(size_t cut=0;cut<7 && cut<n;++cut)
                (void)hes_wcn_qmi_decode(datagram,cut,&msg);
        }
        const size_t bytes=sample()%1024;
        le32(image,((uint32_t)bytes<<8)|((round&1)?HES_BT_PATCH:HES_BT_NVM));
        for(size_t j=0;j<bytes;++j) image[4+j]=(uint8_t)sample();
        if(round%3==0 && bytes>24 && (round&1)) {
            memset(image+4,0,24);
            le32(image+4,(uint32_t)bytes);
            le32(image+8,(uint32_t)(bytes-24));
            image[14]=3; /* Supported skip-intermediate-ACK patch mode. */
        } else if(round%3==0 && bytes>=15 && !(round&1)) {
            memset(image+4,0,12);
            le16(image+4,17); le16(image+6,(uint16_t)(bytes-12));
            image[16]=0; image[17]=0x0e; image[18]=0;
        }
        if(round%5==0) image[sample()%(bytes+4)]^=(uint8_t)(1U<<(sample()%8));
        struct hes_wcn_bt_tlv tlv;
        if(hes_wcn_bt_tlv_parse(image,bytes+4,&tlv)) {
            ++images;
            struct hes_wcn_bt_segment segment;
            (void)hes_wcn_bt_edl(edl,sizeof(edl),&tlv,0,&segment);
            (void)hes_wcn_bt_edl(edl,sample()%sizeof(edl),&tlv,SIZE_MAX,&segment);
        }
        struct hes_wcn_bt_nvm nvm;
        (void)hes_wcn_bt_nvm_parse(image,bytes+4,&nvm);
        (void)hes_wcn_bt_patch_parse(image,bytes+4,&tlv);
        struct hes_wcn_bt_setup setup={0};
        bool pair=(round&1)?hes_wcn_bt_setup_init(&setup,image,bytes+4,fixed_nvm,sizeof(fixed_nvm)):
                           hes_wcn_bt_setup_init(&setup,fixed_patch,sizeof(fixed_patch),image,bytes+4);
        if(pair) {
            ++pairs;
            assert(!hes_wcn_bt_setup_run(&setup,NULL,NULL,NULL));
        }
    }
    assert(decoded>0);
    assert(images>0);
    assert(pairs>0);
    printf("Combined BT setup envelope accepted=%u; all absent-owner runs rejected\n",pairs);
    printf("30000 bounded synthetic QMI/BT envelope mutations passed; QMI accepted=%u BT accepted=%u; no hardware\n",decoded,images);
    return 0;
}
