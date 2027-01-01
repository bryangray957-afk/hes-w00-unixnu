// SPDX-License-Identifier: BSD-2-Clause-Patent
// Commit complete validated blocks together. A failed AUX re-read must
// never replace half the previous mode list or copy an old dock's tail.
static bool s2_edid(void)
{
    static const uint8_t header[8]={0,255,255,255,255,255,255,0};
    uint8_t *e=dp->new_edid;
    uint32_t count=1,got=0;
    bzero(e,sizeof(dp->new_edid));
    for(unsigned i=0;i<count;i++){
        uint8_t *p=e+128*got;
        bool ok=false;
        for(unsigned retry=0;retry<2 && !ok && hes_current_connector();retry++){
            unsigned j=0,sum=0;
            while(j<128 && !edid16(i,j,p+j)) j+=16;
            if(j<128) continue;
            for(j=0;j<128;j++) sum+=p[j];
            ok=!(sum&255u);
        }
        if(!i){
            if(!ok || memcmp(e,header,8) || e[18]!=1) return false;
            count=e[126]<3 ? 1+e[126] : 4;
        }else if(!ok || !p[0]) continue;
        got++;
    }
    if(!got || !hes_current_connector()) return false;
    if(got<4) bzero(e+got*128,512-got*128);
    // The base checksum must agree with the number of usable extensions.
    e[127]+=(uint8_t)(e[126]-(got-1));
    e[126]=(uint8_t)(got-1);
    memcpy(dp->edid,e,512);
    dp->eblocks=got;
    return true;
}
