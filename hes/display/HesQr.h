#pragma once
// Fixed QR Model 2, version 5-L, byte mode, mask 0. Single RS block.
// Scratch is owned by the diagnostics worker, never the presenter.
struct HesQr {
    unsigned char cell[37][37],raw[134];
    static unsigned mul(unsigned a,unsigned b){
        unsigned v=0;
        for(;b;b>>=1){if(b&1)v^=a;a=(a<<1)^((a&128)?0x11d:0);}
        return v;
    }
    void mark(int x,int y,unsigned bit){
        if(unsigned(x)<37 && unsigned(y)<37)cell[y][x]=2|(bit&1);
    }
    void square(int cx,int cy,int radius){
        for(int y=-radius;y<=radius;y++)for(int x=-radius;x<=radius;x++){
            int a=x<0?-x:x,b=y<0?-y:y,d=a>b?a:b;
            mark(cx+x,cy+y,radius==2?d!=1:d!=2 && d!=4);
        }
    }
    bool encode(const char *s){
        unsigned len=0;
        while(s[len])if(++len>106)return false;
        memset(cell,0,sizeof cell);memset(raw,0,sizeof raw);
        raw[0]=0x40|(len>>4);raw[1]=len<<4;
        for(unsigned i=0;i<len;i++){
            unsigned c=(unsigned char)s[i];raw[i+1]|=c>>4;raw[i+2]=c<<4;
        }
        for(unsigned i=len+2;i<108;i++)raw[i]=((i-len)&1)?0x11:0xec;
        unsigned char g[26]={};g[25]=1;
        unsigned root=1;
        for(unsigned i=0;i<26;i++){
            for(unsigned j=0;j<26;j++)g[j]=mul(g[j],root)^(j<25?g[j+1]:0);
            root=mul(root,2);
        }
        for(unsigned i=0;i<108;i++){
            unsigned f=raw[i]^raw[108];
            for(unsigned j=0;j<26;j++)raw[108+j]=(j<25?raw[109+j]:0)^mul(g[j],f);
        }
        for(int i=0;i<37;i++){mark(6,i,!(i&1));mark(i,6,!(i&1));}
        square(3,3,4);square(33,3,4);square(3,33,4);square(30,30,2);
        for(int i=0;i<15;i++){
            unsigned bit=0x77c4u>>i;
            if(i<=7)mark(8,i<6?i:i+1,bit);
            else mark(i==8?7:14-i,8,bit);
            if(i<8)mark(36-i,8,bit);else mark(8,22+i,bit);
        }
        mark(8,29,1);
        unsigned pos=0;
        bool up=true;
        for(int r=36;r>=1;r-=2,up=!up){
            if(r==6)--r;
            for(int n=0;n<37;n++)for(int j=0;j<2;j++){
                int y=up?36-n:n,x=r-j;
                if(cell[y][x]&2)continue;
                unsigned b=pos<1072?(raw[pos/8]>>(7-pos%8))&1:0;
                cell[y][x]=b^!((x+y)&1);++pos;
            }
        }
        return pos==1079;
    }
};
