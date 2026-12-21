"""One frozen SILK-only attack proposal on the fixed R01 source."""
import shutil
from stimuli import b, FROZEN, ROOT

HEADER = (ROOT/'src/Onset.h').read_bytes()
assert b.digest(HEADER)=='dc9f80915b8a6890c9c730d8e2f1a519be6b4df143781d869c0a33e48c8e163b'


def candidate(base,dest):
    shutil.copytree(base,dest)
    p=dest/'Engine.h'
    assert b.digest(p.read_bytes())==FROZEN
    text=p.read_text()
    def swap(old,new):
        nonlocal text
        assert text.count(old)==1
        text=text.replace(old,new)
    swap('#include "Articulation.h"', '#include "Articulation.h"\n#include "Onset.h"')
    swap('    Articulation articulation;', '    Articulation articulation;\n    Onset onset;')
    swap('        articulation={};\n        recall.reset', '        articulation={};onset={};\n        recall.reset')
    swap('        float airOut=air*open*','        const float silkAir=onset.apply(air);\n        float airOut=silkAir*open*')
    swap('        else articulation={};','''        else articulation={};
        if(silk>0)onset.observe(fastHi,hi,unvoiced,targetAir,air,hop);
        else onset={};''')
    (dest/'Onset.h').write_bytes(HEADER)
    p.write_text(text)
