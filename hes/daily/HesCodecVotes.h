// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
// The VA primary speaker and AMIC1 capture paths share two AudioReach
// hardware cores. PRM has no capture-specific reference to drop on a core
// that the resident speaker graph already owns. Track only our own grants.
struct HesCodecVotes {
    bool macro,codec;
    template<class Send> bool acquire(bool borrowed,const Send &send){
        if(macro || codec)return false;
        if(borrowed)return true;
        macro=send(AR_HW_MACRO,true);
        if(macro)codec=send(AR_HW_DCODEC,true);
        return codec;
    }
    template<class Send> bool release(const Send &send){
        if(codec && !send(AR_HW_DCODEC,false))return false;
        codec=false;
        if(macro && !send(AR_HW_MACRO,false))return false;
        macro=false;
        return true;
    }
};
