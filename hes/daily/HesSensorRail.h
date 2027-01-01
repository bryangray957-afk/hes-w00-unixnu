// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace hes {
// Both HES .117 sensor profiles name the same supply for VDD and VDDIO.
// The PMIC7 LDO mode table maps DT mode 3 to 5. Only an active AP vote,
// never a sleep set, a guessed address, or a direct SPMI regulator write.
template<class Ready,class Write>
unsigned sensorSupply(uint32_t addr,Ready ready,Write write){
    // A VRM resource base has HW ID 4 and no register selector.
    if((addr&0xf000fu)!=0x40000u)return 1;
    if(!ready())return 2;
    if(!write(addr,1800u))return 3;
    if(!ready() || !write(addr+8u,5u))return 4;
    if(!ready() || !write(addr+4u,1u))return 5;
    return 0;
}
}
