// SPDX-License-Identifier: BSD-2-Clause-Patent
// Synthetic model input only. These are NOT the tablet's PHY tuning values.
extern "C" {unsigned short hes_usb_qmp_table[166][2]{};}
[[maybe_unused]] static const bool initialized=[](){
    for(unsigned i=0;i<163;++i){hes_usb_qmp_table[i][0]=0x1000+4*i;hes_usb_qmp_table[i][1]=i&255;}
    hes_usb_qmp_table[0][1]=1;
    hes_usb_qmp_table[163][0]=0x143c;hes_usb_qmp_table[163][1]=0x1f;
    hes_usb_qmp_table[164][0]=0x183c;hes_usb_qmp_table[164][1]=0x1f;
    hes_usb_qmp_table[165][0]=0x2108;hes_usb_qmp_table[165][1]=1;
    return true;
}();
