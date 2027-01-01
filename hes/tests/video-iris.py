#!/usr/bin/env python3
"""Run the pinned common Iris tests offline with HES macOS fixtures."""
import os
from pathlib import Path
import runpy
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
repo = root / 'sheng/drivers/QcomIris'
sources = runpy.run_path(str(root / 'hes/video/build.py'))['iris_sources']


def replace(path, before, after):
    text = path.read_text()
    if text.count(before) != 1:
        raise ValueError(f'{path.name} fixture drift: {before}')
    path.write_text(text.replace(before, after))


with tempfile.TemporaryDirectory(prefix='hes-iris-') as t:
    iris = sources(repo, Path(t), with_tests=True)
    (iris / 'deps').symlink_to(repo / 'deps')
    script = iris / 'tools/check.sh'
    replace(script, 'python3 "$root/tools/fetch-sources.py"',
            'test -r "$root/deps/linux/drivers/media/platform/qcom/iris/iris_vpu_buffer.c"')
    test = iris / 'tests/vthost_host.cpp'
    # The stale STOP for one direction must not acknowledge the other
    # direction, nor let a failed session's CLOSE release live buffers.
    replace(iris / 'tests/session_host.c',
            '    deliver(s, last->type, last->port, HFI_FW_FLAGS_SUCCESS, NULL, 0);', '''
    assert(!s->responded);
    if (last->type == HFI_CMD_CLOSE) {
        deliver(s, HFI_CMD_STOP, HFI_PORT_RAW, HFI_FW_FLAGS_SUCCESS, NULL, 0);
        assert(!s->responded);
        deliver(s, HFI_CMD_CLOSE, HFI_PORT_RAW, HFI_FW_FLAGS_SUCCESS, NULL, 0);
        assert(!s->responded);
    } else if (last->type == HFI_CMD_STOP) {
        deliver(s, HFI_CMD_STOP, last->port == HFI_PORT_RAW ? HFI_PORT_BITSTREAM : HFI_PORT_RAW,
                HFI_FW_FLAGS_SUCCESS, NULL, 0);
        assert(!s->responded);
    }
    deliver(s, last->type, last->port, HFI_FW_FLAGS_SUCCESS, NULL, 0);
    assert(s->responded && s->waiting_command == 0);''')
    # Exercise the HES wait policy, including CLOSE after a firmware error.
    board = (root / 'hes/video/HesVideoProbe.cpp').read_text()
    sig = 'bool QcomIrisDeviceWait(struct qcom_iris_session *s, unsigned ms) {'
    fixture = test.read_text()
    def wait_body(src):
        pos = src.index(sig)
        return src[pos:src.index('\n}', pos)+2]
    replace(test, wait_body(fixture), wait_body(board).replace('v.lock, s,', '&gDeviceLock, s,'))
    replace(test, 'extern volatile uint32_t iris_media_stats[14];', '''
extern volatile uint32_t iris_media_stats[14];
extern uint32_t hes_iris_recovery[8];''')
    replace(test, 'static bool gNextLargeEnc = false;', '''
static bool gNextLargeEnc = false;
static std::atomic<bool> hesFaultNext{false};''')
    replace(test, '        if (!fw.sentSettingsChange && !fw.pendingInputs.empty()) {', '''
        if (!fw.pendingInputs.empty() && hesFaultNext.exchange(false)) {
            uint8_t msg[128];
            struct qcom_iris_hfi_writer w;
            qcom_iris_hfi_begin(&w, msg, sizeof msg, s->session_id, 1);
            qcom_iris_hfi_add(&w, HFI_ERROR_FATAL, HFI_FW_FLAGS_SESSION_ERROR,
                               HFI_PAYLOAD_NONE, HFI_PORT_NONE, 0, nullptr, 0);
            fwDeliver(s, msg, qcom_iris_hfi_size(&w));
            return;
        }
        if (!fw.sentSettingsChange && !fw.pendingInputs.empty()) {''')
    replace(test, '    /* dfin, dinv, -dec */', '''
    if (codec == cc("avc1") && getenv("HES_TEST_IRIS_FAULT")) {
        const uint32_t opened = iris_media_stats[0], queued = iris_media_stats[9];
        hesFaultNext = true;
        sendDfrm(3, frame1);
        g.waitCondition([&] { return g.demtDropCount == 1; });
        CHECK(iris_media_stats[5] == 0x04000003u);
        for (unsigned i = 4; i <= 603; ++i) sendDfrm(i, frame2);
        g.waitCondition([&] { return g.demtCount == 2 && g.demtDropCount == 601; });
        CHECK(g.demtDropCount == 601 && iris_media_stats[0] == opened);
        CHECK(iris_media_stats[9] == queued + 1);
        sendDfrm(604, frame1);
        g.waitCondition([&] { return g.demtCount == 3; });
        CHECK(g.demtDropCount == 601 && iris_media_stats[0] == opened + 1);
        CHECK(iris_media_stats[9] == queued + 2 && hes_iris_recovery[0] == 1);
        CHECK(hes_iris_recovery[1] == 600 && hes_iris_recovery[2] == 1);
        CHECK(hes_iris_recovery[4] == codec);
        printf("HES Iris fatal: no replay of bad GOP, 600 dependent frames, one clean IDR restart OK\\n");
    }
    /* dfin, dinv, -dec */''')
    # Run the unperturbed workload first. In a second process require
    # exactly the injected session error, followed by successful output.
    replace(test, '    CHECK(vt_host_errors == 0);', '''
    if (getenv("HES_TEST_IRIS_FAULT")) {
        CHECK(vt_host_errors == 1 && iris_media_stats[4] == 1);
        CHECK(hes_iris_recovery[3] == 1 && hes_iris_recovery[7] == 1);
    } else CHECK(vt_host_errors == 0);''')
    with script.open('a') as stream:
        stream.write('\nHES_TEST_IRIS_FAULT=1 "$out/vthost_host"\n')
    # 3944d59 changed the linear NV12/P010 contract in session_host.c
    # but left vthost_host.cpp:1170 asserting the opposite. Require absence.
    replace(test, 'CHECK(fw.sawUbwcProp &&', 'CHECK(!fw.sawUbwcProp &&')
    replace(test, 'av1FrameNoSeq = {0x32,', 'av1FrameNoSeq = {0x12, 0x00, 0x32,')
    replace(test, 'if (expectDupSeqSuppressed) CHECK(fw.lastInputBytes == frame1.size());', '''
            if (expectDupSeqSuppressed) CHECK(fw.lastInputData == frame1);
            else {
                auto expected = frame1;
                expected.insert(expected.begin() + 2, ext.begin() + 4, ext.end());
                CHECK(expected == fw.lastInputData);
            }''')
    # Exercise the OSX release path, including the map release, on the
    # WebKit-like foreign pool. Never change the production test subject.
    replace(script, 'vt_cxxflags="', 'vt_cxxflags="-DXNU_TARGET_OS_OSX=1 ')
    header = iris / 'tests/vt-stub/IOKit/IOUserClient.h'
    replace(header, 'class IOUserClient : public IOService {', '''
enum { kIOReturnUnsupported = -1 };
using IOTrap = IOReturn (IOService::*)(void*,void*,void*,void*,void*,void*);
struct IOExternalTrap { IOTrap func; };
class IOUserClient : public IOService {
public:
    virtual IOExternalTrap *getTargetAndTrapForIndex(IOService **, uint32_t) { return nullptr; }''')
    service = iris / 'tests/vt-stub/IOKit/IOService.h'
    replace(service, '    static OSDictionary *serviceMatching(', '''
    virtual IOReturn drop(void*,void*,void*,void*,void*,void*) { return kIOReturnBadArgument; }
    virtual IOReturn unmap(void*,void*,void*,void*,void*,void*) { return kIOReturnBadArgument; }
    static OSDictionary *serviceMatching(''')
    replace(test, 'static std::atomic<uint32_t> gSurfaceReleases{0};', '''
static std::atomic<uint32_t> gSurfaceReleases{0}, gSurfaceUnmaps{0};
static thread_local uintptr_t pendingMap;''')
    replace(test, '    IOReturn externalMethod(uint32_t selector,', '''
    IOExternalTrap *getTargetAndTrapForIndex(IOService **out, uint32_t idx) override {
        static IOExternalTrap drop{&IOService::drop}, unmap{&IOService::unmap};
        *out = this;
        return idx == 4 ? &drop : idx == 5 ? &unmap : nullptr;
    }
    IOReturn drop(void *addr,void*,void*,void*,void*,void*) override {
        std::lock_guard<std::mutex> lk(gSurfMu);
        CHECK(!pendingMap && addr);
        pendingMap = uintptr_t(addr);
        auto it = gSurfaces.find(uint32_t(pendingMap));
        CHECK(it != gSurfaces.end() && it->second.refCount > 0);
        it->second.refCount--;
        ++gSurfaceReleases;
        return kIOReturnSuccess;
    }
    IOReturn unmap(void *addr,void*,void*,void*,void*,void*) override {
        CHECK(addr && uintptr_t(addr) == pendingMap);
        pendingMap = 0;
        ++gSurfaceUnmaps;
        return kIOReturnSuccess;
    }
    IOReturn externalMethod(uint32_t selector,''')
    replace(test, 'if (selector == 1) { /* SurfaceRelease */',
            'if (selector == 1) { CHECK(false); /* iPadOS only */')
    replace(test, 'printf("vthost_host: ALL', '''
    CHECK(gSurfaceUnmaps.load() && gSurfaceUnmaps.load() == gSurfaceReleases.load());
    printf("HES macOS: %u paired surface releases, AV1 TD before sequence header\\n", gSurfaceUnmaps.load());
    printf("vthost_host: ALL''')
    env = dict(os.environ, ARM_SMMU_4K_DIR=str(root / 'upstream/kits/ArmSmmu4K'))
    env.pop('HES_TEST_IRIS_FAULT', None)
    # build-daily prepends a cross-toolchain. Use the host compiler for
    # the simulated macOS process and its ASan runtime, as in a direct run.
    env['PATH'] = '/usr/bin:/bin:' + env['PATH']
    env['SDKROOT'] = subprocess.check_output(
        ['/usr/bin/xcrun', '--sdk', 'macosx', '--show-sdk-path'], text=True).strip()
    subprocess.run(['sh', 'tools/check.sh'], cwd=iris, env=env, check=True)
