// Single owner: the EP0 polling thread. No host-selected address or port.
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/kpi_socket.h>
#include <sys/errno.h>
#include <netinet/in.h>
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
static socket_t channel;
extern "C" void hes_ssh_close(){
    if(channel){sock_close(channel);channel=nullptr;}
}
extern "C" void hes_ssh_exchange(const unsigned char *s,unsigned char *out){
    // Caller supplies a zeroed 96-byte reply: magic, errno, sent, received, payload.
    out[0]='H';out[1]='S';
    unsigned op=s[1]-0x60;
    if(op==6){hes_ssh_close();return;}
    if(op==5){
        hes_ssh_close();
        socket_t so=nullptr;
        int e=sock_socket(AF_INET,SOCK_STREAM,IPPROTO_TCP,nullptr,nullptr,&so);
        if(!e){
            channel=so;
            sockaddr_in addr{};
            addr.sin_len=sizeof(addr);addr.sin_family=AF_INET;
            addr.sin_port=__builtin_bswap16(2222);
            addr.sin_addr.s_addr=__builtin_bswap32(0x7f000001u);
            e=sock_connect(so,reinterpret_cast<sockaddr *>(&addr),MSG_DONTWAIT);
            if(e==EINPROGRESS)e=0;
            if(e)hes_ssh_close();
        }
        out[2]=e;return;
    }
    if(!channel || op>4){out[2]=ENOTCONN;return;}
    msghdr msg{};
    iovec vec{};
    msg.msg_iov=&vec;msg.msg_iovlen=1;
    size_t n=0;
    if(op){
        vec.iov_base=const_cast<unsigned char *>(s+2);vec.iov_len=op;
        int e=sock_send(channel,&msg,MSG_DONTWAIT,&n);
        if(e && e!=EWOULDBLOCK){out[2]=e;hes_ssh_close();return;}
        out[3]=n;
    }
    vec.iov_base=out+5;vec.iov_len=91;n=0;
    int e=sock_receive(channel,&msg,MSG_DONTWAIT,&n);
    if(e==EWOULDBLOCK)return;
    if(e || !n){out[2]=e?e:ECONNRESET;hes_ssh_close();return;}
    out[4]=n;
}
