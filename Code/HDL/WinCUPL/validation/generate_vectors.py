#!/usr/bin/env python3
"""Independent state-table expectations; CSIM evaluates compiled CUPL against them.
No wildcard expected outputs. C is one rising clock; 0 is no clock.
Run from any directory. Does not modify the user's original design files.
"""
from pathlib import Path
from itertools import product
import json
import re

ROOT = Path(__file__).resolve().parents[1]
counts = {}
def levels(values):
    return ''.join('Z' if x == 'Z' else 'H' if x else 'L' for x in values)
def write(name, order, rows):
    source = ROOT/'src'/({'Z80_IO_DECODE': 'IO_DECODER.pld', 'Z80_MEM_DECODE': 'MEM_DECODER.pld'}[name])
    content = re.sub(r'/\*.*?\*/', '', source.read_text(), flags=re.S)
    text = '\n'.join(re.findall(r'^\s*(?:Name|PartNo|Location|Device|Date|Revision|Designer|Company|Assembly)\s+[^;]+;', content, re.M))+'\n'
    (ROOT/'simulation').mkdir(exist_ok=True)
    text += 'ORDER: '+', '.join(order)+';\nVECTORS:\n'
    text += '\n'.join(rows)+'\n'
    (ROOT/'simulation'/f'{name}.SI').write_text(text)
    counts[name] = sum(not x.startswith('/*') for x in rows)

io_order = ['CLK','RESET_N','IORQ_N','M1_N','WR_N','RD_N','A7','A6','A5','A4','CPU_A15',
            '!MMU_CTRL','WAIT_N','CS_SEL3','CS_SEL2','CS_SEL1','CS_SEL0','DAT_RW','!DAT_PULSE','!DAT_SEL']
state = 'idle'
rows = []
def io(clock='C', reset=1, iorq=1, m1=1, wr=1, rd=1, block=0, a15=0):
    global state
    valid = reset and not iorq and m1
    writing = valid and not wr and rd
    reading = valid and not rd and wr
    dat = writing and block == 0 and not a15
    if not reset: state = 'idle'
    elif clock == 'C':
        if not dat: state = 'idle'
        else: state = {'idle':'setup','setup':'pulse','pulse':'hold','hold':'done','done':'done'}[state]
    selected = state in ('setup','pulse','hold')
    pulse = state == 'pulse'
    peripheral = {2:2,3:3,4:4,6:6,10:10,11:10}.get(block,0) if valid else 0
    if valid and block in (14,15) and (writing or reading): peripheral = 14
    bits = [(block>>n)&1 for n in (3,2,1,0)]
    inputs = [reset,iorq,m1,wr,rd,*bits,a15]
    outputs = [not(writing and block == 0 and a15),0 if reset and selected else 'Z',
               *[(peripheral>>n)&1 for n in (3,2,1,0)],0,not pulse,not selected]
    rows.append(clock+''.join(map(str,map(int,inputs)))+levels(outputs))

rows.append('/* Exhaustive address/control combinations, reset between cases. */')
for reset,iorq,m1,wr,rd,a15,block in product(range(2),range(2),range(2),range(2),range(2),range(2),range(16)):
    io(reset=0)
    for _ in range(6): io(reset=reset,iorq=iorq,m1=m1,wr=wr,rd=rd,block=block,a15=a15)
rows.append('/* Continuous DAT request: exactly one pulse despite external WAIT extension. */')
io(reset=0)
for _ in range(32): io(iorq=0,wr=0)
rows.append('/* Reset without a clock in every sequencer phase. */')
for phase in range(6):
    io(reset=0)
    for _ in range(phase): io(iorq=0,wr=0)
    io(clock='0',reset=0,iorq=0,wr=0)
    io()
rows.append('/* Back-to-back writes with one inactive sampled interval. */')
for _ in range(16):
    for _ in range(7): io(iorq=0,wr=0)
    io()
write('Z80_IO_DECODE',io_order,rows)

for top in (False,):
    name = 'Z80_MEM_DECODE'
    order = ['CLK','RESET_N','MREQ_N','RD_N','WR_N','MO7','MO6','D1','D0','MMU_CTRL_N','CART_DETECT_N',
             'DAT_BANK','!MAP_ENABLE','!CART_SEL','!ROM_SEL','!SRAMH_SEL','!SRAML_SEL']
    rows=[]; control=0
    def mem(clock='C',reset=1,mreq=1,rd=1,wr=1,region=0,data=0,ctrl=1,cart=1):
        global control
        if not reset: control=0
        elif clock=='C' and not ctrl and not wr and rd: control=data&3
        mapped=bool(control&2)
        read=reset and not mreq and not rd and wr
        write_cycle=reset and not mreq and not wr and rd
        region_device = (['low','high',None,'rom'] if top else ['rom',None,'low','high'])[region]
        selected=None
        if read or write_cycle:
            if mapped: selected=region_device
            elif read: selected='rom'
        if selected=='rom' and not cart: selected='cart'
        inputs=[reset,mreq,rd,wr,region>>1,region&1,(data>>1)&1,data&1,ctrl,cart]
        outputs=[control&1,not mapped,selected!='cart',selected!='rom',selected!='high',selected!='low']
        rows.append(clock+''.join(map(str,map(int,inputs)))+levels(outputs))
    rows.append('/* Every mode, region, cartridge state, reset and memory-strobe combination. */')
    for mode,region,cart,reset,mreq,rd,wr in product(range(4),range(4),range(2),range(2),range(2),range(2),range(2)):
        mem(reset=0)
        mem(wr=0,data=mode,ctrl=0)
        mem(reset=reset,mreq=mreq,rd=rd,wr=wr,region=region,cart=cart)
    rows.append('/* Control capture, idle preservation, invalid strobes, reset without clock. */')
    for initial,data,ctrl,rd,wr in product(range(4),range(4),range(2),range(2),range(2)):
        mem(reset=0);mem(wr=0,data=initial,ctrl=0)
        mem(data=data,ctrl=ctrl,rd=rd,wr=wr)
        mem(clock='0',reset=0)
    write(name,order,rows)

# Exhaustively verify the physical-page permutation, not the flash chip itself.
for page in range(256):
    mapper_word=((page&7)<<8)|(page&0xf8)|0x807
    recovered=((mapper_word>>8)&7)|(mapper_word&0xf8)
    assert recovered==page
    for offset in (0,1,0xaaa,0x1555,0x1fff):
        device_address=((recovered&0x3f)<<13)|offset
        assert device_address==((page&63)*8192+offset)
for rom_base in (0,):
    for command in (0x5555,0x2aaa):
        page=rom_base+(command>>13)
        assert ((page&63)<<13)|(command&8191)==command
(ROOT/'validation'/'vector_counts.json').write_text(json.dumps(counts,indent=2)+'\n')
print(json.dumps(counts,indent=2))
