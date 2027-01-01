// SPDX-License-Identifier: 0BSD
// Inverse of XZ's ARM64 filter, with each FAT block starting at offset 0.
// https://github.com/tukaani-project/xz/blob/v5.8.2/src/liblzma/simple/arm64.c
// The board and the SDK test host are little endian. Use the byte helpers
// because the host tests also exercise buffers without word alignment.
static void HesUndoArm64Bcj(UINT8 *data, UINT32 bytes)
{
    for (UINT32 pos = 0; pos + 4 <= bytes; pos += 4) {
        UINT8 *p = data + pos;
        UINT32 word = ReadUnaligned32((const UINT32 *)p);
        if (word >> 26 == 0x25) {
            word = 0x94000000u | ((word - (pos >> 2)) & 0x03ffffffu);
        } else if ((word & 0x9f000000u) == 0x90000000u) {
            // ADRP splits a signed page displacement into immhi and immlo.
            UINT32 pages = ((word >> 3) & 0x1ffffcu) | ((word >> 29) & 3u);
            if (pages >= 0x20000u && pages < 0x1e0000u) {
                continue;
            }
            pages = (pages - (pos >> 12)) & 0x3ffffu;
            if (pages & 0x20000u) {
                pages |= 0x1c0000u;
            }
            word = (word & 0x9000001fu) | ((pages & 3u) << 29) | ((pages >> 2) << 5);
        } else {
            continue;
        }
        WriteUnaligned32((UINT32 *)p, word);
    }
}
