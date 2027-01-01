"""Compare the staged HES byte stream with the original Iceland H4 framer."""
from pathlib import Path
import sys
p=Path(sys.argv[1])
src=Path('iceland/package/bluetooth/IcelandBluetoothProbe.cpp').read_text()
def section(a,b):
    return src[src.index(a):src.index(b,src.index(a))]
(p/'bt-rewrite.inc').write_text(section('void btLeTightenRange(', 'void btTxSendFramed('))
(p/'bt-previous.inc').write_text(section('struct BtTxFramer {','struct BtLeAssist {')+
    'struct Previous {struct {uintptr_t va;} se; struct :BtLeAssist { BtTxFramer txFramer; } le;};\n'+
    section('void btTxSendFramed(', 'uint32_t uartRxDrain(').replace('BtCtx *b','Previous *b').replace('btTxSendFramed(','previous('))

tty=Path('sheng/drivers/QcaBluetooth/src/qbt_tty.c').read_text()
(p/'bt-fifo.inc').write_text(tty[tty.index('static void bt_tty_fifo_put('):tty.index('/* Called with the lock held: readers')])
