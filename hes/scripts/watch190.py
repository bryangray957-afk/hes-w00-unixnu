"""Read-only macOS USB port observer. Start before the target reboots."""
import argparse
import json
import os
import plistlib
import subprocess
import time
import tempfile
import zlib
from pathlib import Path
from typing import NamedTuple
from read154 import PATTERN
from hes_cable import HES, observe as observe_cable
from hes_dpu_counts import DPU_COUNTS
from hes_cq_wait import CQ_MODES, CQ_WAIT
from hes_s1_diag import S1_DIAG, S1_REVOKES
from hes_touch_stage import HID_QUEUE, TOUCH_LIVE, TOUCH_PATH, TOUCH_QUIET, TOUCH_STABILITY, queue_state, stage_name
from xml.parsers.expat import ExpatError


def snapshot():
    raw = subprocess.check_output(
        ["ioreg", "-a", "-l", "-r", "-c", "IOUSBHostDevice"], timeout=3)
    return list(devices(plistlib.loads(raw))) if raw.strip() else []


def devices(nodes):
    # ioreg nests devices below hubs, including USB-C adapters.
    for node in nodes:
        if node.get("IOObjectClass") == "IOUSBHostDevice":
            yield node
        yield from devices(node.get("IORegistryEntryChildren", []))


def poll():
    # A malformed snapshot is a gap, never evidence of USB disconnection.
    try:
        return snapshot()
    except (plistlib.InvalidFileException, ExpatError, subprocess.SubprocessError, OSError, ValueError):
        return None


def locate(rows, serial):
    targets = [r["locationID"] for r in rows if r.get("USB Serial Number") == serial]
    if len(targets) != 1:
        raise ValueError("expected one target with this serial")
    return targets[0]


class DirectHs(NamedTuple):
    port: int


def direct_companion(controllers, port):
    """Apple silicon exposes HS and SS at separate direct-root locations.
    Only accept a unique HS/SS pair on one physical port. No hub inference.
    This never changes the pinned Fastboot location or pairing record.
    """
    candidates=[]
    for root in controllers:
        children=root.get("IORegistryEntryChildren", [])
        ports=[n for n in children if n.get("locationID")==port]
        if len(ports)!=1:
            continue
        kind=ports[0].get("IOObjectClass")
        if kind not in ("AppleUSB20XHCIARMPort","AppleUSB30XHCIARMPort"):
            continue
        number=ports[0].get("PortNumber")
        if type(number) is not int or number<=0:
            continue
        group=[n for n in children if n.get("PortNumber")==number]
        reverse=kind=="AppleUSB30XHCIARMPort"
        remote="AppleUSB20XHCIARMPort" if reverse else "AppleUSB30XHCIARMPort"
        peer=[n for n in group if n.get("IOObjectClass")==remote]
        if len(group)!=2 or len(peer)!=1:
            continue
        address=peer[0].get("locationID")
        if type(address) is not int or address<=0 or address==port:
            continue
        if reverse and peer[0].get("IORegistryEntryChildren"):
            continue
        candidates.append(DirectHs(address) if reverse else address)
    return candidates[0] if len(candidates)==1 else None


class HubCompanion(NamedTuple):
    port: int
    hs_entry: int
    ss_entry: int
    reverse: bool = False


def hub_companion(controllers, pinned):
    """The paired Genesys dock exposes separate HS and SS hub devices.
    Follow the two actual downstream port records on one root connector.
    Reject other hub models, cascaded hubs and ambiguous port numbering.
    """
    def children(node, kind):
        return [item for item in node.get('IORegistryEntryChildren', ())
                if item.get('IOObjectClass') == kind]

    def downstream(node, kind, product):
        hubs = children(node, 'IOUSBHostDevice')
        if len(hubs) != 1:
            return None
        hub = hubs[0]
        if (hub.get('idVendor'), hub.get('idProduct'), hub.get('bDeviceClass')) != (0x05e3, product, 9):
            return None
        entry = hub.get('IORegistryEntryID')
        drivers = children(hub, kind)
        if type(entry) is not int or not entry or len(drivers) != 1:
            return None
        ports, occupied = {}, set()
        for port in children(drivers[0], kind + 'Port'):
            number = port.get('usb-port-number')
            location = port.get('locationID')
            if (not isinstance(number, bytes) or len(number) != 4 or
                    not 1 <= int.from_bytes(number, 'little') <= 15 or number != port.get('port')
                    or number in ports or type(location) is not int or location <= 0 or location in ports.values()):
                return None
            if children(port, 'IOUSBHostDevice'):
                # The other half must be unoccupied before the reboot.
                occupied.add(location)
            ports[number] = location
        return entry, ports, occupied

    result = []
    for controller in controllers:
        for hs in children(controller, 'AppleUSB20XHCIARMPort'):
            half = downstream(hs, 'AppleUSB20Hub', 0x0610)
            if not half:
                continue
            location = direct_companion(controllers, hs.get('locationID'))
            superspeed = [p for p in children(controller, 'AppleUSB30XHCIARMPort')
                          if location and p.get('locationID') == location]
            if len(superspeed) != 1:
                continue
            other = downstream(superspeed[0], 'AppleUSB30Hub', 0x0626)
            if not other or half[0] == other[0] or half[1].keys() != other[1].keys():
                continue
            for number, addr in half[1].items():
                if addr == pinned and other[1][number] not in other[2] and other[1][number] != pinned:
                    result.append(HubCompanion(other[1][number], half[0], other[0]))
                if other[1][number] == pinned and addr not in half[2] and addr != pinned:
                    result.append(HubCompanion(addr, half[0], other[0], True))
    return result[0] if len(result) == 1 else None


def companion_snapshot(port):
    try:
        raw=subprocess.check_output(
            ["ioreg","-a","-l","-r","-c","AppleUSBXHCI"],timeout=3)
        controllers = plistlib.loads(raw)
        return direct_companion(controllers,port) or hub_companion(controllers,port)
    except (plistlib.InvalidFileException, ExpatError, subprocess.SubprocessError, OSError, ValueError):
        return None


def diagnostic_port(rows, pinned, companion):
    # D9 only. Never send a request based solely on a VID/PID match,
    # and do not move away from an occupied primary location.
    if not rows or not companion or any(r.get("locationID")==pinned for r in rows):
        return pinned
    reverse = isinstance(companion, DirectHs)
    if isinstance(companion, HubCompanion):
        # A reconnected dock can reuse locationIDs. Never follow stale IDs,
        # a pre-existing unrelated device, or an unapproved interface.
        reverse = companion.reverse
        parent, other = ((companion.hs_entry, companion.ss_entry) if reverse else
                         (companion.ss_entry, companion.hs_entry))
        parents = [d for d in rows if d.get('IORegistryEntryID') == parent]
        if len(parents) != 1 or sum(d.get('IORegistryEntryID') == other for d in rows) != 1:
            return pinned
        targets = [d for d in rows if d.get('locationID') == companion.port]
        if (len(targets) != 1 or [0, 255, 0, 0] not in interfaces(targets[0]) or
                not any(d is targets[0] for d in devices(parents))):
            return pinned
        companion = companion.port
    elif reverse:
        companion = companion.port
    pair=[r for r in rows if r.get("locationID")==companion]
    if len(pair)==1:
        dev=pair[0]
        if (dev.get("idVendor"),dev.get("idProduct"))!=(0x1209,1):
            return pinned
        if reverse:
            if (dev.get('bcdUSB') in (0x200,0x210) and dev.get('bMaxPacketSize0')==64 and
                    dev.get('UsbLinkSpeed')==480000000 and [0,255,0,0] in interfaces(dev)):
                return companion
            return pinned
        if (dev.get("bcdUSB") in (0x300,0x310) and dev.get("bMaxPacketSize0")==9 and
            dev.get("UsbLinkSpeed") in (5000000000,10000000000)):
            return companion
    return pinned


def identify(rows, port):
    return sorted((r.get("idVendor"), r.get("idProduct"), r.get("IORegistryEntryID"))
                  for r in rows if r.get("locationID") == port)


def interfaces(node):
    for child in node.get("IORegistryEntryChildren", []):
        if child.get("IOObjectClass") == "IOUSBHostDevice":
            continue
        if "bInterfaceClass" in child and "bInterfaceNumber" in child:
            yield [child.get(k) for k in ("bInterfaceNumber", "bInterfaceClass",
                                          "bInterfaceSubClass", "bInterfaceProtocol")]
        yield from interfaces(child)


def details(rows, port):
    result = []
    for r in rows:
        if r.get("locationID") != port:
            continue
        record = dict(entry=r.get("IORegistryEntryID"), product=r.get("USB Product Name"),
                      interfaces=list(interfaces(r)))
        # A device can be visible before macOS authorises the interface.
        # Use the negotiated link, never infer it from bcdUSB or descriptors.
        rate = r.get("UsbLinkSpeed")
        if type(rate) is int and 0 < rate <= 80_000_000_000:
            record["link_bps"] = rate
        result.append(record)
    return result


def decode_e6(raw):
    if not PATTERN.fullmatch(raw) or not raw.startswith(b"HES243-E6000243") or zlib.crc32(raw[:88])!=int(raw[88:],16):
        raise ValueError("bad E6 record or CRC")
    _,seq,tick,boot,control,fsr,status,first,last,address=[int(raw[i:i+8],16) for i in range(7,87,8)]
    return dict(seq=seq,tick=tick,frame_state=boot>>24,frames=(boot>>16)&255,
                handoff=(boot>>8)&255,loads=boot&255,sctlr=hex(control),fsr=hex(fsr),
                dsts=hex(status),first_out=hex(first),last_cmd=hex(last),
                address=address>>8,config=address&255)


def decode_d9(raw):
    if not PATTERN.fullmatch(raw) or not raw.startswith((b"HES243-D3000243", b"HES243-D4000243", b"HES243-D5000243", b"HES243-D6000243", b"HES243-D7000243", b"HES243-D8000243", b"HES243-D9000243", b"HES243-DA000243", b"HES243-DB000243", b"HES243-DC000243", b"HES243-DD000243", b"HES243-DE000243", b"HES243-DF000243", b"HES243-E0000243", b"HES243-E1000243", b"HES243-E2000243", b"HES243-E3000243", b"HES243-E4000243", b"HES243-E5000243", b"HES243-E7000243", b"HES243-E8000243", b"HES243-E9000243", b"HES243-EA000243", b"HES243-EB000243", b"HES243-EC000243", b"HES243-ED000243", b"HES243-EE000243", b"HES243-EF000243", b"HES243-F0000243", b"HES243-F1000243", b"HES243-F2000243", b"HES243-F3000243", b"HES243-F4000243", b"HES243-F5000243", b"HES243-F6000243", b"HES243-F7000243", b"HES243-F8000243", b"HES243-F9000243", b"HES243-FA000243", b"HES243-FB000243", b"HES243-FC000243", b"HES243-FD000243", b"HES243-FE000243", b"HES243-FF000243")) or zlib.crc32(raw[:88])!=int(raw[88:],16):
        raise ValueError("bad D9 record or CRC")
    if raw.startswith(b"HES243-D3"):
        from hes_app_health import decode
        return decode(int(raw[i:i+8],16) for i in range(15,87,8))
    if raw.startswith(b"HES243-D4"):
        seq,tick,spawns,failed,exec_failed,ms,packed,app_ms,procs=(
            int(raw[i:i+8],16) for i in range(15,87,8))
        app,kind,err=packed>>24,(packed>>16)&255,packed&65535
        if (seq&127!=119 or app>6 or kind>3 or bool(kind)!=bool(err) or
                (not kind and ms) or (not app and app_ms)):
            raise ValueError("invalid D4 launch sample")
        return dict(seq=seq,tick=tick,spawn_returns=spawns,spawn_failures=failed,
                    exec_failures=exec_failed,fail_ms=ms,fail_kind=kind,fail_errno=err,
                    app_id=app,app_ms=app_ms,procs=procs>>16,proc_limit=procs&65535)
    if raw.startswith(b"HES243-E1"):
        keys=('seq','tick')+CQ_WAIT
        result=dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
        if result['seq']&127!=117 or result['cq_mode'] not in CQ_MODES or not result['cq_hz']:
            raise ValueError("invalid E1 CQ timing")
        return result
    for magic,slot,fields in ((b"HES243-E0",0,S1_DIAG), (b"HES243-D8",3,S1_REVOKES),
                              (b"HES243-DF",37,TOUCH_PATH),
                              (b"HES243-DC",38,TOUCH_LIVE),
                              (b"HES243-D5",41,TOUCH_QUIET),
                              (b"HES243-D6",39,TOUCH_STABILITY),
                              (b"HES243-D7",43,HID_QUEUE)):
        if raw.startswith(magic):
            keys=('seq','tick')+fields
            result=dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
            if result['seq']&127!=slot:
                raise ValueError(f"invalid {magic[-2:].decode()} slot")
            if fields == HID_QUEUE and queue_state(result) is None:
                raise ValueError("invalid D7 HID queue state")
            return result
    if raw.startswith(b"HES243-E5"):
        keys=('seq','tick','persona_set','persona_read','reads','execs','abort6','nil_assert','dropped')
        result=dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
        for k in ('persona_set','persona_read'):
            if result[k] not in (0,256,257,258,259):
                raise ValueError("invalid persona observation")
        return result
    if raw.startswith(b"HES243-E4"):
        seq,tick,secondary,data,pages,syncs,errors,clients,busy=(int(raw[i:i+8],16) for i in range(15,87,8))
        return dict(seq=seq,tick=tick,secondary_started=secondary,store_check=data>>16,
                    persist_state=data&65535,write_pages=pages,syncs=syncs,io_errors=errors,
                    gpu_submissions=clients,gpu_busy_pct=busy)
    if raw.startswith(b"HES243-F2"):
        keys=('seq','tick')+('wfe_windows', 'cq_short', 'cq_deadline', 'cq_backoff', 'cq_irq_sleep', 'cq_missed', 'wfe_us')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-FF"):
        seq,tick,hz,rh,rl,ah,al,ms,wall=(int(raw[i:i+8],16) for i in range(15,87,8))
        if not hz or seq&127!=15:
            raise ValueError("invalid FF clock sample")
        return dict(seq=seq,tick=tick,clock_hz=hz,raw_ticks=(rh<<32)|rl,
                    mach_ticks=(ah<<32)|al,mach_ms=ms,calendar_ms=wall)
    if raw.startswith(b"HES243-FE"):
        keys=('seq','tick')+DPU_COUNTS
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-FD"):
        keys=('seq','tick','ws_pid','ws_pid_changes','ws_bsd_returns','ws_last_bsd',
              'ws_exits','watchdog_3e9','watchdog_other')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-FC"):
        keys=('seq','tick')+('present_attempts', 'deferred', 'lock_busy', 'writer_pending', 'copy_changed', 'head_retries', 'last_reason')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-FB"):
        keys=('seq','tick')+('touch_events', 'contact_frames', 'active_contacts', 'hid_paired', 'hid_down', 'hid_up', 'hid_errors')
        result=dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
        flags=result['touch_events']
        if flags>>24==0xa1:
            stage=(flags>>16)&255
            if stage_name(stage) is None:
                raise ValueError('invalid FB v1 Goodix stage')
            result['touch_events']=flags&0xffff
            result['goodix_stage']=stage
        return result
    if raw.startswith(b"HES243-FA"):
        keys=('seq','tick')+('prime_attr', 'selected_khz', 'cap_khz', 'last_set_code', 'get_code', 'get_khz', 'prime_reads')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F9"):
        keys=('seq','tick','ws_enter','ws_locked','ws_leave','ws_wait','ws_wait_done',
              'ws_handoff','ws_handoff_done')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F8"):
        keys=('seq','tick','preempt_count','preempt_net','preempt_gross','preempt_bt0',
              'preempt_bt1','preempt_bt2','preempt_resume')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F7"):
        keys=('seq','tick','alias_pages','view_pages','alias_io','view_io',
              'alias_unmanaged','alias_cache','alias_unwritable')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F6"):
        # XNU timebase (24 MHz) and the device counter used for UFS costs
        # are separate. The latter was converted to ms on the device.
        keys=('seq','tick','irq_slow','irq_peak_ticks','irq_site','md_setup_ms',
              's1_wait_ms','s1_install_ms','s1_revoke_ms')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F5"):
        keys=('seq','tick')+('buffers', 'generic_md', 'bad_length', 'bad_direction', 'prepare_fail', 'map_fail', 'generic_pages')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F4"):
        keys=('seq','tick')+('s1_phase', 's1_error', 's1_control', 'iova_pages', 'iova_releases', 's1_commands', 's1_fsr')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F3"):
        keys=('seq','tick')+('rsc_version', 'rsc_error', 'bcm_read', 'bcm_raised', 'bcm_confirmed', 'mc_before', 'mc_after')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-F1"):
        keys=('seq','tick')+('perf_version','perf_error','perf_mode','cpu0_khz','cpu1_khz','perf_sets','peak_deci_c')
        result=dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
        if result['peak_deci_c']>=1<<31:result['peak_deci_c']-=1<<32
        return result
    if raw.startswith(b"HES243-F0"):
        keys=('seq','tick','plan_sn2','plan_sn0','plan_sh1','plan_sh0','plan_acv','plan_mc0','plan_cn0')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-EF"):
        keys=('seq','tick','scatter_pages','io_normal','io_low','io_background','max_queues','completed_mask','poll_commands')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-EE"):
        keys=('seq','tick','client_attempts','unsupported','alignment','mapping','full','direct_pages','quarantine')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-ED"):
        keys=('seq','tick','ahead_jobs','ahead_read','ahead_saved','ahead_used','ahead_busy','ahead_discard','ahead_errors')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-EC"):
        seq,tick,d,c0,c1,i0,i1,m0,m1=(int(raw[i:i+8],16) for i in range(15,87,8))
        depth=((d>>16)&15)|((d>>21)&16)
        if depth==17:
            depth=1+(m0>>29)+((m1>>29)<<3)
            m0&=0x1fffffff
            m1&=0x1fffffff
        result=dict(seq=seq,tick=tick,device_depth=d&255,lu_depth=(d>>8)&255,mac_depth=depth,
                    cq0=c0,cq1=c1,irq0=i0,irq1=i1,cpu_mask0=m0&255,cpu_mask1=m1&255,
                    its_stage=(d>>20)&7,its_detail=(d>>26)&7,hw_queues=2+2*((d>>29)&3)+8*((d>>23)&1),poll_completed=d>>31,esi_ready=(d>>24)&1,esi0=m0>>8,esi1=m1>>8)
        trace=result['esi0']
        if (result['its_stage']==5 and result['its_detail'] in (3,6)
                and not result['esi_ready'] and trace>>17==0xd and (trace&1023)<=1000):
            def ctl(bits):
                return (bits&1)|((bits&2)<<2)
            result.update(esi0=0,its_cpu=3+result['its_detail']//3,its_write=(trace>>16)&1,
                          its_before=ctl(trace>>14),its_after=ctl(trace>>12),
                          its_seen=ctl(trace>>10),its_polls=trace&1023)
        return result
    if raw.startswith(b"HES243-EB"):
        keys=('seq','tick','wide_pages','wide_batches','paired_reads','pool_full','ws_ok','ws_error','gui_bits')
        result=dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
        packed=result['wide_pages']
        result.update(wide_pages=packed&31,queue_peak=((packed>>8)&15)|((packed>>3)&16)|(packed&96),refills_mod=packed>>12)
        return result
    if raw.startswith(b"HES243-EA"):
        vals=[int(raw[i:i+8],16) for i in range(15,87,8)]
        keys=('seq','tick','timeline_hz','ws_ok_ms','ws_error_ms','surface_ms','retired_ms','lock_ms','copy_ms')
        return {key:None if i>=3 and val==0xffffffff else val
                for i,(key,val) in enumerate(zip(keys,vals))}
    if raw.startswith(b"HES243-E9"):
        keys=('seq','tick','dock_pid','pid_changes','calls','last_call','opens','errors','last_error')
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-E8"):
        seq,tick,flags,commands,pairs,irqs,misses,cycles,error=(int(raw[i:i+8],16) for i in range(15,87,8))
        return dict(seq=seq,tick=tick,mcq_flags=flags&255,mcq_error=(flags>>8)&255,
                    cfg_offset=(flags>>16)*512,commands=commands,pairs=pairs,irqs=irqs,
                    missed=misses,idle_cycles=cycles,storage_fault=error)
    if raw.startswith(b"HES243-E7"):
        seq,tick,rh,rl,bh,bl,tables,ops,pages=(int(raw[i:i+8],16) for i in range(15,87,8))
        return dict(seq=seq,tick=tick,route_ticks=(rh<<32)|rl,service_ticks=(bh<<32)|bl,
                    table_reads=tables,total_reads=ops,total_pages=pages)
    if raw.startswith(b"HES243-E3"):
        seq,tick,hz,hi,lo,worst,gears,link,count=(int(raw[i:i+8],16) for i in range(15,87,8))
        return dict(seq=seq,tick=tick,counter_hz=hz,ufs_ticks=(hi<<32)|lo,
                    worst_ticks=worst,ufs_commands=count,tx_gear=gears>>24,
                    rx_gear=(gears>>16)&255,tx_lanes=(gears>>8)&255,
                    rx_lanes=gears&255,link_mode=link)
    if raw.startswith(b"HES243-E2"):
        keys=("seq","tick","read_ops","disk_pages","demand_pages","cache_pages","ahead_pages","short_polls","sleep_polls")
        return dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-DE"):
        keys=("seq","tick","data_stage","data_status","addon_files","addon_failed","shim_stage","shim_status","dropped")
        values=[int(raw[i:i+8],16) for i in range(15,87,8)]
        return dict(zip(keys,[v-2**32 if 2<=i<=7 and v>=2**31 else v for i,v in enumerate(values)]))
    if raw.startswith(b"HES243-DD"):
        seq,tick,n=(int(raw[i:i+8],16) for i in (15,23,31))
        return dict(seq=seq,tick=tick,event=n>>2,part=n&3,chunk=raw[39:87].decode())
    if raw.startswith(b"HES243-DB"):
        seq,tick,part=(int(raw[i:i+8],16) for i in (15,23,31))
        if part>=17:
            raise ValueError("invalid panic chunk")
        return dict(seq=seq,tick=tick,panic=True,part=part,
                    message=bytes.fromhex(raw[39:87].decode()).split(b"\0")[0].decode(errors="replace"))
    keys=("seq","tick","pid1_calls","pages","last_lba","storage_error","fcntl","usb_fsr","address_config")
    result=dict(zip(keys,(int(raw[i:i+8],16) for i in range(15,87,8))))
    if raw.startswith(b"HES243-DA"):
        flags=result["address_config"]>>16
        result["address_config"] &= 0xffff
        result["syscall"]=result["fcntl"]>>16
        result["fcntl"] &= 0xffff
        result["panic"]=bool(flags & 0x8000)
        for bit,key in enumerate(("frame_transferred","blank_fill","surface_transferred",
                                  "swap_retired","gpu_submitted"),10):
            if flags & (1<<bit):
                result[key]=True
        names=("WindowServer","loginwindow","Finder","Dock","Setup Assistant")
        for key,shift in (("exec_seen",0),("exit_seen",5)):
            result[key]=[name for i,name in enumerate(names) if flags & (1<<(i+shift))]
    return result


def build_reader(folder,boot=False,drain_events=False):
    if drain_events and not boot:
        raise ValueError("event draining requires D9")
    exe=Path(folder)/"ep0"
    subprocess.run([os.environ.get("CC","/usr/bin/clang"),*(["-DHES_BOOT_LOG"] if boot else []),
                    *(["-DHES_DRAIN_EVENTS"] if drain_events else []),str(Path(__file__).with_name("ep0-read243.c")),
                    "-framework","IOKit","-framework","CoreFoundation","-o",str(exe)],check=True)
    return str(exe)


def read_e6(exe,entry,port,decoder=decode_e6,progress=None,quiet=False):
    boot=decoder is decode_d9
    started=time.monotonic_ns()
    try:
        run=subprocess.run([exe,str(entry),str(port)]+(["quiet"] if boot and quiet else []),capture_output=True,timeout=12 if boot else 5)
    except subprocess.TimeoutExpired as exc:
        run=subprocess.CompletedProcess(exc.cmd,124,exc.stdout or b"",b"EP0 timeout")
    finished=time.monotonic_ns()
    if run.returncode==2:
        return False
    samples=[]
    errors=[]
    for i in range(0,len(run.stdout),96):
        try:
            samples.append(decoder(run.stdout[i:i+96]))
        except ValueError as exc:
            errors.append([i//96,str(exc)])
    burst=any("part" in x for x in samples)
    expected=(4 if quiet and not burst else 32) if boot else 5
    sequential=len(samples)==expected and not errors and all(b["seq"]==a["seq"]+1 and b["tick"]>=a["tick"]
                                       for a,b in zip(samples,samples[1:]))
    if progress is not None and sequential and not run.returncode:
        progress.extend(samples)
    print(json.dumps(dict(unix_ns=time.time_ns(),entry=entry,ep0=samples,invalid=errors,
                          read_start_ns=started,read_end_ns=finished,
                          continuous=sequential and run.returncode==0,rc=run.returncode,
                          error=run.stderr.decode(errors="replace"))),flush=True)
    return True


def urgent_sample(x):
    # E8 can precede the next DA snapshot. Never back off on a queue fault.
    return any(x.get(k) for k in ('panic','storage_error','io_errors','nil_assert',
                                   'abort6','exit_seen','mcq_error','storage_fault'))


def scan_delay(batch):
    # Lazy code signing can skip most of the old scan. Never delay a mixed batch.
    if any("part" in x or urgent_sample(x) for x in batch):
        return 0.05
    progress=[x for x in batch if "pid1_calls" in x]
    if progress and all(x.get("fcntl")==97 and x.get("syscall")==92 and
                        42<=x["pid1_calls"]<=522 and 10000<x["pages"]<600000 for x in progress):
        return 3
    return 0.05


class ReadPressure:
    """Optional host backoff during sustained root reads. No link writes."""
    def __init__(self):
        self.prev=None

    def delay(self,batch,now):
        if not batch or any(urgent_sample(x) for x in batch):
            self.prev=None
            return 0
        timing=next((x for x in reversed(batch) if 'ufs_ticks' in x),None)
        if not timing or not timing['counter_hz']:return 0
        old=self.prev
        self.prev=(now,timing)
        if not old:return 0
        previous=old[1]
        elapsed=now-old[0]
        if not 0.5<=elapsed<=30 or timing['counter_hz']!=previous['counter_hz']:return 0
        commands=timing['ufs_commands']-previous['ufs_commands']
        busy=(timing['ufs_ticks']-previous['ufs_ticks'])/timing['counter_hz']
        return 8 if commands>=100*elapsed and busy>=0.8*elapsed else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--seconds", type=int, default=100)
    parser.add_argument("--resume-port", type=int)
    parser.add_argument("--e6",action="store_true",help="read five HES E6 snapshots on the pinned port")
    parser.add_argument("--d9",action="store_true",help="poll D6 through FF system boot progress on the pinned USB port")
    parser.add_argument('--follow-ss',action='store_true',
                        help='follow HES D9 between USB 2 and USB 3 on the same physical port')
    parser.add_argument('--drain-events',action='store_true',
                        help='read queued D9 log fragments faster within a bounded batch')
    parser.add_argument('--adaptive-usb',action='store_true',
                        help='space D9 batches under heavy UFS reads, may miss queued messages')
    args = parser.parse_args()
    if args.follow_ss and (not args.d9 or args.e6):
        parser.error('--follow-ss requires --d9 without --e6')
    if args.drain_events and (not args.d9 or args.e6):
        parser.error('--drain-events requires --d9 without --e6')
    pressure=ReadPressure()
    next_read=0
    previous_entry=None
    quiet=False
    failures=0
    if args.e6 or args.d9:
        temp=tempfile.TemporaryDirectory()
        exe=build_reader(temp.name,args.d9,args.drain_events)
        attempted=set()
    rows = snapshot()
    pinned = locate(rows, args.serial) if args.resume_port is None else args.resume_port
    companion = companion_snapshot(pinned) if args.follow_ss else None
    start = time.monotonic()
    previous = None
    while True:
        poll_delay=0.2
        now = round(time.monotonic()-start, 3)
        port = diagnostic_port(rows,pinned,companion)
        current = identify(rows, port) if rows is not None else "sample_error"
        info = details(rows, port) if rows is not None else None
        if previous != (current, info):
            # Query a marker only on an enumeration transition. Do not add
            # ioreg calls to steady D9 polling or use the marker for pairing.
            published = info
            if (args.d9 and info and len(info) == len(current) == 1 and
                    current[0][:2] == HES and current[0][2] and info[0]["interfaces"]):
                rate, marker = observe_cable(current[0][2])
                if marker and rate and rate == info[0].get("link_bps"):
                    published = [dict(info[0], cable_port=marker[0], cable_code=marker[1])]
            print(json.dumps(dict(seconds=now, unix_ns=time.time_ns(), location=port, devices=current, details=published)), flush=True)
            previous = (current, info)
        # A new enumeration must not inherit the old device's backoff. A failed
        # ioreg snapshot, however, is not evidence of a disconnect.
        if args.d9 and rows is not None:
            observed=current[0][2] if len(current)==1 else None
            if observed!=previous_entry:
                next_read=0
                failures=0
                quiet=False
                pressure=ReadPressure()
                previous_entry=observed
        if (args.e6 or args.d9) and now>=next_read and rows is not None and len(current)==1 and len(info)==1:
            vid,pid,entry=current[0]
            if (vid,pid)==(0x1209,1) and entry and entry not in attempted and info[0]["interfaces"]==[[0,255,0,0]]:
                if args.d9:
                    batch=[]
                    read_e6(exe,entry,port,decode_d9,batch,quiet)
                    failures=0 if batch else min(failures+1,5)
                    quiet=bool(batch) and not any("part" in x or urgent_sample(x) for x in batch)
                    delay=min(2,0.125*2**failures) if failures else scan_delay(batch)
                    # Bound idle request rate even when a short batch completes quickly.
                    if quiet: delay=max(delay,0.85)
                    if args.adaptive_usb:
                        delay=max(delay,pressure.delay(batch,time.monotonic()))
                    if args.drain_events and delay<=0.05 and sum("part" in x for x in batch)>=16:
                        poll_delay=0.06
                    next_read=time.monotonic()-start+delay
                elif read_e6(exe,entry,port):
                    attempted.add(entry)
        if now >= args.seconds:
            break
        time.sleep(poll_delay)
        rows = poll()


if __name__ == "__main__":
    main()
