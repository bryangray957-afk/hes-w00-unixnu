/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesUsbHostProto.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_dwc3(void)
{
	struct hes_dwc3_version v;
	uint32_t result = 0;
	assert(HES_DWC3_BASE == 0x0a600000u && HES_DWC3_BYTES == 0xd93cu);
	assert(HES_USB_SMMU_BYTES == 0x100000u && HES_USB_SID == 0x40u);
	assert(HES_EUSB2_BASE == 0x088e3000u && HES_QMP_BASE == 0x088e8000u);
	assert(HES_DWC3_GRXFSIZ0 == 0xc380u && HES_DWC3_GUCTL == 0xc12cu);

	assert(hes_dwc3_version(0x5533330au, 0, &v));
	assert(v.ip == HES_DWC3_USB3 && v.revision == 0x330au);
	assert(hes_dwc3_version(0x33313130u, 0x3137302au, &v));
	assert(v.ip == HES_DWC3_USB31 && v.revision == 0x3137302au);
	assert(hes_dwc3_version(0x33320000u, 0x3130302au, &v));
	assert(v.ip == HES_DWC3_USB32 && v.revision == 0x3130302au);
	assert(!hes_dwc3_version(0x55330000u, 1, &v));
	assert(!hes_dwc3_version(0x33310000u, UINT32_MAX, &v));
	assert(!hes_dwc3_version(0x33310000u, 0, &v));
	assert(!hes_dwc3_version(0x12345678u, 1, &v));
	assert(!hes_dwc3_version(UINT32_MAX, 1, &v));
	assert(!hes_dwc3_version(0x5533330au, 1, NULL));

	assert(hes_dwc3_host_gctl(0xa5002302u, 2, &result) && result == 0xa5001303u);
	assert(hes_dwc3_host_gctl(result, 1, &result) && result == 0xa5001303u);
	assert(!hes_dwc3_host_gctl(0, 0, &result));
	assert(!hes_dwc3_host_gctl(0, 3, &result));
	assert(!hes_dwc3_host_gctl(HES_GCTL_CORESOFTRESET, 2, &result));
	assert(!hes_dwc3_host_gctl(0, 1, NULL));
	assert(hes_dwc3_guctl_sparse(0x80000080u, true) == 0x80020080u);
	assert(hes_dwc3_guctl_sparse(0x80020080u, false) == 0x80000080u);
	assert(hes_dwc3_guctl_refclkper(0x80400001u) == 0x201u);
	assert(hes_dwc3_gusb2phycfg(0x80000140u, false) == 0x80000100u);
	assert(hes_dwc3_gusb2phycfg(1, true) == 0x41u);
	assert(hes_dwc3_gusb3pipectl(0x88020000u, false) == 0x88000000u);
	assert(hes_dwc3_gusb3pipectl(1, true) == 0x20001u);
	assert(hes_dwc3_grxfsiz_depth(HES_DWC3_USB3, 0x00408025, &result) && result == 0x8025);
	assert(hes_dwc3_grxfsiz_depth(HES_DWC3_USB31, 0x00408025, &result) && result == 0x25);
	assert(!hes_dwc3_grxfsiz_depth(HES_DWC3_USB32, 0x8000, &result));
	assert(!hes_dwc3_grxfsiz_depth(HES_DWC3_USB32, UINT32_MAX, &result));
	assert(!hes_dwc3_grxfsiz_depth(0, 1, &result));
	assert(!hes_dwc3_grxfsiz_depth(HES_DWC3_USB3, 1, NULL));
}

static void test_layout(void)
{
	uint32_t regs[] = {0x01100040, 0x02000320, 0x18400000, 0, 5, 0x1003, 0x081f, 0};
	struct hes_xhci_caps c;
	uint32_t v;
	assert(!hes_xhci_caps_decode(NULL, 8, &c));
	assert(!hes_xhci_caps_decode(regs, 8, NULL));
	for (size_t i = 0; i < 8; ++i)
		assert(!hes_xhci_caps_decode(regs, i, &c));
	assert(hes_xhci_caps_decode(regs, 8, &c));
	assert(c.version == 0x110 && c.op == 64 && c.ports == 2 && c.slots == 32);
	assert(c.ac64 && c.context_bytes == 64 && c.interrupters == 3 && c.scratchpads == 67);
	assert(c.doorbells == 0x1000 && c.runtime == 0x800);
	assert(hes_xhci_cap_offset(&c, 15, &v) && v == 0x3c);
	assert(!hes_xhci_cap_offset(&c, 16, &v));
	assert(!hes_xhci_cap_offset(&c, UINT32_MAX, &v));
	assert(hes_xhci_op_offset(&c, HES_XHCI_USBCMD, &v) && v == 0x40);
	assert(hes_xhci_op_offset(&c, HES_XHCI_DCBAAP + 4, &v) && v == 0x74);
	assert(!hes_xhci_op_offset(&c, 3, &v));
	assert(!hes_xhci_op_offset(&c, 0x10, &v));
	assert(!hes_xhci_op_offset(&c, UINT32_MAX, &v));
	assert(hes_xhci_port_offset(&c, 1, &v) && v == 0x440);
	assert(hes_xhci_port_offset(&c, 2, &v) && v == 0x450);
	assert(!hes_xhci_port_offset(&c, 0, &v));
	assert(!hes_xhci_port_offset(&c, 3, &v));
	assert(!hes_xhci_port_offset(&c, UINT32_MAX, &v));
	assert(hes_xhci_doorbell_offset(&c, 0, &v) && v == 0x1000);
	assert(hes_xhci_doorbell_offset(&c, 32, &v) && v == 0x1080);
	assert(!hes_xhci_doorbell_offset(&c, 33, &v));
	assert(!hes_xhci_doorbell_offset(&c, UINT32_MAX, &v));
	assert(hes_xhci_interrupter_offset(&c, 2, &v) && v == 0x860);
	assert(!hes_xhci_interrupter_offset(&c, 3, &v));
	assert(!hes_xhci_interrupter_offset(&c, UINT32_MAX, &v));
	assert(!hes_xhci_port_offset(NULL, 1, &v));
	assert(!hes_xhci_doorbell_offset(&c, 0, NULL));
	assert(!hes_xhci_interrupter_offset(NULL, 0, &v));
	assert(!hes_xhci_op_offset(&c, 0, NULL));
	assert(!hes_xhci_cap_offset(NULL, 0, &v));

	const uint32_t bad[][2] = {
		{0, 0x0110001c}, {0, 0x01100021}, {0, 0x00960040},
		{1, 0x02000300}, {1, 0x00000320}, {1, 0x02000020}, {1, UINT32_MAX},
		{5, 0x450}, {5, 0x820}, {5, 0x7f80}, {5, UINT32_MAX},
		{6, 0}, {6, 0xfe0}, {6, 0x7fa0}, {6, UINT32_MAX}
	};
	for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i) {
		uint32_t *word = &regs[bad[i][0]];
		uint32_t old = *word;
		*word = bad[i][1];
		assert(!hes_xhci_caps_decode(regs, 8, &c));
		*word = old;
	}
	regs[5] = 0x7f7c;
	regs[4] = 0;
	assert(hes_xhci_caps_decode(regs, 8, &c) && c.context_bytes == 32 && !c.ac64);
	assert(hes_xhci_doorbell_offset(&c, 32, &v) && v == 0x7ffc);
	c.doorbells = UINT32_MAX - 3;
	assert(!hes_xhci_doorbell_offset(&c, 1, &v) && v == 0x7ffc);
}

static void test_portsc(void)
{
	struct hes_xhci_port p;
	uint32_t write;
	uint32_t raw = 0x4e00c000u | (5u << 10) | (7u << 5) | 0x21bu | HES_PORT_CSC;
	assert(hes_xhci_port_decode(raw, &p));
	assert(p.connected && p.enabled && p.powered && p.resetting && p.overcurrent);
	assert(p.speed_id == 5 && p.link_state == 7 && p.changes == HES_PORT_CSC);
	assert(!hes_xhci_port_decode(0, NULL));
	assert(!hes_xhci_port_decode(UINT32_MAX, &p));
	assert(!hes_xhci_port_ack_write(0, 0, NULL));
	assert(!hes_xhci_port_ack_write(UINT32_MAX, 0, &write));
	assert(!hes_xhci_port_ack_write(raw, HES_PORT_PED, &write));
	assert(HES_PORT_CHANGES == 0x00fe0000u);
	/* Exhaust all combinations of observed and requested change bits. */
	for (uint32_t obs = 0; obs < 128; ++obs) {
		for (uint32_t ack = 0; ack < 128; ++ack) {
			uint32_t snapshot = 0xde01ffffu | (obs << 17);
			uint32_t selected = (obs & ack) << 17;
			assert(hes_xhci_port_filter(snapshot, ack << 17) == (0xde01ffffu | selected));
			assert(hes_xhci_port_ack_write(snapshot, ack << 17, &write));
			assert(write == (0x4e00ffe9u | selected));
		}
	}
	assert(hes_xhci_port_filter(0x81800003u, UINT32_MAX) == 0x81800003u);
}

/* Independent wire values catch encoder/decoder mistakes that cancel out. */
static void check_trb(struct hes_trb t, uint64_t parameter, uint32_t status, uint32_t control)
{
	uint8_t storage[18] = {0};
	uint8_t *p = storage + 1;
	struct hes_trb parsed;
	assert(hes_trb_encode(&t, p, 16));
	assert(storage[0] == 0 && storage[17] == 0);
	for (unsigned i = 0; i < 8; ++i)
		assert(p[i] == (uint8_t)(parameter >> (8u * i)));
	for (unsigned i = 0; i < 4; ++i) {
		assert(p[8+i] == (uint8_t)(status >> (8u * i)));
		assert(p[12+i] == (uint8_t)(control >> (8u * i)));
	}
	assert(hes_trb_decode(p, 16, &parsed));
	assert(parsed.type == t.type && parsed.parameter == t.parameter);
	assert(parsed.length == t.length && parsed.slot == t.slot && parsed.endpoint == t.endpoint);
	assert(parsed.port == t.port && parsed.completion == t.completion && parsed.cycle == t.cycle);
	assert(parsed.ioc == t.ioc && parsed.in == t.in && parsed.isp == t.isp);
	assert(parsed.toggle == t.toggle && parsed.event_data == t.event_data);
}

static void test_control(void)
{
	uint8_t setup[8] = {0x80, 6, 0, 1, 0, 0, 18, 0};
	struct hes_trb td[3];
	uint8_t wire[16];
	assert(hes_control_td(setup, 8, 0x10000, 18, td, 3) == 3);
	check_trb(td[0], 0x0012000001000680ull, 8, 0x30840);
	check_trb(td[1], 0x10000, 18, 0x10c04);
	check_trb(td[2], 0, 0, 0x1020);
	assert(hes_trb_encode(td, wire, sizeof wire));
	wire[14] = 2; /* OUT TRT contradicts bmRequestType */
	assert(!hes_trb_decode(wire, 16, td));
	wire[14] = 3;
	wire[12] &= 0xbfu; /* missing IDT */
	assert(!hes_trb_decode(wire, 16, td));

	setup[0] = 0x21;
	assert(hes_control_td(setup, 8, 0x20040, 18, td, 3) == 3);
	check_trb(td[0], 0x0012000001000621ull, 8, 0x20840);
	check_trb(td[1], 0x20040, 18, 0x0c00);
	check_trb(td[2], 0, 0, 0x11020);
	assert(!hes_control_td(setup, 8, 0x10000, 17, td, 3));
	assert(!hes_control_td(setup, 8, 0x10000, 18, td, 2));
	assert(!hes_control_td(setup, 8, 0xfff0, 18, td, 3));
	assert(!hes_control_td(setup, 8, 0, 18, td, 3));
	assert(!hes_control_td(setup, 8, UINT64_MAX, 18, td, 3));
	assert(!hes_control_td(setup, SIZE_MAX, 1, 18, td, 3));
	assert(!hes_control_td(setup, 7, 1, 18, td, 3));
	assert(!hes_control_td(NULL, 8, 1, 18, td, 3));
	assert(!hes_control_td(setup, 8, 1, 18, NULL, 3));
	const uint8_t set_config[8] = {0, 9, 1};
	assert(hes_control_td(set_config, 8, 0, 0, td, 2) == 2);
	check_trb(td[0], 0x10900, 8, 0x840);
	check_trb(td[1], 0, 0, 0x11020);
}

static void test_trbs(void)
{
	const uint64_t addr = 0x123456789abc0000ull;
	check_trb((struct hes_trb){.type=HES_TRB_NORMAL, .parameter=addr, .length=65536,
	                          .cycle=true, .ioc=true}, addr, 65536, 0x421);
	check_trb((struct hes_trb){.type=HES_TRB_NORMAL}, 0, 0, 0x400);
	check_trb((struct hes_trb){.type=HES_TRB_NORMAL, .parameter=UINT64_MAX, .length=1},
	          UINT64_MAX, 1, 0x400);
	check_trb((struct hes_trb){.type=HES_TRB_LINK, .parameter=addr, .toggle=true,
	                          .cycle=true}, addr, 0, 0x1803);
	check_trb((struct hes_trb){.type=HES_TRB_NOOP_COMMAND}, 0, 0, 0x5c00);
	check_trb((struct hes_trb){.type=HES_TRB_ENABLE_SLOT, .cycle=true}, 0, 0, 0x2401);
	check_trb((struct hes_trb){.type=HES_TRB_DISABLE_SLOT, .slot=3}, 0, 0, 0x03002800);
	check_trb((struct hes_trb){.type=HES_TRB_ADDRESS_DEVICE, .slot=255, .parameter=addr},
	          addr, 0, 0xff002c00);
	check_trb((struct hes_trb){.type=HES_TRB_CONFIGURE_ENDPOINT, .slot=1, .parameter=addr},
	          addr, 0, 0x01003000);
	check_trb((struct hes_trb){.type=HES_TRB_EVALUATE_CONTEXT, .slot=2, .parameter=addr},
	          addr, 0, 0x02003400);
	check_trb((struct hes_trb){.type=HES_TRB_TRANSFER_EVENT, .slot=2, .endpoint=3,
	                          .parameter=addr, .length=12, .completion=13, .cycle=true},
	          addr, 0x0d00000c, 0x02038001);
	check_trb((struct hes_trb){.type=HES_TRB_TRANSFER_EVENT, .slot=255, .endpoint=31,
	                          .event_data=true, .parameter=7, .length=0xffffff, .completion=1},
	          7, 0x01ffffff, 0xff1f8004);
	check_trb((struct hes_trb){.type=HES_TRB_COMMAND_COMPLETION, .slot=2, .completion=1,
	                          .parameter=addr}, addr, 0x01000000, 0x02008400);
	check_trb((struct hes_trb){.type=HES_TRB_PORT_CHANGE, .port=2, .completion=1,
	                          .cycle=true}, 0x02000000, 0x01000000, 0x8801);

	struct hes_trb bad[] = {
		{.type=63}, {.type=HES_TRB_NORMAL, .length=1},
		{.type=HES_TRB_NORMAL, .parameter=addr, .length=65537},
		{.type=HES_TRB_NORMAL, .parameter=addr, .length=UINT32_MAX},
		{.type=HES_TRB_NORMAL, .parameter=addr + 1, .length=65536},
		{.type=HES_TRB_NORMAL, .parameter=UINT64_MAX, .length=2},
		{.type=HES_TRB_SETUP, .length=7}, {.type=HES_TRB_STATUS, .parameter=addr},
		{.type=HES_TRB_DATA, .parameter=addr}, {.type=HES_TRB_LINK, .parameter=addr+1},
		{.type=HES_TRB_LINK}, {.type=HES_TRB_ENABLE_SLOT, .slot=1},
		{.type=HES_TRB_ADDRESS_DEVICE, .parameter=addr},
		{.type=HES_TRB_ADDRESS_DEVICE, .slot=1, .parameter=addr+16},
		{.type=HES_TRB_DISABLE_SLOT, .slot=256}, {.type=HES_TRB_NOOP_COMMAND, .ioc=true},
		{.type=HES_TRB_PORT_CHANGE, .port=0, .completion=1},
		{.type=HES_TRB_PORT_CHANGE, .port=256, .completion=1},
		{.type=HES_TRB_PORT_CHANGE, .port=1, .completion=256},
		{.type=HES_TRB_TRANSFER_EVENT, .slot=1, .endpoint=32, .parameter=addr, .completion=1},
		{.type=HES_TRB_TRANSFER_EVENT, .slot=1, .endpoint=1, .parameter=3, .completion=1},
		{.type=HES_TRB_TRANSFER_EVENT, .slot=1, .endpoint=1, .parameter=addr,
		 .completion=1, .length=0x1000000}
	};
	struct hes_trb n = {.type=HES_TRB_NORMAL};
	uint8_t wire[16] = {0};
	for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i)
		assert(!hes_trb_encode(&bad[i], wire, 16));
	assert(!hes_trb_encode(NULL, wire, 16));
	assert(!hes_trb_encode(&n, NULL, 16));
	assert(!hes_trb_decode(wire, 16, &n));
	assert(!hes_trb_decode(NULL, 16, &n));
	assert(!hes_trb_decode(wire, 16, NULL));
	assert(!hes_trb_decode(wire, SIZE_MAX, &n));
	for (size_t i = 0; i < 16; ++i) {
		assert(!hes_trb_encode(&n, wire, i));
		assert(!hes_trb_decode(wire, i, &n));
	}
	assert(hes_trb_encode(&n, wire, 16));
	wire[12] |= 0x10; /* unsupported chained TD */
	assert(!hes_trb_decode(wire, 16, &n));
}

static void test_rings(void)
{
	struct hes_ring r;
	struct hes_trb link;
	assert(!hes_ring_init(NULL, HES_RING_EVENT, 0x1000, 16));
	assert(!hes_ring_init(&r, 4, 0x1000, 16));
	assert(!hes_ring_init(&r, HES_RING_PRODUCER, 0x1000, 15));
	assert(!hes_ring_init(&r, HES_RING_PRODUCER, 0, 16));
	assert(!hes_ring_init(&r, HES_RING_PRODUCER, 0x1010, 16));
	assert(!hes_ring_init(&r, HES_RING_PRODUCER, 0xff40, 16));
	assert(!hes_ring_init(&r, HES_RING_EVENT, UINT64_MAX - 63, 16));
	assert(!hes_ring_init(&r, HES_RING_EVENT, 0x10000, UINT32_MAX));
	assert(hes_ring_init(&r, HES_RING_EVENT, 0x10000, 4096));
	assert(!hes_ring_advance(NULL, NULL));
	assert(hes_ring_init(&r, HES_RING_PRODUCER, 0x1000, 16));
	assert(!hes_ring_advance(&r, NULL) && !r.index);
	for (unsigned i = 0; i < 60; ++i) {
		bool cycle = (i / 15u) % 2u == 0;
		assert(r.index == i % 15u && r.cycle == cycle);
		assert(hes_ring_advance(&r, &link));
		if (r.index == 0) {
			assert(link.type == HES_TRB_LINK && link.cycle == cycle && r.cycle != cycle);
			check_trb(link, 0x1000, 0, cycle ? 0x1803 : 0x1802);
		} else {
			assert(!link.type);
		}
	}
	r.index = 15;
	assert(!hes_ring_advance(&r, &link));
	assert(hes_ring_init(&r, HES_RING_EVENT, 0xff00, 16));
	for (unsigned i = 0; i < 32; ++i) {
		assert(r.index == i % 16u && r.cycle == (i < 16));
		assert(hes_ring_advance(&r, NULL));
	}
	assert(r.index == 0 && r.cycle);
	r.index = UINT32_MAX;
	assert(!hes_ring_advance(&r, NULL));
	r.count = 0;
	assert(!hes_ring_advance(&r, NULL));
}

static void test_ucsi(void)
{
	struct hes_ucsi_status s;
	uint8_t raw[4] = {0, 0, 0x39, 0x40}; /* connected, sourcing, USB, UFP */
	assert(!hes_ucsi_status_decode(NULL, 4, &s));
	assert(!hes_ucsi_status_decode(raw, 4, NULL));
	assert(!hes_ucsi_status_decode(raw, 3, &s));
	assert(hes_ucsi_status_decode(raw, 4, &s));
	assert(s.connected && s.source && s.partner == 2 && s.power_mode == 1);
	assert(s.role == HES_ROLE_HOST);
	raw[2] = 0x2b;
	raw[3] = 0x20;
	assert(hes_ucsi_status_decode(raw, 4, &s));
	assert(s.role == HES_ROLE_DEVICE && !s.source && s.power_mode == 3);
	raw[3] = 0x80;
	assert(hes_ucsi_status_decode(raw, 4, &s) && s.role == HES_ROLE_HOST);
	raw[2] = 0x0b;
	assert(hes_ucsi_status_decode(raw, 4, &s) && s.role == HES_ROLE_NONE);
	raw[2] = 0x23;
	assert(hes_ucsi_status_decode(raw, 4, &s) && !s.connected && s.role == HES_ROLE_NONE);
	raw[2] = 0x2b;
	raw[3] = 0xc0;
	assert(hes_ucsi_status_decode(raw, 4, &s) && s.role == HES_ROLE_NONE);
	raw[3] = 0xe0;
	assert(!hes_ucsi_status_decode(raw, 4, &s));
	raw[2] = 0x2f;
	raw[3] = 0x40;
	assert(!hes_ucsi_status_decode(raw, 4, &s));
}

static void expect_phase(struct hes_typec_state *s, struct hes_typec_sample sample,
                         enum hes_typec_phase phase)
{
	assert(hes_typec_step(s, &sample));
	assert(s->phase == phase);
	assert(s->orientation == ((phase == HES_TC_IDLE || phase == HES_TC_QUIESCE)
	                          ? HES_CC_UNKNOWN : sample.orientation));
}

static void test_typec(void)
{
	struct hes_typec_state state = {0};
	struct hes_typec_sample s = {
		.status = {.role=HES_ROLE_HOST, .connected=true, .source=true,
		           .power_mode=1, .partner=2},
		.fresh=true, .stopped=true, .vbus=HES_VBUS_SAFE0, .orientation=HES_CC1
	};
	assert(!hes_typec_step(NULL, &s));
	expect_phase(&state, s, HES_TC_IDLE); /* no source authorization */
	s.source_authorized = true;
	s.vbus = HES_VBUS_EXTERNAL;
	expect_phase(&state, s, HES_TC_IDLE);
	s.vbus = HES_VBUS_UNKNOWN;
	expect_phase(&state, s, HES_TC_IDLE);
	s.vbus = HES_VBUS_SAFE0;
	s.orientation = HES_CC_UNKNOWN;
	expect_phase(&state, s, HES_TC_IDLE);
	s.orientation = HES_CC1;
	s.fault = true;
	expect_phase(&state, s, HES_TC_IDLE);
	s.fault = false;
	expect_phase(&state, s, HES_TC_REQUEST_SOURCE);
	expect_phase(&state, s, HES_TC_REQUEST_SOURCE);
	s.vbus = HES_VBUS_LOCAL;
	s.stopped = false;
	expect_phase(&state, s, HES_TC_HOST_SOURCE);
	expect_phase(&state, s, HES_TC_HOST_SOURCE);
	s.orientation = HES_CC2;
	expect_phase(&state, s, HES_TC_QUIESCE);
	s.stopped = true;
	expect_phase(&state, s, HES_TC_QUIESCE); /* still sourcing */
	s.vbus = HES_VBUS_SAFE0;
	expect_phase(&state, s, HES_TC_IDLE);
	expect_phase(&state, s, HES_TC_REQUEST_SOURCE);
	s.fresh = false;
	expect_phase(&state, s, HES_TC_QUIESCE);
	expect_phase(&state, s, HES_TC_QUIESCE);
	s.fresh = true;
	expect_phase(&state, s, HES_TC_IDLE);

	s.vbus = HES_VBUS_EXTERNAL;
	s.status.source = false;
	s.source_authorized = false;
	expect_phase(&state, s, HES_TC_IDLE); /* no PD contract */
	s.status.power_mode = 3;
	expect_phase(&state, s, HES_TC_HOST_SINK);
	s.stopped = false;
	s.status.role = HES_ROLE_DEVICE;
	s.status.partner = 1;
	expect_phase(&state, s, HES_TC_QUIESCE);
	expect_phase(&state, s, HES_TC_QUIESCE);
	s.stopped = true;
	expect_phase(&state, s, HES_TC_IDLE);
	expect_phase(&state, s, HES_TC_DEVICE);
	s.status.connected = false;
	expect_phase(&state, s, HES_TC_QUIESCE);
	s.vbus = HES_VBUS_SAFE0;
	expect_phase(&state, s, HES_TC_IDLE);
	assert(!hes_typec_step(&state, NULL) && state.phase == HES_TC_QUIESCE);
	state.phase = 99;
	assert(!hes_typec_step(&state, &s) && state.phase == HES_TC_QUIESCE);

	/* A change in any one of these conditions revokes an active source. */
	s = (struct hes_typec_sample){
		.status = {.role=HES_ROLE_HOST, .connected=true, .source=true,
		           .power_mode=3, .partner=2},
		.fresh=true, .source_authorized=true, .orientation=HES_CC2, .vbus=HES_VBUS_LOCAL
	};
	for (unsigned i = 0; i < 8; ++i) {
		state = (struct hes_typec_state){HES_TC_HOST_SOURCE, HES_CC2};
		struct hes_typec_sample changed = s;
		switch (i) {
		case 0: changed.fresh = false; break;
		case 1: changed.fault = true; break;
		case 2: changed.source_authorized = false; break;
		case 3: changed.vbus = HES_VBUS_SAFE0; break;
		case 4: changed.status.source = false; break;
		case 5: changed.status.connected = false; break;
		case 6: changed.status.partner = 1; break;
		case 7: changed.orientation = HES_CC_UNKNOWN; break;
		}
		expect_phase(&state, changed, HES_TC_QUIESCE);
	}
}

#ifdef HES_TEST_XHCI
#include "HesUsbHostXhci.h"

struct fake_xhci {
	uint32_t regs[0x1100 / 4];
	uint32_t last_portsc_wr;
	uint32_t writes;
};

static uint32_t fake_xhci_r32(void *ctx, uint32_t off)
{
	struct fake_xhci *f = ctx;
	if (off + 4 > sizeof(f->regs) || (off & 3U))
		return UINT32_MAX;
	return f->regs[off / 4];
}

static void fake_xhci_w32(void *ctx, uint32_t off, uint32_t val)
{
	struct fake_xhci *f = ctx;
	if (off + 4 > sizeof(f->regs) || (off & 3U))
		return;
	++f->writes;
	if (off == 0x40U + HES_XHCI_USBCMD) {
		if (val & 2U) {
			/* HCRST clears itself and leaves controller halted. */
			f->regs[off / 4] = val & ~3U;
			f->regs[(0x40U + HES_XHCI_USBSTS) / 4] = 1U;
			return;
		}
		if (val & 1U) {
			f->regs[(0x40U + HES_XHCI_USBSTS) / 4] &= ~1U;
		} else {
			f->regs[(0x40U + HES_XHCI_USBSTS) / 4] |= 1U;
		}
	}
	if (off == 0x40U + HES_XHCI_PORTSC1) {
		f->last_portsc_wr = val;
		f->regs[off / 4] &= ~(val & HES_PORT_CHANGES);
		return;
	}
	f->regs[off / 4] = val;
}

static void test_xhci_driver(void)
{
	assert(hes_usb_host_mode_allowed(0, 0));
	assert(hes_usb_host_mode_allowed(0, 2));
	assert(hes_usb_host_mode_allowed(1, 2));
	assert(hes_usb_host_mode_allowed(2, 0));
	assert(!hes_usb_host_mode_allowed(2, 1));
	assert(!hes_usb_host_mode_allowed(2, 2));

	struct fake_xhci f = {0};
	f.regs[HES_XHCI_CAPLENGTH / 4] = 0x01100040U; /* cap=0x40, hci=1.1 */
	f.regs[HES_XHCI_HCSPARAMS1 / 4] = (2U << 24) | (3U << 8) | 32U; /* 2 ports, 3 intr, 32 slots */
	f.regs[HES_XHCI_HCSPARAMS2 / 4] = 0x11U;
	f.regs[HES_XHCI_HCSPARAMS3 / 4] = 0U;
	f.regs[HES_XHCI_HCCPARAMS1 / 4] = 0x0005U;
	f.regs[HES_XHCI_DBOFF / 4] = 0x1000U;
	f.regs[HES_XHCI_RTSOFF / 4] = 0x800U;
	f.regs[(0x40U + HES_XHCI_USBCMD) / 4] = 1U;
	f.regs[(0x40U + HES_XHCI_USBSTS) / 4] = 0U;
	f.regs[(0x40U + HES_XHCI_PORTSC1) / 4] = HES_PORT_PP | HES_PORT_CCS | HES_PORT_CSC | (4U << 10);

	struct hes_xhci hc = {0};
	const struct hes_xhci_io io = { &f, fake_xhci_r32, fake_xhci_w32, NULL };
	assert(hes_xhci_probe(&hc, &io));
	assert(hc.caps.ports == 2 && hc.caps.slots == 32);
	assert(hes_xhci_halt(&hc, 4));
	assert(hes_xhci_reset(&hc, 4));

	uint32_t raw = 0;
	struct hes_xhci_port p = {0};
	assert(hes_xhci_read_port(&hc, 1, &raw, &p));
	assert(p.connected && p.powered && p.changes == HES_PORT_CSC);
	assert(hes_xhci_ack_port(&hc, 1, HES_PORT_CSC));
	assert((f.last_portsc_wr & HES_PORT_PP) != 0);
	assert((f.last_portsc_wr & HES_PORT_PR) == 0);
	assert((f.last_portsc_wr & HES_PORT_CSC) != 0);

	_Alignas(64) volatile uint32_t ring_mem[64] = {0};
	struct hes_xhci_ring r = {0};
	assert(!hes_xhci_ring_init(&r, HES_RING_PRODUCER, 0x90000000U, ring_mem, sizeof(ring_mem), 4));
	assert(hes_xhci_ring_init(&r, HES_RING_PRODUCER, 0x90000000U, ring_mem, sizeof(ring_mem), 16));
	struct hes_trb noop = { .type = HES_TRB_NOOP_COMMAND };
	assert(hes_xhci_enqueue(&r, &noop));
	assert(r.pending == 1);
	struct hes_trb comp = { .type = HES_TRB_COMMAND_COMPLETION, .parameter = 0x90000000U, .completion = 1 };
	assert(hes_xhci_complete(&r, &comp));
	assert(r.pending == 0);
}
#endif

int main(void)
{
	test_dwc3();
	test_layout();
	test_portsc();
	test_control();
	test_trbs();
	test_rings();
	test_ucsi();
	test_typec();
#ifdef HES_TEST_XHCI
	test_xhci_driver();
#endif
	puts("HesUsbHostProto: all tests passed");
	return 0;
}
