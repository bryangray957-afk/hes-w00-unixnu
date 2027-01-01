// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in the generated ADSP GLINK transport. The existing work loop
// drains deferred RX_DONE messages. A full TX FIFO never replays a callback.
static void hes_qrtr_done(QcomGlink *g,QcomGlinkChannel *c,unsigned i){
    const int reuse=(g->features & QCOM_GLINK_FEATURE_INTENT_REUSE)!=0;
    if(command(g,reuse?QCOM_GLINK_RX_DONE_W_REUSE:QCOM_GLINK_RX_DONE,c->lcid,i+1u)){
        c->local[i].busy=2;
        return;
    }
    c->local[i].busy=0;
    if(!reuse)c->local[i].advertised=0;
}

static void hes_qrtr_receive(QcomGlink *g,QcomGlinkChannel *c,unsigned i,
                            unsigned cmd,uint32_t chunk,uint32_t left){
    // Each HES intent fits in 16 bits. Store the promised remainder in the
    // high half while receiving a fragmented message, independently per ID.
    const uint32_t part=c->local[i].fill;
    const unsigned used=part&0xffffu,remaining=part>>16;
    if(c->local[i].busy){
        g->dropped++;
        return;
    }
    const uint32_t capacity=hes_rx_capacity(c,i);
    if(!chunk || (cmd==QCOM_GLINK_TX_DATA ? part!=0 :
       (!remaining || (uint64_t)chunk+left!=remaining)) ||
       (uint64_t)used+chunk+left>capacity){
        // Reject a broken chain through its final fragment. Never deliver
        // a tail as a new packet or return an intent twice.
        if(part!=UINT32_MAX)g->dropped++;
        c->local[i].fill=left?UINT32_MAX:0;
        if(!left)hes_qrtr_done(g,c,i);
        return;
    }
    uint8_t *const base=c->storage+hes_rx_offset(c,i);
    rx_peek(&g->rx,16,base+used,chunk);
    if(left){
        c->local[i].fill=(left<<16)|(used+chunk);
        return;
    }
    c->local[i].fill=0;
    c->local[i].busy=1;
    ++g->rx_data;
    if(c->client.receive)c->client.receive(c->context,c,base,used+chunk);
    hes_qrtr_done(g,c,i);
}
