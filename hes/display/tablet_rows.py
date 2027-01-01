"""Cover the sign bit in the existing color table for the tablet's full-frame conversion."""
def inject(text):
    start=text.index('// One byte per positive half bit pattern')
    end=text.index('// Rows of RGBA half floats',start)
    block=text[start:end]
    assert block.count('IOMalloc(32768)')==block.count('IOFree(made,32768)')==1
    block=block.replace('IOMalloc(32768)','IOMalloc(65536)').replace('IOFree(made,32768)','IOFree(made,65536)')
    block=block.replace('    if(!__sync_bool_compare_and_swap(&table,','    memset(made+32768,0,32768);\n    if(!__sync_bool_compare_and_swap(&table,')
    assert 'memset(made+32768,0,32768)' in block
    block=block.replace('One byte per positive half bit pattern (32768)','One byte per half bit pattern (65536)')
    text=text[:start]+block+text[end:]
    before='const uint32_t rv=(r&0x8000)?0:table[r],gv=(g&0x8000)?0:table[g],bv=(b&0x8000)?0:table[b];'
    assert text.count(before)==1
    return text.replace(before,'const uint32_t rv=table[r],gv=table[g],bv=table[b];')
