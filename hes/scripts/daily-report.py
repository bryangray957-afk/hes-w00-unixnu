"""Read complete numeric HES markers per USB enumeration. No payload or network identifiers."""
from __future__ import annotations
from dataclasses import dataclass,field
from pathlib import Path
import re,sys

WIDTH=dict(NET=8,RATE=6,JOIN=3,WIFI=3,WLANUI=7,SCAN=8,SCANWAIT=1,EDGE=3,BAT=3,POWER=8,GAUGE=3,GAUGERX=7,PACK=5,
           SYSTEMLIGHT=3,LIGHTOWNER=3,SENSOR=3,ALSHID=3,BTSTEP=3,BTTLV=3,BTACK=3,BTIO=3,BTFIFO=3,BTIRQ=3,
           ALS=3,AUDIO=3,AMP=3,AMPBUS=3,AMPPIN=3,SOUND=3,BTID=3,GAUGERAW0=6,GAUGERAW1=6,FG=5,
           REFRESH=4,BTCLIENT=4,APPS=3,FGCC=4,SHARED=1,BTTTY=7,BTRX=6,BTHCI=8,BTSCAN=9,BTADDR=9,BTDELIVERY=7,BTCLASSIC=13,BTHID=10,BTFOCUS=6,BTFRONT=3,QBG=3,QSYNC=3,RTC=2,BTSVC=3,BTHW=3,MEDIUM=1,WLANLINK=5,
           HAPTICPROBE=4,HAPTICPLAY=4,RGBRAIL=3,RGBIDS=3,FANBUSY=3,
           BTBOARD=3,BTRECOVER=6,PANELRATE=6,VTFLOW=14,VTRECOVER=8,VIDEO=14,USBRESET=8,
           MOTION=6,UNIT=3,RGB=7,RGBLINK=9,RGBQUERY=4,SENSORFS=8,IMUEVENT=8,IMUDROP=8,SENSOPEN=8,FAN=7,FANROUTE=6,FANCTRL=7,RGBPOWER=3,PSCI=3,SENSORPD=6,HAPTIC=7,HAPTICERR=3,MIC=3,DPAUDIO=3,DPAHIST=4,TYPEC=5,UCSI=8,USBROLE=4,USBHALT=3,USBSPEED=2,USBPIPE=4,XHCI=4,OTG=5,USBCORE=13,
           DPALT=4,DPLINK=9,DPHEAD=4,DPDPU=7,DPHIST=9,DPTRACE=9,WCDPATH=10,USBBOOT=2,USBCLOCK=3,USBGCC=7,KGUARD=6)
LINE=re.compile(r'(\d+) (?:tick=\d+ #(?:priority-|critical-|frame-)?\d+ )?MARK (.*)')
SAMPLE=re.compile(r'DAILY ([A-Z]+[01]?)((?: -?\d{1,10}){1,14})')
PMIC=re.compile(r'PMIC n=(\d{1,10}) rc=(\d{1,10}) retry=(\d{1,2}) peak_ms=(\d{1,10})')
READ=re.compile(r'PMIC READ reg=(\d{1,3}) value=(\d{1,3}) n=(\d{1,10})')
DISPLAY=re.compile(r'DPU (DBV|FADE|DBVWAIT|DBVCMD|DBVDEFER|DBVERR|ALSSET|TOUCHGATE)((?: [a-fA-F0-9]{1,8}){3})')
TOUCH=re.compile(r'(\d+) tick=\d+ TOUCH touch_events=\d+ contact_frames=(\d+) active_contacts=\d+ hid_paired=1 hid_down=(\d+) hid_up=(\d+) hid_errors=(\d+) goodix_stage=9')

def fan_sample(value):
    peak,want,pwm,rpm,error,kind,light=value
    if not (-1<=peak<=1250 and want in (0,7000,9800,12400) and
            (20<=pwm<=100 if want else pwm==0) and -1<=rpm<=20000 and 0<=error<=9 and
            kind in (0,2,11,12,17) and (not want or kind and not error) and -3<=light<=2):
        return
    reason=('ok','identity','busy','pins','command','timing','stall','overspeed','stale','unknown-output')[error]
    temp=f'{peak/10:.1f}' if peak>=0 else 'unknown'
    seen=rpm if rpm>=0 else 'pending'
    return f'Fan peak_C={temp} target_rpm={want} PWM={pwm}% measured_rpm={seen} state={reason} LPG={kind} light_en={light}'

def power_sample(value):
    """Only pair readings from the same completed GLINK round."""
    if len(value)!=8:return
    ms,flags,pct,remaining,mv,raw,uv,ua=value
    known,online,ready,dummy=(bool(flags&(1<<i)) for i in range(4))
    if (not 0<=ms<=0xffffffff or not 0<=flags<640 or online and not known or ready and dummy or
        (flags&32 and (not ready or not online or flags>>7!=1)) or
        (flags&64 and not ready) or not (mv==0 or 2500<=mv<=5000) or
        not (raw==-2147483648 or -20000000<=raw<=20000000) or
        not (uv==-1 or 3500000<=uv<=22000000) or not -1<=ua<=10000000 or
        (not online and (uv!=-1 or ua!=-1)) or
        (ready and (not 0<=pct<=100 or not -1<=remaining<=20000)) or
        (not ready and (pct!=-1 or remaining!=-1))):return
    src='OEM' if flags&64 else 'BATTMGR' if ready else 'placeholder' if dummy else 'unavailable'
    returning=str(pct)+'%' if ready else 'unavailable'
    current='unknown' if raw==-2147483648 else str(raw)
    power=f'{uv*ua/1e12:.3f}' if online and uv>=0 and ua>=0 else 'unknown'
    return (f'Power ms={ms} remaining={returning} remaining_mAh={remaining if remaining>=0 else "unknown"} '
            f'source={src} battery_mV={mv or "unknown"} battery_current_raw={current} '
            f'USB={"on" if online else "off" if known else "unknown"} USB_input_W={power} '
            f'dark={int(bool(flags&16))} status={flags>>7}')

USB_ROLES={0:'unknown',1:'detached',2:'power-only',3:'device',4:'host',5:'display'}
DEVICE_SPEED={0:'480 Mb/s',1:'12 Mb/s',4:'5 Gb/s',5:'10 Gb/s'}
HOST_SPEED={1:'12 Mb/s',2:'1.5 Mb/s',3:'480 Mb/s',4:'5 Gb/s',5:'10 Gb/s'}

def usb_ports(tree,p0,p1):
    def port(value):
        if value==0xffffffff:return 'unavailable'
        if not value&1:return 'empty'
        if not value&2:return 'connected, disabled'
        return HOST_SPEED.get((value>>10)&15,'unknown')
    return (f'devices={tree&255} interfaces={(tree>>8)&255} HID={(tree>>16)&255} '
            f'storage={tree>>24} port1={port(p0)} port2={port(p1)}')

def usb_event(key,value):
    if any(x<0 or x>0xffffffff for x in value):return
    if key=='DPALT':
        state,mode,sub,err=value
        pin,mux=mode&63,(mode>>6)&3
        if sub>1 or state&7 not in USB_ROLES:return
        if not mode:return f'DP detached subscription={sub} errors={err}'
        if not ((mux==2 and pin in (3,5)) or (mux==3 and pin in (4,6))):return
        return (f'DP pin={chr(64+pin)} lanes={4 if mux==2 else 2} reverse={(mode>>8)&1} '
                f'HPD={(mode>>9)&1} IRQ={(mode>>10)&1} errors={err}')
    elif key=='WCDPATH':
        kind,count,step,detail,rcg,flags,pads,io,reg,mg=value
        tasks=('USB-enable','USB-restore','AUX-enable','AUX-restore')
        steps=('','map','vote','halt','clock-source','SE-owner','protocol','pad','bias',
               'line-level','snapshot','timing','read','write','switch','ready','ownership')
        if not (kind<len(tasks) and count and 0<step<len(steps) and detail<=65 and
                not rcg&~0x371f and flags<1024 and not pads&0xc000c000 and
                io<256 and reg<0x500 and mg<=255):return
        return (f'WCD {tasks[kind]} attempts={count} stage={steps[step]} detail={detail} '
                f'rcg={rcg:#x} protocol={flags&255} fifo_disabled={(flags>>8)&1} '
                f'restore_pending={flags>>9} pads={pads:#x} lines={io:#x} reg={reg:#x} MG={mg:#x}')
    elif key=='DPAHIST':
        streams,completed,errors,stage=value
        if stage>15 or completed<streams or bool(stage)!=bool(errors):return
        return (f'DisplayPort audio streams={streams} confirmed_10ms={completed} '
                f'faults={errors} last_stage={stage}')
    elif key=='DPTRACE':
        phase,attempts,mode,aux,bad,blocks,tmds,lanes,khz=value
        steps=('','head','clock','PHY','AUX-switch','DPCD','EDID','modes','sink','PLL',
               'training','pixel','trained','link-lost','scanout','teardown')
        mux=(mode>>6)&3
        pin=mode&63
        if not (0<phase<len(steps) and attempts<=3 and blocks<=4 and tmds<=637500 and
                mode<=1023 and mode&0x200 and bad<=0xffffffff and
                ((mux==2 and pin in (3,5)) or (mux==3 and pin in (4,6))) and
                ((not lanes and not khz) or (lanes in (1,2,4) and khz in (162000,270000,540000)))):return
        return (f'DP retained phase={steps[phase]} pin={chr(64+pin)} reverse={(mode>>8)&1} '
                f'tries={attempts} AUX={aux} last_fault={bad:#x} EDID_blocks={blocks} '
                f'TMDS_limit_kHz={tmds} lanes={lanes} rate_kHz={khz}')
    elif key=='DPHEAD':
        stage,nub,tree,attached=value
        if stage in (1,2,4,5,6) and max(nub,tree,attached)<=1:
            return f'DP head stage={stage} nub={nub} tree={tree} attached={attached}'
    elif key=='DPLINK':
        stage,mode,attempts,aux,lanes,khz,w,h,mhz=value
        if stage in (91,92,93,94) and lanes in (0,1,2,4):
            reason=('scanout-drain','AUX-restore','link-init','DP_COM-restore')[stage-91]
            return f'DP link stopped stage={stage} reason={reason} tries={attempts} AUX={aux}'
        if stage in (0,1,2,3,4,5,6) and lanes in (0,1,2,4):
            return (f'DP link stage={stage} tries={attempts} AUX={aux} lanes={lanes} '
                    f'rate_kHz={khz} timing={w}x{h}@{mhz/1000:.3f}')
    elif key=='DPDPU':
        stage,seq,w,h,mhz,pipes,requests=value
        if stage in (0,1,3,4,11,12,13,14,15,91,92,93) and pipes in (1,2):
            return (f'DP DPU stage={stage} seq={seq} timing={w}x{h}@{mhz/1000:.3f} '
                    f'pipes={pipes} flips_submitted={requests}')
    elif key=='DPHIST':
        seq,w,h,mhz,lanes,khz,frames,fmt,err=value
        if not seq:
            if err and not any(value[:-1]):return f'DP retained no confirmed scan error={err}'
            return
        if (not 640<=w<=3840 or not 480<=h<=2560 or not 23000<=mhz<=241000 or
                lanes not in (1,2,4) or khz not in (162000,270000,540000) or fmt>3 or bool(fmt)!=bool(frames)):return
        formats=('none','BGRA','RGBA16F','BGRA+RGBA16F')
        return (f'DP retained seq={seq} timing={w}x{h}@{mhz/1000:.3f} lanes={lanes} rate_kHz={khz} '
                f'frames_latched={frames} format={formats[fmt]} error={err}')
    elif key=='UCSI':
        phase,cmd,fault,cci,n,rc,progress,errors=value
        ops=('status','PPM-reset','enable','capability','notify')
        faults=('ok','timeout','geometry','write','read','version','connector','ack','status','setup','DP-active','not-queued')
        if phase>7 or cmd>=len(ops) or fault>=len(faults) or progress>7:return
        return (f'UCSI op={ops[cmd]} phase={phase} last={faults[fault]} CCI={cci:#x} bytes={n} '
                f'rc={rc} setup={(progress>>1)&1} status={(progress>>2)&1} errors={errors}')
    elif key=='TYPEC':
        role,_,seq,version,err=value
        if role in USB_ROLES:
            return f'Type-C role={USB_ROLES[role]} generation={seq} UCSI=0x{version:x} errors={err}'
    elif key=='USBGCC':
        stage,active,gdsc,master,phy,cfg,agg=value
        if stage>0x37 or active>1:return
        if active and (gdsc,master,phy,cfg,agg)!=(0xfa22f800,0x08000001,0xfa222800,0x08000001,0x08000001):return
        return (f'USB clock handoff stage={stage:#x} inherited={active} GDSC={gdsc:#010x} '
                f'MASTER={master:#010x} PHY={phy:#010x} CFG={cfg:#010x} AGG={agg:#010x}')
    elif key=='USBCLOCK':
        pair,pipe,reset=value
        if pair in (0,1,2,3) and pipe in (0,1) and reset in (0,1):
            endpoint=('EP0','EP1 OUT','EP1 IN','EP1 OUT+IN')[pair]
            return (f'USB firmware {endpoint} source={"PIPE" if pipe else "UTMI"} '
                    f'cleared={"device-reset" if reset else "clock-resume"}')
    elif key=='USBBOOT':
        pair,pipe=value
        if pair in (1,2,3) and pipe in (0,1):
            endpoint=('','OUT','IN','OUT+IN')[pair]
            return f'USB firmware EP1 {endpoint} cleared by device reset, inherited_PIPE={pipe}'
    elif key=='USBRESET':
        kind,phase,ep,hwo,req,kept,resets,stage=value
        if (kind<=1 and phase<=4 and ep<=6 and hwo<=1 and req<=0xffffff and
            kept<=kind and resets<=8 and stage<=255 and (not kept or resets)):
            return (f'USB {"reset" if kind else "disconnect"} phase={phase} ep0={ep} '
                    f'HWO={hwo} standard={req:#08x} retained={kept} count={resets} stage={stage:#x}')
    elif key=='USBSPEED':
        req,speed=value
        if req in (0,5) and speed in DEVICE_SPEED and (req or speed<=1):
            return f'USB device requested={DEVICE_SPEED[req]} negotiated={DEVICE_SPEED[speed]}'
    elif key=='USBPIPE':
        stage,rx,tx,errors=value
        if stage>3 or (stage!=2 and any((rx,tx,errors))):return
        name=('ready','online','offline','unavailable')[stage]
        return f'USB bulk {name} received={rx*32768} sent={tx*32768} errors={errors}'
    elif key=='USBHALT':
        reason,link,error=value
        if 0<=reason<=255 and 0<=link<=15 and 0<=error<=255:
            return f'USB device soft reset exit=0x{reason:02x} link={link} stop={error}'
    elif key=='USBROLE':
        step,state,reason,extra=value
        if step==14 and state&7==4:
            return f'USB dock xHCI ready after DP fallback, generation={state>>3} wait≈{reason/10:g}s'
        if step not in range(1,14) or state&7 not in USB_ROLES:return
        if step in (1,2):
            # Qmp::selectSpeed can succeed with an HS fallback. Only
            # USBSPEED reports a negotiated speed on the device path.
            phase=('ok','mapping','handoff','pin','mux','reset','power','readback','timeout',
                   'orientation','clock','restore','session','ownership')
            if reason>=len(phase):return
            result='failed' if step==2 else 'SS' if extra&1 else 'HS'
            detail=extra>>2
            # The live suspend branch retains b.ss until the clock has
            # stopped. Cold pipe() timeouts instead report a PCS sample.
            suspend={(11,1):'mode', (6,2):'PCS-down', (13,3):'owner',
                     (12,4):'HS-select', (10,5):'PIPE-disable', (6,6):'PIPE-power',
                     (8,7):'PIPE-halt', (10,8):'PIPE-parent', (11,9):'idle',
                     (13,12):'lane-owner', (5,13):'reset-busy', (2,14):'UDC-busy'}
            stage=suspend.get((reason,detail)) if step==2 and (extra&1 or (reason,detail)==(11,9)) else None
            if stage:where=f' suspend={stage}'
            elif step==2 and reason==2 and 0x1000<=detail<=0x1fff:
                flags=detail&4095
                check={0x810:'bulk-out',0x820:'bulk-in',0x830:'bulk-pair'}.get(flags,'idle')
                where=f' check={check} flags={flags:#05x} selection_code=E60E{0x2000|flags:04X}'
            elif step==2 and reason==2 and detail in range(1,7):
                check=('','idle','reference','lane','wrapper','session','suspend')[detail]
                where=f' check={check} selection_code=E60E{0x3000|detail:04X}'
            elif step==2 and reason==10 and detail==10:where=' resume=PIPE-enable'
            elif step==2 and reason==6 and detail==11:where=' resume=PIPE-power'
            else:where=f' offset={detail:#06x}' if reason==7 else f' PCS={detail:#04x}' if reason==8 else ''
            if (reason==7 and (detail%4 or detail>=0x3000)) or (reason==8 and detail>255):return
            side=(' CC2' if extra&2 else ' CC1') if step==1 and extra&1 else ''
            return (f'USB QMP role={USB_ROLES[state&7]} generation={state>>3} '
                    f'path={result}{side} status={phase[reason]}{where}')
        return (f'USB step={step} role={USB_ROLES[state&7]} generation={state>>3} '
                f'reason={reason} detail={extra}')
    elif key=='OTG':
        seq,changes,tree,p0,p1=value
        if changes:
            return f'OTG retained generation={seq} changes={changes} '+usb_ports(tree,p0,p1)
    elif key=='USBCORE':
        stage,reason,failure,iso,gctl,sel,branch,cmd,sts,g10,g11,g27,ref=value
        if stage!=15 or reason>15 or failure>0x1ff or iso>0x1ffff:return
        names=('host','device','qscratch','guard','refs','gcc10','gcc11','pipe','select',
               'coreid','gsnpsid','prtcapdir','ss','suspended','combo','op','halted')
        off=[n for i,n in enumerate(names) if not (iso>>i)&1]
        return (f'USB core stop reason={reason} failure=0x{failure:x} '
                f'GCTL={gctl:#x} select={sel:#x} branch={branch:#x} '
                f'USBCMD={cmd:#x} USBSTS={sts:#x} GCC10={g10:#x} GCC11={g11:#x} '
                f'GCC27={g27:#x} ref={ref:#x} unmet={",".join(off) or "none"}')
    elif key=='XHCI':
        stage,a,b,c=value
        if stage==10:return 'xHCI '+usb_ports(a,b,c)
        if stage==8:return f'xHCI interrupts {a}/{b}/{c}'
        if stage==12:return f'xHCI power={a} requests={b}/{c}'
        if stage==13:return f'xHCI DMA maps={a} unmaps={b} rejected={c}'
        if stage==14:return 'xHCI private IOMapper unavailable'
        if stage==15:return f'xHCI wake requests={a} immediately_ready={b} premature_U3_held={c}'
        if 1<=stage<=11:return f'xHCI stage={stage} detail={a}/{b}/{c}'

@dataclass
class Device:
    ms:int|None=None
    usb:list=field(default_factory=list)
    mac_link:tuple|None=None
    mac_cable:tuple|None=None
    waits:list=field(default_factory=list)
    ext:list=field(default_factory=list)
    chunks:list=field(default_factory=list)
    net:list=field(default_factory=list)
    joins:list=field(default_factory=list)
    light:list=field(default_factory=list)
    pets:list=field(default_factory=list)
    reads:list=field(default_factory=list)
    power:list=field(default_factory=list)
    fades:list=field(default_factory=list)
    dbv:list=field(default_factory=list)
    delays:list=field(default_factory=list)
    gates:list=field(default_factory=list)
    keylat:list=field(default_factory=list)
    dfps:list=field(default_factory=list)
    cancels:list=field(default_factory=list)
    ambient:list=field(default_factory=list)
    wakes:int=0
    touch:tuple|None=None
    stalled:int=0
    stalled_samples:int=0
    last:dict=field(default_factory=dict)
    fan_rpm_max:int=0
    down:int=0
    up:int=0
    rates:int=0
    def contact(self,counters):
        # These are unfiltered candidate frames, never a count of taps.
        # Count intervals only within one enumeration, with a paired HID.
        if self.touch and counters[0]>self.touch[0] and counters[1:]==self.touch[1:]:
            self.stalled+=counters[0]-self.touch[0]
            self.stalled_samples+=1
        self.touch=counters
    def read(self,line):
        if m:=re.fullmatch(r'VM4K ms=(\d+) free=\d+ goal=\d+ avail=\d+ wire=\d+ comp=\d+',line):
            self.ms=int(m[1])
        elif m:=re.fullmatch(r'IOWAIT match IOMedia ms=(\d+) rc=(-?\d+)',line):
            self.waits.append(tuple(map(int,m.groups())))
        elif m:=re.fullmatch(r'EXT ms alloc=(\d+) read=(\d+) hash=(\d+) first_us=(\d+)',line):
            self.ext.append(tuple(map(int,m.groups())))
        elif m:=re.fullmatch(r'EXT pages=(\d{1,2}) commands=(\d{1,5})',line):
            self.chunks.append(tuple(map(int,m.groups())))
        elif m:=PMIC.fullmatch(line):
            self.pets.append((self.ms,*map(int,m.groups())))
        elif m:=READ.fullmatch(line):
            reg,value,n=map(int,m.groups())
            if reg in (70,71) and value<=255:self.reads.append((self.ms,n,reg,value))
        elif line=='THP WAKE':self.wakes+=1
        elif m:=re.fullmatch(r'DPU (DFPS(?:OK|REST|BACK|WAKE)?)((?: [a-fA-F0-9]{1,8}){3})',line):
            a,b,c=(int(x,16) for x in m[2].split())
            rates=(60,90,120,165,185,240)
            tag=m[1]
            if ((tag=='DFPSOK' and a in rates and b in rates and a!=b and c) or
                (tag=='DFPSREST' and a in rates) or
                (tag=='DFPS' and a in rates and b<=15 and c<=3) or
                (tag=='DFPSWAKE' and a<=15 and b in rates and c in rates) or
                (tag=='DFPSBACK' and c in rates and b<=15)):
                self.dfps.append((tag,a,b,c))
                del self.dfps[:-12]
        elif m:=re.fullmatch(r'DPU CANCEL ([01]) ([01]) ([0-8]) ([01])',line):
            self.cancels.append((self.ms,*map(int,m.groups())))
        elif m:=re.fullmatch(r'DPU KEYLAT ([01]) ([a-fA-F0-9]{1,8}) ([a-fA-F0-9]{1,8})',line):
            self.keylat.append(tuple(int(x,16) for x in m.groups()))
            del self.keylat[:-32]
        elif m:=DISPLAY.fullmatch(line):
            value=tuple(int(x,16) for x in m[2].split())
            if m[1]=='DBV':self.dbv.append(value)
            elif m[1]=='FADE':self.fades.append(value)
            elif m[1]=='TOUCHGATE':self.gates.append((self.ms,*value))
            elif m[1]=='ALSSET':self.ambient.append(value)
            else:self.delays.append((self.ms,m[1],*value))
        elif m:=SAMPLE.fullmatch(line):
            key=m[1]
            value=tuple(map(int,m[2].split()))
            if WIDTH.get(key)!=len(value):return
            if key in ('BTBOARD','BTRECOVER','PANELRATE','FANBUSY','RGBIDS','VTFLOW','VTRECOVER'):
                if any(v>0xffffffff or v<0 for i,v in enumerate(value)
                       if key!='VTFLOW' or i!=7):return
                if key=='VTFLOW' and not -(1<<31)<=value[7]<(1<<31):return
                if key=='BTBOARD' and (value[0] not in (0,46) or value[1]>252 or value[2]>1):return
                if key=='BTRECOVER' and (value[0]>4 or value[4]>11):return
                if key=='PANELRATE' and (value[0] not in (0,60,90,120,165,185,240) or value[5] not in (0,60,90,120,165,185,240)):return
                if key=='FANBUSY' and (value[0]>1 or value[1]>2 or value[2]>1):return
                if key=='RGBIDS' and not (value[1]<value[0]<=8 and value[2]<=2):return
            if key=='VIDEO':
                if any(not (-(1<<31)<=v<(1<<31) if i in (0,1,2,12,13) else 0<=v<=0xffffffff)
                       for i,v in enumerate(value)):return
            if key in ('HAPTICPROBE','HAPTICPLAY'):
                side,step,chip,detail=value
                if not (side in (0,1) and 0<=step<=9 and 0<=chip<=65535 and 0<=detail<=15):return
                if key=='HAPTICPROBE' and not 1<=detail<=3:return
                if not step and (not chip or (key=='HAPTICPLAY' and detail!=7)):return
                self.last[key+str(side)]=value
                return
            if key=='KGUARD':
                irq,handlers,peak,pre,a,b=value
                if (min(value)<0 or max(value)>0xffffffff or handlers>irq or peak>=0xd0000 or
                    (a and not 120000<=a<840000) or (b and not 240000<=b<840000)):return
            if key in ('TYPEC','UCSI','USBBOOT','USBCLOCK','USBGCC','USBSPEED','USBRESET','USBPIPE','USBROLE','USBHALT','XHCI','OTG','DPALT','DPLINK','DPHEAD','DPDPU','DPHIST','DPTRACE','DPAHIST','WCDPATH','USBCORE'):
                event=usb_event(key,value)
                if event and (not self.usb or self.usb[-1]!=event):
                    self.usb.append(event)
                    if len(self.usb)>48:del self.usb[:-48]
                return
            if key=='PSCI':
                version,mask,owner=value
                if not (-0x80000000<=version<0x80000000 and 0<=mask<=3 and owner in (0,1)):return
                if (version<2 and mask) or (2<=version<0x10000 and mask!=3) or (owner and not mask):return
            if key=='FAN':
                if not fan_sample(value):return
                # Keep only real in-range feedback while the fan was requested.
                # Idle rows, residual fault readings and PWM are never proof.
                _,target,_,rpm,fault,_,_=value
                if target and not fault and 5300<=rpm<=13250:
                    self.fan_rpm_max=max(self.fan_rpm_max,rpm)
            if key=='FANROUTE':
                pin,step,gpio,sub,checks,retry=value
                if not (1<=pin<=4 and 0<=step<=11 and 0<=gpio<=255 and 0<=sub<=255 and 0<=checks<=4 and retry in (0,1)):return
            if key=='FANCTRL':
                cause,pin,reg,stage,want,got,shutdown=value
                if not (0<=cause<=8 and 1<=pin<=4 and 0x40<=reg<=0x47 and
                        1<=stage<=7 and 0<=want<=1023 and 0<=got<=255 and 0<=shutdown<=7):return
            if key in ('BTHCI','BTSCAN','BTADDR','BTDELIVERY','BTCLASSIC','BTHID','BTFOCUS') and (min(value)<0 or max(value)>0xffffffff):return
            if key=='BTFOCUS' and not value[0]>=value[1]>=value[2]:return
            if key=='BTHID':
                br,le,appearance,rsp,names,bad,kind,interval,window,policy=value
                if appearance>le or kind>4 or policy>3:return
                if not kind and (interval or window or policy):return
                if kind and not 4<=window<=interval<=65535:return
            if key=='BTCLASSIC' and (value[4]>3 or value[5]>255 or value[6]>3 or
                                     value[7] not in (0,*range(8,16)) or value[8]>4):return
            if key=='BTDELIVERY' and value[1]>value[0]:return
            if key=='BTHCI' and (max(value[3],value[4],value[7])>65535 or value[5]>255):return
            if key=='BTADDR' and (value[0]>3 or value[1]>255 or value[4]>value[3] or value[5]>256 or value[8]>0xffffff):return
            if key=='BTSCAN' and (value[5]>65535 or value[6]>255):return
            if key=='POWER':
                row=power_sample(value)
                if row:self.power.append(row)
                return
            if key=='NET' and (not self.net or value[0]!=self.net[-1][1]):
                self.net.append((self.ms,value[0],value[1]))
            if key=='RATE' and min(value)>=0:
                self.rates+=1
                self.down=max(self.down,value[0]);self.up=max(self.up,value[1])
            if key=='JOIN':self.joins.append((self.ms,*value))
            if key=='SYSTEMLIGHT' and value[0]!=2:self.light.append(value)
            if key in ('RGBQUERY','SENSORFS','SENSOPEN','IMUEVENT','IMUDROP') and (min(value)<0 or max(value)>0xffffffff):return
            if key=='UNIT' and (any(v not in (0,1) for v in value) or value[2]>min(value[:2])):return
            if key=='RGBRAIL' and (not 0<=value[0]<=6 or value[1:]!=(1800,5)):return
            if key=='RGBLINK' and not (0<=value[0]<=7 and value[1] in (0,1) and
                    0<=value[2]<=3 and 0<=value[3]<=4 and min(value[4:6])>=0):return
            if key=='RGB':
                connected,found,available,policy,pending,accepted,errors=value
                if not (0<=found<=connected<=1 and 0<=available<=63 and 0<=pending<=63 and
                    pending&~available==0 and 0<=policy<=2 and (found or not policy) and
                    (policy or not available) and 0<=accepted<=0xffffffff and 0<=errors<=0xffffffff):return
            self.last[key]=value
    def report(self):
        if self.waits:yield f'IOMedia ms/rc {self.waits}'
        if self.ext:yield f'External alloc/read/hash ms, first read us {self.ext}'
        if self.chunks:yield f'External pages/commands {self.chunks}'
        if self.pets:
            _,n,rc,retry,peak=self.pets[-1]
            yield f'PMIC last n={n} rc={rc} retry={retry} peak_ms={peak}'
            for ms,n,rc,retry,peak in self.pets:
                if not rc:continue
                later=next((p for p in self.pets if p[1]>n and p[2]==0),None)
                outcome=f'next success n={later[1]} retry={later[3]}' if later else 'no later success recorded'
                yield f'PMIC nearby VM ms={ms} n={n} rc={rc} (0x{rc:x}) retry={retry} {outcome}'
        if self.reads:yield f'PMIC reads nearby VM ms/n/reg/value {self.reads}'
        if self.dbv:yield f'DBV reports {len(self.dbv)} last dbv/level/attempts {self.dbv[-1]} max attempts {max(x[2] for x in self.dbv)}'
        if self.fades:yield f'FADE reports {len(self.fades)} last steps/delta/busy {self.fades[-1]} max delta {max(x[1] for x in self.fades)}'
        if self.delays:yield f'DBV delays nearby VM ms/event and three values {self.delays}'
        for blank,label in ((1,'off'),(0,'on')):
            values=[(ms,attempts) for state,ms,attempts in self.keylat if state==blank]
            if values:
                yield (f'DBV {label} request to ACK ms last={values[-1][0]} '
                       f'max={max(t for t,_ in values)} retries={values[-1][1]} samples={len(values)}')
        if self.cancels:yield f'DPU cancellations nearby VM ms/pending/transferred/validated/deferred {self.cancels}'
        for tag,a,b,c in self.dfps:
            if tag=='DFPSOK':yield f'DFPS TE confirmed {a}->{b} Hz change={c}'
            elif tag=='DFPSREST':yield f'DFPS TE restored {a} Hz changes={b} failures={c}'
            elif tag=='DFPSBACK':yield f'DFPS failure=0x{a:x} packets={b} prior={c} Hz'
            elif tag=='DFPSWAKE':yield f'DFPS stop request packets={a} from={b} target={c} Hz'
            else:yield f'DFPS request target={a} Hz packets={b} phase={c}'
        if self.gates or self.wakes:yield f'Touch gate nearby VM ms/block/reason/DBV {self.gates} wake gestures {self.wakes}'
        if self.ambient:yield f'ALS targets sampled {len(self.ambient)} last nits/position/DBV {self.ambient[-1]}'
        if self.touch:yield f'Paired touch frames/down/up/errors {self.touch} intervals with candidate frames and unchanged HID {self.stalled_samples} ({self.stalled} frames)'
        if self.net:yield f'NET nearby VM ms/state/result {self.net}'
        if self.joins:yield f'JOIN nearby VM ms/source/detail/state {self.joins}'
        if self.rates:yield f'Sampled en0 peak rx/tx {self.down}/{self.up} kb/s over {self.rates} intervals'
        if self.light:yield f'Backlight publication and errors {self.light}'
        if 'WLANUI' in self.last:yield f'Wi-Fi opens/client/ioctl/state/current/found/post errors {self.last["WLANUI"]}'
        if 'MEDIUM' in self.last:yield f'Wi-Fi selected medium {self.last["MEDIUM"][0]}'
        if 'WLANLINK' in self.last:yield f'Wi-Fi linked surveys/reannouncements/SSID reads/BSSID reads/short current rows {self.last["WLANLINK"]}'
        if 'SCAN' in self.last:yield f'Wi-Fi requests/failed/cached/air/completed/results/expired/end {self.last["SCAN"]}'
        if 'REFRESH' in self.last:yield f'Wi-Fi resurvey/failed/cache events/read errors {self.last["REFRESH"]}'
        if 'SHARED' in self.last:yield f'Wi-Fi shared auto-join surveys {self.last["SHARED"][0]}'
        outcome={0:'pending',1:'acknowledged',-1:'send failed',-2:'rejected',-3:'timed out',-4:'link reset',
                 -5:'no transmit space before deadline',-6:'unexpected gauge'}
        if self.mac_link:
            speed,state=self.mac_link
            yield f'USB Mac negotiated={speed} interfaces={state}'
            if self.mac_cable:
                number,code=self.mac_cable
                mode=('USB2-only','USB3-Gen1','USB3-Gen2','USB4-Gen3')[code]
                yield f'USB Mac socket={number} passive_cable_declares={mode}'
        yield from self.usb
        if 'DPAUDIO' in self.last:
            stage,value,count=self.last['DPAUDIO']
            state={0:'unplugged',1:'worker ready',2:'LPCM sink',3:'DSP write confirmed',4:'stopped'}.get(stage,'failed')
            yield f'DisplayPort audio {state} stage/value/count {stage}/{value}/{count}'
        if 'MIC' in self.last:
            stage,value,count=self.last['MIC']
            state={1:'available, capture off',2:'started',3:'DMA active',4:'stopped and cleared'}.get(stage,'failed')
            yield f'WCD939x capture {state} stage/result/periods {stage}/{value}/{count}'
        if 'HAPTICERR' in self.last:
            yield f'Haptics attach error {self.last["HAPTICERR"][0]}'
        for side,name in enumerate(('right','left')):
            for key,steps in (
                ('HAPTICPROBE',('ready','SE22','reset','read0','signature','readID','unsupported','readOTP','OTP','HID')),
                ('HAPTICPLAY',('RAM active','SE22','reset','probe','wave','GO','state read','stop','no RAM state','cancelled'))):
                row=self.last.get(key+str(side))
                if row:
                    _,step,chip,detail=row
                    yield f'Haptics {name} {key[6:].lower()}={steps[step]} chip={chip:#06x} detail={detail}'
        if 'HAPTIC' in self.last:
            mask,right,left,r,l,err,skipped=self.last['HAPTIC']
            yield (f'Haptics mask={mask} right={right:#06x} left={left:#06x} '
                   f'starts={r}/{l} faults={err} skipped={skipped}')
        if 'PSCI' in self.last:
            version,mask,owner=self.last['PSCI']
            yield (f'PSCI version={version:#x} HES hook={owner} '
                   f'off_ready={int(bool(owner and mask&1))} reset_ready={int(bool(owner and mask&2))}')
        if 'FAN' in self.last:
            yield fan_sample(self.last['FAN'])
            peak=self.fan_rpm_max or 'unobserved'
            yield f'Fan valid_feedback_max_rpm={peak} (this USB capture)'
        if 'FANROUTE' in self.last:
            pin,step,typ,sub,checks,retry=self.last['FANROUTE']
            role=('','power','PWM GPIO','tach','LPG')[pin]
            yield f'Fan last route={role} stage={step} ID={typ:02x}/{sub:02x} probes={checks} retry={retry}'
        if 'FANCTRL' in self.last:
            cause,pin,reg,stage,want,got,shutdown=self.last['FANCTRL']
            role=('','power','PWM GPIO','tach','LPG')[pin]
            op=('','read','write','readback','mismatch','duty1','duty2','sync')[stage]
            yield (f'Fan cause={cause} {role}+{reg:#04x} {op} requested={want:#04x} '
                   f'observed={hex(got) if stage==4 else "unknown"} shutdown_errors={shutdown:#x}')
        if 'RGBRAIL' in self.last:
            code,mv,mode=self.last['RGBRAIL']
            reason=('acknowledged','resource missing','TCS busy','voltage failed','mode failed',
                    'enable failed','TCS unavailable')[code]
            yield f'RGB/IMU L1B_E0 request {mv}mV mode={mode} {reason}'
        if 'RGBLINK' in self.last:
            routes,reg,rq,lq,rx,malformed,stage,result,tftp=self.last['RGBLINK']
            yield f'RGB routes={routes} registry={reg} queries={rq}/{lq} responses={rx} malformed={malformed} RPC={stage}/{result} TFTP={tftp}'
        if 'RGB' in self.last:
            connected,found,available,policy,pending,accepted,errors=self.last['RGB']
            which=('pending','ADSP','board')[policy]
            yield f'RGB PD={connected} SUID={found} zones={available:#04x} source={which} pending={pending:#04x} ACK={accepted} errors={errors}'
        if 'RGBQUERY' in self.last:
            empty,failed,transport,service=self.last['RGBQUERY']
            yield f'RGB lookup empty={empty} rejected={failed} last_transport={transport} last_service={service}'
        if 'SENSORFS' in self.last:
            calls,hit,miss,write,cfg,reg,rgb,imu=self.last['SENSORFS']
            yield f'ADSP RPC calls={calls} read={hit} miss={miss} write={write} nonempty_dirs={cfg}/{reg} RGB_reads={rgb} IMU_reads={imu}'
        if 'SENSOPEN' in self.last:
            ok,miss,rgb,imu,lib,platform,reg,other=self.last['SENSOPEN']
            yield (f'ADSP product read/miss={ok}/{miss} misses RGB={rgb} IMU={imu} library={lib} '
                   f'platform={platform} registry={reg} other={other}')
        if 'UNIT' in self.last:
            paired,visible,match=self.last['UNIT']
            yield f'HES unit bound={paired} published={visible} match={match}'
        if 'IMUDROP' in self.last:
            wire,ack,event,vector,lookup,source,stale,inactive=self.last['IMUDROP']
            yield (f'BMI3x0 rejects wire={wire} ACK={ack} event={event} vector={vector} '
                   f'discovery={lookup} source={source} stale={stale} inactive={inactive}')
        if 'IMUEVENT' in self.last:
            cfg,empty,notice,fault,rejected,last,bad,hid=self.last['IMUEVENT']
            yield (f'BMI3x0 config={cfg} empty={empty} notices={notice} events_failed={fault} '
                   f'QMI_failed={rejected} last={last} malformed={bad} HID_failed={hid}')
        if 'SENSORPD' in self.last:
            yield f'ADSP sensor PD stage/result/SMMU-bank and registry bound/served/missing {self.last["SENSORPD"]}'
        if 'MOTION' in self.last:
            mask,a,g,ha,hg,errors=self.last['MOTION']
            yield (f'BMI3x0 service={mask&1} accel={a} gyro={g} HID={ha}/{hg} '
                   f'discovery={(mask>>1)&3} requested={(mask>>3)&3} errors={errors}')
        if 'RTC' in self.last:
            reason,rc=self.last['RTC']
            observed={0:'not sampled',1:'PMK8850 + SMEM',2:'early context unavailable',
                      3:'SMEM unavailable',4:'global partition missing',5:'offset missing',
                      6:'invalid item',7:'arbiter unavailable',8:'observer mismatch',
                      9:'SPMI in use',10:'unstable counter',11:'offset changed',12:'out of range'}
            sync=outcome.get(rc,'unknown') if rc else 'not confirmed'
            yield f'HES RTC source={observed.get(reason,"unknown")} QBG_time={sync}'
        if 'QSYNC' in self.last:
            seen,model,profile=self.last['QSYNC']
            state={0:'waiting',1:'primary',-1:'mismatch'}.get(seen,'unknown')
            yield (f'HES QBG event={state} model={outcome.get(model,"unknown")} '
                   f'profile={outcome.get(profile,"unknown")}')
        if 'QBG' in self.last:
            rc,prop,size=self.last['QBG']
            yield f'HES gauge registration {outcome.get(rc,"unknown")} property={prop} bytes={size}'
        if 'BTHW' in self.last:
            reads,x,y=self.last['BTHW']
            if 0<=reads<=0xffffffff and not (x or y):
                yield f'Bluetooth physical_profile_reads={reads}'
        if 'BTSVC' in self.last:
            stock,daemon,tool=self.last['BTSVC']
            yield f'Bluetooth system_selection={stock} bluetoothd_execs={daemon} BlueTool_execs={tool}'
        if 'BTFRONT' in self.last:
            phase=self.last['BTFRONT'][0]
            yield 'Hamilton early registration '+{0:'failed',1:'transport only',2:'transport and controller service'}.get(phase,'unknown')
        if 'BTCLIENT' in self.last:yield f'Hamilton power/boot reads/opens/speed requests {self.last["BTCLIENT"]}'
        if 'PANELRATE' in self.last:
            hz,down,up,why,restored,boot=self.last['PANELRATE']
            last=f'{hz}Hz' if hz else 'unobserved'
            yield f'Panel boot={boot}Hz TE_confirmed={last} down={down} up={up} last_backoff={why:#x} restored={restored}'
        if 'VIDEO' in self.last:
            st,rc,mmu,driver,clients,msgs,refused,opened,closed,decoded,bad,fw,pas,clock=self.last['VIDEO']
            yield (f'Iris stage={st}/{rc} mmu={mmu} paravirt={driver} clients={clients} messages={msgs} '
                   f'refused={refused} opened={opened} closed={closed} decoded={decoded} '
                   f'frame_errors={bad} firmware_errors={fw} pas={pas} clock={clock}')
        if 'KGUARD' in self.last:
            irq,handlers,peak,pre,a,b=self.last['KGUARD']
            yield (f'Kernel overruns IRQ={irq} in_handler={handlers} peak_ms={peak/24000:.3f} '
                   f'preemption={pre} first_ms={a/24000:.3f}/{b/24000:.3f}')
        if 'VTRECOVER' in self.last:
            faults,skips,restarts,restored,fmt,w,h,streak=self.last['VTRECOVER']
            codec={int.from_bytes(f,'big'): f.decode() for f in (b'avc1',b'hvc1',b'hev1',b'vp09',b'av01')}
            yield (f'Iris recovery faults={faults} skipped={skips} restarts={restarts} '
                   f'output_resumed={restored} last_codec={codec.get(fmt,"unknown")} '
                   f'size={w}x{h} consecutive_at_failure={streak}')
        if 'VTFLOW' in self.last:
            i,queued,hw,out,dropped,fail,step,rc,bad,sessions,raw,fw,api,state=self.last['VTFLOW']
            yield (f'Video input={i} queued={queued} decoded={hw} returned={out} dropped={dropped} '
                   f'host_errors={fail} stage={step}/{rc} frame_errors={bad} session_errors={sessions} '
                   f'last_session_error={raw:#x} firmware_errors={fw} last_api_error={api:#x} paravirt={state}')
        if 'BTBOARD' in self.last:
            profile,changed,loaded=self.last['BTBOARD']
            yield f'Hamilton RF profile={profile} bytes_changed={changed} NVM_sent={loaded}'
        if 'BTRECOVER' in self.last:
            owner,tries,auto,recovered,last,exits=self.last['BTRECOVER']
            phase=('absent','starting','online','offline','blocked')[owner]
            yield (f'Hamilton state={phase} attempts={tries} retries={auto} recovered={recovered} '
                   f'last_failure={last} runtime_faults={exits}')
        if 'FANBUSY' in self.last:
            misses,pauses,hold=self.last['FANBUSY']
            yield f'Fan last contention misses={misses} pauses={pauses} waiting_at_event={hold}'
        if 'RGBIDS' in self.last:
            count,index,confirmed=self.last['RGBIDS']
            yield f'RGB discovery candidates={count} probing={index+1} confirmed={confirmed}'
        if 'BTHCI' in self.last:
            sent,reply,reset,last,failed,rc,late,op=self.last['BTHCI']
            yield f'Hamilton HCI commands={sent} replies={reply} resets={reset} last={last:04x} last_error={failed:04x}/{rc:02x} timeouts={late} last_timeout={op:04x}'
            if failed==0xfc79 and rc==1:
                yield 'Hamilton last failed command: vendor version query 0xfc79 rejected (unknown command)'
        if 'BTSCAN' in self.last:
            br,le,ex,ok,bad,op,rc,classic,ble=self.last['BTSCAN']
            yield f'Hamilton scan inquiry={br} LE={le} extended={ex} starts_ok={ok} errors={bad} last_error={op:04x}/{rc:02x} reports={classic}/{ble}'
            if op in (0x200c,0x2042) and rc==0x12:
                yield 'Hamilton last LE scan enable rejected (invalid command parameters)'
        if 'BTCLASSIC' in self.last:
            q,done,cancel,hits,lap,units,mode,mask,filt,requests,names,short,adjusted=self.last['BTCLASSIC']
            access=('unknown','GIAC','LIAC','other')[lap]
            fmt=('unknown','standard','RSSI','EIR')[mode]
            reports=f'{mask&7:03b}' if mask else 'unknown'
            policy=('unknown','clear','all','class','address')[filt]
            yield (f'Hamilton classic requests={q} done={done} cancel={cancel} reports={hits} '
                   f'access={access} length={units} mode={fmt} mask(EIR/RSSI/standard)={reports} '
                   f'filter={policy} name_requests={requests} names_ok={names} invalid_EIR={short} masks_adjusted={adjusted}')
        if 'BTFOCUS' in self.last:
            intent,used,ack,br,le,directed=self.last['BTFOCUS']
            yield (f'Hamilton foreground hints={intent} matched={used} accepted={ack} '
                   f'ACL_link_events_BR_LE={br}/{le} directed_reports={directed}')
        if 'BTHID' in self.last:
            br,le,appearance,rsp,names,bad,kind,interval,window,policy=self.last['BTHID']
            mode=('unknown','passive-1M','active-1M','passive-coded','active-coded')[kind]
            yield (f'Hamilton HID reports={br}/{le} classic/LE appearance={appearance} '
                   f'scan_responses={rsp} names_present={names} malformed_AD={bad} '
                   f'scan={mode} window/interval={window}/{interval} filter_policy={policy if kind else "unknown"}')
        if 'BTADDR' in self.last:
            own,dup,host,sent,done,status,started,aborted,first=self.last['BTADDR']
            last='pending' if status==256 else f'{status:02x}' if sent else 'none'
            yield (f'Hamilton scan own_type={own} duplicate_filter={dup} OS_address_acks={host} '
                   f'local_address_acks={done}/{sent} last={last} LE_started={started} '
                   f'aborted={aborted} first_error_after_reset={first>>8:04x}/{first&255:02x}')
        if 'BTDELIVERY' in self.last:
            conn,disc,done,cancel,queued,shed,read=self.last['BTDELIVERY']
            yield (f'Hamilton connectable_reports={conn} discoverable_flags={disc} inquiry_done={done} '
                   f'inquiry_cancelled={cancel} LE_queued={queued} LE_shed={shed} TTY_read_bytes={read}')
        if 'BTRX' in self.last:
            events,adv,shed,full,acl,other=self.last['BTRX']
            if 0<=adv<=events<=0xffffffff and min(shed,full,acl,other)>=0 and max(shed,full,acl,other)<=0xffffffff:
                yield (f'Hamilton H4 events={events} LE_reports={adv} LE_shed={shed} '
                       f'backpressure={full} ACL={acl} other={other}')
        if 'BTTTY' in self.last:
            state,busy,err,opened,closed,rx,tx=self.last['BTTTY']
            if 0<=state<=3 and min(busy,err,opened,closed,rx,tx)>=0:
                stages=('not attempted','major unavailable','devfs pending','published')
                yield (f'Hamilton node={stages[state]} busy={busy} open_errno={err} '
                       f'opened={opened} closed={closed} user_read_bytes={rx} user_write_bytes={tx}')
        if 'APPS' in self.last:yield f'App cryptex stage/status and daemon overlay status {self.last["APPS"]}'
        if 'BTIO' in self.last:
            flags,tx,rx=self.last['BTIO']
            if 0<=flags<8:
                yield (f'Hamilton tty_open={flags&1} irq_attached={(flags>>1)&1} rts_paused={(flags>>2)&1} '
                       f'tx_done={tx&0xffffffff} rx_retired={rx&0xffffffff}')
        if 'AMPPIN' in self.last:
            reason,khz,pin=self.last['AMPPIN']
            reasons=('configured','reset-low-failed','reset-high-failed','address-nack',
                     'data-nack','timeout','transfer-error','not-idle','slow-retry')
            if 0<=reason<len(reasons) and khz in (100,400) and 0<=pin<1<<18:
                yield (f'FS19 {reasons[reason]} {khz}kHz SDZ-config=0x{pin>>4:x} '
                       f'SDA={pin&1} SCL={(pin>>1)&1} SDZ={(pin>>2)&1} output={(pin>>3)&1}')
        if self.power:yield from self.power
        if 'FG' in self.last:
            have,raw,mv,dummy,pause=self.last['FG']
            if have in (0,1) and dummy in (0,1) and (not mv or 2500<=mv<=5000) and pause in (3000,10000,30000):
                yield (f'QBG state_raw={raw if have else "unknown"} voltage_mV={mv or "unknown"} '
                       f'placeholder={dummy} next_ms={pause}')
        for k,v in self.last.items():yield f'{k} last ' + ' '.join(map(str,v))
# boot-events emits these two records together. A Fastboot device can use
# the same physical port at a different speed. Match only a single HES UDC,
# never a hub, another ID, or a non-adjacent snapshot after an unplug.
HOST_DEVICE=re.compile(r'([0-9]{1,12}(?:\.[0-9]{1,9})?)s USB \[\[4617, 1, ([1-9][0-9]{0,19})\]\]')
HOST_LINK=re.compile(r'([0-9]{1,12}(?:\.[0-9]{1,9})?)s USBHOST link_bps=(\d{1,11}) interfaces=(present|pending)(?: cable_port=([1-9][0-9]?) cable_code=([0-3]))?')
HOST_RATE={12_000_000:'12 Mb/s',480_000_000:'480 Mb/s',5_000_000_000:'5 Gb/s',10_000_000_000:'10 Gb/s'}

def parse(lines):
    out={}
    pending=None
    for line in lines:
        if pending:
            ts,entry=pending.groups()
            pending=None
            if m:=HOST_LINK.fullmatch(line.rstrip()):
                rate=HOST_RATE.get(int(m[2]))
                if ts==m[1] and rate and int(entry)<1<<64:
                    if entry not in out:out[entry]=Device()
                    out[entry].mac_link=(rate,m[3])
                    out[entry].mac_cable=(int(m[4]),int(m[5])) if m[4] else None
                continue
        if pending:=HOST_DEVICE.fullmatch(line.rstrip()):continue
        if m:=LINE.fullmatch(line.rstrip()):
            if not m[2].startswith(('VM4K ','IOWAIT ','EXT ','DAILY ','PMIC ','DPU FADE ','DPU DBV',
                                    'DPU TOUCHGATE ','DPU KEYLAT ','DPU ALSSET ','DPU CANCEL ','DPU DFPS','THP WAKE')):continue
            if m[1] not in out:out[m[1]]=Device()
            out[m[1]].read(m[2])
        elif m:=TOUCH.fullmatch(line.rstrip()):
            if m[1] not in out:out[m[1]]=Device()
            out[m[1]].contact(tuple(map(int,m.groups()[1:])))
    return out
def records(paths):
    for p in paths:
        with Path(p).open(errors='replace') as stream:yield from stream
if __name__=='__main__':
    if len(sys.argv)<2:raise SystemExit('expected live.txt files in capture order')
    for usb,device in parse(records(sys.argv[1:])).items():
        print('USB',usb,'last VM ms',device.ms)
        print(*device.report(),sep='\n')
