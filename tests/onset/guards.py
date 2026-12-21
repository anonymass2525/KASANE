"""Regression controls and uninstrumented DSP check against the fixed v1.7."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

from scipy.io import wavfile
import numpy as np
from stimuli import b, negatives, suite, ROOT
from measure import read
from regress import state_check


def controls():
    yield from negatives()
    for r in b.RATES:
        for c in b.LENGTH:
            x,t=b.stimulus(c,'mid',0,r)
            for mode,midi,title in [('classic','layer','off'),('dryair','layer','breath0'),
                                    ('recall','memory','stored'),('silk','none','no_notes')]:
                yield f'{title}-{c}-{r}',x,b.score(t,r,midi),r,mode


def verify(src,out,product=False):
    new=out/'proposal'
    if product:
        for h in ('Engine.h','Onset.h'):
            assert (ROOT/'src'/h).read_bytes()==(new/h).read_bytes()
        new=ROOT/'src'
    for h in ('Inflection.h','Articulation.h','Revoice.h','StoreWindow.h','Vowels.inc',
              'Support.h','Processor.h','Controller.h','Silk.h'):
        assert (src/h).read_bytes()==(new/h).read_bytes(),h
    # Compare all parameter definitions and ordering including status & writes.
    assert (src/'Engine.h').read_bytes().split(b'#include "Silk.h"')[0]==(
            new/'Engine.h').read_bytes().split(b'#include "Silk.h"')[0]
    with TemporaryDirectory() as folder, ThreadPoolExecutor(4) as pool:
        work=Path(folder)
        bins=[b.offline(work,s,label,False) for s,label in [(src,'v17'),(new,'selected')]]
        def check(case):
            key,x,events,r,mode=case
            table=[]
            for length in (64,511):
                y,st,sha=b.run(bins[0],x,events,r,length,mode)
                z,st2,sha2=b.run(bins[1],x,events,r,length,mode)
                assert sha==sha2 and st==st2,key
                same=y[:,:2].tobytes()==z[:,:2].tobytes()
                if key.startswith(('quiet-','no_notes-')):
                    assert not np.any(z[:,:2])
                table.append(dict(id=key,block=length,mode=mode,bit_equal=int(same),
                                  max_delta=float(abs(y[:,:2]-z[:,:2]).max()),
                                  old_sha=b.digest(y[:,:2].tobytes()),new_sha=b.digest(z[:,:2].tobytes())))
            assert table[0]['new_sha']==table[1]['new_sha'] and table[0]['old_sha']==table[1]['old_sha']
            return table
        results=[row for p in pool.map(check,controls()) for row in p]
        b.save(out/'controls.csv',results)
        print('Null controls and legacy',sum(k['bit_equal'] for k in results),len(results))
        assert len(results)==192 and all(k['bit_equal'] for k in results)
        r,x=wavfile.read(ROOT/'examples/Aoi-Sora-Voice.wav')
        x=x.astype('f')/32768
        assert r==48000
        bank=b''
        aoi=[]
        for j,at in enumerate((16320,43440,74880,17184,44544,76320)):
            a=[b.run(exe,x[:at+12000],[(0,64,106)],r,511,'silk',at) for exe in bins]
            old=a[0][1]
            assert old==a[1][1] and struct.unpack('<i',old[:4])[0]==at+3792
            if j>=3:
                bank+=old[4:84]
            aoi.append(dict(at=at,save=at+3792,slot=b.digest(old[4:84]),
                            differences=int(np.sum(a[0][0][:,:2]!=a[1][0][:,:2]))))
        b.save(out/'store.csv',aoi)
        old=state_check(src,work,bank)
        assert state_check(new,work,bank)==old
        print('STORE 6/6. KSNE v1/v2/v3 matched',b.digest(old))
        n=0
        for group in ('main','pairs','hold','joined'):
            records=[read(out/label/group) for label in ('old','new')]
            def plain(item):
                (tag,x,events,t,r,prefix),a,z=item
                for exe,entry in zip(bins,(a,z)):
                    y,state,sha=b.run(exe,x,events,r,511)
                    assert entry['id']==tag and sha==entry['input_sha']
                    assert entry['stereo_sha']==b.digest(y[:,:2].tobytes())
                    assert entry['bank_sha']==b.digest(state)
                return 2
            n+=sum(pool.map(plain,zip(suite(group),*records,strict=True)))
        assert n==832
        print('Verified uninstrumented stereo outputs',n)


if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('base',type=Path)
    cli.add_argument('output',type=Path)
    cli.add_argument('--product',action='store_true')
    a=cli.parse_args()
    verify(a.base,a.output,a.product)
