"""Load a linked 4 KiB page as Mach-O would, including zero-filled tails."""


def page_data(image, va):
    if va & 4095:
        raise ValueError('unaligned kernel page')
    seg, = (s for s in image.segments if s['name'] != '__LINKEDIT' and
            s['va'] <= va and va+4096 <= s['va']+s['size'])
    backed = max(0, min(4096, seg['va']+seg['filesize']-va))
    # Do not borrow bytes from an adjacent file segment for __bss.
    data = image.read(va, backed) if backed else b''
    if len(data) != backed:
        raise ValueError('truncated file-backed kernel page')
    return data + bytes(4096-backed)
