"""One frozen SILK-only attack proposal on the fixed R01 source."""
import shutil
from stimuli import b, FROZEN

HEADER = """#pragma once
// Local to the SILK noise branch. Borrow part of the existing gap between
// the envelope and its target on a fast rising edge, never during release.
struct Onset {
    bool armed=true;
    int remaining=0, ramp=0;
    float lead=0, goal=0, step=0;

    void observe(float fast,float slow,float unvoiced,float target,float air,int hop){
        const float gap=target-air;
        if(air<.0025f || fast<.10f*slow)armed=true;
        if(!remaining && armed && unvoiced>.07f && fast>slow &&
           gap>.005f && gap>.25f*air){
            remaining=7;
            armed=false;
        }
        if(!remaining && !lead && !ramp)return;
        float next=0;
        if(remaining){
            if(gap>0 && fast>.60f*slow){
                const float advance=.85f*gap;
                next=advance<.50f*air?advance:.50f*air;
                if(remaining<4)next*=.25f*remaining;
            }
            --remaining;
        }
        // Smooth each change over half a control interval.
        goal=next;
        ramp=(hop+1)/2;
        step=(goal-lead)/ramp;
    }

    float apply(float air){
        if(ramp){
            lead+=step;
            if(--ramp==0)lead=goal;
        }
        return air+lead;
    }
};
"""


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
    (dest/'Onset.h').write_text(HEADER)
    p.write_text(text)
