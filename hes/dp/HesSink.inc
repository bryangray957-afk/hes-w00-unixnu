// SPDX-License-Identifier: BSD-2-Clause-Patent
// Keep the board's QMP AUX trim. Retry a deferred request, never cycle
// unrelated tuning profiles or toggle the hub's HPD gate.
    dp->phyclr=false;
    if(!hes_current_connector())return false;
    uint8_t probe;
    (void)aux_xfer(true,true,0x102,&probe,1);
    st=aux_try(true,true,0,c,16);
    if(st && hes_current_connector()){
        uint32_t control=rd(b+X_AUX_CTRL);
        wr(b+X_AUX_CTRL,control|AUX_CTRL_RESET);
        IOSleep(1);
        wr(b+X_AUX_CTRL,control&~AUX_CTRL_RESET);
        st=aux_try(true,true,0,c,16);
    }
    if(st || c[0]<0x10 || c[0]>0x22 || c[1]<0x06 || c[1]==0xff)return false;
    const unsigned lanes=c[2]&31;
    if(lanes!=1 && lanes!=2 && lanes!=4)return false;
    memcpy(dp->dpcd,c,sizeof(dp->dpcd));
    return hes_current_connector();
}
