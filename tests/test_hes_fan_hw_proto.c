/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "HesFanHwProto.h"
#include "HesSpmiProto.h"

enum operation { OWNER, READ, WRITE, WRITE16 };
struct event { enum operation op; enum hes_fan_hw_block block; uint8_t reg; uint16_t value; };
struct fake {
	uint8_t regs[HES_FAN_HW_BLOCKS][256];
	uint32_t owners[HES_FAN_HW_BLOCKS];
	struct event trace[512];
	unsigned calls, writes, fail_at, fail_again, fail_from, drop_at, corrupt_at;
	bool failed_write_applies, retain_ctrl_bits;
	uint8_t corrupt_mask;
};

static bool event(struct fake *f, enum operation op, enum hes_fan_hw_block b, uint8_t reg, uint16_t value)
{
	assert(b >= HES_FAN_HW_PWM && b < HES_FAN_HW_BLOCKS);
	assert(f->calls < sizeof(f->trace) / sizeof(f->trace[0]));
	/* Every access stays within the four known peripherals and explicit windows. */
	assert(op == OWNER || reg == 4U || reg == 5U || (reg >= 0x40U && reg <= 0x47U) ||
	       (op == READ && reg == 0x4AU && (b == HES_FAN_HW_POWER_GPIO || b == HES_FAN_HW_PWM_GPIO)));
	assert(op != WRITE || (reg >= 0x40U && reg <= 0x47U));
	assert(op != WRITE16 || (b == HES_FAN_HW_PWM && reg == 0x44U));
	f->trace[f->calls++] = (struct event){ op, b, reg, value };
	return f->calls == f->fail_at || f->calls == f->fail_again ||
	       (f->fail_from && f->calls >= f->fail_from);
}

static int owner(void *ctx, enum hes_fan_hw_block b, uint32_t *out)
{
	struct fake *f = ctx;
	if (event(f, OWNER, b, 0U, 0U)) return HES_SPMI_ETIMEDOUT;
	*out = f->owners[b];
	return 0;
}

static int read8(void *ctx, enum hes_fan_hw_block b, uint8_t reg, uint8_t *out)
{
	struct fake *f = ctx;
	if (event(f, READ, b, reg, 0U)) return HES_SPMI_ETIMEDOUT;
	*out = f->regs[b][reg] ^ (f->calls == f->corrupt_at ? (f->corrupt_mask ? f->corrupt_mask : 1U) : 0U);
	return 0;
}

static int write8(void *ctx, enum hes_fan_hw_block b, uint8_t reg, uint8_t value)
{
	struct fake *f = ctx;
	const bool fail = event(f, WRITE, b, reg, value);
	++f->writes;
	if ((!fail || f->failed_write_applies) && f->calls != f->drop_at)
		f->regs[b][reg] = b == HES_FAN_HW_PWM && reg == 0x47U ? 0U :
		                 (b == HES_FAN_HW_PWM && reg == 0x46U && !f->retain_ctrl_bits ? value & 0xDBU : value);
	return fail ? HES_SPMI_ETIMEDOUT : 0;
}

static int write16le(void *ctx, enum hes_fan_hw_block b, uint8_t reg, uint16_t value)
{
	struct fake *f = ctx;
	const bool fail = event(f, WRITE16, b, reg, value);
	++f->writes;
	if ((!fail || f->failed_write_applies) && f->calls != f->drop_at) {
		f->regs[b][reg] = (uint8_t)value;
		f->regs[b][reg + 1U] = (uint8_t)(value >> 8U);
	}
	return fail ? HES_SPMI_ETIMEDOUT : 0;
}

static struct hes_fan_hw_io io_for(struct fake *f)
{
	return (struct hes_fan_hw_io){ f, owner, read8, write8, write16le };
}

static struct fake inherited(bool running)
{
	struct fake f = { 0 };
	const uint8_t types[] = { 0x13U, 0x10U, 0x10U, 0x10U };
	const uint8_t subs[] = { 0x0BU, 0x13U, 0x15U, 0x12U };
	/* #37 inherited GPIO windows, followed by original-system running state. */
	const uint8_t boot[4][7] = {
		{ 0, 4, 0, 0, 0, 0, 0 }, { 0, 0, 4, 0, 0, 1, 0x80 },
		{ 0, 1, 4, 0, 1, 1, 0x80 }, { 0, 0, 4, 0, 0, 1, 0x80 }
	};
	const uint8_t stock[4][7] = {
		{ 0, 3, 0x22, 0, 40, 0, 0x80 }, { 1, 1, 5, 0, 0x82, 2, 0x80 },
		{ 0, 1, 0, 0, 0, 1, 0x80 }, { 2, 0, 4, 0, 0x80, 1, 0x80 }
	};
	for (unsigned i = 0; i < HES_FAN_HW_BLOCKS; ++i) {
		f.regs[i][4] = types[i]; f.regs[i][5] = subs[i];
		memcpy(f.regs[i] + 0x40U, running ? stock[i] : boot[i], 7U);
	}
	return f;
}

static void reset_trace(struct fake *f)
{
	f->calls = f->writes = f->fail_at = f->fail_again = f->fail_from = 0U;
	f->drop_at = f->corrupt_at = 0U;
	f->failed_write_applies = false;
	f->corrupt_mask = 0U;
}

static void off(const struct fake *f)
{
	assert(f->regs[HES_FAN_HW_POWER_GPIO][0x44] == 0U);
	assert(f->regs[HES_FAN_HW_PWM_GPIO][0x44] == 2U);
	assert((f->regs[HES_FAN_HW_PWM][0x46] & 0xDBU) == 0U);
	assert(f->regs[HES_FAN_HW_PWM][0x43] == 0U);
}

static void recovery_writes(const struct fake *f)
{
	assert(f->calls >= 10U);
	unsigned begin = 0U;
	for (unsigned i = 0U; i + 1U < f->calls; ++i) {
		const struct event *e = &f->trace[i];
		if (e[0].op == WRITE && e[0].block == HES_FAN_HW_POWER_GPIO && e[0].reg == 0x44 && !e[0].value &&
		    e[1].op == WRITE && e[1].block == HES_FAN_HW_PWM_GPIO && e[1].reg == 0x44 && e[1].value == 2U) begin = i + 1U;
	}
	assert(begin);
	unsigned control = 0U, sync = 0U;
	for (unsigned i = begin; i < f->calls; ++i) {
		const struct event *e = &f->trace[i];
		if (e->op == WRITE && e->block == HES_FAN_HW_PWM && e->reg == 0x46U && e->value == 0x24U) control = i;
		if (e->op == WRITE && e->block == HES_FAN_HW_PWM && e->reg == 0x47U && e->value == 1U) sync = i;
	}
	assert(control > begin && sync > control);
	/* Even a failed sync is followed by an attempt to clear the window. */
	assert(f->trace[sync + 1U].op == READ && f->trace[sync + 1U].reg == 0x43U);
	const struct event *end = f->trace + f->calls - 4U;
	for (unsigned i = 0U; i < 4U; ++i) assert(end[i].op == READ);
	assert(end[0].block == HES_FAN_HW_POWER_GPIO && end[1].block == HES_FAN_HW_PWM_GPIO);
	assert(end[2].reg == 0x46U && end[3].reg == 0x43U);
}

static unsigned find_write(const struct fake *f, enum hes_fan_hw_block b, uint8_t reg, uint8_t value)
{
	for (unsigned i = 0; i < f->calls; ++i)
		if (f->trace[i].op == WRITE && f->trace[i].block == b &&
		    f->trace[i].reg == reg && f->trace[i].value == value) return i + 1U;
	assert(false);
	return 0;
}

static void pwm_sequence(const struct fake *f, bool running, uint8_t count)
{
	const struct event expected_on[] = {
		{ WRITE, HES_FAN_HW_PWM, 0x43, 0x20 }, { WRITE, HES_FAN_HW_PWM, 0x41, 3 },
		{ WRITE, HES_FAN_HW_PWM, 0x42, 0x22 }, { WRITE16, HES_FAN_HW_PWM, 0x44, count },
		{ WRITE, HES_FAN_HW_PWM, 0x46, 0xA4 }, { WRITE16, HES_FAN_HW_PWM, 0x44, count },
		{ WRITE, HES_FAN_HW_PWM, 0x47, 1 }, { WRITE, HES_FAN_HW_PWM, 0x43, 0 }
	};
	const struct event expected_off[] = {
		{ WRITE, HES_FAN_HW_PWM, 0x43, 0x20 }, { WRITE, HES_FAN_HW_PWM, 0x46, 0x24 },
		{ WRITE, HES_FAN_HW_PWM, 0x47, 1 }, { WRITE, HES_FAN_HW_PWM, 0x43, 0 }
	};
	const struct event *expected = running ? expected_on : expected_off;
	const unsigned length = running ? 8U : 4U;
	unsigned found = 0U;
	for (unsigned i = 0U; i < f->calls; ++i) {
		const struct event *e = &f->trace[i];
		if (e->block != HES_FAN_HW_PWM || (e->op != WRITE && e->op != WRITE16)) continue;
		assert(found < length);
		assert(e->op == expected[found].op && e->reg == expected[found].reg && e->value == expected[found].value);
		++found;
	}
	assert(found == length);
}

static void test_identity_and_arguments(void)
{
	struct fake f = inherited(false);
	struct hes_fan_hw_io io = io_for(&f);
	struct hes_fan_hw_state s = { 0 };
	struct hes_fan_hw_identity ids[4] = { {0x13, 0x0b, 0}, {0x10, 0x13, 0}, {0x10, 0x15, 0}, {0x10, 0x12, 0} };
	assert(hes_fan_hw_identity_matches(ids));
	assert(!hes_fan_hw_identity_matches(NULL));
	for (unsigned b = 0; b < 4U; ++b) {
		for (unsigned value = 0; value < 256U; ++value) {
			const uint8_t old_type = ids[b].type, old_sub = ids[b].subtype;
			ids[b].type = (uint8_t)value;
			assert(hes_fan_hw_identity_matches(ids) == (value == old_type));
			ids[b].type = old_type; ids[b].subtype = (uint8_t)value;
			assert(hes_fan_hw_identity_matches(ids) == (value == old_sub));
			ids[b].subtype = old_sub;
		}
		ids[b].owner = 1U; assert(!hes_fan_hw_identity_matches(ids)); ids[b].owner = 0U;
		f.owners[b] = 1U;
		assert(hes_fan_hw_candidate_prepare(&io, &s) == HES_SPMI_EACCES && !f.writes);
		f.owners[b] = 0U; reset_trace(&f);
		f.regs[b][5] ^= 1U;
		assert(hes_fan_hw_candidate_prepare(&io, &s) == HES_SPMI_EACCES && !f.writes);
		f.regs[b][5] ^= 1U; reset_trace(&f);
	}
	uint32_t bus, ppid;
	const uint32_t buses[] = { 0, 0, 0, 1 }, ppids[] = { 0x1eb, 0x190, 0x391, 0x792 };
	for (unsigned b = 0; b < 4U; ++b) {
		assert(hes_fan_hw_endpoint((enum hes_fan_hw_block)b, &bus, &ppid));
		assert(bus == buses[b] && ppid == ppids[b]);
	}
	assert(!hes_fan_hw_endpoint(HES_FAN_HW_BLOCKS, &bus, &ppid));
	assert(!hes_fan_hw_endpoint((enum hes_fan_hw_block)-1, &bus, &ppid));
	assert(!hes_fan_hw_endpoint(HES_FAN_HW_PWM, NULL, &ppid));
	uint8_t count;
	for (unsigned pct = 0; pct <= 101U; ++pct) {
		const bool valid = pct == 0U || (pct >= 20U && pct <= 100U);
		assert(hes_fan_hw_candidate_count(pct, &count) == valid);
		if (valid) assert(count == (pct == 100U ? 63U : pct * 64U / 100U));
	}
	assert(hes_fan_hw_candidate_count(63U, &count) && count == 40U);
	assert(!hes_fan_hw_candidate_count(UINT32_MAX, &count));
	assert(!hes_fan_hw_candidate_count(20U, NULL));
	assert(hes_fan_hw_candidate_count(29U, &count) && count == 18U);
	assert(hes_fan_hw_candidate_count(30U, &count) && count == 19U);
	for (unsigned i = 0U; i < 2U; ++i) {
		const enum hes_fan_hw_block b = i ? HES_FAN_HW_PWM_GPIO : HES_FAN_HW_POWER_GPIO;
		f.regs[b][0x4A] = 1U;
		assert(hes_fan_hw_candidate_prepare(&io, &s) == HES_SPMI_EACCES && !f.writes);
		f.regs[b][0x4A] = 0U; reset_trace(&f);
	}
	assert(hes_fan_hw_candidate_prepare(NULL, &s) == HES_SPMI_EINVAL);
	assert(hes_fan_hw_candidate_prepare(&io, NULL) == HES_SPMI_EINVAL);
	assert(hes_fan_hw_candidate_apply(&io, &s, 20U) == HES_SPMI_EACCES);
	assert(!f.writes);
	/* Neither the new identity helper nor host transactions widen the old gate. */
	assert(!hes_pmic_pwm_is_valid(0x13U, 0x0BU));
}

static void test_prepare_and_all_duties(void)
{
	for (unsigned model = 0U; model < 2U; ++model)
	for (unsigned inherited_running = 0; inherited_running < 2U; ++inherited_running) {
		struct fake f = inherited(inherited_running != 0U);
		f.retain_ctrl_bits = model != 0U;
		const struct hes_fan_hw_io io = io_for(&f);
		struct hes_fan_hw_state s;
		assert(!hes_fan_hw_candidate_prepare(&io, &s));
		assert(s.prepared && !s.faulted && s.output == HES_FAN_HW_STOPPED);
		off(&f);
		for (unsigned pct = 20U; pct <= 100U; ++pct) {
			reset_trace(&f);
			assert(!hes_fan_hw_candidate_apply(&io, &s, pct));
			assert(s.output == HES_FAN_HW_RUNNING && s.requested_pct == pct);
			pwm_sequence(&f, true, (uint8_t)(pct == 100U ? 63U : pct * 64U / 100U));
			if (pct == 20U) {
				assert(find_write(&f, HES_FAN_HW_POWER_GPIO, 0x44, 0x80) <
				       find_write(&f, HES_FAN_HW_PWM_GPIO, 0x44, 0x82));
				assert(find_write(&f, HES_FAN_HW_PWM_GPIO, 0x44, 0x82) <
				       find_write(&f, HES_FAN_HW_PWM, 0x43, 0x20));
			} else {
				for (unsigned i = 0U; i < f.calls; ++i)
					assert(f.trace[i].op != WRITE || f.trace[i].block == HES_FAN_HW_PWM);
			}
			assert(find_write(&f, HES_FAN_HW_PWM, 0x43, 0x20) < find_write(&f, HES_FAN_HW_PWM, 0x46, 0xA4));
			assert(find_write(&f, HES_FAN_HW_PWM, 0x47, 1) < find_write(&f, HES_FAN_HW_PWM, 0x43, 0));
			unsigned duty = 0U, enable = find_write(&f, HES_FAN_HW_PWM, 0x46, 0xA4);
			for (unsigned i = 0U; i < f.calls; ++i) if (f.trace[i].op == WRITE16) {
				assert(f.trace[i].value == (pct == 100U ? 63U : pct * 64U / 100U));
				assert(duty == 0U ? i + 1U < enable : i + 1U > enable);
				++duty;
			}
			assert(duty == 2U);
			assert(f.regs[0][0x43] == 0U && f.regs[0][0x47] == 0U);
		}
		reset_trace(&f);
		assert(!hes_fan_hw_candidate_apply(&io, &s, 0U));
		assert(s.output == HES_FAN_HW_STOPPED && !s.requested_pct);
		pwm_sequence(&f, false, 0U);
		assert(f.writes == 6U); /* GPIOs, glitch bracket, control, sync; retain duty. */
		assert(f.regs[0][0x44] == 63U);
		off(&f);
		reset_trace(&f);
		assert(!hes_fan_hw_candidate_apply(&io, &s, 0U) && f.writes == 4U);
		pwm_sequence(&f, false, 0U);
		reset_trace(&f);
		assert(hes_fan_hw_candidate_apply(&io, &s, 19U) == HES_SPMI_EINVAL && !f.calls);
		assert(hes_fan_hw_candidate_apply(&io, &s, UINT32_MAX) == HES_SPMI_EINVAL && !f.calls);
	}
}

static void test_every_io_failure(void)
{
	unsigned cases = 0;
	for (unsigned model = 0U; model < 2U; ++model)
	for (unsigned phase = 0; phase < 4U; ++phase) {
		struct fake base = inherited(true);
		base.retain_ctrl_bits = model != 0U;
		const struct hes_fan_hw_io base_io = io_for(&base);
		struct hes_fan_hw_state initial = { 0 }, success;
		if (phase) assert(!hes_fan_hw_candidate_prepare(&base_io, &initial));
		if (phase >= 2U) assert(!hes_fan_hw_candidate_apply(&base_io, &initial, 63U));
		reset_trace(&base);
		struct fake reference = base;
		const struct hes_fan_hw_io ref_io = io_for(&reference);
		success = initial;
		const uint32_t pct = phase == 2U ? 0U : (phase == 3U ? 80U : 63U);
		assert(!(phase ? hes_fan_hw_candidate_apply(&ref_io, &success, pct) :
		                  hes_fan_hw_candidate_prepare(&ref_io, &success)));
		for (unsigned fail = 1U; fail <= reference.calls; ++fail) {
			for (unsigned applied = 0; applied < 2U; ++applied) {
				struct fake f = base;
				const struct hes_fan_hw_io io = io_for(&f);
				struct hes_fan_hw_state s = initial;
				f.fail_at = fail; f.failed_write_applies = applied != 0U;
				const int rc = phase ? hes_fan_hw_candidate_apply(&io, &s, pct) :
				                       hes_fan_hw_candidate_prepare(&io, &s);
				assert(rc == HES_SPMI_ETIMEDOUT && s.error == rc && s.faulted && !s.prepared);
				if (fail <= 14U) {
					assert(!f.writes && s.output == HES_FAN_HW_UNKNOWN);
				} else {
					recovery_writes(&f); off(&f);
					assert(s.output == HES_FAN_HW_STOPPED && !s.recovery_error);
				}
				reset_trace(&f);
				assert(hes_fan_hw_candidate_apply(&io, &s, 63U) == HES_SPMI_EACCES && !f.calls);
				assert(!hes_fan_hw_candidate_prepare(&io, &s));
				assert(s.prepared && !s.faulted && !s.error && !s.recovery_error);
				++cases;
			}
		}
	}
	printf("fan candidate: %u injected I/O failure cases passed\n", cases);
}

static void test_readback_and_failed_recovery(void)
{
	struct fake base = inherited(false);
	const struct hes_fan_hw_io base_io = io_for(&base);
	struct hes_fan_hw_state initial;
	assert(!hes_fan_hw_candidate_prepare(&base_io, &initial));
	reset_trace(&base);
	struct fake reference = base;
	const struct hes_fan_hw_io ref_io = io_for(&reference);
	struct hes_fan_hw_state success = initial;
	assert(!hes_fan_hw_candidate_apply(&ref_io, &success, 63U));
	const unsigned power = find_write(&reference, HES_FAN_HW_POWER_GPIO, 0x44, 0x80);
	for (unsigned mode = 0; mode < 3U; ++mode) {
		struct fake f = base;
		const struct hes_fan_hw_io io = io_for(&f);
		struct hes_fan_hw_state s = initial;
		if (mode == 0U) f.drop_at = power;
		if (mode == 1U) f.corrupt_at = power + 1U;
		if (mode == 2U) f.fail_from = power;
		assert(hes_fan_hw_candidate_apply(&io, &s, 63U) != 0);
		recovery_writes(&f);
		assert(s.faulted && !s.prepared);
		if (mode < 2U) {
			off(&f); assert(!s.recovery_error && s.output == HES_FAN_HW_STOPPED);
		} else {
			assert(s.error == HES_SPMI_ETIMEDOUT && s.recovery_error == HES_SPMI_ETIMEDOUT);
			assert(s.output == HES_FAN_HW_UNKNOWN);
		}
	}
	/* A repeated duty still verifies hardware, including the FG configuration. */
	struct fake f = reference;
	reset_trace(&f);
	f.regs[HES_FAN_HW_FG_GPIO][0x42] = 4U;
	struct hes_fan_hw_io io = io_for(&f);
	struct hes_fan_hw_state s = success;
	assert(hes_fan_hw_candidate_apply(&io, &s, 63U) == HES_SPMI_EIO);
	recovery_writes(&f); off(&f);
	assert(s.faulted && s.output == HES_FAN_HW_STOPPED);
	reset_trace(&f);
	s = success; f.regs[HES_FAN_HW_PWM][5] = 0x0cU;
	assert(hes_fan_hw_candidate_apply(&io, &s, 0U) == HES_SPMI_EACCES && !f.writes);
	assert(s.output == HES_FAN_HW_UNKNOWN);
}

static void test_recovery_failures_and_enable_readback(void)
{
	unsigned cases = 0U;
	for (unsigned model = 0U; model < 2U; ++model) {
		struct fake base = inherited(false);
		base.retain_ctrl_bits = model != 0U;
		const struct hes_fan_hw_io base_io = io_for(&base);
		struct hes_fan_hw_state initial;
		assert(!hes_fan_hw_candidate_prepare(&base_io, &initial));
		reset_trace(&base);
		struct fake reference = base;
		struct hes_fan_hw_io ref_io = io_for(&reference);
		struct hes_fan_hw_state s = initial;
		assert(!hes_fan_hw_candidate_apply(&ref_io, &s, 63U));
		const unsigned enable = find_write(&reference, HES_FAN_HW_PWM, 0x46U, 0xA4U);
		/* Non-retained control bits are ignored; every other bit is checked. */
		for (unsigned bit = 0U; bit < 8U; ++bit) {
			struct fake f = base;
			struct hes_fan_hw_io io = io_for(&f);
			s = initial; f.corrupt_at = enable + 1U; f.corrupt_mask = (uint8_t)(1U << bit);
			const int rc = hes_fan_hw_candidate_apply(&io, &s, 63U);
			if (bit == 2U || bit == 5U) assert(!rc && s.output == HES_FAN_HW_RUNNING);
			else { assert(rc == HES_SPMI_EIO && s.faulted); recovery_writes(&f); off(&f); }
		}
		const unsigned clock = find_write(&reference, HES_FAN_HW_PWM, 0x41U, 3U);
		reference = base; s = initial; reference.fail_at = clock;
		assert(hes_fan_hw_candidate_apply(&ref_io, &s, 63U) == HES_SPMI_ETIMEDOUT);
		const unsigned end = reference.calls;
		for (unsigned fail = clock + 1U; fail <= end; ++fail)
		for (unsigned applied = 0U; applied < 2U; ++applied) {
			struct fake f = base;
			struct hes_fan_hw_io io = io_for(&f);
			s = initial; f.fail_at = clock; f.fail_again = fail; f.failed_write_applies = applied != 0U;
			assert(hes_fan_hw_candidate_apply(&io, &s, 63U) == HES_SPMI_ETIMEDOUT);
			assert(s.error == HES_SPMI_ETIMEDOUT && s.recovery_error == HES_SPMI_ETIMEDOUT);
			assert(s.faulted && !s.prepared && !s.requested_pct);
			recovery_writes(&f);
			const bool confirmed = f.regs[HES_FAN_HW_POWER_GPIO][0x44U] == 0U &&
			                       f.regs[HES_FAN_HW_PWM_GPIO][0x44U] == 2U &&
			                       (f.regs[HES_FAN_HW_PWM][0x46U] & 0xDBU) == 0U &&
			                       f.regs[HES_FAN_HW_PWM][0x43U] == 0U && fail <= f.calls - 4U;
			assert(s.output == (confirmed ? HES_FAN_HW_STOPPED : HES_FAN_HW_UNKNOWN));
			++cases;
		}
	}
	printf("fan candidate: %u secondary recovery I/O failure cases passed\n", cases);
}

int main(void)
{
	test_identity_and_arguments();
	test_prepare_and_all_duties();
	test_every_io_failure();
	test_readback_and_failed_recovery();
	test_recovery_failures_and_enable_readback();
	puts("test_hes_fan_hw_proto: all tests passed (simulation only)");
	return 0;
}
