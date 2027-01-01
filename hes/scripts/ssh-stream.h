// SSH ProxyCommand: exactly one EP0 request in flight. Never replay on USB error.
#include <errno.h>
#include <poll.h>
#include <signal.h>
static int exchange(IOUSBDeviceInterface500 **dev,unsigned op,const unsigned char *buf,unsigned char *reply){
    IOUSBDevRequestTO req={0};
    req.bmRequestType=0xc0;
    req.bRequest=0x60+op;
    if(op<=4){
        if(op)req.wValue=buf[0];
        if(op>1)req.wValue|=buf[1]<<8;
        if(op>2)req.wIndex=buf[2];
        if(op>3)req.wIndex|=buf[3]<<8;
    }
    req.wLength=96;req.pData=reply;
    req.noDataTimeout=2500;req.completionTimeout=3000;
    IOReturn rc=(*dev)->DeviceRequestTO(dev,&req);
    if(rc || req.wLenDone!=96 || reply[0]!='H' || reply[1]!='S' ||
       reply[3]>(op<=4?op:0) || reply[4]>91){
        fprintf(stderr,"HES SSH EP0 error %08x (%u bytes)\n",rc,req.wLenDone);return 1;
    }
    if(reply[2]){fprintf(stderr,"HES sshd: %s\n",strerror(reply[2]));return 1;}
    return 0;
}
static int stream(IOUSBDeviceInterface500 **dev){
    unsigned char tx[4],reply[96];
    unsigned n=0;
    signal(SIGPIPE,SIG_IGN);
    if(exchange(dev,5,NULL,reply))return 4;
    for(;;){
        struct pollfd p={STDIN_FILENO,POLLIN,0};
        if(!n){
            int ready=poll(&p,1,0);
            if(ready<0){if(errno==EINTR)continue;break;}
            if(ready){
                ssize_t got=read(0,tx,4);
                if(got<=0)break;
                n=(unsigned)got;
            }
        }
        if(exchange(dev,n,tx,reply))return 5;
        n-=reply[3];
        memmove(tx,tx+reply[3],n);
        if(reply[4] && (fwrite(reply+5,1,reply[4],stdout)!=reply[4] || fflush(stdout)))break;
        if(!reply[3] && !reply[4])usleep(8000);
    }
    exchange(dev,6,NULL,reply);
    return 0;
}
