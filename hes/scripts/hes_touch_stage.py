"""FB milestones from HesTouchBoard.cpp and DF/DC wire order from HesTouchPath.h."""

TOUCH_PATH = ('touch_bad_points', 'touch_unconfirmed', 'touch_guarded', 'touch_noise',
              'touch_paced', 'touch_notify', 'touch_unacked')
TOUCH_LIVE = ('touch_loops', 'touch_probes', 'touch_spi_errors', 'touch_frames',
              'touch_failures', 'touch_send_begin', 'touch_send_end')
# D5 counts matrices, except quiet_resets which counts discarded profiles.
TOUCH_QUIET = ('quiet_training', 'quiet_evaluated', 'quiet_raw_seed', 'quiet_cleared',
               'quiet_positive', 'quiet_negative', 'quiet_resets')
TOUCH_STABILITY = ('stable_scans', 'stable_churn', 'stable_strict', 'stable_enter',
                   'stable_postponed', 'stable_admitted', 'stable_interrupted')
HID_QUEUE = ('hid_sample', 'hid_status', 'hid_attempts', 'hid_drops',
             'hid_head', 'hid_tail', 'hid_notifications')
QUEUE_STATES = ('waiting', 'no-sink', 'no-service', 'closed', 'no-open-client',
                'ambiguous', 'unstable', 'no-debug', 'no-queue', 'ready', 'worker-failed')


def queue_state(packet):
    """Only compare two ready samples with the same nonzero generation."""
    sample, status, attempts, drops, head, tail, notifications = (packet[k] for k in HID_QUEUE)
    state = status & 255
    if not state:
        return None if any((sample, status, attempts, drops, head, tail, notifications)) else 'waiting'
    if state >= len(QUEUE_STATES) or not status >> 8 or not sample or drops > attempts:
        return None
    if QUEUE_STATES[state] != 'ready' and any((attempts, drops, head, tail, notifications)):
        return None
    return QUEUE_STATES[state]

STAGES = (
    ('off', '未编入驱动'),
    ('linked', '驱动已编入，尚未请求启动'),
    ('starting', '请求启动工作线程'),
    ('wait-desktop', '等待桌面和显示就绪'),
    ('wait-submit', '等待桌面提交'),
    ('hid-init', '开始初始化 HID'),
    ('controller-init', '开始初始化控制器'),
    ('reading', '已进入读帧循环'),
    ('first-frame', '已收到有效帧'),
    ('baseline', '已建立基线'),
)


def stage_name(value, *, chinese=False):
    if type(value) is not int or not 0 <= value <= 255:
        return None
    index, stopped = value & 0x7f, value & 0x80
    if index >= len(STAGES) or (stopped and index < 2):
        return None
    name, text = STAGES[index]
    if chinese:
        return text + ('，工作线程未能启动或已退出' if stopped else '')
    return name + ('/stopped' if stopped else '')
