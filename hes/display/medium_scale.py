"""HES 8.4-inch mode. Keep GOP, boot mapping and DPU at native dimensions."""
from pathlib import Path


def inject(text, supersample=False, high=False):
    w,h=(1800,2880) if supersample else (1200,1920)
    def one(old, new):
        nonlocal text
        if text.count(old) != 1:
            raise ValueError('medium display mode anchor: ' + old)
        text = text.replace(old, new)

    one('installBootDimensions((uint32_t)video.v_width,(uint32_t)video.v_height);',
        f'''const bool medium=video.v_width==1440 && video.v_height==2304 && video.v_rowBytes==5760;
            installBootDimensions(medium?{w}:(uint32_t)video.v_width,medium?{h}:(uint32_t)video.v_height);''')
    one('valid=width==video.v_width && height==video.v_height;',
        f'valid=medium?(width=={w} && height=={h}):(width==video.v_width && height==video.v_height);')
    one('valid=native_legacy_gop_mapping_observed(this,bootMapping,width,height);',
        f'''valid=native_legacy_gop_mapping_observed(this,bootMapping,video.v_width,video.v_height);
                if(valid && medium) setProperty("HES-Desktop-{w}x{h}",1ULL,32);''')
    one('uint64_t blankLength=(uint64_t)bw*bh*4;',
        '''if(bw==1200 && bh==1920){bw=1440;bh=2304;}
            uint64_t blankLength=(uint64_t)bw*bh*4;''')
    anchor='memcpy(dstRect,reinterpret_cast<const unsigned char *>(request)+kRequestRect1,sizeof(dstRect));'
    one(anchor, anchor+'''
        if(width==1200 && height==1920){
            if(!hesPanelRect(dstRect)){
                native_legacy_transfer_observed(kIOReturnBadArgument,request,0);return;
            }
            width=1440;height=2304;
        }''')
    if supersample:
        one('if(bw==1200 && bh==1920)', 'if(bw==1800 && bh==2880)')
        one('if(width==1200 && height==1920)', 'if(width==1800 && height==2880)')
        one('const int blitted=native_legacy_blit_scaled(', 'const int blitted=hesArea54(')
        include='#include "NativeLegacyRequest.h"'
        one(include,include+'\n'+Path(__file__).with_name('area54.h').read_text())
    helper = Path(__file__).with_name('medium_rect.h').read_text()
    if supersample:
        helper='#define HES_AREA54 1\n'+helper
    if high:
        helper+='extern "C" unsigned hes_hd224_rate();\n'
        one('unsigned hz=0;PE_parse_boot_argn("vsync",&hz,sizeof(hz));return hz;',
            'return hes_hd224_rate();')
        anchor='unsigned hz=60;PE_parse_boot_argn("vsync",&hz,sizeof(hz));if(!hz || hz>240)hz=60;'
        assert text.count(anchor)==2
        text=text.replace(anchor,'unsigned hz=hes_hd224_rate();')
        anchor='if(valid && !publishDisplayAttributes(width,height))'
        one(anchor, 'if(valid && primary && medium)hes_dpu_start(video.v_baseAddr,video.v_width,video.v_height,video.v_rowBytes);\n                '+anchor)
    return helper + '\n' + text
