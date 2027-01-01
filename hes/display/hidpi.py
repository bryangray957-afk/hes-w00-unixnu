"""Expose a single full-size composition target on the internal HES display."""
def inject(text):
    def replace(old, new):
        nonlocal text
        assert text.count(old) == 1, old
        text = text.replace(old, new)
    replace('OSDictionary *layers=OSDictionary::withCapacity(1);',
            'OSDictionary *layers=OSDictionary::withCapacity(2);')
    replace('layers->setObject("MaxNumLayers",count))',
            'layers->setObject("MaxNumLayers",count) && layers->setObject("FullFrameRequired",count))')
    replace('*scaling=OSDictionary::withCapacity(2);','*scaling=OSDictionary::withCapacity(4);')
    old = ' || '.join(f'!putNumber(scaling,"RGBLayer_{key}",4)' for key in ('MinScaleFraction','MaxScale'))
    new = ' ||\n               '.join(f'!putNumber(scaling,"{layer}Layer_{key}",1)'
                                     for layer in ('RGB','YUV') for key in ('MinScaleFraction','MaxScale'))
    replace(old, new)
    return composition_rotation(text)


def composition_rotation(text):
    """UniXNU NativeLegacyDisplay. Keep native timing and delegate rotation to WindowServer."""
    old='setProperty("IOMFBScalingLimits",scaling);'
    assert text.count(old)==1 and 'IOMFBSupportsRotation' not in text
    return text.replace(old,'''setProperty("IOMFBScalingLimits",scaling) &&
                 setProperty("IOMFBSupportsRotation",kOSBooleanFalse) &&
                 setProperty("SupportsRotation",kOSBooleanFalse) &&
                 setProperty("IOMFBDisableFlip",kOSBooleanTrue);''')


def measured_rate(text):
    """Measure before constructing the timing object, EDID or vsync timer."""
    query = 'unsigned hz=0;PE_parse_boot_argn("vsync",&hz,sizeof(hz));return hz;'
    timing = 'unsigned hz=60;PE_parse_boot_argn("vsync",&hz,sizeof(hz));if(!hz || hz>240)hz=60;'
    publish = 'if(valid && !publishDisplayAttributes(width,height))'
    assert text.count(query)==1 and text.count(timing)==2 and text.count(publish)==1
    text = text.replace(query, 'return hes_hd224_rate();').replace(timing, 'unsigned hz=hes_hd224_rate();')
    text = text.replace(publish, '''if(valid && primary && !video.v_rotate && video.v_depth==32 &&
                   video.v_baseAddr==bootMapping->getPhysicalAddress() && bootMapping->getLength()>=1440ull*2304*4)
                    hes_dpu_start(video.v_baseAddr,width,height,video.v_rowBytes);
                ''' + publish)
    return 'extern "C" unsigned hes_hd224_rate();\n' + text
