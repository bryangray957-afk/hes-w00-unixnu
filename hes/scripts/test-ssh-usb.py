"""Simulate both ends of the EP0 bridge with a short-writing mock socket."""
import subprocess,tempfile
from pathlib import Path
root=Path(__file__).resolve().parents[1]
src=r'''
#include <IOKit/usb/IOUSBLib.h>
#include <cstdio>
#include <unistd.h>
#include <cassert>
#include <sys/socket.h>
#include <netinet/in.h>
#include <cstring>
#include <vector>
#include "ssh-stream.h"
#define HES_USB_SSH 1
#include "control160.h"
using socket_t=void *;
static int opened;
static unsigned char last[4];
static size_t used;
int sock_socket(int a,int b,int c,void*,void*,socket_t *so){
    assert(!opened && a==AF_INET && b==SOCK_STREAM && c==IPPROTO_TCP);
    *so=&opened;opened=1;return 0;
}
int sock_connect(socket_t,sockaddr *addr,int f){
    sockaddr_in *a=(sockaddr_in*)addr;
    assert(ntohs(a->sin_port)==2222 && ntohl(a->sin_addr.s_addr)==0x7f000001 && f==MSG_DONTWAIT);
    return EINPROGRESS;
}
void sock_close(socket_t){assert(opened);opened=0;}
int sock_send(socket_t,msghdr *m,int f,size_t*n){
    assert(opened && !used && f==MSG_DONTWAIT);
    *n=used=std::min<size_t>(2,m->msg_iov->iov_len);
    memcpy(last,m->msg_iov->iov_base,used);
    return 0;
}
int sock_receive(socket_t,msghdr*m,int f,size_t*n){
    assert(opened && f==MSG_DONTWAIT && m->msg_iov->iov_len==91);
    if(!used)return EWOULDBLOCK;
    memcpy(m->msg_iov->iov_base,last,used);*n=used;used=0;return 0;
}
''' + (root/'usb/HesSsh.cpp').read_text().replace('#include <sys/kpi_socket.h>','') + r'''
hesusb::Control160 ctrl;
static IOReturn transfer(void*,IOUSBDevRequestTO*r){
    uint8_t s[8]={r->bmRequestType,r->bRequest};
    memcpy(s+2,&r->wValue,2);memcpy(s+4,&r->wIndex,2);memcpy(s+6,&r->wLength,2);
    auto ans=ctrl.setup(s,8,0x1209,1,nullptr);
    assert(ans.size==96);memcpy(r->pData,ans.bytes,96);r->wLenDone=96;return 0;
}
int main(){
    uint8_t s[8]={0xc0,0x65,0,0,0,0,96,0};
    assert(!ctrl.setup(s,8,0x1209,1,nullptr).size && !opened);
    ctrl.config=1;
    IOUSBDeviceInterface500 mock={},*p=&mock;mock.DeviceRequestTO=transfer;
    uint8_t reply[96];
    assert(!exchange(&p,5,nullptr,reply) && opened);
    assert(!exchange(&p,0,nullptr,reply) && reply[4]==0);
    assert(!exchange(&p,6,nullptr,reply) && !opened);
    assert(exchange(&p,0,nullptr,reply));
    assert(!stream(&p) && !opened);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'check'
    subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined','-I',root/'scripts','-I',root/'usb','-x','c++','-','-o',exe,'-framework','IOKit','-framework','CoreFoundation'],input=src,text=True,check=True)
    data=bytes(range(256))*32+b'end'
    assert subprocess.check_output([exe],input=data)==data
print('EP0 SSH: gated open, loopback only, nonblocking idle, short writes, binary echo, disconnect OK')
