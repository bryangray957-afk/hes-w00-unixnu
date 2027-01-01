"""E1 wire order for CanoeLatency::snapshot. Values are independently sampled."""

CQ_MODES = (1, 2, 3)  # measure, raw counter, scheduler-aware
CQ_WAIT = ('cq_mode', 'cq_hz', 'cq_timed', 'cq_requested_us', 'cq_elapsed_us',
           'cq_ge44', 'cq_fallbacks')
