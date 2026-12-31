/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Clean-room UCSI 1.2/2.0 client state machine over Qualcomm PMIC GLINK.
 */
#include "HesUcsiProto.h"
#include <string.h>

#define OFF_VERSION         0u
#define OFF_CCI             4u
#define OFF_CONTROL         8u
#define OFF_MESSAGE_IN      16u

#define CCI_NOT_SUPPORTED   (1u << 25)
#define CCI_CANCEL_COMPLETE (1u << 26)
#define CCI_RESET_COMPLETE  (1u << 27)
#define CCI_BUSY            (1u << 28)
#define CCI_ACK_COMPLETE    (1u << 29)
#define CCI_ERROR           (1u << 30)
#define CCI_CMD_COMPLETE    (1u << 31)
#define CCI_CONN_CHANGE(c)  ((uint8_t)((c) & 0x7fu))

#define CMD_PPM_RESET       0x01ull
#define CMD_CANCEL          0x02ull
#define CMD_ACK_CC          (0x04ull | (1ull << 17))
#define CMD_ACK_CI          (0x04ull | (1ull << 16))
#define CMD_CLEAR_RESET     0x05ull
#define CMD_SET_NTFY_MIN    (0x05ull | (1ull << 16) | (1ull << 31))
#define CMD_GET_CAP         0x06ull
#define CMD_GET_CONN_CAP    0x07ull
#define CMD_SET_UOR_HOST    (0x09ull | (1ull << 16) | (1ull << 23) | (1ull << 25))
#define CMD_GET_CONN_STATUS 0x12ull
#define CMD_GET_ERR_STATUS  0x13ull

#define CAP_ALTMODE_DETAILS (1u << 2)
#define CAP_PDO_DETAILS     (1u << 3)
#define CAP_EXT_SUPPLY      (1u << 5)
#define CAP_PD_RESET        (1u << 7)
#define CAP_ATTN_VDO        (1u << 9)
#define CAP_FW_UPDATE       (1u << 10)
#define CAP_SECURITY_REQ    (1u << 11)
#define CAP_RETIMER_MODE    (1u << 12)

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xffu);
	p[1] = (uint8_t)((v >> 8) & 0xffu);
	p[2] = (uint8_t)((v >> 16) & 0xffu);
	p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint64_t supported_ntfy(uint32_t version, uint16_t features)
{
	uint64_t mask = 0xdbe70000ull;
	if (features != 0u) {
		if (!(features & CAP_ALTMODE_DETAILS))
			mask &= ~(1ull << 24);
		if (!(features & CAP_PDO_DETAILS))
			mask &= ~((1ull << 22) | (1ull << 21));
		if (!(features & CAP_EXT_SUPPLY))
			mask &= ~(1ull << 17);
		if (!(features & CAP_PD_RESET))
			mask &= ~(1ull << 23);
	}
	if (version > 0x0120u) {
		mask |= (1ull << 32);
		if (features & CAP_ATTN_VDO)
			mask |= (1ull << 19);
		if (features & CAP_FW_UPDATE)
			mask |= (1ull << 20);
		if (features & CAP_SECURITY_REQ)
			mask |= (1ull << 26);
		if (features & CAP_RETIMER_MODE)
			mask |= (1ull << 29);
	}
	return mask;
}

static size_t emit_read(struct hes_ucsi_client *u, uint8_t *out, size_t cap)
{
	if (!out || cap < 12u)
		return 0u;
	put32(out, HES_UCSI_OWNER);
	put32(out + 4, 1u);
	put32(out + 8, HES_UCSI_OP_READ);
	u->awaiting_rx = true;
	u->wait_ticks = 0u;
	return 12u;
}

static size_t emit_cmd(struct hes_ucsi_client *u, enum hes_ucsi_state next,
                       uint64_t control, uint8_t *out, size_t cap)
{
	const uint32_t buf_bytes = u->buffer_bytes ? u->buffer_bytes : HES_UCSI_V1_BUF;
	const size_t total = 12u + buf_bytes + 4u;
	if (!out || cap < total || buf_bytes > HES_UCSI_V2_BUF)
		return 0u;
	memset(out, 0, total);
	put32(out, HES_UCSI_OWNER);
	put32(out + 4, 1u);
	put32(out + 8, HES_UCSI_OP_WRITE);
	put32(out + 12u + OFF_CONTROL, (uint32_t)(control & 0xffffffffull));
	put32(out + 12u + OFF_CONTROL + 4u, (uint32_t)(control >> 32));
	u->state = next;
	u->awaiting_rx = true;
	u->wait_ticks = 0u;
	u->busy_ticks = 0u;
	u->cmd_had_error = false;
	u->cmd_need_err = false;
	return total;
}

static size_t emit_ack_cc(struct hes_ucsi_client *u, enum hes_ucsi_state ack_state,
                          uint32_t cci, uint8_t *out, size_t cap)
{
	const bool had_err = (cci & (CCI_ERROR | CCI_NOT_SUPPORTED)) != 0u;
	const bool need_err = (cci & CCI_ERROR) != 0u && !(cci & CCI_NOT_SUPPORTED);
	const size_t n = emit_cmd(u, ack_state, CMD_ACK_CC, out, cap);
	if (n) {
		u->cmd_had_error = had_err;
		u->cmd_need_err = need_err;
		if (had_err)
			++u->errors;
	}
	return n;
}

static size_t emit_err_status(struct hes_ucsi_client *u, enum hes_ucsi_state resume,
                              uint8_t *out, size_t cap)
{
	u->err_resume = resume;
	return emit_cmd(u, HES_UCSI_GET_ERR_STATUS, CMD_GET_ERR_STATUS, out, cap);
}

static void record_status(struct hes_ucsi_client *u, uint8_t conn, const uint8_t *msg_in)
{
	if (conn < 1u || conn > HES_UCSI_MAX_CONNS)
		return;
	struct hes_ucsi_status decoded;
	if (!hes_ucsi_status_decode(msg_in, 4u, &decoded))
		return;
	const uint32_t raw = get32(msg_in);
	const bool connect_chg = (raw & (1u << 14)) != 0u;
	struct hes_ucsi_conn *c = &u->conns[conn];
	if (!c->valid || c->decoded.connected != decoded.connected ||
	    c->decoded.role != decoded.role || connect_chg) {
		++u->connection_generation;
		if (!decoded.connected) {
			u->host_role_requested = false;
			u->host_role_error = false;
		}
	}
	c->valid = true;
	c->raw_status = raw;
	c->decoded = decoded;
}

static size_t advance_after_error(struct hes_ucsi_client *u, enum hes_ucsi_state failed_state,
                                  uint8_t *out, size_t cap)
{
	switch (failed_state) {
	case HES_UCSI_ENABLE_MIN:
	case HES_UCSI_GET_CAP:
	case HES_UCSI_ENABLE_FULL:
		u->state = HES_UCSI_FAILED;
		u->ready = false;
		return 0u;
	case HES_UCSI_GET_CONN_CAP:
		return emit_cmd(u, HES_UCSI_GET_INIT_STATUS,
		                CMD_GET_CONN_STATUS | ((uint64_t)u->init_conn << 16), out, cap);
	case HES_UCSI_GET_INIT_STATUS:
		if (u->init_conn < u->num_connectors) {
			++u->init_conn;
			return emit_cmd(u, HES_UCSI_GET_CONN_CAP,
			                CMD_GET_CONN_CAP | ((uint64_t)u->init_conn << 16), out, cap);
		}
		return emit_cmd(u, HES_UCSI_ENABLE_FULL,
		                0x05ull | supported_ntfy(u->version, u->features), out, cap);
	case HES_UCSI_ASK_STATUS:
		if (u->change_read || u->change_pending) {
			u->change_pending = false;
			u->change_read = false;
			++u->changes;
			return emit_cmd(u, HES_UCSI_ACK_CHANGE, CMD_ACK_CI, out, cap);
		}
		u->state = HES_UCSI_READY;
		return 0u;
	case HES_UCSI_SET_UOR_HOST:
		u->host_role_error = true;
		u->state = HES_UCSI_READY;
		return 0u;
	default:
		u->state = HES_UCSI_READY;
		return 0u;
	}
}

static size_t maybe_continue_ready(struct hes_ucsi_client *u, uint32_t cci,
                                   uint8_t *out, size_t cap)
{
	const uint8_t chg = CCI_CONN_CHANGE(cci);
	if (chg >= 1u && chg <= u->num_connectors) {
		u->change_conn = chg;
		u->change_pending = true;
	}
	if (u->change_pending) {
		const uint8_t conn = u->change_conn ? u->change_conn : 1u;
		u->change_pending = false;
		u->change_read = true;
		return emit_cmd(u, HES_UCSI_ASK_STATUS,
		                CMD_GET_CONN_STATUS | ((uint64_t)conn << 16), out, cap);
	}
	if (u->host_role_pending && !u->host_role_requested) {
		u->host_role_pending = false;
		u->host_role_requested = true;
		return emit_cmd(u, HES_UCSI_SET_UOR_HOST, CMD_SET_UOR_HOST, out, cap);
	}
	u->state = HES_UCSI_READY;
	return 0u;
}

size_t hes_ucsi_init(struct hes_ucsi_client *u, uint8_t *tx_out, size_t tx_cap)
{
	if (!u || !tx_out || tx_cap < 12u)
		return 0u;
	memset(u, 0, sizeof(*u));
	u->num_connectors = 1u;
	u->init_conn = 1u;
	u->change_conn = 1u;
	u->state = HES_UCSI_FIRST_READ;
	return emit_read(u, tx_out, tx_cap);
}

bool hes_ucsi_request_host_role(struct hes_ucsi_client *u)
{
	if (!u || u->state == HES_UCSI_FAILED || u->host_role_requested)
		return false;
	u->host_role_pending = true;
	return true;
}

bool hes_ucsi_needs_fast_poll(const struct hes_ucsi_client *u)
{
	if (!u)
		return false;
	return u->awaiting_rx || u->notify_pending || u->change_pending ||
	       u->host_role_pending ||
	       (u->state != HES_UCSI_IDLE && u->state != HES_UCSI_READY && u->state != HES_UCSI_FAILED);
}

static size_t handle_busy(struct hes_ucsi_client *u, uint8_t *tx_out, size_t tx_cap)
{
	if (++u->busy_ticks < HES_UCSI_BUSY_GRACE) {
		/* Stay in current state waiting for PPM to finish. */
		u->awaiting_rx = false;
		return 0u;
	}
	if (u->recoveries >= HES_UCSI_MAX_RECOVER) {
		u->state = HES_UCSI_FAILED;
		u->ready = false;
		return 0u;
	}
	++u->recoveries;
	u->cancel_next = u->state;
	return emit_cmd(u, HES_UCSI_CANCEL, CMD_CANCEL, tx_out, tx_cap);
}

size_t hes_ucsi_on_rx(struct hes_ucsi_client *u, const uint8_t *rx, size_t rx_len,
                      uint8_t *tx_out, size_t tx_cap)
{
	if (!u || !rx || rx_len < 12u || !tx_out)
		return 0u;
	if (get32(rx) != HES_UCSI_OWNER)
		return 0u;
	const uint32_t op = get32(rx + 8);
	if (op == HES_UCSI_OP_NOTIFY) {
		if (u->awaiting_rx || (u->state != HES_UCSI_READY && u->state != HES_UCSI_FAILED)) {
			u->notify_pending = true;
			return 0u;
		}
		if (u->state == HES_UCSI_READY) {
			u->state = HES_UCSI_IND_READ;
			return emit_read(u, tx_out, tx_cap);
		}
		return 0u;
	}
	if (op != HES_UCSI_OP_READ && op != HES_UCSI_OP_WRITE)
		return 0u;
	if (!u->awaiting_rx)
		return 0u;
	u->awaiting_rx = false;
	u->retries = 0u;

	if (op == HES_UCSI_OP_WRITE) {
		/* Write acknowledgement only: read the updated CCI/MESSAGE_IN buffer next. */
		return emit_read(u, tx_out, tx_cap);
	}

	const size_t min_read = 12u + HES_UCSI_V1_BUF;
	if (rx_len < min_read)
		return 0u;
	const uint8_t *buf = rx + 12u;
	const size_t buf_len = rx_len - 12u;
	if (u->buffer_bytes == 0u) {
		u->buffer_bytes = (buf_len >= HES_UCSI_V2_BUF) ? HES_UCSI_V2_BUF : HES_UCSI_V1_BUF;
	}
	const uint32_t cci = get32(buf + OFF_CCI);
	const uint8_t *msg_in = buf + OFF_MESSAGE_IN;
	u->last_cci = cci;

	if (u->state == HES_UCSI_FIRST_READ) {
		u->version = get16(buf + OFF_VERSION);
		if (cci & CCI_RESET_COMPLETE)
			return emit_cmd(u, HES_UCSI_CLEAR_RESET, CMD_CLEAR_RESET, tx_out, tx_cap);
		if (cci & CCI_CMD_COMPLETE)
			return emit_ack_cc(u, HES_UCSI_ACK_STALE_CC, cci, tx_out, tx_cap);
		return emit_cmd(u, HES_UCSI_RESET, CMD_PPM_RESET, tx_out, tx_cap);
	}

	if (u->state == HES_UCSI_CLEAR_RESET) {
		return emit_cmd(u, HES_UCSI_RESET, CMD_PPM_RESET, tx_out, tx_cap);
	}

	if (u->state == HES_UCSI_RESET) {
		if (!(cci & CCI_RESET_COMPLETE))
			return 0u; /* caller tick will re-read */
		return emit_cmd(u, HES_UCSI_ENABLE_MIN, CMD_SET_NTFY_MIN, tx_out, tx_cap);
	}

	if (u->state == HES_UCSI_POST_READ) {
		u->ready = true;
		return maybe_continue_ready(u, cci, tx_out, tx_cap);
	}

	if (u->state == HES_UCSI_IND_READ) {
		const uint8_t chg = CCI_CONN_CHANGE(cci);
		if (chg >= 1u && chg <= u->num_connectors) {
			u->change_conn = chg;
			u->change_pending = true;
		}
		if (cci & CCI_CMD_COMPLETE)
			return emit_ack_cc(u, HES_UCSI_ACK_STALE_CC, cci, tx_out, tx_cap);
		return maybe_continue_ready(u, cci, tx_out, tx_cap);
	}

	if (u->state == HES_UCSI_CANCEL) {
		if (!(cci & CCI_CANCEL_COMPLETE))
			return handle_busy(u, tx_out, tx_cap);
		return emit_ack_cc(u, HES_UCSI_ACK_CANCEL, cci, tx_out, tx_cap);
	}

	/* Handle unexpected CCI_BUSY on ordinary commands. */
	if (cci & CCI_BUSY)
		return handle_busy(u, tx_out, tx_cap);

	switch (u->state) {
	case HES_UCSI_ENABLE_MIN:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		return emit_ack_cc(u, HES_UCSI_ACK_ENABLE_MIN, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_ENABLE_MIN:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (u->cmd_had_error)
			return advance_after_error(u, HES_UCSI_ENABLE_MIN, tx_out, tx_cap);
		return emit_cmd(u, HES_UCSI_GET_CAP, CMD_GET_CAP, tx_out, tx_cap);
	case HES_UCSI_GET_CAP:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		if (!(cci & (CCI_ERROR | CCI_NOT_SUPPORTED))) {
			u->features = get16(msg_in);
			const uint8_t nconn = msg_in[4] & 0x7fu;
			if (nconn >= 1u && nconn <= HES_UCSI_MAX_CONNS)
				u->num_connectors = nconn;
			else
				u->num_connectors = 1u;
		}
		return emit_ack_cc(u, HES_UCSI_ACK_GET_CAP, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_GET_CAP:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (u->cmd_had_error)
			return advance_after_error(u, HES_UCSI_GET_CAP, tx_out, tx_cap);
		u->init_conn = 1u;
		return emit_cmd(u, HES_UCSI_GET_CONN_CAP,
		                CMD_GET_CONN_CAP | ((uint64_t)u->init_conn << 16), tx_out, tx_cap);
	case HES_UCSI_GET_CONN_CAP:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		return emit_ack_cc(u, HES_UCSI_ACK_GET_CONN_CAP, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_GET_CONN_CAP:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (u->cmd_need_err)
			return emit_err_status(u, HES_UCSI_GET_CONN_CAP, tx_out, tx_cap);
		return emit_cmd(u, HES_UCSI_GET_INIT_STATUS,
		                CMD_GET_CONN_STATUS | ((uint64_t)u->init_conn << 16), tx_out, tx_cap);
	case HES_UCSI_GET_INIT_STATUS:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		if (!(cci & (CCI_ERROR | CCI_NOT_SUPPORTED)))
			record_status(u, u->init_conn, msg_in);
		return emit_ack_cc(u, HES_UCSI_ACK_INIT_STATUS, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_INIT_STATUS:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (u->cmd_need_err)
			return emit_err_status(u, HES_UCSI_GET_INIT_STATUS, tx_out, tx_cap);
		if (u->init_conn < u->num_connectors) {
			++u->init_conn;
			return emit_cmd(u, HES_UCSI_GET_CONN_CAP,
			                CMD_GET_CONN_CAP | ((uint64_t)u->init_conn << 16), tx_out, tx_cap);
		}
		return emit_cmd(u, HES_UCSI_ENABLE_FULL,
		                0x05ull | supported_ntfy(u->version, u->features), tx_out, tx_cap);
	case HES_UCSI_ENABLE_FULL:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		return emit_ack_cc(u, HES_UCSI_ACK_ENABLE_FULL, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_ENABLE_FULL:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (u->cmd_had_error)
			return advance_after_error(u, HES_UCSI_ENABLE_FULL, tx_out, tx_cap);
		u->state = HES_UCSI_POST_READ;
		return emit_read(u, tx_out, tx_cap);
	case HES_UCSI_ACK_STALE_CC:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (!u->ready)
			return emit_cmd(u, HES_UCSI_RESET, CMD_PPM_RESET, tx_out, tx_cap);
		return maybe_continue_ready(u, cci, tx_out, tx_cap);
	case HES_UCSI_ASK_STATUS:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		if (!(cci & (CCI_ERROR | CCI_NOT_SUPPORTED)))
			record_status(u, u->change_conn ? u->change_conn : 1u, msg_in);
		return emit_ack_cc(u, HES_UCSI_ACK_STATUS, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_STATUS:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (u->cmd_need_err)
			return emit_err_status(u, HES_UCSI_ASK_STATUS, tx_out, tx_cap);
		u->change_read = false;
		++u->changes;
		return emit_cmd(u, HES_UCSI_ACK_CHANGE, CMD_ACK_CI, tx_out, tx_cap);
	case HES_UCSI_ACK_CHANGE:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		return maybe_continue_ready(u, cci, tx_out, tx_cap);
	case HES_UCSI_SET_UOR_HOST:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		return emit_ack_cc(u, HES_UCSI_ACK_UOR_HOST, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_UOR_HOST:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		if (u->cmd_need_err)
			return emit_err_status(u, HES_UCSI_SET_UOR_HOST, tx_out, tx_cap);
		if (u->cmd_had_error)
			u->host_role_error = true;
		return maybe_continue_ready(u, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_CANCEL:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		return advance_after_error(u, u->cancel_next, tx_out, tx_cap);
	case HES_UCSI_GET_ERR_STATUS:
		if (!(cci & CCI_CMD_COMPLETE))
			return 0u;
		if (!(cci & (CCI_ERROR | CCI_NOT_SUPPORTED)))
			u->last_error = get16(msg_in);
		return emit_ack_cc(u, HES_UCSI_ACK_ERR_STATUS, cci, tx_out, tx_cap);
	case HES_UCSI_ACK_ERR_STATUS:
		if (!(cci & CCI_ACK_COMPLETE))
			return 0u;
		return advance_after_error(u, u->err_resume, tx_out, tx_cap);
	default:
		return 0u;
	}
}

size_t hes_ucsi_on_tick(struct hes_ucsi_client *u, uint8_t *tx_out, size_t tx_cap)
{
	if (!u || !tx_out || u->state == HES_UCSI_IDLE || u->state == HES_UCSI_FAILED)
		return 0u;
	if (!u->awaiting_rx) {
		if (u->state == HES_UCSI_READY) {
			if (u->notify_pending) {
				u->notify_pending = false;
				u->state = HES_UCSI_IND_READ;
				return emit_read(u, tx_out, tx_cap);
			}
			if (u->change_pending || (u->host_role_pending && !u->host_role_requested))
				return maybe_continue_ready(u, 0u, tx_out, tx_cap);
			return 0u;
		}
		if (u->busy_ticks > 0u)
			return emit_read(u, tx_out, tx_cap);
		return 0u;
	}
	if (++u->wait_ticks < HES_UCSI_TIMEOUT_TICKS)
		return 0u;
	if (++u->retries <= HES_UCSI_MAX_RECOVER)
		return emit_read(u, tx_out, tx_cap);
	u->state = HES_UCSI_FAILED;
	u->ready = false;
	return 0u;
}
