"""Budget DarwinBoot's late HES records in the fixed ARM64 boot_args field."""
import re

CAPACITY=1024
SHORT={'usb135a':'hu0','usb135b':'hu1','usb135c':'hu2','usb135d':'hu3',
       'cb136a':'hc0','cb136b':'hc1','plan153':'hp3'}

# HES runs on physical hardware. The compatibility ADT uses vmm-present
# for other services, but bluetoothd consequently skips its hardware UART.
# Use the macOS profile's existing per-service option. The daily presenter
# reads this one option only to retire swaps, including in GPU mode.
RADIO_ARG='vmm-hide=bluetoothd'
RETIRE_ARG='hret=1'
LEGACY_RETIRE='offline-legacy-cpu-present=1'

def physical_bluetooth_args(source):
    if (source.count('"'+LEGACY_RETIRE+'"')!=1 or
        any(s in source for s in ('"vmm-hide=', '"hret='))):
        raise ValueError('ambiguous HES radio or swap handoff')
    replacement='"'+RETIRE_ARG+'","'+RADIO_ARG+'"'
    if len(RETIRE_ARG)+1+len(RADIO_ARG)>len(LEGACY_RETIRE):
        raise ValueError('increased HES late handoff budget')
    return source.replace('"'+LEGACY_RETIRE+'"',replacement)

def check_physical_bluetooth(args,body):
    opts=args.split()
    if ([k for k in opts if k.split('=',1)[0] in ('vmm-hide','hret','offline-legacy-cpu-present','exec-env')]
            !=[RETIRE_ARG,RADIO_ARG]):
        raise ValueError('unexpected HES physical Bluetooth routing')
    if not all(k in body for k in (b'hret\0',b'vmm-hide\0',b'cu.BLTH\0',
                                   b'/usr/sbin/bluetoothd\0',b'bluetoothd:BT_HCI_TRANSPORT=H4BC:POSIX\0')):
        raise ValueError('missing HES radio or swap argument reader')

def compact(source):
    # Only shorten the wire names. Keep the HOB, validity predicates, live
    # register reads, format conversions and duplicate checks intact.
    for old,new in SHORT.items():
        if source.count(old+'=')!=2 or new+'=' in source:
            raise ValueError('unexpected firmware field '+old)
        source=source.replace(old+'=',new+'=')
    for old,new in [('usb135','hu'),('cb136','hc'),('plan153','hp3')]:
        token=f'AsciiStrStr (Args->CommandLine, "{old}")'
        if source.count(token)!=1:raise ValueError('unexpected guard '+old)
        source=source.replace(token,f'AsciiStrStr (Args->CommandLine, " {new}")')
    return source

def replay(args,*,short=True,tag=2147483647,slot=2048,wide=1):
    if not 0<tag<=2147483647 or not 1<=slot<=2048 or wide not in (0,1):
        raise ValueError('invalid HES pool')
    records=[
        f' hestag118={tag} heswide={wide} heshold117={slot}',
        f' usb135a={0x80303} usb135b={0x4ffff} usb135c={0x4ffff} usb135d={0x4ffff}',
        f' cb136a={0x80010} cb136b={0x8ff10}',f' rel139={0x13908}',
        ' ret183=0x52001001 mod183=0x54849849',' plan153=832']
    # The loader reserves six decimal digits for rel139, even though the
    # accepted 0x13908 value uses only five. The NUL must fit too.
    skipped=[]
    for i,row in enumerate(records):
        if short:
            for old,new in SHORT.items():row=row.replace(' '+old+'=',' '+new+'=')
        required=47 if i==0 else 14 if i==3 else len(row)
        if len(args)+required>=CAPACITY:
            skipped.extend(k.split('=')[0] for k in row.split())
        else:args+=row
    return args,skipped

def check(args,body):
    if len(args.encode('ascii'))!=len(args) or not args or args.strip()!=args:
        raise ValueError('unexpected command line')
    keys=set(SHORT)|set(SHORT.values())|{'ret183','mod183','rel139','heswide','heshold117','hestag118'}
    for token in args.split():
        k=token.split('=')[0]
        if k in keys or re.match(r'^(hu|hc|hp3)',k):
            raise ValueError('conflicting boot field '+k)
    for k in set(SHORT.values())|{'ret183','mod183','rel139'}:
        if k.encode()+b'\0' not in body:raise ValueError('missing kernel reader '+k)
    output,missing=replay(args)
    if missing or len(output)>=CAPACITY:raise ValueError('insufficient handoff space '+str(missing))
    print(f'HES handoff: {len(args)} + {len(output)-len(args)} = {len(output)} bytes, '
          f'{CAPACITY-1-len(output)} free before NUL, touch and USB records present')
