"""Build Sheng's in-memory FastRPC / TFTP registry for HES. No general
Android filesystem pass-through, calibration history or user data."""
from pathlib import Path
import io,json,math,re,subprocess,tarfile,sys
stock=Path(__file__).resolve().parents[2]/'private/hes-android/stock-117'
vendor=stock/'tree/vendor/etc/sensors'
cache=stock/'hes-als-registry.json'
prefix='mnt/vendor/persist/sensors/registry/'
allow=r'(HES_stk6b9x_0|HES_honor_rgb_light|kaanapali_(?:power_0|irq|dynamic_sensors|qrd_default_sensors)|sns_transport_ppe|sensors_registry)\.json\.[.a-zA-Z_0-9-]+|sns_reg_config'
def read_android(serial):
    adb=['adb','-s',serial,'exec-out']
    assert subprocess.check_output(adb+['getprop ro.build.display.id']).startswith(b'HES-W00 11.0.0.117(')
    arc=subprocess.check_output(adb+['cd /'+prefix+'registry && tar cf - HES_stk6b9x_0.* HES_honor_rgb_light.* kaanapali_power_0.* kaanapali_irq.* kaanapali_dynamic_sensors.* kaanapali_qrd_default_sensors.* sns_transport_ppe.* sensors_registry.* sns_reg_config'])
    files={}
    with tarfile.open(fileobj=io.BytesIO(arc)) as t:
        for f in t:
            assert re.fullmatch(allow,f.name) and f.isfile() and 0<f.size<=32768
            b=t.extractfile(f).read().decode()
            json.loads(b)
            files[f.name]=b
    validate(files)
    # Keep only the stock light and platform records in the private .117 tree.
    data=json.dumps(files,sort_keys=True,separators=(',',':'))
    if cache.exists():assert cache.read_text()==data
    else:
        with cache.open('x') as fp:fp.write(data)
        cache.chmod(0o600)
    print('HES stock sensor registry',len(files),len(data))
def validate(files):
    assert 10<=len(files)<=120
    for k,v in files.items():
        assert re.fullmatch(allow,k) and len(v)<=32768
        json.loads(v)
    k='stk6b9x_0_platform.config'
    cfg=json.loads(files['HES_stk6b9x_0.json.'+k])[k]
    assert int(cfg['slave_config']['data'],0)==0x47 and cfg['owner']=='sns_stk6b9x'
motion_name='HES_bmi3x0_0.json'

def sensor_product():
    # Honor's ReadProductName uses a binary device-tree property, not
    # the newline-terminated Qualcomm soc0/platform_subtype attribute.
    path='/proc/device-tree/honor_sensor_info/product_name'
    value=bytes(int(x,16) for x in subprocess.check_output(
        ['fdtget','-t','bx',str(stock.parents[1]/'live.dtb'),'/honor_sensor_info',
         'product_name'],text=True).split())
    if value!=b'HES\x00':raise ValueError('unexpected Honor sensor product property')
    image=stock/'tree/vendor/firmware_mnt/image'
    for i in (20,21,26,35):
        if path.encode()+b'\0' not in (image/f'adsp.b{i:02d}').read_bytes():
            raise ValueError('unexpected .117 sensor product lookup')
    return path[1:],value

def qrtr_intents():
    node='/soc/remoteproc-adsp@03000000/glink-edge/qcom,adsp_qrtr'
    dt=str(stock.parents[1]/'live.dtb')
    if subprocess.check_output(['fdtget','-t','s',dt,node,'qcom,glink-channels'],text=True).strip()!='IPCRTR':
        raise ValueError('unexpected HES ADSP channel')
    raw=subprocess.check_output(['fdtget','-t','x',dt,node,'qcom,intents'],text=True)
    if tuple(int(x,16) for x in raw.split())!=(0x800,5,0x2000,3,0x4400,2):
        raise ValueError('unexpected HES QRTR buffer profile')

def project_groups(name,config):
    """Translate .117 nested groups into the flat SEE registry files.

    Use the defaults in the signed vendor image, without replacing factory
    calibration on the tablet. The generated registry exists in RAM only.
    """
    files={}
    def group(path,src):
        assert isinstance(src,dict) and isinstance(src.get('owner'),str)
        fields={'owner':src['owner']}
        for key,value in src.items():
            if key=='owner':continue
            assert re.fullmatch(r'[.]?[a-zA-Z_0-9]+',key)
            if key.startswith('.'):
                group(path+key,value)
                key=key[1:]
                value={'type':'grp','ver':'0','data':''}
            else:
                kind,ver,data=(value[t] for t in ('type','ver','data'))
                assert kind in ('flt','str','int') and str(ver).isdigit() and isinstance(data,str)
                if kind=='int':
                    data=str(int(data,0))
                elif kind=='flt':
                    assert math.isfinite(float(data))
                    data=format(float(data),'.9g')
                value=dict(type=kind,ver=ver,data=data)
            assert key not in fields
            fields[key]=value
        filename=name+'.'+path
        assert filename not in files and len(filename)<190
        files[filename]=json.dumps({path:fields},separators=(',',':'))
    for root,data in config.items():
        if root=='config':continue
        assert re.fullmatch('[a-zA-Z_0-9]+',root)
        group(root,data)
    return files

def motion_registry():
    config=json.loads((vendor/'config'/motion_name).read_text())
    assert config['config']==dict(hw_platform=['QRD'],platform_family=['160'],platform_subtype=['HES'])
    platform=config['bmi3x0_0_platform']
    assert platform['owner']=='bmi3x0'
    bus=platform['.config']
    assert bus['vdd_rail']['data']==bus['vddio_rail']['data']=='L1B_E0'
    assert [int(bus[k]['data'],0) for k in
            ('bus_type','bus_instance','slave_config','dri_irq_num','min_odr','max_odr')]==[1,3,0,200,20,500]
    assert [platform['.orient'][k]['data'] for k in 'xyz']==['-x','-y','+z']
    files=project_groups(motion_name,config)
    for k in ('accel','gyro'):
        assert motion_name+'.bmi3x0_0.'+k+'.config' in files
    return files

def _patch_hes_vfs(vfs,motion):
    if motion:
        before='    static const char vp0[] SHENG_VFS_DC ='
        if vfs.count(before)!=1:
            raise ValueError('unexpected ShengSensorsVfs.h layout (vp0)')
        vfs=vfs.replace(before,
            '    static const char product[] SHENG_VFS_DC = "HES";\n'
            '    if (sheng_sns_eq_ci(norm, "proc/device-tree/honor_sensor_info/product_name")) {\n'
            '        if (out_data) *out_data = product;\n'
            '        if (out_len) *out_len = (uint32_t)sizeof(product);\n'
            '        return 0;\n    }\n'+before)
        write=vfs.index('static inline int sheng_sns_vfs_write_at(')
        insert=vfs.index('    const char *base = sheng_sns_basename(norm);',write)
        vfs=vfs[:insert]+'    if (sheng_sns_lookup_virtual(norm, NULL, NULL) == 0) return -1;\n'+vfs[insert:]
        vfs=vfs.replace('"Unknown\\n"','"HES\\n"').replace('{ vp2, vd2, 8u }','{ vp2, vd2, sizeof(vd2)-1u }')
        assert 'vd2[] SHENG_VFS_DC = "HES\\n";' in vfs and '{ vp2, vd2, sizeof(vd2)-1u }' in vfs
    for short,full in (('config/', 'vendor/etc/sensors/config/'),
                       ('registry/',prefix+'registry/')):
        match='sheng_sns_starts_ci(v->ro_files[i].path, "'+short+'")'
        if vfs.count(match)!=1:
            raise ValueError('unexpected ShengSensorsVfs.h layout ('+short+')')
        replacement='sheng_sns_starts_ci(v->ro_files[i].path, "'+full+'")'
        if short=='registry/':
            replacement='('+replacement+' &&\n                    '+(
                '!sheng_sns_eq_ci(sheng_sns_basename(v->ro_files[i].path), "DIR") &&\n'
                '                    sheng_sns_match_rw(v, v->ro_files[i].path) < 0)')
        vfs=vfs.replace(match,replacement)
    return vfs

def generate(shared,dest,motion=False):
    import os
    if os.getenv('HES_PUBLIC_CI')=='1':
        vfs=(shared/'ShengSensorsVfs.h').read_text().replace('519','661').replace('SM8550','SM8850')
        if motion:
            vfs=_patch_hes_vfs(vfs,True)
            vp0_check='    if (sheng_sns_eq_ci(norm, "vendor/etc/sensors/sns_reg_config")) {'
            anchor='    for (size_t i = 0; i < sizeof(kVirt) / sizeof(kVirt[0]); ++i) {'
            if vfs.count(anchor)!=1:
                raise ValueError('unexpected ShengSensorsVfs.h layout (kVirt)')
            override=(
                '    extern char hes_sns_reg_cfg[4096];\n'
                '    extern uint32_t hes_sns_reg_cfg_len;\n'
                +vp0_check+'\n'
                '        if (hes_sns_reg_cfg_len > 0u && hes_sns_reg_cfg_len <= sizeof(hes_sns_reg_cfg)) {\n'
                '            if (out_data) *out_data = hes_sns_reg_cfg;\n'
                '            if (out_len) *out_len = hes_sns_reg_cfg_len;\n'
                '            return 0;\n'
                '        }\n'
                '    }\n'
            )
            vfs=vfs.replace(anchor,override+anchor)
        (dest/'ShengSensorsVfs.h').write_text(vfs)
        (dest/'ShengSensorsRegistryData.h').write_text(
            '#pragma once\n'
            '#include "ShengSensorsVfs.h"\n'
            '#define HES_SNS_MAX_FILES 256u\n'
            '#define HES_SNS_BLOB_CAP  (256u * 1024u)\n'
            '#ifdef __cplusplus\n'
            'extern "C" {\n'
            '#endif\n'
            'extern uint8_t hes_sns_blob[HES_SNS_BLOB_CAP];\n'
            'extern uint32_t hes_sns_blob_len;\n'
            'extern uint32_t hes_sns_blob_count;\n'
            'extern char hes_sns_reg_cfg[4096];\n'
            'extern uint32_t hes_sns_reg_cfg_len;\n'
            '#ifdef __cplusplus\n'
            '}\n'
            '#endif\n'
            'static ShengSensorRegFile gHesSnsRuntimeFiles[HES_SNS_MAX_FILES];\n'
            'static inline uint32_t hes_sns_load_runtime_files(const ShengSensorRegFile **out_files) {\n'
            '    uint32_t len = hes_sns_blob_len;\n'
            '    uint32_t want = hes_sns_blob_count;\n'
            '    if (!len || len == 0xFFFFFFFFu || len > HES_SNS_BLOB_CAP ||\n'
            '        !want || want == 0xFFFFFFFFu || want > HES_SNS_MAX_FILES) {\n'
            '        if (out_files) *out_files = NULL;\n'
            '        return 0u;\n'
            '    }\n'
            '    uint32_t off = 0u, idx = 0u;\n'
            '    while (idx < want && off + 8u <= len) {\n'
            '        uint32_t plen = (uint32_t)hes_sns_blob[off] | ((uint32_t)hes_sns_blob[off + 1u] << 8);\n'
            '        uint32_t dlen = (uint32_t)hes_sns_blob[off + 4u] | ((uint32_t)hes_sns_blob[off + 5u] << 8) |\n'
            '                        ((uint32_t)hes_sns_blob[off + 6u] << 16) | ((uint32_t)hes_sns_blob[off + 7u] << 24);\n'
            '        off += 8u;\n'
            '        if (!plen || plen >= 256u || off + plen + 1u > len || hes_sns_blob[off + plen] != 0u) break;\n'
            '        const char *path = (const char *)&hes_sns_blob[off];\n'
            '        off = (off + plen + 1u + 3u) & ~3u;\n'
            '        if (dlen > len - off) break;\n'
            '        const uint8_t *data = &hes_sns_blob[off];\n'
            '        off = (off + dlen + 3u) & ~3u;\n'
            '        gHesSnsRuntimeFiles[idx].path = path;\n'
            '        gHesSnsRuntimeFiles[idx].data = data;\n'
            '        gHesSnsRuntimeFiles[idx].size = dlen;\n'
            '        ++idx;\n'
            '    }\n'
            '    if (out_files) *out_files = idx ? gHesSnsRuntimeFiles : NULL;\n'
            '    return idx;\n'
            '}\n')
        return
    reg=json.loads(cache.read_text())
    validate(reg)
    if motion:
        qrtr_intents()
        # The six RGB outputs share SEE transport with motion. Keep the
        # STK ambient-light sensor out of both registry paths.
        from rgb import registry,source
        lighting=registry(project_groups,reg)
        reg={k:v for k,v in reg.items() if not k.startswith('HES_')}
        reg.update(motion_registry())
        reg.update(lighting)
    files={prefix+'registry/'+k:v.encode() for k,v in reg.items()}
    files[prefix+'registry/DIR']=b'DIR'
    files[prefix+'parsed_file_list.csv']=''.join(k+'\n' for k in reg if k!='sns_reg_config').encode()
    files[prefix+'sns_reg_version']=b'version=1'
    names=[]
    for n in (vendor/'config/json.lst').read_text().splitlines():
        if not re.fullmatch('[a-zA-Z0-9_]+[.]json',n):continue
        if motion and n.startswith('HES_') and n not in (motion_name,source):continue
        if not (motion and n==motion_name or re.fullmatch(allow,n+'.select')):continue
        if not (vendor/'config'/n).is_file():continue
        files['vendor/etc/sensors/config/'+n]=(vendor/'config'/n).read_bytes()
        names.append(n)
    assert ('HES_stk6b9x_0.json' in names)==(not motion)
    if motion:
        assert names.count(source)==1 and not any(k.startswith('HES_stk6b9x_0') for k in [*names,*reg])
    assert names.count(motion_name)==int(motion)
    files['vendor/etc/sensors/config/json.lst']=''.join(n+'\r\n' for n in names).encode()
    vfs=(shared/'ShengSensorsVfs.h').read_text().replace('519','661').replace('SM8550','SM8850')
    off=vfs.index('static const char kSnsRegCfg[]')
    vfs=vfs[:off]+'''static const char kSnsRegCfg[] SHENG_VFS_DC = '''+json.dumps((vendor/'sns_reg_config').read_text())+';\n    '+vfs[vfs.index('static const char vp0[]',off):]
    if motion:
        product,value=sensor_product()
        before='    static const char vp0[] SHENG_VFS_DC ='
        assert vfs.count(before)==1
        vfs=vfs.replace(before,
            '    static const char product[] SHENG_VFS_DC = "'+value[:-1].decode('ascii')+'";\n'
            '    if (sheng_sns_eq_ci(norm, "'+product+'")) {\n'
            '        if (out_data) *out_data = product;\n'
            '        if (out_len) *out_len = (uint32_t)sizeof(product);\n'
            '        return 0;\n    }\n'+before)
        # The in-memory registry may override writable groups only.
        write=vfs.index('static inline int sheng_sns_vfs_write_at(')
        insert=vfs.index('    const char *base = sheng_sns_basename(norm);',write)
        vfs=vfs[:insert]+'    if (sheng_sns_lookup_virtual(norm, NULL, NULL) == 0) return -1;\n'+vfs[insert:]
        # Qualcomm registry rules match QRD, HES and family 160. Match
        # the data AND the length, or the subtype lookup reads four extra bytes.
        vfs=vfs.replace('"Unknown\\n"','"HES\\n"').replace('{ vp2, vd2, 8u }','{ vp2, vd2, sizeof(vd2)-1u }')
        assert 'vd2[] SHENG_VFS_DC = "HES\\n";' in vfs and '{ vp2, vd2, sizeof(vd2)-1u }' in vfs
    # HES retains the complete .117 paths for both apps_std and TFTP.
    # Sheng's enumerator expects stripped keys. The old code stat'ed
    # both directories successfully but returned zero names on readdir.
    for short,full in (('config/', 'vendor/etc/sensors/config/'),
                       ('registry/',prefix+'registry/')):
        match='sheng_sns_starts_ci(v->ro_files[i].path, "'+short+'")'
        assert vfs.count(match)==1
        replacement='sheng_sns_starts_ci(v->ro_files[i].path, "'+full+'")'
        if short=='registry/':
            # DIR is the TFTP sentinel. An overlay shadows the ROM record
            # and the common enumerator adds its basename exactly once.
            replacement='('+replacement+' &&\n                    '+(
                '!sheng_sns_eq_ci(sheng_sns_basename(v->ro_files[i].path), "DIR") &&\n'
                '                    sheng_sns_match_rw(v, v->ro_files[i].path) < 0)')
        vfs=vfs.replace(match,replacement)
    (dest/'ShengSensorsVfs.h').write_text(vfs)
    rows=[]
    with (dest/'ShengSensorsRegistryData.h').open('w') as f:
        f.write('#pragma once\n#include "ShengSensorsVfs.h"\n')
        for i,(k,data) in enumerate(sorted(files.items())):
            assert data and len(data)<=65536 and len(k)<256
            f.write('static const uint8_t hesSns%d[]={%s};\n'%(i,','.join(map(str,data))))
            rows.append('    {%s,hesSns%d,%d},\n'%(json.dumps(k),i,len(data)))
        f.write('static const ShengSensorRegFile kShengSensorRegFiles[]={\n'+''.join(rows)+'};\n')
        f.write('static const uint32_t kShengSensorRegFileCount=%du;\n'%len(rows))
if __name__=='__main__':
    read_android(sys.argv[1])
