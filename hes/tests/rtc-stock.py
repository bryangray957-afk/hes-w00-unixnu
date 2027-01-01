# SPDX-License-Identifier: BSD-2-Clause-Patent
"""HES .117 ARM64 RTC + gauge clock replay on synthetic SMEM/PMIC data only."""
from pathlib import Path
import runpy,struct,sys,subprocess
from unicorn.arm64_const import UC_ARM64_REG_X0,UC_ARM64_REG_PC

common=runpy.run_path(str(Path(__file__).with_name('battery-stock.py')))
Driver=common['Driver']
base=common['HEAP']
dev,ops,chip,layout,bss,record,out=[base+i*4096 for i in range(7)]
def q(v):return struct.pack('<Q',v)
def word(v):return struct.pack('<I',v)

class Rtc(Driver):
    def __init__(self):
        folder=common['modules'].parents[2]/'vendor_boot_a/lib/modules'
        super().__init__(str(folder/'rtc-pm8xxx'))
        put=self.cpu.mem_write
        put(bss,q(ops))
        put(ops+8,q(self.fn['pm8xxx_rtc_read_time']))
        put(dev+0x98,q(chip))
        put(chip+8,q(chip+0x80))
        put(chip+0x18,q(layout))
        put(layout+8,word(0x6148))
        self.ticks=155
        self.roll=False
        self.calls=0

    def step(self,cpu,pc,size,unused):
        if pc in self.reloc:
            kind,ref,off=self.reloc[pc]
            if ref=='.bss' and kind in (277,286):
                target=bss+off
                if kind==286:
                    target=int.from_bytes(cpu.mem_read(target,8),'little')
                cpu.reg_write(UC_ARM64_REG_X0+(cpu.mem_read(pc,1)[0]&31),target)
                cpu.reg_write(UC_ARM64_REG_PC,pc+4)
                return
        super().step(cpu,pc,size,unused)

    def bsp(self,name,a,b,c,d,e,f):
        put=self.cpu.mem_write
        if name=='qcom_smem_alloc':
            assert a==0xffffffff and b==135 and c==488
            return -17 # existing fixture, never create a real item
        if name=='qcom_smem_get':
            assert a==0xffffffff and b==135 and self.cpu.mem_read(c,8)==q(488)
            return record
        if name=='regmap_bulk_read':
            assert a==chip+0x80 and b==0x6148 and d==4
            put(c,word(self.ticks))
            self.calls+=1
            if self.roll:
                self.ticks+=1
                self.roll=False
            return 0
        if name=='regmap_read':
            assert a==chip+0x80 and b==0x6148
            put(c,word(self.ticks&255))
            return 0
        if name=='rtc_time64_to_tm':
            put(b,q(a))
            return 0
        if name=='rtc_tm_to_time64':
            return int.from_bytes(self.cpu.mem_read(a,8),'little')
        if name in ('rtc_valid_tm','_printk'):return 0
        raise AssertionError(name)

class Stamp(Driver):
    def bsp(self,name,a,b,c,d,e,f):
        if name=='ktime_get_real_ts64':
            self.cpu.mem_write(a,q(self.now)+q(123456789))
            return 0
        if name=='hihonor_oem_glink_oem_set_prop':
            assert a==0x32 and c==8
            self.blob=bytes(self.cpu.mem_read(b,c))
            self.cpu.emu_stop() # only the clock leg
            return 0
        raise AssertionError(name)

def replay(check=None):
    rtc=Rtc()
    link=Driver('honor_oem_glink')
    for i,adjust in enumerate((1799999000,1800000000,1800123527)):
        rtc.cpu.mem_write(record,q(i+91)+q(1728+i)+q(adjust))
        assert rtc.run('honor_rtc_time_daemon_init',dev)==0
        for count in (0,155,255,257,65535,1234567):
            rtc.ticks=count
            rtc.roll=(count&255)==255
            before=rtc.calls
            assert rtc.run('honor_rtc_time_daemon_read_time',dev,out)==0
            assert rtc.calls-before==(2 if (count&255)==255 else 1)
            seconds=int.from_bytes(rtc.cpu.mem_read(out,8),'little')
            assert seconds==adjust+rtc.ticks
            # A fresh worker call has a full frame. No kernel or BSP side effects.
            battery=Stamp('adsp_battery')
            battery.now=seconds
            battery.blob=None
            battery.cpu.reg_write(UC_ARM64_REG_X0,dev+8)
            battery.cpu.emu_start(battery.fn['adsp_battery_dts_glink_sync_work'],common['END'],count=100)
            assert battery.blob==q(seconds)
            link.cpu.mem_write(dev,battery.blob)
            assert link.run('hihonor_oem_glink_oem_set_prop',0x32,dev,8)==0
            expected=struct.pack('<4I',0x800e,1,0x10001,0x32)+q(seconds)+bytes(504)+word(8)
            assert link.messages[-1]==expected
            if check:
                assert subprocess.check_output([check,str(adjust),str(rtc.ticks)])==expected
    print('HES .117 RTC/AP clock: 18 ARM64 replays of SMEM 135, counter rollover and 532-byte time request OK')
if __name__=='__main__':
    if not __debug__:raise SystemExit('Assertions required')
    replay(sys.argv[1] if len(sys.argv)>1 else None)
