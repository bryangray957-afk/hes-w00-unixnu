"""Exercise the generated HES lease wait and retirement retry with a virtual clock."""
import subprocess
import sys
import tempfile
from pathlib import Path

root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'hes/gpu'))
import scanout
import ws_activity

source=(root/'upstream/drivers/Adreno740/NativeAdrenoPublish.cpp').read_text()
source=scanout.instrument_publish(ws_activity.observe(source))
begin=source.index('static IOReturn dispatchWithScanoutWait(')
wait=source[begin:source.index('static IOReturn runCore(',begin)]
start=source.index('        uint64_t hesScanoutDeadline=0;')
end=source.index('        if(method==NativeAdrenoMethodWaitFence',start)
retry=source.index('            const bool retry_retire_busy=',end)
stop=source.index('\n        }\n        if(is_submit || method==',retry)
body=wait+'''
static int submit(Connection *connection,uint32_t method) {
    bool is_submit=method>=1 && method<=3,freeing=false;
    void *input=nullptr,*output=nullptr;
    size_t input_size=0,output_size=0;
    uint64_t *lockWait=nullptr;
    int status=0,freed=0;
'''+source[start:end]+source[retry:stop]+'''
    return status;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    (Path(tmp)/'scan-wait.inc').write_text(body)
    subprocess.run(['xcrun','clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                    '-I'+tmp,root/'hes/tests/scanout-wait.cpp','-o',tmp+'/wait'],check=True)
    subprocess.run([tmp+'/wait'],check=True)
