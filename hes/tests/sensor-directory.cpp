// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use the generated HES files and the same FastRPC opendir/readdir as sensor_pd.
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <set>
#include "ShengSensorsRegistryData.h"
#include "HesFastrpcProto.h"
#include "HesSensorRail.h"
#include "QcomFastrpcListener.h"

static ShengSensorsVfs vfs;
static QcomFastrpcListener service;
static uint8_t heap[FLIS_IN_OFF+FLIS_IN_CAP];
static void *allocate(void*,size_t n){return malloc(n);}
static void release(void*,void *p){free(p);}
static int list(void*,const char *path,uint8_t **out,uint32_t *len){
    return sheng_sns_vfs_list_dir(&vfs,path,out,len);
}
static uint64_t handle;
static uint8_t *invoke(unsigned method,const char *path=nullptr){
    uint8_t *in=heap+FLIS_IN_OFF;
    uint32_t used=0,prev=0;
    auto put=[&](const void *p,uint32_t n){
        qcom_flis_w32(in+used,n);used+=4;
        used=(used+7u)&~7u;
        assert(used+n<FLIS_IN_CAP);
        memcpy(in+used,p,n);used+=n;
    };
    uint32_t sc=method<<24;
    if(path){
        const uint32_t n=uint32_t(strlen(path))+1;
        put(&n,4);put(path,n);sc|=2<<16;
    }else{
        put(&handle,8);sc|=1<<16;
    }
    unsigned size=method==26?8:method==28?264:0;
    if(size){qcom_flis_w32(in+used,size);used+=4;sc|=1<<8;}
    assert(!qcom_flis_dispatch(&service,heap,FLIS_H_APPS_STD,sc,used,&prev));
    assert(prev==(size?size+8:0));
    return heap+FLIS_PREV_OFF+8;
}
static std::set<std::string> names(const char *path){
    handle=qcom_flis_r64(invoke(26,path));
    assert(handle);
    std::set<std::string> found;
    for(;;){
        auto *out=invoke(28);
        if(qcom_flis_r32(out+260))break;
        std::string base(reinterpret_cast<char*>(out+4));
        assert(!base.empty() && base!="DIR" && base.find('/')==std::string::npos);
        assert(found.insert(base).second && found.size()<512);
        std::string file=std::string(path)+"/"+base;
        int dir=1;
        uint64_t size=0;
        uint8_t *data=nullptr;
        uint32_t n=0;
        assert(!sheng_sns_vfs_stat(&vfs,file.c_str(),&dir,&size) && !dir && size);
        assert(!sheng_sns_vfs_read(&vfs,file.c_str(),&data,&n) && n==size && data);
        free(data);
        assert(base.find("HES_stk6b9x")==std::string::npos);
    }
    invoke(27);return found;
}
int main(){
    {
        // The shared RGB and motion LDO is an exact board binding. Check
        // every busy or failed stage, including no send after a lost ACK.
        unsigned n=0;
        constexpr uint32_t base=0x41230u;
        const uint32_t offsets[]={0,8,4},values[]={1800,5,1};
        for(unsigned fail=0;fail<=3;++fail){
            n=0;
            const unsigned result=hes::sensorSupply(base,[]{return true;},[&](uint32_t addr,uint32_t value){
                assert(n<3 && addr==base+offsets[n] && value==values[n]);
                return n++!=fail;
            });
            assert(n==(fail<3?fail+1:3) && result==(fail<3?fail+3:0));
        }
        for(unsigned fail=0;fail<3;++fail){
            n=0;
            const unsigned result=hes::sensorSupply(base,[&]{return n!=fail;},[&](uint32_t,uint32_t){
                ++n;return true;
            });
            assert(n==fail && result==(fail?fail+3:2));
        }
        for(auto addr:{0u,0x30010u,0x50020u,base+4,~0u})
            assert(hes::sensorSupply(addr,[]{assert(false);return false;},
                     [](uint32_t,uint32_t){assert(false);return false;})==1);
    }
    sheng_sns_vfs_init(&vfs,kShengSensorRegFiles,kShengSensorRegFileCount,allocate,release,nullptr);
    {
        const char product[]="/proc/device-tree/honor_sensor_info/product_name";
        uint8_t *p=nullptr;
        uint32_t n=0;
        uint64_t bytes=0;
        int dir=1;
        assert(!sheng_sns_vfs_stat(&vfs,product,&dir,&bytes) && !dir && bytes==4);
        assert(!sheng_sns_vfs_read(&vfs,product,&p,&n) && n==4 && !memcmp(p,"HES",4));
        assert(sheng_sns_vfs_write(&vfs,product,p,n));
        free(p);p=nullptr;
        assert(sheng_sns_vfs_read(&vfs,"/proc/device-tree/another/product_name",&p,&n));
        assert(!sheng_sns_vfs_read(&vfs,"/sys/devices/soc0/platform_subtype",&p,&n) &&
               n==4 && !memcmp(p,"HES\n",4));
        free(p);
    }
    qcom_flis_init(&service,nullptr,[](void*,uint8_t *p){free(p);},nullptr,list,nullptr,nullptr);
    const auto cfg=names("/vendor/etc/sensors/config");
    const char *path="/mnt/vendor/persist/sensors/registry/registry";
    const auto reg=names(path);
    assert(cfg.count("json.lst") && cfg.count("HES_honor_rgb_light.json") && cfg.count("HES_bmi3x0_0.json"));
    unsigned rgb=0,bmi=0;
    for(const auto &s:reg){
        rgb+=s.find("HES_honor_rgb_light.json.")==0;
        bmi+=s.find("HES_bmi3x0_0.json.")==0;
        assert(s!="parsed_file_list.csv" && s!="sns_reg_version");
    }
    assert(rgb==4 && bmi==29);
    const auto overridePath=std::string(path)+"/HES_honor_rgb_light.json.honor_rgb_light";
    const uint8_t sample[]={'{','}'};
    assert(!sheng_sns_vfs_write(&vfs,overridePath.c_str(),sample,2));
    assert(names("/persist/sensors/registry/registry/")==reg);
    assert(names("/vendor/etc/sensors/config/")==cfg);
    printf("HES FastRPC config=%zu registry=%zu rgb=%u bmi=%u, all readable, overlay unique\n",
           cfg.size(),reg.size(),rgb,bmi);
    qcom_flis_shutdown(&service);
    sheng_sns_vfs_shutdown(&vfs);
}
