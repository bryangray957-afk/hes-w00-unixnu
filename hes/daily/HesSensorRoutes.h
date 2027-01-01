// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// Cold initialization only, before ShengQrtr publishes its GLINK channel.
// qcom_qrtr_add_service appends into a fixed table. Never mutate it after
// hello, while a receive callback could be walking the same table.
namespace hes { namespace sensor {
template<class Table,class Add> bool routes(Table &table,unsigned first,unsigned count,Add add){
    const unsigned base=table.local_count;
    const unsigned capacity=sizeof(table.local)/sizeof(table.local[0]);
    if(table.hello_sent || table.hello_received || !count || count>3 ||
       base>capacity || capacity-base<6+count)return false; // six TFTP services
    for(unsigned i=0;i<base;i++)
        if(table.local[i].port-first<count)return false;
    for(unsigned i=0;i<count;i++){
        for(unsigned pass=0;pass<3;pass++){
            const bool ok=add(first+i);
            if(ok && table.local_count==base+i+1 && table.local[base+i].port==first+i)break;
            if(table.local_count!=base+i || pass==2){
                while(table.local_count>base)table.local[--table.local_count]={};
                return false;
            }
        }
    }
    return true;
}
} }
