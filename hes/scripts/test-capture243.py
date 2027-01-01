"""Run with uv run --with pillow --with zxing-cpp python hes/scripts/test-capture243.py."""
from pathlib import Path
import subprocess
from read154 import photo, records

work = Path("private/d243-work")
for mode, stage in enumerate((0xfb,0x50,0x49,0x39,0x56,0x45,0x56,0x81,0xa1,0xa1,0xc1,0xc1,0xc1,0xf1,0xfc,0xfd,0xf3,0xfd,0x39,0xf1,0xf3,0xf3,0xf3)):
    raw = subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    assert b"D243 EP0 replay failed" not in raw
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
print("D243 23 QR, byte stream and status checks passed")

# F4 uses C for address readback before sizing and size readback afterwards.
from read154 import decode
from zlib import crc32
for step in (1,2,3,5,6):
    values=(0xf4,0x80007,(step<<24)|0x80000,0x1000,0x1000,0,0x38071,0xc8280,0xe0400,10)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    result=decode(prefix+b'%08X'%crc32(prefix))
    assert result['address_step']==step and result['address_mask']==0x80000
    assert not result['halted_ring_roundtrip'] and not result['hardware_dma_tested']
    field='size' if step>=3 else 'address'
    assert result[field+'_read']=='00001000' and result[field+'_restore']=='00000000'
print('D243 five diagnostic records passed')
raw=subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", "23"])
record,=records([raw])
assert record==photo(work/"replay-23.pgm")
assert record["rows"]["A"][0]=="000000ED" and record["route_failure"]==64
assert record["active_banks"]==[0,5] and record["route_samples"]==1
assert not record["local_cb3_asid3_cycle"] and not record["hardware_dma_tested"]
print("D243 unexpected bank blocked before controller writes")
for mode,reason in [(24,["cb0_ttbr0_zero","cb2_ttbr0_zero"]),(25,["missing_handoff"])]:
    raw=subprocess.check_output([str(work/"test-plan153-host"), "-v plan153=832", str(mode)])
    record,=records([raw])
    assert record==photo(work/f"replay-{mode}.pgm")
    assert record["rows"]["A"][0]=="000000EB" and record["retained_checks"]==reason
    assert not record["hardware_dma_tested"] and not record["asid_ownership_verified"]
print("D243 zero TTBRs and absent handoff blocked")
for status,flag in [(0x5487384d,None),(0x54873a4d,'cb0_sctlr_changed'),(0x54c7384d,'cb2_tcr_changed')]:
    values=(0xeb,0x80007,0x52001001,status,0x888888,0,0x38071,0xc8280,0x11040400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    found=decode(prefix+b'%08X'%crc32(prefix))
    a,b=found['bank_modes']['cb0'],found['bank_modes']['cb2']
    assert a['sctlr_zero'] and not a['sctlr_m'] and a['tcr_zero'] and a['ttbr1_zero']
    assert b['sctlr_m'] and b['epd0'] and b['epd1'] and not b['tcr_zero']
    assert found['retained_checks']==['cb0_ttbr0_zero','cb2_ttbr0_zero']+([flag] if flag else [])
print('D243 mixed bank modes and changes passed')
for code in (0x85f30400,0x85090000,0x84030000):
    values=(0xf3,0x80007,code,0x40f00000,0x420004,0xf00000,0x38071,0xc8280,0x110a0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        result=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError as exc:
        assert code!=0x85f30400 and 'timeout trace' in str(exc)
        continue
    assert code==0x85f30400 and result['extra_wait_ms']==300
    assert result['gcc_timeout']==4 and result['gcc_before']==0
    assert result['gcc_final_differs'] and result['gctl_changed'] and result['dsts_changed']
    assert not result['reset_bit_set'] and not result['hardware_dma_tested']
print('D243 delayed reset and malformed traces passed')
values=(0xed,0x80007,5,0,0x80020000,0x10c00,0x38071,0xc8280,0x11040400,15)
prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
result=decode(prefix+b'%08X'%crc32(prefix))
assert result['bank_phase']==1 and result['cb2_issue']==12 and not result['cb0_issue']
assert not result['retained_runtime_ok'] and 'route_counts' not in result
print('D243 collision decode passed')
for code in [0x12020000,0x40000]:
    values=(0xed,0x80007,5,0,0x80040000,code,0x38071,0xc8280,0x11040400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    result=decode(prefix+b'%08X'%crc32(prefix))
    assert result['bank_phase']==(2 if code>>24 else 4)
    assert result['cb3_issues']==(['ttbr0','tlb_busy'] if code>>24 else [])
    assert not result['hardware_dma_tested']
print('D243 CB3 and post-probe errors decoded')
values=(0xed,0x80007,5,0,0x80060000,0x04050000,0x38071,0xc8280,0xe0400,15)
prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
result=decode(prefix+b'%08X'%crc32(prefix))
assert result['setup_issue']==4 and 'cb3_issues' not in result
assert not result['private_setup_verified'] and not result['setup_submitted']
print("D243 setup failure decoded")
for mask in (0,1,2,4,8,16,32,64,128,255,256):
    values=(0xea,0x80007,5,0xd1000000|mask,0x60000,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        record=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError as exc:
        assert mask==256 and 'registry record' in str(exc)
        continue
    assert mask<256 and len(record["registry_missing"])==bin(mask).count("1")
    assert record["active_banks"]==[0,2]
    assert not record["asid_ownership_verified"] and not record["hardware_dma_tested"]
print("D243 registry masks passed")
for sample in range(128):
    values=(0xea,0x80007,5,0xd100007f|(sample<<9)|((sample>>5==1)<<23),0x60000,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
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
print('D243 all 128 clock encodings passed')
for profile in range(256):
    values=(0xea,0x80007,5,0xd100407f|(profile<<16),0x60000,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert profile<128
        continue
    assert profile>=128 and rec['dcfg_speed']==profile&7
    for bit,key in enumerate(('utmi_vbus_valid_bit','sw_session_select','lane0_power_bit','phyif_bit'),3):
        assert rec[key]==bool(profile&(1<<bit))
    assert rec['clock_sample']=='stable' and not rec['setup_submitted']
print('D243 all 256 speed and session encodings passed')
for trial in range(6):
    values=(0xea,0x80007,5,0xd195407f,0x60000|trial,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert trial==5
        continue
    assert rec['hs_trial']==('skipped','restored','unchanged','restore_failed','state_changed')[trial]
    assert rec['active_banks']==[0,2] and rec['dcfg_speed']==5
    assert not rec['setup_submitted'] and not rec['hardware_dma_tested']
print('D243 trial records passed')
for session in range(6):
    values=(0xea,0x80007,5,0xd195407f,0x60001|(session<<4),0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert session==5
        continue
    assert rec['session_trial']==('skipped','restored','unchanged','restore_failed','state_changed')[session]
    assert rec['hs_trial']=='restored' and not rec['setup_submitted']
print('D243 session records passed')

names=('skipped','restored','readback_failed','restore_failed','unstable')
for out in range(6):
    for inc in range(6):
        values=(0xea,0x80007,5,0xd195407f,0x60011|(out<<8)|(inc<<12),0x202,0x38071,0xc8280,0xe0400,15)
        prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
        valid=out<5 and inc<5 and (not inc or out!=0)
        try:
            rec=decode(prefix+b'%08X'%crc32(prefix))
        except ValueError:
            assert not valid
            continue
        assert valid and rec['ep0_out_params']==names[out] and rec['ep0_in_params']==names[inc]
        assert not rec['ep0_command_sent']
print('D243 EP0 parameter records passed')
for flags in range(1,65536):
    values=(0xea,0x80007,(flags<<16)|0xc817,0xd195407f,0x61111,0x202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec["forward_mask"]==23 and rec["reverse_mask"]==0 and rec["blocks_16k"]==2
    assert rec["offset_mask_16k"] == flags >> 12
    assert rec['local_page_check']==bool(flags&2048)
    assert rec['active_banks']==[0,2] and rec['page_range_mask']==flags&63
    for bit,key in enumerate(('pages_distinct','usb_registered','ufs_registered','page_validator_present','cb3_registered'),6):
        assert rec[key]==bool(flags&(1<<bit))
    assert not rec['asid_ownership_verified']
print('D243 combined resource records passed')
for k in range(7):
  for valid,found in ((0,0),(1,0),(1,1)):
    status=0x4000|(valid<<13)|(valid*63<<7)|(found<<k)
    values=(0xea,0x80007,0xf87fcbe0,0xd195407f,0x61111,0x202|(status<<16),0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['forward_mask']==0 and rec['reverse_mask']==31
    assert not rec["sorted_contiguous"]
    assert rec["registry_complete"]==bool(valid)
    assert rec["registry_count_capped_63"]==(63 if valid else None)
    assert rec["iokit_scanned"] and "shared_16k" not in rec
    assert list(rec["iokit_services"].values())[k] is (bool(found) if valid else None)
    assert rec['route_counts']==dict(valid=2,translate=2,bypass=0,fault=0)
print('D243 IOKit status, direction and route counts passed')

from itertools import permutations
for rank,order in enumerate(permutations(range(6))):
    values=(0xea,0x80007,0xf87fc800|rank,0xd195407f,0x61111,0x80000202,0x38071,0xc8280,0xe0400,15)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert tuple(rec["page_offsets_4k"])==order
    roles=("L0","L1","L2","L3","event","transfer")
    assert rec["physical_order"]==[role for _,role in sorted(zip(order,roles))]
print("D243 all 720 physical orders decoded")

# Reproduce the D207 timeout with complete and interrupted D243 snapshots.
for status in (0x4000,0x6000,0x7fc0,0x7fff):
    values=(0xf3,(status<<16)|0x807,0x85880000,0x40f00000,0x400004,0x40f00000,
            0x38071,0xc8280,0x110a0400,9)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec["registry_complete"]==bool(status&0x2000)
    assert rec["iokit_services"]["IOResources"] is (bool(status&64) if status&0x2000 else None)
    assert rec["timeout_dsts"]=="00400004" and rec["timeout_dctl"]==rec["final_dctl"]=="40F00000"
    assert rec["extra_wait_ms"]==800 and rec["reset_bit_set"] and rec["page_audit_ok"]
    assert rec["seconds"]==9 and rec["reset_code"]==0
print("D243 combined timeout and registry records passed")

for mask in range(512):
    values=(0xf3,0x60c00807,0x85880000,0x40f00000,0x400004,0x40f00000,
            0x38071,0xa00c8280|(mask<<20),0x110a0400,0xe0710009)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec["high_status"]==200 and rec["reset_bit_set"]
    for i,k in enumerate(rec["usb_kexts"].values()):
        assert list(k.values())==[bool(mask&(1<<(i+3*j))) for j in range(3)]
print("D243 all 512 bundle status combinations passed")
for stage in range(16):
    values=(0xf3,0x60c20807,0x85880000,0x40f00000,0x400004,0x40f00000,
            0xd0038071|(stage<<24),0xbc4c8280,0x110a0400,0xe1730009)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['nub_stage']==stage and rec['tcr2_read']=='00038071'
    assert rec['rows']['D'][0]==f'D{stage:X}038071'
    assert rec['reset_bit_set'] and rec['usb_kexts']['AppleUSBXDCI']['after']
print("D243 provider stage and reset trace coexistence passed")
for primary in range(8):
    for alt in range(1,4):
        diagnostic=primary|(alt<<3)
        values=(0xea,0x80007,0xf87fc930,0xd195407f,0x61111,0xefc00202,
                0xd6038071|(diagnostic<<18),0xbc4c8280,0xe0400,0xe0730009)
        prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
        rec=decode(prefix+b'%08X'%crc32(prefix))
        assert rec['iokit_map']==('id_ok','missing_range','wrong_physical_address','map_failed','null_address','short_map','id_mismatch','wrong_range_length')[primary]
        assert rec['direct_map']==('map_failed','id_mismatch','id_ok')[alt-1]
        assert rec['tcr2_read']=='00038071' and rec['nub_stage']==6
print('D243 all 24 mapping result pairs passed')
for detail in (32,33,39,43,47,63):
    values=(0xea,0x80007,0xf87fc930,0xd195407f,0x61111,0xefc00202,
            0xdf038071|(detail<<18),0xbc4c8280,0xe0400,0xe0730009)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['xdci_result']=='attached_verified' and rec['direct_map']==rec['iokit_map']=='id_ok'
    for i,key in enumerate(('powered_halted','irq_attached','irq_masked','irq_config_ok','irq_seen')):
        assert rec[key]==bool(detail&(1<<i))
print('D243 IRQ decoding passed')
for flags in range(16):
    values=(0xea,0x80007,0xf87fc930,0xd195407f,0x61111,0xefc00202,
            0xdf038071|(flags<<18),0xbc4c8280,0xe0400,0xe0730009)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['child_start_ok']==((flags&7)==7)
    for i,key in enumerate(('provider_power_ok','provider_loop','provider_level_irq','irq_seen')):
        assert rec[key]==bool(flags&(1<<i))
print("D243 16 provider combinations passed")
for props in range(4):
    for diagnostic in (0,1,2,0x12be,0x12df):
        for raw in (0,0x8000):
            word=0xdf0c0000|(props<<13)|diagnostic|raw
            values=(0xea,0x80007,0xf87fc930,0xd195407f,0x61111,0xefc00202,
                    word,0xbc4c8280,0xe0400,0xe0730009)
            prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
            rec=decode(prefix+b'%08X'%crc32(prefix))
            assert rec['irq_controllers']==bool(props&1) and rec['irq_specifiers']==bool(props&2)
            assert rec['irq_error_low12']==(diagnostic&4095 if diagnostic&4096 else None)
            assert rec['irq_type_low12']==(None if diagnostic&4096 else diagnostic)
            assert rec['tcr2_read']==('00038071' if raw else '00038011')
print('D243 40 IRQ lookup records passed')
for bits in (0,3,7,27,31,59):
    values=(0x38,0x80000,bits,0x2430000f,0,0,0xdf1ce001,0xbc4c8280,0,10)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    for i,key in enumerate(('xdci_start_called','native_returned','native_ok','native_power_request','native_power_ready','native_irq_request')):
        assert rec[key]==bool(bits&(1<<i))
print('D243 native results passed')
for mask in range(1024):
    values=(0x38,0x80005,3|(mask<<6),0x2430000f,0xe40c292c,0xe70c2de5,0xdf1ce001,0xbc4c8280,0x400,10)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['native_returned'] and not rec['native_ok']
    assert len(rec['native_access'])==mask.bit_count()
    assert 'middle_hash' not in rec and rec['timeline']==[]
print('D243 1024 native access masks passed')
for bits in range(512):
    values=(0x38,0x80005,0xc3|(bits<<16),0x2430006f,0x502bfadd,0xf132f851,0xdf1ce001,0xbc4c8280,0x400,10)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert len(rec['native_hooks'])==bits.bit_count()
    assert 'missing_sequence' not in rec
print("D243 512 callback masks passed")
values=(0x38,0x80005,0xc800c7,0x243001ef,0x12345678,0x70bf5081,0xdf1ce001,0xbc4c8280,0x400,10)
prefix=b'HES243-'+b''.join(b'%08X'%v for v in values)+b'-'
rec=decode(prefix+b'%08X'%crc32(prefix))
assert rec['timeline']==[] and 'after_start' not in rec
for count in range(64):
    flags=0x00c800c3|(count<<25)|((0<count<=32)<<31)
    sample=(*values[:2],flags,*values[3:])
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['hw_interrupters']==count and rec['count_initialized']==(0<count<=32)
print('D243 hardware count and write flag replay passed')
sample=(*values[:3],0x2430000f,0xe8000020|(37<<6)|(63<<12),0x04eb9190,*values[6:])
prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
rows=decode(prefix+b'%08X'%crc32(prefix))['timeline']
assert [r['ms'] for r in rows]==[0,100,1000,3000]
assert rows[0]['halted'] and rows[1]['registered'] and not rows[1]['matched']
assert rows[2]['matched'] and rows[2]['run_stop'] and rows[2]['ep0_mask']==3
assert rows[3]['inactive'] and 'halted' not in rows[3]
print('D243 timeline replay passed')

assert rows[0]['clients_capped_3']==0 and not rows[0]['opened']
assert rows[1]['active_client'] and not rows[1]['matched_client']
assert rows[2]['matched_client'] and rows[2]['opened'] and rows[2]['clients_capped_3']==3
assert not rows[3]['clients_valid'] and 'opened' not in rows[3]
print('D243 client replay passed')

assert decode(prefix+b'%08X'%crc32(prefix))['configuration']=='standardBringup'

for mask in [*range(4096),*(i<<11|0x211 for i in range(32))]:
    sample=(*values[:3],0x2430000f|(mask<<4),0xe8820820,0x93939390,*values[6:])
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert sum(1<<i for i,v in enumerate(rec['irq_trace'].values()) if v)==mask&2047
    assert sum(1<<i for i,v in enumerate(rec['irq_snapshots'].values()) if v is True)==mask>>11
print('D243 IRQ masks and snapshots passed')
for code in range(16):
    sample=(*values[:2],7,0x243080df,((0xe0+code)<<24)|0x820820,0x93939390,*values[6:])
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert rec['usable_request']==['skipped','already_nonzero','returned_success','returned_error'][code>>2]
    assert len(rec['timeline'])==4
print('D243 16 request and configuration cases passed')
for bit in range(24):
    sample=(*values[:3],0x2430a11f,0xe8820820,0x93000000|(1<<bit),*values[6:])
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
    rec=decode(prefix+b'%08X'%crc32(prefix))
    assert [r['ms'] for r in rec['timeline']]==[3000]
    for i,key in enumerate(('register','unregister')):
        row=rec['irq_snapshots'][key]
        raw=sum(int(row[k])<<j for j,k in enumerate(('event_address','masked','device_events','run','reset','halted','ep0_mask')))|(row['command_status']<<8)
        assert raw==((1<<bit)>>(12*i))&4095
print('D243 register and unregister fields passed')
for index,key in enumerate(('before_publish','register','unregister')):
    for bits in range(64):
        sample=(*values[:3],0x2430a11f,0xe8b80000|(bits<<(6*index)),0x93421421,*values[6:])
        prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
        rec=decode(prefix+b'%08X'%crc32(prefix))
        rows=rec['reset_samples']
        assert rec['timeline'][0]['clients_capped_3']==2
        if bits&32:
            assert list(rows)==[key]
            assert sum(int(rows[key][name])<<i for i,name in enumerate(('ep0_out_active','ep0_in_active','device_reset','core_reset','halted')))==bits&31
        else:
            assert not rows
print('D243 reset samples passed')
for stage in (1,2,3,6,7):
    for flags,label in ((0,'not_observed'),(5,'success'),(19,'timeout_still_set'),(35,'timeout_late_clear')):
        marker=0xa5000085|(stage<<16)|(flags<<8)
        sample=(0x38,marker,0xc800c7,0x243001ef,0x12345678,0x70bf5081,0xdf1ce001,0xbc4c8280,0x400,15)
        prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
        rec=decode(prefix+b'%08X'%crc32(prefix))
        assert rec['hs_handoff']['native_reset']==label and rec['seconds']==15
        assert rec['rows']['A'][1]==f'{marker:08X}'
print('D243 HS photo fields passed')
for rep in (0,1,2,3,4,8,9,10,11):
    for phy in (0,0x2000,0x496b,0x5fff):
        sample=(0x38,0xa5031385,0xa4ca12ff,0x2430a11f,0x58bb0c30,0xd6000000,0xdf1ce001,0xbc4c8280,
                0xb6000000|(rep<<16)|phy,0xee6cc229)
        prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
        rec=decode(prefix+b'%08X'%crc32(prefix))
        assert rec['hs_handoff']['native_reset']=='timeout_still_set'
        assert 'usb_flags' not in rec
        assert rec['repeater'].get('ready')==(bool(rep&1) if rep>=8 else None)
        if phy==0x496b:
            assert rec['m31']['fsel']==6 and rec['m31']['sleepm'] and not rec['m31']['por']
        if phy<0x4000:assert 'enabled' not in rec['m31']
print('D243 PHY and repeater photo fields passed')
for rep,label in enumerate(('map_error','ambiguous','no_matching_ppid','read_error','changed',
                            'no_ee0_channel','invalid_bus_range',None,'stable','stable','stable','stable')):
    sample=(0x38,0xa5031385,0xa4ca12ff,0x2430a11f,0x58bb0c30,0xd6000000,0xdf1ce001,0xbc4c8280,
            0xb700496b|(rep<<16),0xee6cc22b)
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
    try:
        rec=decode(prefix+b'%08X'%crc32(prefix))
    except ValueError:
        assert label is None
        continue
    r=rec['repeater']
    assert r['bus']==1 and r['target_bus'] and r['sample']==label
    assert r.get('enabled')==(bool(rep&2) if rep>=8 else None)
    assert r.get('ready')==(bool(rep&1) if rep>=8 else None)
print('D243 bus 1 repeater photo fields passed')
sample=(*sample[:8],0xb8820fff,sample[9])
prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
pair=decode(prefix+b'%08X'%crc32(prefix))['controller_samples']
assert pair['before_publish']['port_cap']==2 and not pair['before_publish']['core_reset']
assert pair['last_timeout']['speed']==7 and all(pair['last_timeout'].values())
print('D243 controller pair passed')
sample=(*sample[:8],0xb9000000|(0x33<<17)|(0x7f<<10)|52,sample[9])
prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
pair=decode(prefix+b'%08X'%crc32(prefix))['session_samples']
assert pair['timeout_refclkper']==52 and all(pair['last_timeout'].values())
assert pair['before_publish']==dict(utmi_selected=True,phystatus_sw=True,
    clock_disabled=False,vbus_valid_override=False,sw_session_select=True,
    mock_utmi_enabled=True,mock_utmi_off=False)
print('D243 B9 session pair passed')
for flags,low in [(5,0),(19,(0x3b<<10)|52)]:
    sample=(0x38,0xa5030085|(flags<<8),*sample[2:8],0xba000000|(0x3b<<17)|low,sample[9])
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in sample)+b'-'
    pair=decode(prefix+b'%08X'%crc32(prefix))['session_samples']
    assert pair['vbus_trial'] and pair['before_publish']['vbus_valid_override']
    assert pair['last_timeout']==(pair['before_publish'] if low else None)
    assert pair['timeout_refclkper']==(52 if low else None)
print('D243 BA VBUS trial passed')

def decode_e243(e,marker=0xa5031385):
    data=(0x38,marker,*sample[2:8],e,sample[9])
    prefix=b'HES243-'+b''.join(b'%08X'%v for v in data)+b'-'
    return decode(prefix+b'%08X'%crc32(prefix))
for e in (0xb8820820,0xb966cc34,0xba76ec34,0xbb0faa1d):
    r=decode_e243(e)
    assert not {'usb_flags','usb_observations','usb_snapshot_complete','reset_stage'} & r.keys()
    assert r['hs_handoff']['native_reset']=='timeout_still_set'
assert 'usb_flags' not in decode_e243(0xb70b496b,0xa5080085)
assert decode_e243(0xba76ec34)['session_samples']['last_timeout']['vbus_valid_override']
assert not decode_e243(0xb966cc34)['session_samples']['last_timeout']['vbus_valid_override']
bb=decode_e243(0xbb0faa1d)['reset_timing']
assert bb==dict(status='measured',native_elapsed_ms_floor=250,native_elapsed_saturated=False,
    observe_1s=dict(device_reset=True,after_return_ms_min=700,after_return_ms_exclusive_max=800),
    observe_3s=dict(device_reset=False,after_return_ms_min=2800,after_return_ms_exclusive_max=2900))
for code,status in ((0x20,'multiple_resets'),(0x800,'invalid_clock'),(0x820,'no_return_sample')):
    assert decode_e243(0xbb000000|code)['reset_timing']==dict(status=status)
for code in range(64):
    try:
        bb=decode_e243(0xbbfff000|code)['reset_timing']
    except ValueError:
        assert code==32
        continue
    assert code!=32 and bb['native_elapsed_saturated'] and bb['observe_1s'] is None
    obs=bb['observe_3s']
    if code==0:
        assert obs is None
    else:
        assert obs['device_reset']==bool(code&32)
        assert obs['after_return_ms_min']==((code&31)-1)*100
        assert (obs['after_return_ms_exclusive_max'] is None)==((code&31)==31)
print('D243 BB reset duration, delayed DCTL samples and tagged E records passed')

ss_labels=('sw_reset','sw_pwrdn','serdes_start','pcs_start','phystatus',
           'pipe_enabled','pipe_off','lane0_power_present','phy_soft_reset',
           'suspend_phy','utmi_mux_configured')
for i in range(2048):
    a,b=0x800|i,0xfff^i
    r=decode_e243(0xbc000000|(a<<12)|b)
    assert 'usb_flags' not in r and 'reset_timing' not in r
    assert r['hs_handoff']['native_reset']=='timeout_still_set'
    for name,expected in [('before_publish',a),('at_timeout',b)]:
        v=r['ss_samples'][name]
        assert v['sample']=='stable'
        assert (0x800|sum(int(v[key])<<j for j,key in enumerate(ss_labels)))==expected
for i,status in enumerate(('not_sampled','mapping_unavailable','power_profile_mismatch',
    'fabric_profile_mismatch','aux_clock_unavailable','controller_id_mismatch',
    'invalid_controls','invalid_pcs','changed','multiple_resets')):
    samples=decode_e243(0xbc000000|(i<<12)|i)['ss_samples']
    assert samples['before_publish']==samples['at_timeout']==dict(sample=status)
for bad in (0xbc00a800,0xbc8007ff):
    try:decode_e243(bad)
    except ValueError:continue
    raise AssertionError('accepted invalid BC sample')
r=decode_e243(0xbcc60000,0xa5030585)
assert r['ss_samples']['at_timeout']==dict(sample='not_sampled')
assert r['hs_handoff']['native_reset']=='success'
assert r['ss_samples']['before_publish']['pipe_enabled'] and r['ss_samples']['before_publish']['pipe_off']
print('D243 BC SS snapshots, missing data and all 2048 bit combinations passed')

for i in range(2048):
    a,b=0x800|i,0xfff^i
    r=decode_e243(0xbd000000|(a<<12)|b)
    assert not {'ss_samples','usb_flags','reset_timing','session_samples'} & r.keys()
    assert r['hs_handoff']['native_reset']=='timeout_still_set'
    for name,raw in [('before_publish',a),('at_timeout',b)]:
        val=r['combo_samples'][name]
        assert val['sample']=='stable' and val['ssphy_ifc']==raw%4
        assert val['ss_capability']==('disabled','gen1','gen2','reserved')[raw%4]
        for bit,key in [(2,'usb3_mode'),(3,'dp_mode'),(4,'common_sw_reset'),
                        (5,'common_sw_pwrdn'),(10,'pcs_sw_reset')]:
            assert val[key]==bool(raw&(1<<bit))
        for shift,key in [(6,'dp_reset'),(8,'usb3_reset')]:
            code=(raw>>shift)&3
            assert val[key]['source']==('hardware','hardware','software','software')[code]
            assert val[key]['sw_request']==bool(code&1)
            assert val[key]['software_asserted'] is (None,None,False,True)[code]
for i,status in enumerate(('not_sampled','mapping_unavailable','power_profile_mismatch',
        'fabric_profile_mismatch','aux_clock_unavailable','controller_id_mismatch',
        'invalid_controls','invalid_pcs','changed','multiple_resets','invalid_hwparams','invalid_common')):
    q=decode_e243(0xbd000000|(i<<12)|i)['combo_samples']
    assert q['before_publish']==q['at_timeout']=={'sample':status}
for bad in (0xbd00c800,0xbd8007ff):
    try:decode_e243(bad)
    except ValueError:continue
    raise AssertionError('accepted invalid BD sample')
r=decode_e243(0xbdc26000,0xa5030585)
assert r['hs_handoff']['native_reset']=='success'
assert r['combo_samples']['at_timeout']==dict(sample='not_sampled')
assert r['combo_samples']['before_publish']['ss_capability']=='gen2'
assert 'combo_samples' not in decode_e243(0xbcc71c71)
print('D243 BD hardware capability, USB3/DP mode and all 2048 reset combinations passed')

# BD field capture: local Hs243 flags were discarded, E contains the bank FSR.
prefix=b'HES243-00000038A507008500000000243000000000000000000000D0038071BC4C82800000040080008008-'
r=decode(prefix+b'%08X'%crc32(prefix))
assert r['handoff_preflight']==dict(status='rejected',flags=None,bank_fsr=0x400)
assert not {'usb_flags','usb_observations','combo_samples','reset_stage'} & r.keys()
assert r['hs_handoff']['native_reset']=='not_observed' and not r['xdci_start_called']
print('D243 BD preflight rejection preserved as unrecorded flags')

# Keep the original field capture intact except for BE's replacement of E left.
be_base=prefix
def rejected243(word):
    data=be_base[:71]+b'%08X'%word+be_base[79:]
    return decode(data+b'%08X'%crc32(data))
assert rejected243(0x400)==r
for flags,names in [(0x110,['ep0_out_busy','event_address']),
                    (0x140,['event_size_or_count','event_address']),
                    (0x108,['endpoints_enabled','event_address']),
                    (0x400,['device_address'])]:
    rec=rejected243(0xbe000000|flags)
    assert rec['handoff_preflight']==dict(status='rejected',flags=flags,reasons=names,
                                            changed_mask=0,changed_registers=[])
    assert rec['hs_handoff']['native_reset']=='not_observed'
    assert not {'usb_flags','usb_observations','combo_samples','reset_stage'} & rec.keys()
regs=('DCFG','DCTL','DEVTEN','DSTS','DALEPENA','DEPCMD0','DEPCMD1',
      'GEVNTADRLO0','GEVNTADRHI0','GEVNTSIZ0','GEVNTCOUNT0','GCTL')
for mask in range(1,4096):
    rec=rejected243(0xbe000002|(mask<<12))['handoff_preflight']
    assert rec['changed_mask']==mask and rec['reasons']==['changed']
    assert rec['changed_registers']==[k for i,k in enumerate(regs) if mask&(1<<i)]
for bad in (0xbe000000,0xbe000100,0xbe000800,0xbe000002,0xbe001004):
    try:rejected243(bad)
    except ValueError:continue
    raise AssertionError('accepted inconsistent BE preflight masks')
assert 'handoff_preflight' not in decode_e243(0xbdc26c26)
print('D243 BE rejected handoffs, all 4095 change masks and legacy BD capture passed')

# BF uses two samples with positive readback bits. C0/C1 are failure records.
for before in (0xbff,0xfff):
    path="hs_utmi" if before==0xbff else "inherited_ss"
    for bits in range(1024):
        after=(before&0xc00)|bits
        r=decode_e243(0xbf000000|(before<<12)|after)
        assert "usb_flags" not in r and "reset_stage" not in r
        x=r["stock_usb"]
        assert x["before_publish"]==dict(status="stable",path=path,mismatch=[])
        assert x["after_reset_call"]["path"]==path
        assert len(x["after_reset_call"]["mismatch"])==10-bits.bit_count()
        assert r["hs_handoff"]["native_reset"]=="timeout_still_set"
for code,label in [(0,"not_sampled"),(1,"guard"),(2,"invalid_read"),(3,"changed"),(9,"multiple_resets")]:
    assert decode_e243(0xbfbff000|code)["stock_usb"]["after_reset_call"]["status"]==label
r=decode_e243(0xc0117000,0xa5020085)
assert r["stock_usb"]["operation"]=="gctl_clock_gating" and "usb_flags" not in r
r=decode_e243(0xc1202000,0xa5030585)
assert r["stock_usb"]["phase"]=="after_reset" and r["hs_handoff"]["driver_reset_result"]=="io_error"
assert decode_e243(0xbfbffbff,0xa5030585)["hs_handoff"]["native_reset"]=="success"
for bad in (0xbf000000,0xbfbff004,0xbfbfffff,0xc1ff1000,0xc1117000):
    try:decode_e243(bad)
    except ValueError:continue
    raise AssertionError("accepted inconsistent BF/C1 result")
print("D243 BF HS/SS readbacks, native return, C0/C1 errors and 2048 field combinations passed")

# BF camera sample captured before the provider could update the screen.
bf_sample=b'HES243-00000038A503008500000000243000000000000000000000D0038071BC4C8280BFBFF0008000800F-'
def preview243(record):
    return decode(record+b'%08X'%crc32(record))
assert preview243(bf_sample)['stock_usb']['frame']=='possible_bf_preview'
for path in (b'BFF',b'FFF'):
    c2=bf_sample.replace(b'BFBFF000',b'BF'+path+b'00A')
    r=preview243(c2)
    assert r['stock_usb']['frame']=='before_publication'
    assert r['stock_usb']['after_reset_call']['status']=='before_publication'
    assert r['seconds']==15 and r['hs_handoff']['native_reset']=='not_observed'
    for bad in (c2.replace(b'A5030085',b'A5031385'),c2.replace(b'D0038071',b'D1038071')):
        try:preview243(bad)
        except ValueError:continue
        raise AssertionError('accepted an inconsistent C2 preview')
print('D243 C2 preview, BF legacy photo and stale reset rejection passed')

# C2 hardware photo, then C3 no-reset records using the same controller state.
c2_hardware=b'HES243-00000038A5030085A4C812C72430000FE382082093939393DF1CE001BC4C8280BFBFF00080008006-'
old=preview243(c2_hardware)
assert old['configuration']=='other' and old['usable_request']=='skipped'
assert old['native_ok'] and old['seconds']==6 and len(old['timeline'])==4
assert all(x['halted'] and x['clients_capped_3']==0 for x in old['timeline'])
assert 'configuration_at_publish' not in old['stock_usb']
for path in (b'BFF',b'FFF'):
    for state in range(8):
        for value,original in [(0x42,'standardBringup'),(11,'unknownHardware'),(15,'other')]:
            sample=0x400|(state<<7)|value
            frame=c2_hardware.replace(b'BFBFF000',b'BF'+path+b'%03X'%sample)
            r=preview243(frame)
            c=r['stock_usb']['configuration_at_publish']
            assert c==dict(original=original,registered=bool(state&1),matched=bool(state&2),
                           inactive=bool(state&4),fallback_attempted=False,fallback_write_ok=False,
                           readback_standard=value==0x42)
            assert r['hs_handoff']['native_reset']=='not_observed'
            assert r['stock_usb']['after_reset_call']==dict(status='not_sampled')
            assert r['timeline']==old['timeline']
for value in (0x41b,0x43b,0x47b):
    c=preview243(c2_hardware.replace(b'BFBFF000',b'BFBFF%03X'%value))['stock_usb']['configuration_at_publish']
    assert c['fallback_attempted'] and c['fallback_write_ok']==bool(value&32)
    assert c['readback_standard']==bool(value&64)
c3=c2_hardware.replace(b'BFBFF000',b'BFBFF442')
for bad in (c3.replace(b'A5030085',b'A5031385'),c3.replace(b'DF1CE001',b'D0038071'),
            c3.replace(b'A4C812C7',b'A4C812C3'),c3.replace(b'BFBFF442',b'BFBFF4FB'),
            c3.replace(b'BFBFF442',b'BFBFF42B'),c3.replace(b'BFBFF442',b'BFBFF40C')):
    try:preview243(bad)
    except ValueError:continue
    raise AssertionError('accepted inconsistent C3 configuration')
print('D243 C2 hardware sample, C3 no-reset configuration and conflicts passed')

for code in range(8):
    msg=be_base.replace(b'A5070085',b'A5090085').replace(b'0000040080008008',b'E200000%d80008008'%code)
    row=decode(msg+b'%08X'%crc32(msg))
    assert row['prepublish_route']==code and not row['setup_submitted']
    assert row['hs_handoff']['stage']=='usb_route_rejected'
for word,verified in [(b'E2575904',True),(b'E2565404',False),(b'E2430004',False)]:
    msg=be_base.replace(b'A5070085',b'A5090085').replace(b'0000040080008008',word+b'80008008')
    row=decode(msg+b'%08X'%crc32(msg))
    assert row['private_mapping']['verified']==verified and not row['setup_submitted']
