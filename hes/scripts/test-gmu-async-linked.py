"""Execute the linked HES completion routine with modeled clock and HFI poll results."""
from pathlib import Path
import re,struct,subprocess,sys
from unicorn import Uc,UC_ARCH_ARM64,UC_MODE_ARM,UC_HOOK_CODE
from unicorn.arm64_const import (UC_ARM64_REG_X0,UC_ARM64_REG_SP,UC_ARM64_REG_LR,
                                 UC_ARM64_REG_PC,UC_CPU_ARM64_MAX)

if not __debug__:
    raise SystemExit('requires assertions')
sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'upstream/kits/XnuPrelink'))
from kc_image import Image

k=Path(sys.argv[1])
image=Image(k.read_bytes())
nm=subprocess.check_output(['xcrun','nm','-n',k],text=True)
syms={s:int(a,16) for a,s in re.findall(r'(?m)^([0-9a-f]+) [SsTtBbDd] (\S+)$',nm)}
mask=(1<<44)-1
def sym(part):
    names=[s for s in syms if part in s]
    assert len(names)==1,names
    return syms[names[0]]&mask

pc=syms['_hesGmuProgress']
code=image.read(pc,min(a for a in syms.values() if a>pc)-pc)
poll=sym('HesSched6Render4poll')
wake=sym('_hesGmuWake')
retired=syms.get('_hes_gpu_retired',0)&mask
fail=sym('hesGmuResultE')
clock=syms['_mach_absolute_time']&mask
delay=syms['_IODelay']&mask
callbacks=[clock,delay,poll,fail,wake]+([retired] if retired else [])
pipelined='_hesGmuPlanFollow' in syms
if pipelined:
    # Pipeline records retain their in-memory layout for ordered promotion.
    deferred=[sym('hesDeferredE')+offset for offset in (0,8,16,24,28,32)]
    pipeline=sym('hesPipelineE')
    leading=sym('HesSched6Render7leading')
    arm,partial=map(sym,['_hesGmuArm','_hesGmuRetirePartial'])
    callbacks.extend((leading,arm,partial))
else:
    deferred=[sym('hesDeferredE.'+str(i)) for i in range(6)]
port,renderer,last,stats=map(sym,['hesSchedPortE','hesRendererE','hesLastRetiredE','_hes_async_stats'])
page,stack,stop=0x171000,0x172000,0x173000
checks=0

def run(results,*,join=False,tick=15,stamp=3,stage=10,old=87,failed=0,nowork=False,
        expect=1,error=0,depth=1,advanced=0,stale=False):
    global checks
    cpu=Uc(UC_ARCH_ARM64,UC_MODE_ARM)
    cpu.ctl_set_cpu_model(UC_CPU_ARM64_MAX)
    for address in {a&~4095 for a in [pc&mask,(pc&mask)+len(code),*callbacks,
                   *deferred,port,renderer,renderer+156,last,stats,stats+72,page,stack,stop,
                   *([pipeline,pipeline+159] if pipelined else [])]}:
        cpu.mem_map(address,4096)
    cpu.mem_write(pc&mask,code)
    def put(a,v,size=4):cpu.mem_write(a,v.to_bytes(size,'little'))
    def get(a,size=4):return int.from_bytes(cpu.mem_read(a,size),'little')
    for a,v,n in zip(deferred,[0 if nowork else page,10,50,88,3,failed],[8,8,8,4,4,1]):
        put(a,v,n)
    put(port,0x100,8)
    put(renderer+148,stamp+depth-1)
    put(renderer+156,stage)
    put(last,87)
    put(page,old)
    if pipelined:
        put(pipeline,0 if nowork else depth)
        for i in range(1,depth):
            addr=pipeline+16+(i-1)*56
            for off,v,n in [(0,page,8),(8,10+i,8),(16,50+i,8),(24,88+i+int(stale),4),(28,3+i,4)]:
                put(addr+off,v,n)
    arms=[]
    acquired=[]
    times=[tick]
    replies=list(results)
    errors=[]
    signalled=[]
    notifications=[]
    def hook(cpu,addr,size,info):
        if addr==clock:cpu.reg_write(UC_ARM64_REG_X0,times[0])
        elif addr==delay:
            assert join and cpu.reg_read(UC_ARM64_REG_X0)==20
            times[0]+=20
        elif addr==poll or (pipelined and addr==leading):
            assert get(page)==old+len(signalled) and get(last)==87+len(signalled)
            assert (addr==poll)==(depth-len(signalled)==1)
            cpu.reg_write(UC_ARM64_REG_X0,replies.pop(0))
        elif pipelined and addr==arm:
            arms.append(cpu.reg_read(UC_ARM64_REG_X0))
        elif pipelined and addr==partial:
            acquired.append(get(page))
        elif addr==fail:errors.append(cpu.reg_read(UC_ARM64_REG_X0))
        elif addr==wake:signalled.append((get(page),get(last)))
        elif addr==retired:
            # The display worker is modeled separately. The linked driver must
            # publish the fence and signal its waiter before requesting a retry.
            notifications.append((get(page),get(last),len(signalled),get(stats+8,8)))
    for a in callbacks:
        put(a,0xd65f03c0)
        cpu.hook_add(UC_HOOK_CODE,hook,begin=a,end=a)
    cpu.reg_write(UC_ARM64_REG_X0,int(join))
    cpu.reg_write(UC_ARM64_REG_SP,stack+4096)
    cpu.reg_write(UC_ARM64_REG_LR,stop)
    cpu.emu_start(pc&mask,stop,count=3000)
    assert cpu.reg_read(UC_ARM64_REG_PC)==stop
    assert cpu.reg_read(UC_ARM64_REG_X0)&0xffffffff==expect&0xffffffff
    assert not replies and errors==([error] if error else [])
    success=expect==1 and not nowork
    completed=depth if success else advanced
    assert notifications==([(87+i,87+i,i,i) for i in range(1,completed+1)] if retired else [])
    assert get(page)==old+completed and get(last)==87+completed
    signals=[(87+i,87+i) for i in range(1,completed+1)]
    if error:signals.append((old+completed,87+completed))
    assert signalled==signals
    assert arms==[89+i for i in range(min(completed,depth-1))]
    assert acquired==([87+advanced] if advanced and expect==0 else [])
    assert get(deferred[0],8)==(0 if success or nowork else page)
    assert get(deferred[5],1)==int(bool(error or failed))
    assert get(stats+8,8)==completed and get(stats+16,8)==int(join and success)
    if 0<advanced<depth:
        assert get(deferred[3])==88+advanced and get(deferred[4])==3+advanced
        assert get(pipeline)==depth-advanced
    checks+=1

run([],nowork=True)
run([0])
run([1],expect=0)
run([1,0],join=True)
run([1,1,1],join=True,expect=-1,error=10)
run([0],tick=60)
run([1],tick=50,expect=-1,error=10)
for state in (dict(stamp=4),dict(stage=9),dict(old=86)):
    run([],expect=-1,error=12,**state)
run([],failed=1,expect=-1)
for reason in (5,6,7,8,9,12):run([reason],expect=-1,error=reason)
if pipelined:
    for depth in (2,3):
        run([0]*depth,depth=depth)
        run([1]+[0]*depth,depth=depth,join=True)
        run([1],depth=depth,expect=0)
        run([1],depth=depth,tick=50,expect=-1,error=10)
        run([],depth=depth,stale=True,expect=-1,error=12)
        for count in range(1,depth):
            run([0]*count+[1],depth=depth,advanced=count,expect=0)
            run([0]*count+[6],depth=depth,advanced=count,expect=-1,error=6)
    print('Linked ARM64 ordered promotion, coalesced retirement and per-fence failure verified')
print(f'ARM64 GMU completion: {checks} worker, poll, join, timeout, stale identity and poison cases passed')
