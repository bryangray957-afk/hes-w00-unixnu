// SPDX-License-Identifier: MIT
#pragma once

// Baldur R169 sq_admit, with a separate queue for non-visible work. Rotation
// belongs to the display controller here. The caller holds g.lock from
// selection through dispatch, including any publication to HWSCHED.
struct HesAdmission {
    struct Ticket {
        Ticket *next=nullptr, *prev=nullptr;
        unsigned lane=0;
    };
    enum : unsigned { App, Display, Background };
    Ticket *first[3]{}, *last[3]{};
    unsigned consecutive=0,foreground=0;

    Ticket *pick() const {
        // Two display grants before a waiting app, and at most four
        // visible grants before a waiting utility/background task. Each
        // lane stays FIFO. With no competition the producer never waits.
        if(first[Background] && foreground>=4)return first[Background];
        if(first[Display] && (!first[App] || consecutive<2))return first[Display];
        return first[App]?first[App]:first[Background];
    }
    void join(Ticket &t,bool display,bool background=false) {
        const unsigned lane=display?Display:background?Background:App;
        t.lane=lane;
        t.prev=last[lane];
        if(t.prev)t.prev->next=&t;
        else first[lane]=&t;
        last[lane]=&t;
    }
    void leave(Ticket &t,bool admitted) {
        const unsigned d=t.lane;
        if(t.prev)t.prev->next=t.next;
        else first[d]=t.next;
        if(t.next)t.next->prev=t.prev;
        else last[d]=t.prev;
        t.next=t.prev=nullptr;
        if(!first[App] || (admitted && d==App))consecutive=0;
        else if(admitted && d==Display && consecutive<2)++consecutive;
        if(!first[Background] || (admitted && d==Background))foreground=0;
        else if(admitted && foreground<4)++foreground;
    }
};
