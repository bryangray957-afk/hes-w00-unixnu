import runpy
from pathlib import Path
parse=runpy.run_path(str(Path(__file__).with_name('daily-report.py')))['parse']
def marker(entry,msg):return f'{entry} tick=23 #critical-4 MARK {msg}\n'
regs=' '.join(map(str,(0xfa22f800,0x08000001,0xfa222800,0x08000001,0x08000001)))
sample=parse([marker(4,'DAILY USBGCC 55 1 '+regs),marker(4,'DAILY USBGCC 55 1 0 0 0 0 0'),
              marker(4,'DAILY KGUARD 1 1 192000 2 360000 600000'),
              marker(4,'DAILY KGUARD 1 3 192000 2 360000 600000')])['4']
assert len(sample.usb)==1 and 'inherited=1 GDSC=0xfa22f800 MASTER=0x08000001' in sample.usb[0]
assert any('peak_ms=8.000 preemption=2 first_ms=15.000/25.000' in s for s in sample.report())
rows=[marker(1,'VM4K ms=7700 free=1 goal=2 avail=3 wire=4 comp=5'),
      marker(1,'DAILY NET 6 0 5785 -48 8722 3 2 4'),
      marker(2,'DAILY NET 2 0 0 0 0 0 0 0'),
      marker(1,'DAILY NET 6 0 5785 -40 8122 3 2 4'),
      marker(1,'DAILY RATE 1234 17 0 1 13 5'),
      marker(1,'DAILY RATE 321 62 0 1 53 12'),
      marker(1,'DAILY RATE 99999 12 0 0'),
      marker(1,'DAILY NET secret'),marker(1,'DAILY RAW 11 12 13'),
      marker(1,"INCOMPLETE missing=[2] prefix='MARK DAILY NET 0 0 0 0 0 0 0 0'"),
      marker(1,'DAILY NET 1 0 0 0 0 0 0 0'),marker(2,'DAILY SYSTEMLIGHT 1 0 0'),
      marker(1,'EXT ms alloc=9 read=420 hash=38 first_us=400')]
d=parse(rows)
clock=parse([marker(6,'DAILY RTC 1 1')])['6']
assert 'HES RTC source=PMK8850 + SMEM QBG_time=acknowledged' in clock.report()
clock=parse([marker(6,'DAILY RTC 5 0')])['6']
assert 'HES RTC source=offset missing QBG_time=not confirmed' in clock.report()
bt=parse([marker(6,'DAILY BTSVC 1 1 0')])['6']
assert 'Bluetooth system_selection=1 bluetoothd_execs=1 BlueTool_execs=0' in list(bt.report())
frames=parse([marker(6,'DAILY BTRX 513 420 1099 2 44 7')])['6']
assert 'Hamilton H4 events=513 LE_reports=420 LE_shed=1099 backpressure=2 ACL=44 other=7' in frames.report()
for event,model,profile,outcome in [('1','1','1','primary model=acknowledged profile=acknowledged'),
                                   ('-1','-3','0','mismatch model=timed out profile=pending')]:
    rec=parse([marker(5,f'DAILY QSYNC {event} {model} {profile}')])['5']
    assert 'HES QBG event='+outcome in list(rec.report())
assert d['1'].net==[(7700,6,0),(7700,1,0)] and d['2'].net==[(None,2,0)]
assert d['1'].rates==2 and d['1'].down==1234 and d['1'].up==62
assert d['1'].ext==[(9,420,38,400)] and d['2'].light==[(1,0,0)]
assert all('secret' not in row and 'RAW' not in row for row in d['1'].report())
radio=parse([marker(4,'DAILY REFRESH 1 0 1 0'),marker(4,'DAILY BTCLIENT 2 1 3 4'),
             marker(4,'DAILY SHARED 1'),marker(4,'DAILY BTTTY 3 1 0 1 0 47 32'),
             marker(4,'DAILY BTTTY 3 0 0 0'),marker(4,'DAILY FGCC 1 -18 2000 4000'),
             marker(4,'DAILY REFRESH 4 100'),marker(4,'DAILY BTCLIENT 1 1 1 1 9')])
assert 'Wi-Fi resurvey/failed/cache events/read errors (1, 0, 1, 0)' in list(radio['4'].report())
assert 'Hamilton power/boot reads/opens/speed requests (2, 1, 3, 4)' in list(radio['4'].report())
assert 'Hamilton node=published busy=1 open_errno=0 opened=1 closed=0 user_read_bytes=47 user_write_bytes=32' in list(radio['4'].report())
assert 'Wi-Fi shared auto-join surveys 1' in list(radio['4'].report())
assert radio['4'].last['FGCC']==(1,-18,2000,4000)
d=parse([marker(1,'PMIC n=74 rc=1095 retry=0 peak_ms=10001'),
         marker(1,'PMIC READ reg=71 value=128 n=74'),
         marker(1,'PMIC READ reg=71 value=256 n=74'),
         marker(1,'DPU DBV 5ee 6 f'),marker(1,'DPU FADE 1e a 10'),
         marker(1,'DPU DBVWAIT 7ce 0 500'),marker(1,'DPU DBVDEFER 7ce a64 2f'),
         marker(1,'EXT pages=14 commands=1094'),marker(1,'DAILY AMPBUS 2 1025 7'),
         marker(1,'DAILY GAUGERAW0 1 5000 51 -7 25 4000'),
         marker(1,'DAILY FG 1 -2 4403 1 30000'),marker(1,'DAILY FG 1 -2 4403 1'),
         marker(1,'DAILY AMPPIN 3 400 106507'),
         marker(1,'DAILY BTIO 3 1720 1416'),
         marker(2,'PMIC n=71 rc=4361 retry=0 peak_ms=10001'),
         marker(2,'PMIC n=72 rc=0 retry=1 peak_ms=10251'),
         marker(2,'PMIC n=90 rc=0 retry=0 peak_ms=10001'),
         marker(1,'PMIC n=75 rc=0 retry=1 peak_ms=10251 extra')])
assert d['1'].reads==[(None,74,71,128)] and len(d['1'].pets)==1
assert d['1'].dbv==[(1518,6,15)] and d['1'].fades==[(30,10,16)]
assert d['1'].delays==[(None,'DBVWAIT',1998,0,1280),(None,'DBVDEFER',1998,2660,47)]
assert d['1'].chunks==[(14,1094)] and d['1'].last['AMPBUS']==(2,1025,7)
assert d['1'].last['GAUGERAW0'][3]==-7
assert 'QBG state_raw=-2 voltage_mV=4403 placeholder=1 next_ms=30000' in list(d['1'].report())
assert 'FS19 address-nack 400kHz SDZ-config=0x1a00 SDA=1 SCL=1 SDZ=0 output=1' in list(d['1'].report())
assert 'Hamilton tty_open=1 irq_attached=1 rts_paused=0 tx_done=1720 rx_retired=1416' in list(d['1'].report())
assert any('no later success recorded' in row for row in d['1'].report())
assert any('next success n=72 retry=1' in row for row in d['2'].report())
def touch(dev,frames,down):
    return f'{dev} tick=123 TOUCH touch_events=13327 contact_frames={frames} active_contacts=0 hid_paired=1 hid_down={down} hid_up=210 hid_errors=0 goodix_stage=9'
d=parse([touch(1,7081,3230),touch(2,7199,3230),touch(1,7601,3230),touch(1,7690,3240),
         marker(1,'DPU TOUCHGATE 1 1 af1'),marker(1,'THP WAKE'),marker(2,'THP WAKE invalid'),
         marker(1,'DPU TOUCHGATE 0 4 af1'),marker(1,'DPU ALSSET 78 80a baf')])
assert d['1'].stalled==520 and d['1'].stalled_samples==1 and not d['2'].stalled
assert d['1'].gates==[(None,1,1,0xaf1),(None,0,4,0xaf1)] and d['1'].wakes==1 and not d['2'].wakes
assert d['1'].ambient==[(120,0x80a,0xbaf)]
d=parse([marker(3,'DAILY SCAN 8 1 4 3 3 17 1 2'),marker(3,'DAILY SCAN 9 1'),
         marker(3,'DAILY SCANWAIT 1'),marker(3,'DAILY WLANUI 2 37 5 12 10 9 0'),
         marker(3,'DAILY WLANUI 1 2 0 3 0 0 password'),marker(3,'DPU DBVCMD 2a 0 1e')])['3']
assert d.last==dict(SCAN=(8,1,4,3,3,17,1,2),SCANWAIT=(1,),WLANUI=(2,37,5,12,10,9,0))
assert d.delays==[(None,'DBVCMD',42,0,30)] and 'password' not in str(list(d.report()))
d=parse([marker(3,'DPU CANCEL 1 1 2 0'),marker(3,'DPU CANCEL 0 1 9 2'),
         marker(3,'DPU DBVERR f 1 ff'),marker(3,'DPU DBVERR 1 2')])['3']
assert d.cancels==[(None,1,1,2,0)] and d.delays==[(None,'DBVERR',15,1,255)]
dfps=parse([marker(9,'DPU DFPS 3c d 0'),marker(9,'DPU DFPSOK a5 3c 1'),
            marker(9,'DPU DFPSBACK 11 d 3c'),marker(9,'DPU DFPSREST 3c 1 1'),
            marker(9,'DPU DFPSOK 3c a5 2'),marker(9,'DPU DFPSOK 0 a5 4'),
            marker(9,'DPU DFPSOK 3c 3c 3')])['9']
assert len(dfps.dfps)==5
lat=parse([marker(9,'DPU KEYLAT 1 3b 12'),marker(9,'DPU KEYLAT 0 01 f'),marker(9,'DPU KEYLAT 2 1 0')])['9']
assert lat.keylat==[(1,59,18),(0,1,15)]
assert 'DBV off request to ACK ms last=59 max=59 retries=18 samples=1' in lat.report()
assert [s for s in dfps.report() if 'TE confirmed' in s]==[
    'DFPS TE confirmed 165->60 Hz change=1','DFPS TE confirmed 60->165 Hz change=2']
power_rows=['12000 231 97 9521 4448 451 4727000 541000',
            '22000 139 -1 -1 4428 470 4701000 600000',
            '32000 261 0 0 3290 -620 -1 -1',
            '42000 128 -1 -1 4200 -2147483648 -1 -1']
samples=power_rows+['100 4 101 -1 4400 400 -1 -1','100 8 50 -1 4400 0 -1 -1',
                    '0 5 12 -1 4428 5 4800000 20000','1 3 -1 -1 4400 1 28000000 3',
                    '20 2 -1 -1 4400 600 5000000 60','5 9 -1 -1 -1 0 -1 -1']
p=parse([marker(8,'DAILY POWER '+s).replace('#critical-','#frame-') for s in samples])['8'].power
assert len(p)==4 and 'remaining=97% remaining_mAh=9521 source=OEM' in p[0] and 'USB_input_W=2.557' in p[0]
assert 'remaining=unavailable' in p[1] and 'source=placeholder' in p[1] and 'USB_input_W=2.821' in p[1]
assert 'remaining=0%' in p[2] and 'USB=off USB_input_W=unknown' in p[2]
assert 'battery_current_raw=unknown' in p[3] and 'USB=unknown' in p[3]
import subprocess
guest=Path(__file__).with_name('guest-power.command').read_text()
subprocess.run(['/bin/zsh','-fn'],input=guest,text=True,check=True)
run=guest.split("print '电量与功率")[0]
for line in ('', '"HESPanelRate" = "0 0 0 0 0 165"',
             '"HESPanelRate" = "60 3 2 0 0 165" "HESVideoFlow" = "6 4 3 2 1 5 4 -33 4 7 8 5 4 2"',
             '"HESPanelRate" = "60 3 2 0 0 165" "HESVideoFlow" = "6 4 3 2 1 5 4 -33 4 7 8 5 4 2"'):
    run+='show_panel_video '+repr(line)+'\n'
for s in power_rows+power_rows[-1:]*10:
    run+="show_power_sample "+repr('"HESPowerSample" = "' + s + '"')+" || echo stale\n"
for sample in ('7 4 3 2 7','8 6 3 2 7','8 6 3 2 8','80 80 75 74 8',
               '80 80 75 75 8','80 80 75 75 8','1 1 1 1 0','4 4 4 4 0'):
    submit,feed,decode,deliver,fault=sample.split()
    line=f'"HESVideoFlow" = "{submit} {feed} {decode} {deliver} 0 0 0 0 0 {fault} 0 0 0 2"'
    run+='show_panel_video '+repr(line)+'\n'
for s in ['1 530 0 0 -1 0 0 1','2 654 9800 64 -1 0 12 2','3 633 9800 64 9775 0 12 2','3 633 9800 64 9775 0 12 2','4 -1 0 0 -1 5 12 -1']:
    run+="show_fan_sample "+repr('"HESFanSample" = "' + s + '"')+" || exit 2\n"
out=subprocess.check_output(['/bin/zsh','-f'],input=run,text=True)
assert '面板启动档 165 Hz' in out and out.count('面板最近确认 60 Hz')==1
assert out.count('视频累计　提交 6　硬件输入 4　硬解返回 3')==1 and '交回播放器 2' in out and '接口 5（4/-33）' in out
assert out.count('正在采样，累计帧数仅供参考')==2 and out.count('无法据此判定软解')==2
assert '硬件暂未收到新帧' in out and '硬件已收到输入，暂未出帧' in out and '硬解会话报错' in out
assert '硬解有输出　新增 72 帧　交回播放器 72 帧' in out and '正在交回已解码的帧　新增 1 帧' in out
assert '硬解有输出　新增 3 帧' in out and out.count('硬解有输出')==2
assert '65.4 °C' in out and '等待转速反馈' in out and out.count('实测 9775 RPM')==1
assert '缺少有效反馈' in out and '灯效供电尚未确认' in out
fan=parse([marker(20,'DAILY FAN 633 9800 64 9775 0 12 2'),marker(20,'DAILY FAN 650 13000 101 1 1 1 1')])['20']
assert any('Fan peak_C=63.3 target_rpm=9800 PWM=64% measured_rpm=9775 state=ok' in s for s in fan.report())
# An attached host can miss early feedback. Its maximum is scoped to
# the capture and remains available after the fan has stopped.
rows=[marker(20,'DAILY FAN 633 9800 64 9775 0 12 2'),
      marker(20,'DAILY FAN 569 7000 50 7240 0 12 2'),
      marker(20,'DAILY FAN 567 7000 50 13251 0 12 2'),
      marker(20,'DAILY FAN 450 0 0 -1 0 12 2'),
      marker(21,'DAILY FAN 610 7000 50 -1 0 12 2'),
      marker(21,'DAILY FAN 610 7000 50 5299 0 12 2'),
      marker(21,'DAILY FAN 460 0 0 8800 5 12 2')]
captured=parse(rows)
assert 'Fan valid_feedback_max_rpm=9775 (this USB capture)' in captured['20'].report()
assert 'Fan valid_feedback_max_rpm=unobserved (this USB capture)' in captured['21'].report()
assert '97%（9521 mAh）' in out and '2.557 W' in out and '剩余 0%' in out and '剩余 50%' not in out
assert out.count('剩余电量暂不可用')==2 and out.count('stale')==2
print('Power samples, USB input, placeholder rejection and stale desktop readings OK')
print('Daily USB report per boot, complete numeric markers and no payload pass')

# The Mac's own enumeration can precede the first readable guest marker.
udc='2.0s USB [[4617, 1, 72]]'
hs='2.0s USBHOST link_bps=480000000 interfaces=pending'
ss='2.0s USBHOST link_bps=5000000000 interfaces=present'
assert list(parse([udc,hs])['72'].report())==['USB Mac negotiated=480 Mb/s interfaces=pending']
for invalid in (['2.0s USB [[6353, 53261, 72]]',ss],[udc,'2.0s USB []',ss],
                [udc,ss.replace('2.0s','3.1s')],[udc,ss.replace('5000000000','1')],
                [udc.replace('72]]','72], [4617, 1, 73]]'),ss],[udc,'',ss],[ss]):
    assert not parse(invalid)
links=parse([udc,hs,udc,ss,udc.replace('72','73'),hs,marker(72,'DAILY OTG 9 4 16777729 0 5123')])
assert links['72'].mac_link==('5 Gb/s','present') and links['73'].mac_link==('480 Mb/s','pending')
assert links['72'].usb[0].endswith('port2=10 Gb/s')
# Replug retains the last real OTG observation, even though the new cable
# negotiates at USB2 speed. A PHY request alone does not count as USB3.
usb=parse([marker(12,'DAILY TYPEC 4 0 9 528 0'),
           marker(12,'DAILY USBROLE 7 76 5 32'),
           marker(12,'DAILY XHCI 10 16777729 0 5123'),
           marker(12,'DAILY XHCI 8 19 29 3'),
           marker(12,'DAILY USBSPEED 5 0'),
           marker(12,'DAILY OTG 9 4 16777729 0 5123'),
           marker(12,'DAILY USBSPEED 5 5'),marker(12,'DAILY USBSPEED 0 4'),
           marker(12,'DAILY XHCI 10 0 4097 4294967295'),
           marker(12,'DAILY OTG 7 4 0 0 -1'),marker(12,'DAILY TYPEC 19 0 1 2 3')])['12']
assert usb.usb==['Type-C role=host generation=9 UCSI=0x210 errors=0',
                 'USB step=7 role=host generation=9 reason=5 detail=32',
                 'xHCI devices=1 interfaces=2 HID=0 storage=1 port1=empty port2=10 Gb/s',
                 'xHCI interrupts 19/29/3',
                 'USB device requested=10 Gb/s negotiated=480 Mb/s',
                 'OTG retained generation=9 changes=4 devices=1 interfaces=2 HID=0 storage=1 port1=empty port2=10 Gb/s',
                 'USB device requested=10 Gb/s negotiated=10 Gb/s',
                 'xHCI devices=0 interfaces=0 HID=0 storage=0 port1=connected, disabled port2=unavailable']
assert set(usb.usb)<=set(usb.report())
qmp=parse([marker(12,'DAILY USBROLE 1 0 7 24816'),marker(12,'DAILY USBROLE 1 11 0 3'),
           marker(12,'DAILY USBROLE 2 12 8 256'),marker(12,'DAILY USBROLE 1 0 7 24820'),
           marker(12,'DAILY USBROLE 1 0 7 49152'),marker(12,'DAILY USBROLE 1 0 14 1')])['12']
assert qmp.usb==['USB QMP role=unknown generation=0 path=HS status=readback offset=0x183c',
                 'USB QMP role=device generation=1 path=SS CC2 status=ok',
                 'USB QMP role=host generation=1 path=failed status=timeout PCS=0x40']
mapped=parse([marker(12,'DAILY XHCI 13 412 412 0'),
              marker(12,'DAILY XHCI 14 0 0 0'),
              marker(12,'DAILY XHCI 13 -1 0 0')])['12']
assert mapped.usb==['xHCI DMA maps=412 unmaps=412 rejected=0','xHCI private IOMapper unavailable']
clocks=parse([marker(12,'DAILY USBCLOCK 1 0 1'),marker(12,'DAILY USBCLOCK 0 1 0'),
              marker(12,'DAILY USBCLOCK 4 0 0'),marker(12,'DAILY USBCLOCK 3 2 1'),
              marker(12,'DAILY USBCLOCK 2 1 2')])['12']
assert clocks.usb==['USB firmware EP1 OUT source=UTMI cleared=device-reset',
                     'USB firmware EP0 source=PIPE cleared=clock-resume']
preboot=parse([marker(12,'DAILY USBBOOT 1 0'),marker(12,'DAILY USBBOOT 2 1'),
               marker(12,'DAILY USBBOOT 0 0'),marker(12,'DAILY USBBOOT 3 2')])['12']
assert preboot.usb==['USB firmware EP1 OUT cleared by device reset, inherited_PIPE=0',
                     'USB firmware EP1 IN cleared by device reset, inherited_PIPE=1']
handoff=parse([marker(12,'DAILY USBROLE 2 11 2 12'),
               marker(12,f'DAILY USBROLE 2 11 2 {0x1810<<2}'),
               marker(12,f'DAILY USBROLE 2 11 2 {0x1040<<2}')])['12']
assert handoff.usb[0].endswith('check=lane selection_code=E60E3003')
assert handoff.usb[1].endswith('check=bulk-out flags=0x810 selection_code=E60E2810')
assert handoff.usb[2].endswith('check=idle flags=0x040 selection_code=E60E2040')
park=parse([marker(12,'DAILY USBROLE 2 12 8 29'),marker(12,'DAILY USBROLE 2 12 8 28'),
            marker(12,'DAILY USBROLE 2 12 10 40'),marker(12,'DAILY USBROLE 2 12 11 7'),
            marker(12,'DAILY USBROLE 2 12 11 36'),marker(12,'DAILY USBROLE 2 12 13 49'),
            marker(12,'DAILY USBROLE 2 12 5 53'),marker(12,'DAILY USBROLE 2 12 2 57')])['12']
assert [e.split()[-1] for e in park.usb]==['suspend=PIPE-halt','PCS=0x07','resume=PIPE-enable','suspend=mode',
                                          'suspend=idle','suspend=lane-owner','suspend=reset-busy','suspend=UDC-busy']
halt=parse([marker(12,'DAILY USBHALT 99 3 0'),marker(12,'DAILY USBHALT 99 16 2'),
            marker(12,'DAILY USBHALT 99 3 24'),marker(12,'DAILY USBHALT 256 0 0')])['12']
assert halt.usb==['USB device soft reset exit=0x63 link=3 stop=0',
                  'USB device soft reset exit=0x63 link=3 stop=24']
pipe=parse([marker(13,'DAILY USBPIPE 0 0 0 0'),marker(13,'DAILY USBPIPE 1 0 0 0'),
            marker(13,'DAILY USBPIPE 2 12 31 1'),marker(13,'DAILY USBPIPE 0 1 0 0'),
            marker(13,'DAILY USBPIPE 1 0 0 -1'),marker(13,'DAILY USBPIPE 9 1 2 0')])['13']
assert pipe.usb==['USB bulk ready received=0 sent=0 errors=0',
                  'USB bulk online received=0 sent=0 errors=0',
                  'USB bulk offline received=393216 sent=1015808 errors=1']
rgb=parse([marker(18,'DAILY RGB 1 1 63 2 0 3 0'),marker(19,'DAILY RGB 1 0 63 2 0 2 0')])
assert 'RGB PD=1 SUID=1 zones=0x3f source=board pending=0x00 ACK=3 errors=0' in rgb['18'].report()
assert not any(row.startswith('RGB ') for row in rgb['19'].report())
print("USB Type-C, OTG, bulk, RGB and actual port negotiation reports OK")

wcd=parse([marker(11,'DAILY WCDPATH 2 3 9 0 1 3 0 16 0 0'),
           marker(11,'DAILY WCDPATH 2 3 14 9 1545 515 0 245 1031 0'),
           marker(11,'DAILY WCDPATH 3 1 15 0 1 3 0 245 0 72'),
           marker(11,'DAILY WCDPATH 0 0 1 0 0 0 0 0 0 0'),
           marker(11,'DAILY WCDPATH 0 1 17 0 0 0 0 0 0 0'),
           marker(11,'DAILY WCDPATH 2 1 15 0 1 3 0 245 0 256')])['11']
assert len(wcd.usb)==3 and 'AUX-enable attempts=3 stage=line-level' in wcd.usb[0]
assert 'restore_pending=1' in wcd.usb[1] and 'reg=0x407' in wcd.usb[1]
assert 'AUX-restore attempts=1 stage=ready' in wcd.usb[2]
dp=parse([marker(14,'DAILY DPALT 45 707 1 0'),
          marker(14,'DAILY DPALT 45 643 1 0'),
          marker(14,'DAILY DPHEAD 1 1 1 1'),
          marker(14,'DAILY DPLINK 1 643 1 300 4 540000 3840 2160 60000'),
          marker(14,'DAILY DPDPU 4 9 3840 2160 60000 2 1'),
          marker(14,'DAILY DPTRACE 12 1 643 49 0 2 0 4 540000'),
          marker(14,'DAILY DPTRACE 6 3 708 20 262144 0 0 0 0'),
          marker(14,'DAILY DPTRACE 6 3 708 20 262144 5 0 0 0'),
          marker(14,'DAILY DPHIST 9 3840 2160 60000 4 540000 298 3 0'),
          marker(14,'DAILY DPHIST 9 3840 2160 60000 4 540000 298 0 0'),
          marker(14,'DAILY DPHIST 0 0 0 0 0 0 0 0 10'),
          marker(14,'DAILY DPHEAD 1 1 1')])['14']
assert dp.usb==[
    'DP pin=C lanes=4 reverse=0 HPD=1 IRQ=0 errors=0',
    'DP head stage=1 nub=1 tree=1 attached=1',
    'DP link stage=1 tries=1 AUX=300 lanes=4 rate_kHz=540000 timing=3840x2160@60.000',
    'DP DPU stage=4 seq=9 timing=3840x2160@60.000 pipes=2 flips_submitted=1',
    'DP retained phase=trained pin=C reverse=0 tries=1 AUX=49 last_fault=0x0 EDID_blocks=2 TMDS_limit_kHz=0 lanes=4 rate_kHz=540000',
    'DP retained phase=EDID pin=D reverse=0 tries=3 AUX=20 last_fault=0x40000 EDID_blocks=0 TMDS_limit_kHz=0 lanes=0 rate_kHz=0',
    'DP retained seq=9 timing=3840x2160@60.000 lanes=4 rate_kHz=540000 frames_latched=298 format=BGRA+RGBA16F error=0',
    'DP retained no confirmed scan error=10'],dp.usb
lost=parse([marker(41,'DAILY DPLINK 94 643 1 20 0 0 0 0 0'),
            marker(41,'DAILY DPLINK 95 643 1 20 0 0 0 0 0'),
            marker(41,'DAILY BTHCI 7 7 3 64633 64633 1 0 0')])['41']
assert lost.usb==['DP link stopped stage=94 reason=DP_COM-restore tries=1 AUX=20']
assert any('0xfc79 rejected' in line for line in lost.report())
print('HES DP reports separate HPD, training, DPU submission and retained confirmed scans')

snd=parse([marker(15,'DAILY DPAHIST 1 74 0 0'),marker(15,'DAILY DPAHIST 3 85 1 10'),
           marker(15,'DAILY DPAHIST 1 0 1 3'),marker(15,'DAILY DPAHIST 0 0 0 1'),
           marker(15,'DAILY DPAHIST 0 0 1 99'),marker(15,'DAILY DPAUDIO 3 2 4')])['15']
assert snd.usb==['DisplayPort audio streams=1 confirmed_10ms=74 faults=0 last_stage=0',
                 'DisplayPort audio streams=3 confirmed_10ms=85 faults=1 last_stage=10']
assert any('DSP write confirmed' in s for s in snd.report())

# Only counters from the driver can appear here. A toggled GUI switch or
# a submitted scan isn't evidence that this radio has observed a report.
link=parse([marker(27,'DAILY BTHCI 42 41 2 8258 8258 12 1 8257'),
            marker(27,'DAILY BTSCAN 1 2 3 4 1 8204 12 5 103'),
            marker(27,'DAILY BTADDR 1 0 0 1 1 0 2 0 2100242'),
            marker(27,'DAILY BTADDR 5 0 1 1 1 0 2 0 0'),
            marker(27,'DAILY BTADDR 0 1 0 1 3 0 2 0 0'),
            marker(27,'DAILY BTSCAN 1 2 3 4 1 8204 300 0 0'),
            marker(27,'DAILY BTHCI 1 1 1 1 -1 1 1 1'),
            marker(27,'DAILY RGBLINK 7 1 1 2 4 1 9 0 6'),
            marker(27,'DAILY RGBRAIL 0 1800 5'),
            marker(27,'DAILY RGBRAIL 0 1300 7'),
            marker(27,'DAILY RGBLINK 1 1 1 5 4 1 9 0 6'),
            marker(27,'DAILY FANROUTE 4 10 19 18 1 0'),
            marker(27,'DAILY FANCTRL 4 4 70 4 164 160 4'),
            marker(27,'DAILY FANCTRL 4 4 70 0 164 160 1'),
            marker(27,'DAILY HAPTICPROBE 1 3 0 2'),
            marker(27,'DAILY HAPTICPROBE 0 0 37760 1'),
            marker(27,'DAILY HAPTICPLAY 0 8 37760 0'),
            marker(27,'DAILY HAPTICPLAY 1 0 37760 7'),
            marker(27,'DAILY HAPTICPLAY 0 0 37760 1'),
            marker(27,'DAILY FANROUTE 5 10 19 18 1 0')])['27']
lines=list(link.report())
reject=parse([marker(76,'DAILY BTSCAN 0 54 0 0 54 8204 18 0 0')])['76']
assert any('invalid command parameters' in t for t in reject.report())
assert not any('invalid command parameters' in t for t in lines)
assert any('Hamilton HCI commands=42 replies=41 resets=2' in line and 'last_timeout=2041' in line for line in lines)
assert any('last_error=200c/0c reports=5/103' in line for line in lines)
assert any('local_address_acks=1/1' in line and 'LE_started=2' in line and
           'first_error_after_reset=200c/12' in line for line in lines)
assert any('RGB routes=7 registry=1 queries=1/2 responses=4 malformed=1' in line for line in lines)
assert any('L1B_E0 request 1800mV mode=5 acknowledged' in line for line in lines)
assert any('Fan last route=LPG stage=10 ID=13/12 probes=1 retry=0' in line for line in lines)
assert any('Fan cause=4 LPG+0x46 mismatch requested=0xa4 observed=0xa0 shutdown_errors=0x4' in t for t in lines)
assert any('left probe=read0' in t for t in lines) and any('right probe=ready' in t for t in lines)
assert any('left play=RAM active' in t for t in lines) and any('right play=no RAM state' in t for t in lines)
for sample,expected in [('65537 3 1','off_ready=1 reset_ready=1'),('65536 1 1','off_ready=1 reset_ready=0'),
                        ('2 3 0','off_ready=0 reset_ready=0'),('-1 0 0','off_ready=0 reset_ready=0')]:
    pwr=parse([marker(63,'DAILY PSCI '+sample),marker(63,'DAILY PSCI 2 1 1'),
               marker(63,'DAILY PSCI -1 3 1'),marker(63,'DAILY PSCI 65536 4 1')])['63']
    assert any(expected in line for line in pwr.report())
btguest=Path(__file__).with_name('guest-bluetooth.command').read_text()
subprocess.run(['/bin/zsh','-fn'],input=btguest,text=True,check=True)
body=btguest.split("print '蓝牙状态")[0]
def bt_card(state,hci,scan,extra=''):
    text=f'"HESBtBoot" = "{state}"\n"HESBtHci" = "{hci}"\n"HESBtScan" = "{scan}"'
    return subprocess.run(['/bin/zsh','-f'],input=body+"bt_status '"+text+extra+"'\n",text=True,capture_output=True)
empty='0 0 0 0 0 0 0 0 0'
live='3 0 9 1 1 1 1 1 3 0 0 1 0 1 0'
seen='32 31 1 8258 8204 12 1 8257'
assert '固件或身份应答' in bt_card('-1 7 9 1 3 1 1 1 3 0 0 0 0 0 0',seen,empty).stdout
assert '未接管' in bt_card('3 0 9 1 1 1 1 1 3 0 0 0 0 0 0',seen,empty).stdout
assert '等待控制器应答' in bt_card(live,'1 0 0 3075 0 0 0 0',empty).stdout
assert '拒绝过扫描' in bt_card(live,seen,'0 1 0 0 1 8204 12 0 0').stdout
assert '尚未收到设备报告' in bt_card(live,seen,'1 0 1 2 0 0 0 0 0').stdout
assert '发现报告' in bt_card(live,seen,'1 0 1 2 0 0 0 1 43').stdout
snap=bt_card(live,'336 336 2 8204 64828 1 0 0','10 87 0 97 0 0 0 0 725',
             '\n"HESBtDelivery" = "101 3 7 3 600 0 21540"\n"HESBtAddress" = "1 1 0 1 1 0 87 0 16595969"')
assert snap.returncode==0 and '声明可发现 3' in snap.stdout and '系统已读串口 21540' in snap.stdout
resume=parse([marker(7,'DAILY '+row) for row in [
    'BTBOARD 46 243 1','BTBOARD 46 300 1','BTRECOVER 2 3 1 1 10 1','BTRECOVER 5 1 1 1 1 1',
    'PANELRATE 60 3 2 0 0 165','PANELRATE 61 3 2 0 0 165',
    'VTFLOW 6 4 3 2 1 5 4 -33 4 7 8 5 4 2','VTFLOW 2 0 0 0 0 0 0 -2147483649 0 0 0 0 0 0',
    'FANBUSY 0 1 1','RGBIDS 2 1 1','RGBIDS 8 8 0']])['7']
resume_text='\n'.join(resume.report())
for text in ('bytes_changed=243 NVM_sent=1','state=online attempts=3','TE_confirmed=60Hz',
             'decoded=3 returned=2','stage=4/-33','pauses=1','candidates=2 probing=2'):
    assert text in resume_text,text
hid=parse([marker(7,'DAILY BTHID 2 7 3 11 17 1 2 64 40 0'),
           marker(7,'DAILY BTHID 99 7 9 11 17 1 2 64 40 0'),
           marker(7,'DAILY BTHID 99 7 3 11 17 1 2 32 40 0'),
           marker(7,'DAILY BTHID 99 7 3 11 17 1 0 64 40 0'),
           marker(7,'DAILY BTHID 99 7 3 11 17 1 2 64 40 4')])['7']
assert any('HID reports=2/7' in s and 'scan=active-1M window/interval=40/64' in s for s in hid.report())
focus=parse([marker(7,'DAILY BTFOCUS 5 4 3 1 2 8'),marker(7,'DAILY BTFOCUS 5 6 3 1 2 8'),
             marker(7,'DAILY BTFOCUS 6 4 5 1 2 8'),marker(7,'DAILY BTFOCUS 7 4 3 -1 2 8')])['7']
assert any('hints=5 matched=4 accepted=3 ACL_link_events_BR_LE=1/2 directed_reports=8' in s for s in focus.report())
classic=parse([marker(7,'DAILY BTCLASSIC 30 24 6 0 1 8 3 15 1 0 0 0 1'),
               marker(7,'DAILY BTCLASSIC 99 24 6 0 1 8 3 16 1 0 0 0 1'),
               marker(7,'DAILY BTCLASSIC 99 24 6 0 1 8 3 10 5 0 0 0 1')])['7']
assert any('classic requests=30 done=24 cancel=6 reports=0' in s and
           'access=GIAC length=8 mode=EIR mask(EIR/RSSI/standard)=111 filter=clear' in s
           for s in classic.report())
assert '厂商命令 fd3c' in snap.stdout and '命令错误' not in snap.stdout
delivery=parse([marker(7,'DAILY BTDELIVERY 101 3 7 3 600 0 21540'),
                marker(7,'DAILY BTDELIVERY 0 1 7 3 600 0 21540')])['7']
assert any('connectable_reports=101 discoverable_flags=3' in s for s in delivery.report())
assert '实体蓝牙配置 3 次' in bt_card(live,seen,empty,'\n"HESBtHw" = "3"').stdout
assert '实体蓝牙配置' not in bt_card(live,seen,empty,'\n"HESBtHw" = "-1"').stdout
assert 'Bluetooth physical_profile_reads=2' in parse([marker(3,'DAILY BTHW 2 0 0')])['3'].report()
assert bt_card('3 0 1',seen,empty).returncode!=0
assert bt_card(live,seen,empty+' 0').returncode!=0
routes=guest.split("print '电量与功率")[0]
for sec in [35,40,45]:
    routes+=f'''show_fan_sample '"HESFanSample" = "{sec} 654 0 0 -1 1 0 2"
"HESFanRoute" = "4 10 19 18 1 0"'\n'''
out=subprocess.check_output(['/bin/zsh','-f'],input=routes,text=True)
assert out.count('PWM 控制器，型号不符 13/12')==1
print('Offline Bluetooth status, per-port RGB and bounded fan retry diagnostics OK')

e=parse([marker(29,'DAILY UCSI 5 0 8 3221225472 544 0 3 2'),
         marker(29,'DAILY UCSI 5 8 8 0 0 0 0 0'),
         marker(29,'DAILY SENSORFS 81 16 2 0 1 1 4 6'),
         marker(29,'DAILY SENSOPEN 1 0 1 0 2 3 4 5'),
         marker(29,'DAILY SENSOPEN 0 0 0 0 0 0 -1 0'),
         marker(29,'DAILY IMUEVENT 2 3 4 5 6 7 8 9'),
         marker(29,'DAILY UNIT 1 1 1'),
         marker(29,'DAILY UNIT 1 0 1'),
         marker(29,'DAILY UNIT 2 1 1'),
         marker(29,'DAILY IMUDROP 3 4 5 6 7 8 9 10'),
         marker(29,'DAILY IMUDROP 0 0 -1 0 0 0 0 0'),
         marker(29,'DAILY IMUEVENT 1 0 0 0 0 0 4294967296 0'),
         marker(29,'DAILY RGBQUERY 4 0 0 0'),
         marker(29,'DAILY RGBQUERY -1 1 0 0')])['29']
assert e.usb==['UCSI op=status phase=5 last=status CCI=0xc0000000 bytes=544 rc=0 setup=1 status=0 errors=2']
assert any('nonempty_dirs=1/1 RGB_reads=4 IMU_reads=6' in row for row in e.report())
assert any('RGB lookup empty=4 rejected=0' in row for row in e.report())
assert any('product read/miss=1/0 misses RGB=1 IMU=0 library=2 platform=3 registry=4 other=5' in row for row in e.report())
assert any('HES unit bound=1 published=1 match=1' in row for row in e.report())
assert any('rejects wire=3 ACK=4 event=5 vector=6 discovery=7 source=8 stale=9 inactive=10' in row for row in e.report())
assert any('config=2 empty=3 notices=4 events_failed=5 QMI_failed=6 last=7 malformed=8 HID_failed=9' in row for row in e.report())
for hz in (60,90,120,165,185,240):
    events=parse([marker(1,'DAILY '+row) for row in [
        f'PANELRATE {hz} 3 2 0 0 165', 'VIDEO 6 0 0 2 3 5239 0 1034 1034 992 0 6129 0 0',
        'VTRECOVER 1 600 1 1 1635148593 1920 1080 1','VTRECOVER -1 1 1 1 1 1 1 1',
        'USBRESET 1 1 0 1 8389121 1 2 17','USBRESET 0 1 0 1 0 1 1 17']])['1']
    results='\n'.join(events.report())
    assert f'TE_confirmed={hz}Hz' in results and 'opened=1034 closed=1034 decoded=992' in results
    assert 'output_resumed=1 last_codec=avc1' in results
    assert 'retained=1 count=2' in results and 'USB disconnect' not in results
