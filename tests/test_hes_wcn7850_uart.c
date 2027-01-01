/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Exercise the production FIFO UART lifecycle with ordered MMIO observations.
 * This model cannot establish board ownership or validate hardware timing. */
#include "HesWcn7850BtUart.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define ACTIVE (1U << 12)
#define START (1U << 27)
#define BLOCK 0x80000002U
enum { STATUS=0x40, MCLK=0x48, SCLK=0x4c, RFR=0x2ac,
       MCTRL=0x604, SCOMMAND=0x630, SCTRL=0x634, SIRQ=0x640, SCLR=0x648,
       TXFIFO=0x800, RXFIFO=0x804 };
struct model {
	uint32_t reg[0x900 / 4];
	unsigned operations, writes, sleeps, fail_at, pending, delay,
	         cancel_delay, start_delay, cancels, aborts, starts, releases;
	bool fail_after_write, cancel_no_irq, cancel_active, cancel_ctrl,
	     abort_no_irq, late_cancel_only, tail, no_start, ignore_block, ignore_restore,
	     se_off;
};
static struct model hw;

static void complete(struct model *m)
{
	unsigned cmd=m->pending;
	m->pending=0;
	if(cmd==1) {
		if(!m->no_start) m->reg[STATUS/4]=ACTIVE;
		return;
	}
	if(cmd==4) {
		if(!m->cancel_no_irq) m->reg[SIRQ/4]|=1U<<4;
		if(!m->cancel_active) m->reg[STATUS/4]=0;
		if(!m->cancel_ctrl) m->reg[SCTRL/4]=0;
		if(m->tail) m->reg[RXFIFO/4]=0x90000001U;
	} else {
		assert(cmd==2);
		if(!m->abort_no_irq && !m->late_cancel_only) m->reg[SIRQ/4]|=1U<<5;
		if(m->late_cancel_only) m->reg[SIRQ/4]|=1U<<4;
		m->reg[STATUS/4]=0;
		m->reg[SCTRL/4]=0;
	}
}
static bool read_mmio(void *ctx,uint64_t addr,uint32_t *v)
{
	struct model *m=ctx;
	if(++m->operations==m->fail_at) return false;
	if(addr>=HES_WCN_GCC_QUP3 && addr<=HES_WCN_GCC_QUP3+0x1c) { *v=1; return true; }
	if(addr==HES_WCN_GCC_SE5) { *v=m->se_off ? 1U<<31 : 1; return true; }
	if(addr==HES_WCN_QUP3_BASE+4) { *v=0x20050000; return true; }
	assert(addr>=HES_WCN_BT_UART_BASE && addr<HES_WCN_BT_UART_BASE+sizeof(m->reg));
	unsigned off=(unsigned)(addr-HES_WCN_BT_UART_BASE);
	assert(!(off&3) && off!=0x780); /* Lifecycle must preserve every RX byte. */
	*v=m->reg[off/4];
	return true;
}
static bool write_mmio(void *ctx,uint64_t addr,uint32_t v)
{
	struct model *m=ctx;
	bool fail=++m->operations==m->fail_at;
	++m->writes;
	/* No clock, FIFO, IRQ-enable, unrelated register or physical address writes. */
	assert(addr>=HES_WCN_BT_UART_BASE);
	unsigned off=(unsigned)(addr-HES_WCN_BT_UART_BASE);
	assert(off==RFR || off==SCTRL || off==SCOMMAND || off==SCLR);
	if(fail && !m->fail_after_write) return false;
	switch(off) {
	case RFR:
		assert(v==BLOCK || v==0 || v==0x80000001U);
		if(v==BLOCK && m->ignore_block) break;
		if(v!=BLOCK) {
			assert(m->reg[STATUS/4]==ACTIVE && !m->reg[SCTRL/4]);
			++m->releases;
			if(m->ignore_restore) break;
		}
		m->reg[RFR/4]=v;
		break;
	case SCTRL:
		assert(v==4 || v==2);
		assert(m->reg[RFR/4]==BLOCK);
		if(v==4) ++m->cancels; else ++m->aborts;
		m->reg[SCTRL/4]=v;
		m->pending=v; m->delay=v==4 ? m->cancel_delay : 0;
		if(!m->delay) complete(m);
		break;
	case SCOMMAND:
		assert(m->reg[RFR/4]==BLOCK && !m->reg[STATUS/4] && !m->reg[SCTRL/4]);
		assert(v==(START|0x42U)); /* Preserve the inherited parameters. */
		++m->starts; m->reg[SCOMMAND/4]=v;
		m->pending=1; m->delay=m->start_delay;
		if(!m->delay) complete(m);
		break;
	case SCLR:
		assert(v && !(v&~0x31U) && (m->reg[SIRQ/4]&v)==v);
		m->reg[SIRQ/4]&=~v;
		break;
	}
	return !fail;
}
static void sleep_ms(void *ctx,unsigned ms)
{
	struct model *m=ctx; assert(ms==1); ++m->sleeps;
	assert(m->sleeps<=80);
	if(m->delay && !--m->delay) complete(m);
}
static struct hes_wcn_bt_io io(void)
{
	return (struct hes_wcn_bt_io){&hw,read_mmio,write_mmio,sleep_ms};
}
static void reset(void)
{
	memset(&hw,0,sizeof(hw));
	hw.reg[STATUS/4]=ACTIVE; hw.reg[MCLK/4]=hw.reg[SCLK/4]=0x1a1;
	hw.reg[0x68/4]=0x200;
	hw.reg[0x260/4]=hw.reg[0x284/4]=0x4380e;
	hw.reg[0x264/4]=hw.reg[0x288/4]=0xc3e0e;
	hw.reg[0x268/4]=hw.reg[0x28c/4]=8;
	hw.reg[SCOMMAND/4]=START|0x42U;
}
static void init(struct hes_wcn_bt_uart_session *s)
{
	memset(s,0,sizeof(*s)); struct hes_wcn_bt_io bus=io();
	assert(hes_wcn_bt_uart_init(s,&bus) && !hw.writes);
	assert(s->phase==HES_BT_UART_RUNNING && !s->quiesced);
}
static void poisoned(struct hes_wcn_bt_uart_session *s)
{
	assert(s->phase==HES_BT_UART_FAILED);
	unsigned ops=hw.operations; struct hes_wcn_bt_io bus=io();
	assert(!hes_wcn_bt_uart_stop(s) && !hes_wcn_bt_uart_restart(s));
	assert(!hes_wcn_bt_uart_init(s,&bus) && hw.operations==ops);
}
static unsigned cycle(void)
{
	struct hes_wcn_bt_uart_session s; reset(); init(&s); hw.operations=0;
	assert(hes_wcn_bt_uart_stop(&s) && s.quiesced && s.phase==HES_BT_UART_STOPPED);
	assert(hw.cancels==1 && !hw.aborts && !hw.releases && !hw.reg[SIRQ/4]);
	hw.reg[MCLK/4]=hw.reg[SCLK/4]=0x11; /* Clock owner changes divider while stopped. */
	assert(hes_wcn_bt_uart_restart(&s) && s.phase==HES_BT_UART_RUNNING && !s.quiesced);
	assert(hw.starts==1 && hw.releases==1 && hw.reg[RFR/4]==0);
	return hw.operations;
}
static void test_preconditions(void)
{
	static const struct {unsigned off; uint32_t value;} bad[]={
		{STATUS,0},{STATUS,ACTIVE|1U},{TXFIFO,1},{RXFIFO,0x90000001U},
		{MCTRL,4},{SCTRL,2},{MCTRL,1},{SCTRL,1},{SIRQ,0x10},{SIRQ,2},{RFR,BLOCK},
		{RFR,0x80000003U},{RFR,4},{MCLK,0},{SCLK,0x21}
	};
	for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i) {
		reset(); hw.reg[bad[i].off/4]=bad[i].value;
		struct hes_wcn_bt_uart_session s={0}; struct hes_wcn_bt_io bus=io();
		assert(!hes_wcn_bt_uart_init(&s,&bus) && !hw.writes && s.phase==HES_BT_UART_UNINIT);
	}
	reset(); struct hes_wcn_bt_uart_session s={0}; struct hes_wcn_bt_io bus=io();
	assert(!hes_wcn_bt_uart_init(NULL,&bus) && !hes_wcn_bt_uart_init(&s,NULL));
	assert(!hes_wcn_bt_uart_stop(NULL) && !hes_wcn_bt_uart_restart(NULL));
	assert(!hes_wcn_bt_uart_stop(&s) && !hes_wcn_bt_uart_restart(&s) && !hw.operations);
	bus.write=NULL; assert(!hes_wcn_bt_uart_init(&s,&bus) && !hw.operations);
	bus=io(); bus.sleep_ms=NULL; assert(!hes_wcn_bt_uart_init(&s,&bus) && !hw.operations);
	reset(); bus=io(); assert(hes_wcn_bt_uart_init(&s,&bus));
	unsigned init_ops=hw.operations;
	for(unsigned point=1;point<=init_ops;++point) {
		reset(); memset(&s,0,sizeof(s)); hw.fail_at=point;
		assert(!hes_wcn_bt_uart_init(&s,&bus) && !hw.writes && s.phase==HES_BT_UART_UNINIT);
	}
	for(unsigned i=0;i<sizeof(bad)/sizeof(bad[0]);++i) {
		reset(); init(&s); hw.reg[bad[i].off/4]=bad[i].value;
		assert(!hes_wcn_bt_uart_stop(&s) && !hw.writes); poisoned(&s);
	}
}
static void test_transitions(void)
{
	for(unsigned variant=0;variant<8;++variant) {
		struct hes_wcn_bt_uart_session s; reset();
		if(variant==0) hw.reg[RFR/4]=0x80000001U;
		init(&s);
		if(variant==1) { hw.cancel_delay=3; hw.start_delay=3; }
		if(variant==2) hw.cancel_no_irq=true;
		if(variant==3) hw.cancel_active=true;
		if(variant==4) hw.cancel_ctrl=true;
		if(variant==5) { hw.cancel_no_irq=true; hw.late_cancel_only=true; }
		if(variant==6) { hw.cancel_no_irq=true; hw.abort_no_irq=true; }
		if(variant==7) hw.tail=true;
		if(variant<=1) {
			assert(hes_wcn_bt_uart_stop(&s) && s.quiesced);
			assert(hes_wcn_bt_uart_restart(&s) && hw.reg[RFR/4]==(variant ? 0 : 0x80000001U));
			assert(hw.sleeps==(variant ? 6U : 0U));
		} else {
			assert(!hes_wcn_bt_uart_stop(&s) && hw.reg[RFR/4]==BLOCK);
			assert(s.quiesced==(variant>=2 && variant<=4));
			if(variant==7) assert(hw.reg[RXFIFO/4]==0x90000001U && !hw.aborts);
			else assert(hw.aborts==1 && hw.sleeps==(variant>=5 ? 40U : 20U));
			poisoned(&s);
		}
	}
	for(unsigned variant=0;variant<7;++variant) {
		struct hes_wcn_bt_uart_session s; reset(); init(&s);
		assert(hes_wcn_bt_uart_stop(&s));
		if(variant==0) hw.no_start=true;
		if(variant==1) hw.ignore_restore=true;
		if(variant==2) hw.reg[RXFIFO/4]=0x90000001U;
		if(variant==3) hw.reg[MCLK/4]=0;
		if(variant==4) hw.reg[SCLK/4]^=0x10;
		if(variant==5) hw.reg[SIRQ/4]=2;
		if(variant==6) hw.se_off=true;
		assert(!hes_wcn_bt_uart_restart(&s) && hw.reg[RFR/4]==BLOCK);
		assert(s.quiesced==(variant<=1));
		poisoned(&s);
	}
}
static void test_faults(unsigned normal_ops)
{
	for(unsigned after=0;after<2;++after) {
		for(unsigned point=1;point<=normal_ops;++point) {
			struct hes_wcn_bt_uart_session s; reset(); init(&s);
			hw.operations=0; hw.fail_at=point; hw.fail_after_write=after!=0;
			bool stopped=hes_wcn_bt_uart_stop(&s);
			bool restarted=stopped && hes_wcn_bt_uart_restart(&s);
			assert(!restarted && hw.operations>=point);
			poisoned(&s);
		}
	}
	/* Block write readback must succeed before the cancel command. */
	struct hes_wcn_bt_uart_session s; reset(); init(&s); hw.ignore_block=true;
	assert(!hes_wcn_bt_uart_stop(&s) && !hw.cancels && !hw.aborts); poisoned(&s);
}
int main(void)
{
	test_preconditions();
	unsigned ops=cycle();
	test_transitions();
	test_faults(ops);
	printf("GENI lifecycle: transitions, tail preservation, late completions and %u I/O faults passed\n",2*ops);
	return 0;
}
