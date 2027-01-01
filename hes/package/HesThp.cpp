#include "HesThp.h"
#include "HesTouch.h"
extern "C" {
#include "GeniSpi.h"
}
bool hes::ThpSession::transfer(unsigned wireBytes) {
    failure=Setup;
    transferStatus=0;
    if(!spi || !spi->cur_speed_hz || spi->cur_speed_hz>10000000 ||
       spi->last_mode!=0 || spi->last_cs!=0 || (spi->cur_bpw && spi->cur_bpw!=8) ||
       !wireBytes || wireBytes>sizeof(tx))return false;
    transferStatus=exchange?exchange(tx,rx,wireBytes):geni_spi_transfer(spi,tx,rx,wireBytes,0);
    failure=transferStatus?Transfer:None;
    return !transferStatus;
}
bool hes::ThpSession::readAt(uint32_t address,unsigned bytes) {
    if(!readHeader(tx,bytes,address)){failure=Setup;transferStatus=0;return false;}
    return transfer(bytes+8);
}
extern "C" bool hes_thp_read(hes::ThpSession *s) {
    return s && s->readAt(s->frameAddress,s->frameBytes);
}
extern "C" bool hes_thp_irq(hes::ThpSession *s) {
    return s && s->processFrame();
}
bool hes::ThpSession::processFrame(bool (*skipRejected)(void *)) {
    using T=hes::ThpSession;
    auto *s=this;
    if(!s->decode){s->failure=T::Setup;return false;}
    HesFinger pts[10]{};
    unsigned count=10;
    s->retryBytes=0;
#ifdef HES_DRAG_GUARD
    s->holdDrag=false;
#endif
    bool received=hes_thp_read(s);
    if(received && s->requiredBytes){
        unsigned length=s->requiredBytes(s->rx+8,s->frameBytes);
        if(length>s->frameBytes && length<=hes::maxFrame){
            // A missed IRQ can invalidate the last frame's size prediction.
            // Read a complete replacement once, never splice two snapshots.
            s->frameBytes=s->retryBytes=length;
            received=hes_thp_read(s);
        }
    }
    if(received){
        if(!s->decode(s->context,s->rx+8,s->frameBytes,pts,&count)){
            // Preserve the SPI failure of an attempted replacement read.
            if(s->failure==T::None)s->failure=T::Decode;
            if(s->failure==T::Decode && skipRejected && skipRejected(s->context)){
                s->failure=T::None;
                return true;
            }
        }
        else if(!hes::valid(pts,count))s->failure=T::InvalidPoints;
#ifdef HES_DRAG_GUARD
        // Keep the existing tip down without resending its last position.
        else if(s->holdDrag && count==1)return true;
#endif
#ifdef HES_AFE_AUDIT
        else if(count){s->failure=T::InvalidPoints;return false;}
#else
        else if(!hes_touch_frame(pts,count)){s->failure=T::Publish;return false;}
#endif
        else return true;
    }
    hes_touch_cancel();
    return false;
}
