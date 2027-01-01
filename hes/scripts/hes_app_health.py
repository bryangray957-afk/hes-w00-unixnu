"""HES243 D3. Only fixed event IDs, boot time and numerical results travel over USB."""
IMAGES=(
    'other', 'System Settings', 'Safari', 'Notes',
    'Calculator', 'Preview', 'TextEdit', 'Finder',
    'App Store', 'Terminal', 'Mail', 'Photos',
    'Maps', 'com.apple.WebKit.WebContent', 'com.apple.WebKit.GPU', 'com.apple.WebKit.Networking',
    'com.apple.WebKit', 'NotificationCenter', 'WidgetKit', 'WidgetExtension',
    'chronod', 'widgetd', 'WeatherWidget', 'lsd',
    'runningboardd', 'launchservicesd', 'syspolicyd', 'iconservicesd',
    'iconservicesagent', 'IconServicesAgent', 'Dock', 'xpcproxy',
    'launchd', 'mobileactivationd', 'cryptexd', 'wifip2pd',
    'unixnu-absentd', 'Spotlight', 'corespotlightd', 'launchservices',
    'PlugInKit', 'pkd', 'com.apple.appkit.xpc.openAndSavePanelService', 'usernoted',
)
STAGES=('unknown','path','lookup','transaction','permissions','header','activation')
EXITS=('app','webkit','widget','service','icons')


def describe(slot,ms,packed):
    """Validate the wire word before decoding. Times are device uptime, in ms."""
    if not (0 <= slot < 27 and 0 <= ms <= 0xffffffff and 0 <= packed <= 0xffffffff):
        raise ValueError("invalid health word")
    image,tag,value=packed>>24,(packed>>16)&255,packed&65535
    if image>=len(IMAGES) or (not image and slot in (1,2,5,6,7,8,9,10,19,20)):
        raise ValueError("invalid image")
    name=IMAGES[image]
    if slot<=1 and 1<=tag<=6 and value:
        return f'exec target={name} stage={STAGES[tag]} errno={value}'
    if slot in (2,3) and tag in (1,2) and value:
        return f'{"spawn" if tag==1 else "execve"} caller={name} errno={value}'
    if slot==4 and not tag and value:
        return f'resource caller={name} errno={value}'
    if slot==5 and not tag and image<=12:
        return f'exec ok image={name} pid16={value}'
    if 6<=slot<=10 or slot==12:
        label=f'{EXITS[slot-6]} exit image={name}' if slot<12 else 'first WindowServer exit'
        return f'{label} status={value>>8} sig={value&127} ns={tag}'
    if slot==11 and not tag and not value:
        return f'absent-service target={name}'
    if slot in (13,19):
        label='first WindowServer fault' if slot==13 else f'fault image={name}'
        return f'{label} sig={tag} code={value}'
    if slot==14:
        return f'first WindowServer VM codes={value&255}/{value>>8}/{tag}'
    if slot in (15,20):
        label='first WindowServer pagein' if slot==15 else f'pagein image={name}'
        return f'{label} fs={tag&63} ro={(tag>>6)&1} root={tag>>7} errno={value}'
    if slot in (16,17,21,22):
        who='WindowServer' if slot<21 else name
        op='open' if slot in (16,21) else 'close'
        return f'GPU {op} image={who} phase={tag} rc16=0x{value:04x}'
    if slot==18:
        return f'WindowServer Metal step=0x{value:04x}'
    if slot==23:
        return f'WindowServer MetalPluginName lookup pid16={value}'
    if slot==24 and not (image or tag):
        return f'GPU children={value}'
    if slot==25 and not (image or tag):
        return f'GPU unsupported probes16={value}'
    if slot==26 and not image and tag in (2,3,4):
        return f'GPU failed open phase={tag} children={value}'
    raise ValueError("invalid health event")


def decode(words):
    seq,tick,bank,*data=words
    if seq&127!=118 or bank!=(seq>>7)%9 or len(data)!=6:
        raise ValueError("invalid D3 bank")
    events=[]
    for i in range(3):
        ms,packed=data[2*i:2*i+2]
        if ms or packed:
            slot=bank*3+i
            describe(slot,ms,packed)
            events.append((slot,ms,packed))
    return dict(seq=seq,tick=tick,health_bank=bank,health=events)
