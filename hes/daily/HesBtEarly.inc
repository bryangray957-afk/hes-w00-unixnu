// SPDX-License-Identifier: BSD-2-Clause-Patent
// BaldurWireless wuji_bt.cpp publishes the service before radio startup.
// Only the personalized HES seed carries a verified controller address.
// The generic one must wait for HCI Read BD_ADDR. No borrowed identity.
static BtCtx *hesFront;
#ifdef HES_BT_PERSONAL
static void hesBtPublishKnown(BtCtx *b){
    if(b->radio || !sheng_fw_open || !sheng_fw_read || !sheng_fw_close)return;
    void *h=nullptr;
    uint64_t n=0;
    if(sheng_fw_open("/private/var/firmware/bt/hmtnv20.b2e",&h,&n) || !h)return;
    uint8_t address[6]{};
    bool valid=false;
    if(n==10140){
        auto *bytes=static_cast<uint8_t *>(IOMalloc(n));
        if(bytes){
            hes::HamiltonTags tags{};
            valid=!sheng_fw_read(h,0,bytes,n) && hes::hamiltonTags(bytes,unsigned(n),tags) &&
                  hes::controllerAddress(bytes+tags.board,address);
            IOFree(bytes,n);
        }
    }
    sheng_fw_close(h);
    if(valid)publishBluetoothService(b,address,3200000u);
}
#endif
