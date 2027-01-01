// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The verified 16 KiB table itself stays in the existing window. Like
// Baldur's VerifiedTableCache, map each group back to its current slot.
// Links are 1-based. Maintain true LRU without scanning a full window,
// allocating on a miss, or making a nested read wait for an earlier one.
struct HesTableIndex {
    static constexpr unsigned maxGroups=8192, maxSlots=1024;
    uint16_t where[maxGroups], newer[maxSlots], older[maxSlots];
    unsigned oldest, newest, used;
    void touch(unsigned slot){
        unsigned link=slot+1;
        if(link==newest)return;
        unsigned a=older[slot], b=newer[slot];
        if(a) newer[a-1]=b;
        else if(oldest==link)oldest=b;
        if(b)older[b-1]=a;
        if(!oldest)oldest=link;
        if(newest)newer[newest-1]=link;
        older[slot]=newest;
        newer[slot]=0;
        newest=link;
    }
    // The tag is authoritative, including on a hit in the reverse table.
    unsigned find(unsigned group,const unsigned *tags,unsigned capacity){
        if(group>=maxGroups || !capacity || capacity>maxSlots)return capacity;
        const unsigned slot=unsigned(where[group])-1;
        if(slot>=capacity || tags[slot]!=group+1)return capacity;
        touch(slot);
        return slot;
    }
    // Only called with a verified source and the cache lock held. The
    // caller copies the entire table and updates its tag before unlocking.
    unsigned insert(unsigned group,const unsigned *tags,unsigned capacity){
        if(group>=maxGroups || !capacity || capacity>maxSlots)return capacity;
        unsigned slot=used<capacity ? used++ : oldest-1;
        if(slot>=capacity)return capacity;
        unsigned old=tags[slot];
        if(old && old<=maxGroups && where[old-1]==slot+1)where[old-1]=0;
        where[group]=slot+1;
        touch(slot);
        return slot;
    }
};
