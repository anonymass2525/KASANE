"""Differential controls for one selected candidate. Run after compare.py."""
import argparse
import re
import struct
import subprocess
import zlib
from tempfile import TemporaryDirectory
from pathlib import Path
from scipy.io import wavfile
import numpy as np
from bench import (HERE, ROOT, RATES, offline, run, stimulus, score, save,
                   rows, digest, db)
from trial import variant
from compare import read


def state_check(src,tmp,bank):
    work=tmp/'codec'
    work.mkdir(exist_ok=True)
    old=(ROOT/'tests/RevoiceTests.h').read_text().split('Stream old;old.data={')[1].split('};')[0]
    v2=bytes(map(int,re.findall(r'\d+',old)))
    (work/'v2').write_bytes(v2)
    # Construct v3 from genuine old settings and the learned bank.
    data=struct.pack('<3I',0x454e534b,3,22)+v2[12:-4]+struct.pack('<4I',10000000,5000000,10000000,0)+bank
    (work/'v3').write_bytes(data+struct.pack('<I',zlib.crc32(data)))
    s=(src/'Support.h').read_text()
    codec=s[s.index('constexpr int savedCount='):s.index('// Each packed pair')]
    (work/'codec.inc').write_text(codec)
    exe=work/'state'
    subprocess.run(['g++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-I',str(src),
                    '-I',str(work),str(HERE/'state.cpp'),'-o',str(exe)],check=True)
    out=subprocess.check_output([exe,ROOT/'ref/KSNE-v1.bin',work/'v2',work/'v3'])
    assert len(out)==3*344
    return out


def regression(src,out,check_product=False):
    group=(out/'choice.txt').read_text().strip()
    assert group in ('time','band')
    records=[]
    with TemporaryDirectory() as temp:
        tmp=Path(temp)
        new=tmp/'selected'
        variant(src,new,group)
        if check_product:
            assert (new/'Engine.h').read_bytes()==(ROOT/'src/Engine.h').read_bytes()
        for h in ('Inflection.h','Vowels.inc','Revoice.h','StoreWindow.h','Silk.h','Support.h'):
            assert (src/h).read_bytes()==(ROOT/'src'/h).read_bytes()
        old=offline(tmp,src,'old_clean',False)
        current=offline(tmp,new,'new_clean',False)
        def null(name,r,block,x,events,mode='silk',arm=-1,exact=True):
            y,s,sha=run(old,x,events,r,block,mode,arm)
            z,b,check=run(current,x,events,r,block,mode,arm)
            assert sha==check and s==b
            diff=z[:,:2]-y[:,:2]
            peak=float(np.max(abs(z[:,:2])))
            delta=db(z[:,:2])-db(y[:,:2])
            same=y[:,:2].tobytes()==z[:,:2].tobytes()
            records.append(dict(test=name,rate=r,block=block,mode=mode,input_sha=sha,
                                bit_equal=int(same),max_diff=float(np.max(abs(diff))),
                                new_peak=peak,delta_db=delta,saved_at=struct.unpack('<i',b[:4])[0],
                                slot_sha=digest(b[4:]),old_sha=digest(y[:,:2].tobytes()),
                                new_sha=digest(z[:,:2].tobytes())))
            assert (same or not exact) and peak<=.70, (name,r,delta)
            if name.startswith(('vowel','breath')):
                assert -.1<=delta<=1.e-8 and peak<=float(np.max(abs(y[:,:2])))+1.e-7
            if name.startswith(('quiet','no_notes')):
                assert peak==0
            return b
        for r in RATES:
            for length in (64,511):
                for neg in ('quiet','vowel','breath'):
                    for midi in ('fixed','layer'):
                        for voice in (0,1):
                            x,t=stimulus(neg,'initial',voice,r)
                            null(f'{neg}_{midi}_{voice}',r,length,x,score(t,r,midi),exact=neg=='quiet')
                for c in ('s','sh','t','k'):
                    x,t=stimulus(c,'mid',0,r)
                    for mode,keys,title in [('classic','layer','off'),('dryair','layer','muted'),
                                            ('recall','memory','bank'),('silk','none','no_notes')]:
                        null(title+'_'+c,r,length,x,score(t,r,keys),mode)
        r,data=wavfile.read(ROOT/'examples/Aoi-Sora-Voice.wav')
        assert r==48000
        x=data.astype('f')/32768
        # Arm slot I independently for each original seed and each demo offset.
        bank=b''
        for j,at in enumerate((16320,43440,74880,17184,44544,76320)):
            b=null('aoi_'+str(at),r,511,x[:at+12000],[(0,64,106)],'silk',at,False)
            assert struct.unpack('<i',b[:4])[0]==at+3792
            if j>=3:
                bank+=b[4:84]
        one=state_check(src,tmp,bank)
        two=state_check(new,tmp,bank)
        assert one==two
        print('v1/v2/v3 load, CRC, truncation, v3 round-trip and matched bytes',digest(one))
        # Recheck all input and stereo output digests without diagnostic probes.
        n=0
        for stage,hold,joined in (('',False,False),('hold_',True,False),('joined_',True,True)):
            for exe,folder in [(old,stage+'base' if stage else 'baseline'),(current,stage+group)]:
                reference=read(out/folder)
                for (tag,x,events,t,r),row in zip(rows(hold,joined),reference,strict=True):
                    y,_,sha=run(exe,x,events,r,511)
                    assert row['id']==tag and sha==row['input_sha']
                    assert digest(y[:,:2].tobytes())==row['output_sha']
                    n+=1
        print('Uninstrumented engine matches',n)
    save(out/'regression.csv',records)
    print('Controls and stored values',len(records),sum(i['bit_equal'] for i in records))
    for group in ('vowel','breath','aoi'):
        a=[r for r in records if r['test'].startswith(group)]
        print(group,len(a),'max abs dB',max(abs(i['delta_db']) for i in a),'max diff',max(i['max_diff'] for i in a))


if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('base',type=Path)
    cli.add_argument('output',type=Path)
    cli.add_argument('--product',action='store_true')
    args=cli.parse_args()
    regression(args.base,args.output,args.product)
