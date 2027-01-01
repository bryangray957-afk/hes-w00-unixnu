"""Bind Baldur's MEMLAT protocol and dual-cluster CPU policy to HES-W00."""
from pathlib import Path
import hashlib
import re
import subprocess

ROOT = Path(__file__).resolve().parents[2]
IPC = ROOT / 'UniXNU-baldur/package/BaldurPlatformIpc'
DTB = ROOT / 'private/live.dtb'
# UniXNU-baldur 1e6e12ea9a7d23b1be211c584243c379f7227b6f, BSD-2-Clause-Patent.
DIGESTS = {
    'BaldurScmiMemlatProto.c': 'a8b1aabf05b791603dda5c4902b7a52558600386beecaefc59ad7d7a9155b775',
    'BaldurScmiMemlatProto.h': '0f790804f39da4de06a9ef8bd443299f330556311a0a522355057de5c5ae9fda',
    'BaldurScmiMemlat.cpp': '448b6dccef743b63e3ab12e66486ee36e15759b65e43e74a2c78951c07ad0335',
    'BaldurScmiCpufreqProto.h': '5f53c292c3f1e4b8e791434ca397ad573ef9b99bc8469451d9027e8110ce69f6',
    'BaldurScmiCpufreqProto.c': 'f772ab5092fdf942b810e5a4cbd5c1de23054477f9656091fcf056eb6a56eb13',
    'BaldurCpuIdle.c': '6111cddf59ba897098e9d5153034397df9dd55a712849f8db64921cc2eb37492',
}
SOURCES = [Path(__file__).resolve(), *(IPC / name for name in DIGESTS)]


def require(ok, field):
    if not ok:
        raise ValueError('HES Baldur platform mismatch in ' + field)


def query(*args):
    return subprocess.check_output(['fdtget', *args[:1], DTB, *args[1:]], text=True).strip()


def cells(node, key):
    return list(map(int, query('-tu', node, key).split()))


def verify(protocol):
    require(query('-ts', '/rootparam', 'qcom,product_name') == 'HES-W00', 'model')
    cp = '/soc/qcom,cpucp@0x18830000'
    sram = '/soc/cpucp-sram@0x1d838000'
    scmi = '/soc/qcom,cpucp-scmi'
    require(query('-ts', cp, 'compatible') == 'qcom,cpucp-v2' and
            cells(cp, 'reg')[:4] == [0, 0x18830000, 0, 0x300] and
            query('-ts', cp, 'reg-names').split() == ['tx', 'rx'], cp)
    require(cells(sram, 'reg') == [0, 0x1d838000, 0, 0x400] and
            cells(sram + '/scmi-shmem@0', 'reg') == [0, 0x200] and
            cells(sram + '/scmi-shmem@1', 'reg') == [0x200, 0x200], sram)
    handle = cells(cp, 'phandle')
    require(query('-ts', scmi, 'compatible') == 'arm,scmi' and
            query('-ts', scmi, 'mbox-names').split() == ['tx', 'rx'] and
            cells(scmi, 'mboxes') == [*handle, 0, *handle, 2] and
            cells(scmi, 'shmem') == [cells(sram + '/scmi-shmem@' + i, 'phandle')[0] for i in '01'] and
            cells(scmi + '/protocol@80', 'reg') == [0x80], scmi)
    require(cells('/soc/qcom,pmu', 'qcom,pmu-events-tbl') ==
            [8, 255, 2, 2, 17, 255, 1, 0, 23, 255, 255, 5, 4096, 255, 255, 8], 'PMU')
    cpus = {}
    for i, addr in enumerate((0, 0x100, 0x200, 0x300, 0x400, 0x500, 0x10000, 0x10100)):
        cpu = f'/cpus/cpu@{addr:x}'
        require(cells(cpu, 'reg') == [0, addr], cpu)
        cpus[cells(cpu, 'phandle')[0]] = 1 << i
    require(len(cpus) == 8, 'CPU handles')
    # Compare every row against the actual donor C initializer. In the first
    # two groups firmware encodes CPU and memory in whole MHz. QoS is binary.
    rows = []
    for g, (name, hw, lo, hi) in enumerate((('ddr', 0, 547000, 5333000),
                                           ('llcc', 1, 282000, 1350000), ('ddrqos', 3, 0, 1))):
        group = '/soc/qcom,memlat/' + name
        target = '/soc/qcom,dcvs/' + name
        table = '/soc/' + name + '-freq-table'
        path = target + ('/sp' if g == 2 else '/fp')
        require(cells(group, 'qcom,target-dev') == cells(target, 'phandle') and
                cells(group, 'qcom,sampling-path') == cells(path, 'phandle') and
                cells(target, 'qcom,dcvs-hw-type') == [hw] and
                cells(target, 'qcom,freq-tbl') == cells(table, 'phandle') and
                cells(group, 'qcom,miss-ev') == [0x17], group)
        levels = cells(table, 'qcom,freq-tbl')
        require(min(levels) == lo and max(levels) == hi, table)
        for idx, mon in enumerate(query('-l', group).split()):
            node = group + '/' + mon
            props = query('-p', node).split()
            require('qcom,cpucp-enabled' in props and
                    query('-ts', node, 'compatible') == 'qcom,memlat-mon', node)
            compute = 'qcom,compute-mon' in props
            mask = sum(cpus[h] for h in set(cells(node, 'qcom,cpulist')))
            freq = cells(node, 'qcom,cpufreq-memfreq-tbl')
            require(len(freq) % 2 == 0 and set(freq[1::2]) <= set(levels), node)
            rows.extend([g, idx, mask, 0 if compute else 20000000, int(not compute), len(freq) // 2])
            rows.extend(value if g == 2 and i % 2 else value // 1000 for i, value in enumerate(freq))
    body = protocol.split('const MlMon ml_mon[11] = {', 1)[1].split('};', 1)[0]
    words = re.findall(r'0x[0-9a-f]+|\d+', re.sub(r'/\*.*?\*/', '', body, flags=re.S))
    require(rows == [int(w, 0) for w in words], '11 CPU masks, classes and 41 frequency pairs')


def source(name):
    data = (IPC / name).read_bytes()
    require(hashlib.sha256(data).hexdigest() == DIGESTS[name], name)
    return data.decode()


def render_cpu():
    # Keep the complete governor, including cold_submit_rate, the battery
    # profile and thermal hysteresis. No second PDP transport or sysctls.
    h = source('BaldurScmiCpufreqProto.h')
    c = source('BaldurScmiCpufreqProto.c')
    source('BaldurCpuIdle.c')
    body = '\n'.join((
        h[h.index('#define WUJI_SCMI_MAX_DOMAINS'):h.index('struct wuji_scmi_shmem {')],
        h[h.index('struct wuji_scmi_fastchannel {'):h.index('struct wuji_scmi_transport {')],
        h[h.index('#define WUJI_TSENS_INVALID_DC'):h.index('static inline uint32_t\nwuji_scmi_make_header(')],
        c[c.index('void\nwuji_cpufreq_compute_per_cpu_busy('):c.index('void\nwuji_cpufreq_compute_cluster_busy(')],
        c[c.index('void\nwuji_cpufreq_gov_init('):c.index('void\nwuji_cpufreq_gov_step(')]))
    require('wuji_cpufreq_gov_step_ex(' in body and 'SYSCTL_' not in body, 'CPU governor')
    return ('// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
            '// UniXNU-baldur 1e6e12ea, BaldurScmiCpufreqProto\n'
            'extern "C" uint64_t baldur_cpu_idle_ticks(int);\n'
            'namespace hesfreq { namespace {\n' + body + '\n} }\n')


def render():
    files = {name: source(name) for name in DIGESTS}
    header = files['BaldurScmiMemlatProto.h']
    protocol = files['BaldurScmiMemlatProto.c']
    cpu = files['BaldurScmiCpufreqProto.h']
    ipc = files['BaldurScmiMemlat.cpp']
    verify(protocol)
    # The HES worker only uses the verified MEMLAT mailbox. It never
    # requests or maps the optional vendor telemetry address.
    header=header.replace('int ml_telemetry_base(Ml *, uint64_t *);','')
    protocol=protocol[:protocol.index('/* Kaanapali CPUCP telemetry.')]+protocol[protocol.index('static int call('):]
    # The HES display probe is one kernel C++ translation unit. Keep all
    # donor symbols private, without exporting a second platform IPC driver.
    key = 'static inline uint32_t\nwuji_scmi_make_header('
    return '\n'.join((
        '// SPDX-License-Identifier: BSD-2-Clause-Patent',
        '// UniXNU-baldur 1e6e12ea, BaldurPlatformIpc',
        'namespace hesmem { namespace {',
        header[header.index('typedef struct'):header.rindex('#ifdef __cplusplus')],
        cpu[cpu.index(key):cpu.index('\n}', cpu.index(key)) + 2],
        protocol[protocol.index('#if !defined'):].replace('_Static_assert(', 'static_assert(')
            .replace('(MlVotes){0}', 'MlVotes{}'),
        ipc[ipc.index('static inline void barrierML'):ipc.index('static void initML')]
            .replace('ram.p', 'ram.base').replace('tx.p', 'tx.base'),
        '} }', ''))
