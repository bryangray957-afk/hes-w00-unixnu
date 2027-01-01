"""Run with uv run --with pillow --with zxing-cpp python hes/scripts/test-capture242.py."""
from pathlib import Path
import subprocess
from read154 import photo, records

work = Path("private/d242-work")
for mode, stage in enumerate((0xfb,0x50,0x49,0x39,0x56,0x45,0x56,0x81,0xa1,0xa1,0xc1,0xc1,0xc1,0xf1,0xfc,0xfd,0xf3,0xfd,0x39,0xf1,0xf3,0xf3,0xf3)):
    raw = subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    assert b"D242 EP0 replay failed" not in raw
    record, = records(raw[i:i+1] for i in range(len(raw)))
    assert photo(work/f"replay-{mode}.pgm") == record
    assert record["halted_ring_roundtrip"]==(mode in (0,14,15,17))
    if mode in (0,14,15,17):
        assert record["local_gate_checked"] and record["pinned_after_unlock"]
        assert record["private_setup_verified"] and not record["setup_submitted"]
        stage=0xea
        assert record["retained_checks"]==[]
        assert record["registry_missing"]==["exclusive","coherent","quiescent","cb3","two_page_range","page_validator","usb_provider"]
        assert record["local_cb3_asid3_cycle"]
        assert record["active_banks"]==[0,2] and record["route_samples"]==3
        assert record["route_counts"]==dict(valid=2,translate=2,bypass=0,fault=0)
        assert not record["route_failure"] and not record["asid_ownership_verified"]
    assert int(record["rows"]["A"][0],16) == stage
    assert record["ep0_replay_ok"] == record["page_audit_ok"] == (mode in (0,8,9,10,11,12,13,14,15,16,17,19,20,21,22))
    assert record["ttbr_roundtrip"] == (mode < 8 or mode >= 10)
    assert record["high_ttbr_roundtrip"] == (mode < 8 or mode>=13)
    assert record["tcr2_read"] == ("FFFFFFFF" if mode in (8,9) else "00038091" if mode==10 else "00038071")
    assert record["tcr2_xor"] == (None if mode in (8,9) else "00000080" if mode==10 else "00000060")
    assert record["sctlr_cycle_ok"] == (mode < 8 or mode>=13)
    assert record["local_sync_ok"] == (mode < 8 or mode>=13)
    if mode in (11,12):assert record["high_status"] == (0x43 if mode==11 else 0x53)
    if mode==13:
        assert record["usb_flags"]==0x630 and record["usb_snapshot_complete"]
        assert record["usb_observations"]==["ep0_out_busy","ep0_in_busy","device_events","device_address"]
    if mode>=14:assert record["reset_stage"]==[6,6,2,6,0,0,1,1,1][mode-14]
    assert record["event_address_cleared"]==(mode in (0,14,15,17))
    if stage==0xf3 or mode in (0,14,15,17):
        assert record["nub_stage"]==15 and record["iokit_services"]["QcomDwc3Nub"]
        assert record["matched_active"]["QcomDwc3Nub"]
        assert record["usb_kexts"]["AppleUSBXDCI"]==dict(before=False,load_error=False,after=True)
        assert record["usb_kexts"]["IOUSBHostFamily"]["before"]
        assert record["metaclasses"]["IOMapper"] and not record["matched_active"]["IOMapper"]
        assert record["metaclasses"]["AppleUSBXDCI"] and record["metaclasses"]["IOUSBHostDevice"]
        assert record["matched_active"]["IOResources"] and record["reset_code"]==0
    if stage==0xf3:
        assert record["rows"]["A"][1]=="61D60807"
        assert record["registry_complete"] and record["registry_count_capped_63"]==3
        assert record["iokit_services"]["IOResources"] and not record["iokit_services"]["IOMapper"]
    if mode==16:
        assert record["extra_wait_ms"]==800 and record["reset_bit_set"]
        assert record["timeout_dctl"]==record["final_dctl"]=="40000000"
        assert record["gcc_before"]==record["gcc_timeout"]
        assert not record["gcc_final_differs"] and "guard_phase" not in record
    if mode>=20:
        assert record["guard_phase"]==2
        assert record["guard_failures"]==[["dctl"],["dsts"],["dctl","dsts"]][mode-20]
        assert record["first_observed"]==("00420005" if mode==21 else "00000100")
    assert not record["hardware_dma_tested"]
print("D242 23 QR, byte stream and status checks passed")

# F4 uses C for address readback before sizing and size readback afterwards.
from read154 import decode
from zlib import crc32
for step in (1,2,3,5,6):
    values=(0xf4,0x80007,(step<<24)|0x80000,0x1000,0x1000,0,0x38071,0xc8280,0xe0400,10)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    result=decode(prefix+b'%08X'%crc32(prefix))
    assert result['address_step']==step and result['address_mask']==0x80000
    assert not result['halted_ring_roundtrip'] and not result['hardware_dma_tested']
    field='size' if step>=3 else 'address'
    assert result[field+'_read']=='00001000' and result[field+'_restore']=='00000000'
print('D242 five diagnostic records passed')
raw=subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", "23"])
record,=records([raw])
assert record==photo(work/"replay-23.pgm")
assert record["rows"]["A"][0]=="000000ED" and record["route_failure"]==64
assert record["active_banks"]==[0,5] and record["route_samples"]==1
assert not record["local_cb3_asid3_cycle"] and not record["hardware_dma_tested"]
print("D242 unexpected bank blocked before controller writes")
for mode,reason in [(24,["cb0_ttbr0_zero","cb2_ttbr0_zero"]),(25,["missing_handoff"])]:
    raw=subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    record,=records([raw])
    assert record==photo(work/f"replay-{mode}.pgm")
    assert record["rows"]["A"][0]=="000000EB" and record["retained_checks"]==reason
    assert not record["hardware_dma_tested"] and not record["asid_ownership_verified"]
print("D242 zero TTBRs and absent handoff blocked")
for status,flag in [(0x5487384d,None),(0x54873a4d,'cb0_sctlr_changed'),(0x54c7384d,'cb2_tcr_changed')]:
    values=(0xeb,0x80007,0x52001001,status,0x888888,0,0x38071,0xc8280,0x11040400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    found=decode(prefix+b'%08X'%crc32(prefix))
    a,b=found['bank_modes']['cb0'],found['bank_modes']['cb2']
    assert a['sctlr_zero'] and not a['sctlr_m'] and a['tcr_zero'] and a['ttbr1_zero']
    assert b['sctlr_m'] and b['epd0'] and b['epd1'] and not b['tcr_zero']
    assert found['retained_checks']==['cb0_ttbr0_zero','cb2_ttbr0_zero']+([flag] if flag else [])
print('D242 mixed bank modes and changes passed')
for code in (0x85f30400,0x85090000,0x84030000):
    values=(0xf3,0x80007,code,0x40f00000,0x420004,0xf00000,0x38071,0xc8280,0x110a0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        result=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError as exc:
        assert code!=0x85f30400 and 'timeout trace' in str(exc)
        continue
    assert code==0x85f30400 and result['extra_wait_ms']==300
    assert result['gcc_timeout']==4 and result['gcc_before']==0
    assert result['gcc_final_differs'] and result['gctl_changed'] and result['dsts_changed']
    assert not result['reset_bit_set'] and not result['hardware_dma_tested']
print('D242 delayed reset and malformed traces passed')
values=(0xed,0x80007,5,0,0x80020000,0x10c00,0x38071,0xc8280,0x11040400,15)
prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
result=decode(prefix+b'%08X'%crc32(prefix))
assert result['bank_phase']==1 and result['cb2_issue']==12 and not result['cb0_issue']
assert not result['retained_runtime_ok'] and 'route_counts' not in result
print('D242 collision decode passed')
for code in [0x12020000,0x40000]:
    values=(0xed,0x80007,5,0,0x80040000,code,0x38071,0xc8280,0x11040400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    result=decode(prefix+b'%08X'%crc32(prefix))
    assert result['bank_phase']==(2 if code>>24 else 4)
    assert result['cb3_issues']==(['ttbr0','tlb_busy'] if code>>24 else [])
    assert not result['hardware_dma_tested']
print('D242 CB3 and post-probe errors decoded')
values=(0xed,0x80007,5,0,0x80060000,0x04050000,0x38071,0xc8280,0xe0400,15)
prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
result=decode(prefix+b'%08X'%crc32(prefix))
assert result['setup_issue']==4 and 'cb3_issues' not in result
assert not result['private_setup_verified'] and not result['setup_submitted']
print("D242 setup failure decoded")
for mask in (0,1,2,4,8,16,32,64,128,255,256):
    values=(0xea,0x80007,5,0xd0000000|mask,0x60000,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        record=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError as exc:
        assert mask==256 and 'registry record' in str(exc)
        continue
    assert mask<256 and len(record["registry_missing"])==bin(mask).count("1")
    assert record["active_banks"]==[0,2]
    assert not record["asid_ownership_verified"] and not record["hardware_dma_tested"]
print("D242 registry masks passed")
for sample in range(128):
    values=(0xea,0x80007,5,0xd000007f|(sample<<9)|((sample>>5==1)<<23),0x60000,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert sample>>5!=1 and sample&31
        continue
    assert sample>>5==1 or not sample&31
    assert rec['clock_sample']==('unmapped','stable','invalid','changed')[sample>>5]
    if sample>>5==1:
        for i,name in enumerate(('utmi_selected','pipe_status_sw','utmi_disabled','usb2_susphy','usb3_susphy')):
            assert rec[name]==bool(sample&(1<<i))
    else:
        assert 'utmi_selected' not in rec
print('D242 all 128 clock encodings passed')
for profile in range(256):
    values=(0xea,0x80007,5,0xd000407f|(profile<<16),0x60000,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert profile<128
        continue
    assert profile>=128 and rec['dcfg_speed']==profile&7
    for bit,key in enumerate(('utmi_vbus_valid_bit','sw_session_select','lane0_power_bit','phyif_bit'),3):
        assert rec[key]==bool(profile&(1<<bit))
    assert rec['clock_sample']=='stable' and not rec['setup_submitted']
print('D242 all 256 speed and session encodings passed')
for trial in range(6):
    values=(0xea,0x80007,5,0xd095407f,0x60000|trial,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert trial==5
        continue
    assert rec['hs_trial']==('skipped','restored','unchanged','restore_failed','state_changed')[trial]
    assert rec['active_banks']==[0,2] and rec['dcfg_speed']==5
    assert not rec['setup_submitted'] and not rec['hardware_dma_tested']
print('D242 trial records passed')
for session in range(6):
    values=(0xea,0x80007,5,0xd095407f,0x60001|(session<<4),0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert session==5
        continue
    assert rec['session_trial']==('skipped','restored','unchanged','restore_failed','state_changed')[session]
    assert rec['hs_trial']=='restored' and not rec['setup_submitted']
print('D242 session records passed')

names=('skipped','restored','readback_failed','restore_failed','unstable')
for out in range(6):
    for inc in range(6):
        values=(0xea,0x80007,5,0xd095407f,0x60011|(out<<8)|(inc<<12),0x202,0x38071,0xc8280,0xe0400,15)
        prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
        valid=out<5 and inc<5 and (not inc or out!=0)
        try:
            rec=decode(prefix+b'%08X'%crc32(prefix))
        except ValueError:
            assert not valid
            continue
        assert valid and rec['ep0_out_params']==names[out] and rec['ep0_in_params']==names[inc]
        assert not rec['ep0_command_sent']
print('D242 EP0 parameter records passed')
for flags in range(1,65536):
    values=(0xea,0x80007,(flags<<16)|0xc817,0xd095407f,0x61111,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec["forward_mask"]==23 and rec["reverse_mask"]==0 and rec["blocks_16k"]==2
    assert rec["offset_mask_16k"] == flags >> 12
    assert rec['local_page_check']==bool(flags&2048)
    assert rec['active_banks']==[0,2] and rec['page_range_mask']==flags&63
    for bit,key in enumerate(('pages_distinct','usb_registered','ufs_registered','page_validator_present','cb3_registered'),6):
        assert rec[key]==bool(flags&(1<<bit))
    assert not rec['asid_ownership_verified']
print('D242 combined resource records passed')
for k in range(7):
  for valid,found in ((0,0),(1,0),(1,1)):
    status=0x4000|(valid<<13)|(valid*63<<7)|(found<<k)
    values=(0xea,0x80007,0xf87fcbe0,0xd095407f,0x61111,0x202|(status<<16),0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['forward_mask']==0 and rec['reverse_mask']==31
    assert not rec["sorted_contiguous"]
    assert rec["registry_complete"]==bool(valid)
    assert rec["registry_count_capped_63"]==(63 if valid else None)
    assert rec["iokit_scanned"] and "shared_16k" not in rec
    assert list(rec["iokit_services"].values())[k] is (bool(found) if valid else None)
    assert rec['route_counts']==dict(valid=2,translate=2,bypass=0,fault=0)
print('D242 IOKit status, direction and route counts passed')

from itertools import permutations
for rank,order in enumerate(permutations(range(6))):
    values=(0xea,0x80007,0xf87fc800|rank,0xd095407f,0x61111,0x80000202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert tuple(rec["page_offsets_4k"])==order
    roles=("L0","L1","L2","L3","event","transfer")
    assert rec["physical_order"]==[role for _,role in sorted(zip(order,roles))]
print("D242 all 720 physical orders decoded")

# Reproduce the D207 timeout with complete and interrupted D242 snapshots.
for status in (0x4000,0x6000,0x7fc0,0x7fff):
    values=(0xf3,(status<<16)|0x807,0x85880000,0x40f00000,0x400004,0x40f00000,
            0x38071,0xc8280,0x110a0400,9)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec["registry_complete"]==bool(status&0x2000)
    assert rec["iokit_services"]["IOResources"] is (bool(status&64) if status&0x2000 else None)
    assert rec["timeout_dsts"]=="00400004" and rec["timeout_dctl"]==rec["final_dctl"]=="40F00000"
    assert rec["extra_wait_ms"]==800 and rec["reset_bit_set"] and rec["page_audit_ok"]
    assert rec["seconds"]==9 and rec["reset_code"]==0
print("D242 combined timeout and registry records passed")

for mask in range(512):
    values=(0xf3,0x60c00807,0x85880000,0x40f00000,0x400004,0x40f00000,
            0x38071,0xa00c8280|(mask<<20),0x110a0400,0xe0710009)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec["high_status"]==200 and rec["reset_bit_set"]
    for i,k in enumerate(rec["usb_kexts"].values()):
        assert list(k.values())==[bool(mask&(1<<(i+3*j))) for j in range(3)]
print("D242 all 512 bundle status combinations passed")
for stage in range(16):
    values=(0xf3,0x60c20807,0x85880000,0x40f00000,0x400004,0x40f00000,
            0xd0038071|(stage<<24),0xbc4c8280,0x110a0400,0xe1730009)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['nub_stage']==stage and rec['tcr2_read']=='00038071'
    assert rec['rows']['D'][0]==f'D{stage:X}038071'
    assert rec['reset_bit_set'] and rec['usb_kexts']['AppleUSBXDCI']['after']
print("D242 provider stage and reset trace coexistence passed")
for primary in range(8):
    for alt in range(1,4):
        diagnostic=primary|(alt<<3)
        values=(0xea,0x80007,0xf87fc930,0xd095407f,0x61111,0xefc00202,
                0xd6038071|(diagnostic<<18),0xbc4c8280,0xe0400,0xe0730009)
        prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
        rec=decode(prefix+b'%08X'%crc32(prefix))
        assert rec['iokit_map']==('id_ok','missing_range','wrong_physical_address','map_failed','null_address','short_map','id_mismatch','wrong_range_length')[primary]
        assert rec['direct_map']==('map_failed','id_mismatch','id_ok')[alt-1]
        assert rec['tcr2_read']=='00038071' and rec['nub_stage']==6
print('D242 all 24 mapping result pairs passed')
for detail in (32,33,39,43,47,63):
    values=(0xea,0x80007,0xf87fc930,0xd095407f,0x61111,0xefc00202,
            0xdf038071|(detail<<18),0xbc4c8280,0xe0400,0xe0730009)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['xdci_result']=='attached_verified' and rec['direct_map']==rec['iokit_map']=='id_ok'
    for i,key in enumerate(('powered_halted','irq_attached','irq_masked','irq_config_ok','irq_seen')):
        assert rec[key]==bool(detail&(1<<i))
print('D242 IRQ decoding passed')
for flags in range(16):
    values=(0xea,0x80007,0xf87fc930,0xd095407f,0x61111,0xefc00202,
            0xdf038071|(flags<<18),0xbc4c8280,0xe0400,0xe0730009)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['child_start_ok']==((flags&7)==7)
    for i,key in enumerate(('provider_power_ok','provider_loop','provider_level_irq','irq_seen')):
        assert rec[key]==bool(flags&(1<<i))
print("D242 16 provider combinations passed")
for props in range(4):
    for diagnostic in (0,1,2,0x12be,0x12df):
        for raw in (0,0x8000):
            word=0xdf0c0000|(props<<13)|diagnostic|raw
            values=(0xea,0x80007,0xf87fc930,0xd095407f,0x61111,0xefc00202,
                    word,0xbc4c8280,0xe0400,0xe0730009)
            prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
            rec=decode(prefix+b'%08X'%crc32(prefix))
            assert rec['irq_controllers']==bool(props&1) and rec['irq_specifiers']==bool(props&2)
            assert rec['irq_error_low12']==(diagnostic&4095 if diagnostic&4096 else None)
            assert rec['irq_type_low12']==(None if diagnostic&4096 else diagnostic)
            assert rec['tcr2_read']==('00038071' if raw else '00038011')
print('D242 40 IRQ lookup records passed')
for bits in (0,3,7,27,31,59):
    values=(0x38,0x80000,bits,0x2420000f,0,0,0xdf1ce001,0xbc4c8280,0,10)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    for i,key in enumerate(('xdci_start_called','native_returned','native_ok','native_power_request','native_power_ready','native_irq_request')):
        assert rec[key]==bool(bits&(1<<i))
print('D242 native results passed')
for mask in range(1024):
    values=(0x38,0x80005,3|(mask<<6),0x2420000f,0xe40c292c,0xe70c2de5,0xdf1ce001,0xbc4c8280,0x400,10)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['native_returned'] and not rec['native_ok']
    assert len(rec['native_access'])==mask.bit_count()
    assert 'middle_hash' not in rec and rec['timeline']==[]
print('D242 1024 native access masks passed')
for bits in range(512):
    values=(0x38,0x80005,0xc3|(bits<<16),0x2420006f,0x502bfadd,0xf132f851,0xdf1ce001,0xbc4c8280,0x400,10)
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert len(rec['native_hooks'])==bits.bit_count()
    assert 'missing_sequence' not in rec
print("D242 512 callback masks passed")
values=(0x38,0x80005,0xc800c7,0x242001ef,0x12345678,0x70bf5081,0xdf1ce001,0xbc4c8280,0x400,10)
prefix=b'HES242-'+b''.join(b'%08X'%v for v in values)+b'-'
rec=decode(prefix+b'%08X'%crc32(prefix))
assert rec['timeline']==[] and 'after_start' not in rec
for count in range(64):
    flags=0x00c800c3|(count<<25)|((0<count<=32)<<31)
    sample=(*values[:2],flags,*values[3:])
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['hw_interrupters']==count and rec['count_initialized']==(0<count<=32)
print('D242 hardware count and write flag replay passed')
sample=(*values[:3],0x2420000f,0xe8000020|(37<<6)|(63<<12),0x04eb9190,*values[6:])
prefix=b'HES242-'+b''.join(b'%08X'%v for v in sample)+b'-'
rows=decode(prefix+b'%08X'%crc32(prefix))['timeline']
assert [r['ms'] for r in rows]==[0,100,1000,3000]
assert rows[0]['halted'] and rows[1]['registered'] and not rows[1]['matched']
assert rows[2]['matched'] and rows[2]['run_stop'] and rows[2]['ep0_mask']==3
assert rows[3]['inactive'] and 'halted' not in rows[3]
print('D242 timeline replay passed')

assert rows[0]['clients_capped_3']==0 and not rows[0]['opened']
assert rows[1]['active_client'] and not rows[1]['matched_client']
assert rows[2]['matched_client'] and rows[2]['opened'] and rows[2]['clients_capped_3']==3
assert not rows[3]['clients_valid'] and 'opened' not in rows[3]
print('D242 client replay passed')

assert decode(prefix+b'%08X'%crc32(prefix))['configuration']=='standardBringup'

for mask in [*range(4096),*(i<<11|0x211 for i in range(32))]:
    sample=(*values[:3],0x2420000f|(mask<<4),0xe8820820,0x93939390,*values[6:])
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert sum(1<<i for i,v in enumerate(rec['irq_trace'].values()) if v)==mask&2047
    assert sum(1<<i for i,v in enumerate(rec['irq_snapshots'].values()) if v is True)==mask>>11
print('D242 IRQ masks and snapshots passed')
for code in range(16):
    sample=(*values[:2],7,0x242080df,((0xe0+code)<<24)|0x820820,0x93939390,*values[6:])
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['usable_request']==['skipped','already_nonzero','returned_success','returned_error'][code>>2]
    assert len(rec['timeline'])==4
print('D242 16 request and configuration cases passed')
for bit in range(24):
    sample=(*values[:3],0x2420a11f,0xe8820820,0x93000000|(1<<bit),*values[6:])
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert [r['ms'] for r in rec['timeline']]==[3000]
    for i,key in enumerate(('register','unregister')):
        row=rec['irq_snapshots'][key]
        raw=sum(int(row[k])<<j for j,k in enumerate(('event_address','masked','device_events','run','reset','halted','ep0_mask')))|(row['command_status']<<8)
        assert raw==((1<<bit)>>(12*i))&4095
print('D242 register and unregister fields passed')
for bit in range(18):
    sample=(*values[:3],0x2420a11f,0xe8b80000|(1<<bit),0x93421421,*values[6:])
    prefix=b'HES242-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    a,b=rec['before_publish'],rec['at_irq_register']
    result=a['command']|(a['active']<<4)|(a['status']<<5)|(a['event_size']<<9)|(a['event_address']<<10)|(a['valid']<<11)|(b['command']<<12)|(b['active']<<16)|(b['address_changed']<<17)
    assert result==1<<bit and rec['timeline'][0]['clients_capped_3']==2
print('D242 baseline and register fields passed')
