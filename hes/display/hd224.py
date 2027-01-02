"""Check the HD224 stock DFPS switch sequences and brightness payload against the live tree.

The panel node carries six timing profiles (60/90/120/165/185/240 Hz). All six
share the same PHY, DSC, topology and clock; each has its own LP-mode DCS
timing-switch-command. Reproduce the stock sequences verbatim: no PLL, DSC or
timing rewrite, no external DMA buffer.
"""
from pathlib import Path
import hashlib
import subprocess


# Stock timing@index and SHA-256 of qcom,mdss-dsi-timing-switch-command.
RATES = (
    (60, 0, 'f350e923e1b6e55c8744a30e20b3e7257651ccfa862470d8096048faae151b1c'),
    (90, 2, '8848b6f46ad46de986fad8efb63cb6e6af81914d99c59a254aa1022330ff2d94'),
    (120, 1, 'a89bb5720ba40773d2a307b2669ebe57f13211fb54dcf6a92d6c4c2cb77cf463'),
    (165, 5, 'c65e6a79a1990a2f72c3ebd4e60cd46c48207eb3394a8cd3e59b06a36ae3dc46'),
    (185, 4, '41ec1217c18a13d95a161dcd2e34e4bdf8ffd4b08cdb6ec67dd880e2ef9709ad'),
    (240, 3, 'df946aed8d4d7087ecd6ff85dd6c9064094c609b63108138c3133d1f0268abe7'),
)
EXCLUSIVE = {'cell-index', 'qcom,mdss-dsi-panel-framerate',
             'qcom,mdss-dsi-timing-switch-command'}


def generate(out, high=False):
    del high  # All six stock DFPS rates are always emitted.
    import os
    if os.getenv('HES_PUBLIC_CI')=='1':
        (out/'HesRates.h').write_text(
            '// Public CI zero-initialized slots for local post-build injection\n'
            'extern "C" {\n'
            'extern unsigned hd60[13];\n'
            'extern unsigned hd90[15];\n'
            'extern unsigned hd120[15];\n'
            'extern unsigned hd165[13];\n'
            'extern unsigned hd185[13];\n'
            'extern unsigned hd240[13];\n'
            'unsigned hd60[13] = {};\n'
            'unsigned hd90[15] = {};\n'
            'unsigned hd120[15] = {};\n'
            'unsigned hd165[13] = {};\n'
            'unsigned hd185[13] = {};\n'
            'unsigned hd240[13] = {};\n'
            '}\n')
        return
    dt = Path(__file__).resolve().parents[2]/'private/live.dtb'
    def read(node, prop):
        raw=subprocess.check_output(['fdtget','-t','bx',dt,node,prop],text=True)
        return bytes(int(x,16) for x in raw.split())
    def props(path):
        return set(subprocess.check_output(['fdtget','-p',dt,path],text=True).split())
    if read('/soc/qcom,mdss_dsi_ctrl0@9ac0000','reg')[:16] != bytes.fromhex('00000000 09ac0000 00000000 00001000'):
        raise ValueError('DSI0 resource')
    panel='/soc/qcom,mdss_mdp@9800000/qcom,mdss_dsi_260_494_8p4_dphy_cmd_ver_002'
    for name,value in {
        'qcom,mdss-dsi-set-bl-commands':bytes.fromhex('15010040000002fe00 39010030000003510000'),
        'qcom,mdss-dsi-set-bl-commands-state':b'dsi_lp_mode\0',
        'qcom,mdss-dsi-bl-inverted-dbv':b'',
        'honor,mdss-dsi-set-bl-commands-enabled':b'',
        'qcom,mdss-dsi-bl-max-level':bytes.fromhex('00003fff'),
        'qcom,mdss-dsi-bl-min-level':bytes.fromhex('00000008'),
    }.items():
        if read(panel,name)!=value: raise ValueError('HD224 brightness '+name)
    timings=panel+'/qcom,mdss-dsi-display-timings'
    base=timings+'/timing@1'
    base_names=props(base)
    data=[]
    for hz,index,digest in RATES:
        node=timings+'/timing@'+str(index)
        def prop(k):return read(node,'qcom,mdss-dsi-'+k)
        if int.from_bytes(prop('panel-clockrate'),'big')!=1723850000 or int.from_bytes(prop('panel-framerate'),'big')!=hz:
            raise ValueError('HD224 clock')
        if hashlib.sha256(prop('panel-phy-timings')).hexdigest()!='b8c88bbcf2dc31eab13f6407417d5f009cf8e706f64663322e1af579babd8250':
            raise ValueError('PHY')
        # Stock DFPS changes only the framerate and the LP DCS switch command.
        names=props(node)
        if names!=base_names: raise ValueError('HD224 mode property set')
        for name in names-EXCLUSIVE:
            if read(base,name)!=read(node,name): raise ValueError('HD224 mode differs at '+name)
        cmd=prop('timing-switch-command')
        if prop('timing-switch-command-state')!=b'dsi_lp_mode\0' or hashlib.sha256(cmd).hexdigest()!=digest:
            raise ValueError('HD224 command mismatch')
        words=[]
        for off in range(0,len(cmd),9):
            last=off+9==len(cmd)
            if cmd[off:off+7]!=bytes([0x15,1,0,0x30 if last else 0x40,0,0,2]):
                raise ValueError('unexpected DCS packet')
            words.append(hex(0x150000 | (0x80000000 if last else 0) | int.from_bytes(cmd[off+7:off+9],'little')))
        data.append('[[maybe_unused]] static constexpr unsigned hd%d[]={%s};'%(hz,','.join(words)))
    (out/'HesRates.h').write_text('\n'.join(data)+'\n')
