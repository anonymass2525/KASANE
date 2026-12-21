"""Assemble two alternatives from v1.6 with only one difference: gain placement."""
from pathlib import Path
import shutil
from bench import ROOT, digest

def variant(base, dest, name):
    assert name in ('time','band')
    shutil.copytree(base,dest)
    shutil.copyfile(ROOT/'src/Articulation.h',dest/'Articulation.h')
    engine=dest/'Engine.h'
    text=engine.read_text()
    assert digest(text.encode())=='424560b12f5570d8d6f184a3ebfeb934fbe9cb953e5bbdf64b1555d7a27987bd'
    def edit(old,new):
        nonlocal text
        assert text.count(old)==1,old
        text=text.replace(old,new)
    edit('#include "Revoice.h"', '#include "Revoice.h"\n#include "Articulation.h"')
    edit('    Inflection pitchFollow;', '    Inflection pitchFollow;\n    Articulation articulation;')
    edit('        pitchFollow.reset();','        pitchFollow.reset();\n        articulation={};')
    edit('hiss=0,raw[bands];','hiss=0,fastHi=0,raw[bands];')
    edit('if(freq[i]<3750)lo+=q*q;else hi+=q*q;', '''if(freq[i]<3750)lo+=q*q;
            else {
                hi+=q*q;
                if(silk>0)fastHi+=a*a;
            }''')
    edit('        if(air<1.e-9f) air=0;', '''        if(air<1.e-9f) air=0;
        if(silk>0)articulation.observe(fastHi,hi,unvoiced,air,hop);
        else articulation={};''')
    if name=='time':
        edit('*(lastNoise*1.98f+coloured*3.9f);',
             '*(lastNoise*1.98f+coloured*3.9f)*articulation.gain();')
    else:
        edit('*(lastNoise*1.98f+coloured*3.9f);',
             '*(lastNoise*1.98f+coloured*3.9f*articulation.gain());')
    engine.write_text(text)
