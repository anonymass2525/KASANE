"""Reproduce the R01 comparison. The v1.6 source tree is the first argument."""
import argparse
import csv
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
from bench import LENGTH, BANDS, measure, offline, digest, save
from trial import variant


def read(folder):
    with open(folder/'metrics.csv') as file:
        return [{k:v if k=='id' or k.endswith('sha') else float(v) for k,v in row.items()}
                for row in csv.DictReader(file)]


def compare(a,b,kind):
    old,new=read(a),read(b)
    assert len(old)==len(new)==(32 if kind=='joined' else 96)
    pairs=[]
    for x,y in zip(old,new):
        tag=x['id']
        assert tag==y['id'] and x['input_sha']==y['input_sha']
        u=np.load(a/(tag+'.npy'))
        v=np.load(b/(tag+'.npy'))
        assert u[:,4:].tobytes()==v[:,4:].tobytes(),tag
        row=dict(id=tag,tail_old=x['tail'],tail_new=y['tail'],
                 fall=x['tail']-y['tail'],air_ms=x['air_ms'],new_ms=y['air_ms'])
        for k in ['lag','high_ms','cv','hv','c','v','air_c','air_tail',
                  *['early'+str(l) for l,h in BANDS],*['vowel'+str(l) for l,h in BANDS]]:
            row['d_'+k]=y[k]-x[k]
        row.update(peak=y['peak'],lim=y['lim'],clip=y['clip'],nonfinite=y['nonfinite'])
        pairs.append(row)
    save(b/'delta.csv',pairs)
    def col(k):
        return np.array([r[k] for r in pairs])
    def bands(key):
        return max(max(abs(col('d_'+key+str(l)))) for l,h in BANDS)
    def count(k):
        return int(np.sum(col(k)>-12))
    summary=dict(n=len(pairs),old=count('tail_old'),new=count('tail_new'),
                 fall=float(np.median(col('fall'))),lag_worse=max(col('d_lag')),
                 cv=max(abs(col('d_cv'))),hv=max(abs(col('d_hv'))),
                 early=bands('early'),stable=bands('vowel'),peak=max(col('peak')),
                 failures=sum(sum(col(k)) for k in ['lim','clip','nonfinite']))
    per={c:float(np.median([r['fall'] for r in pairs if r['id'].startswith(c+'-')])) for c in LENGTH}
    print(b.name,kind,{k:round(float(v),5) for k,v in summary.items()},
          {k:round(v,3) for k,v in per.items()},flush=True)
    s=summary
    base_ok=s['stable']<=.1 and s['failures']==0
    if kind=='joined':
        ok=base_ok and s['fall']>=1
    else:
        cap=44 if kind=='main' else s['old']//2
        ok=(base_ok and s['fall']>=3 and min(per.values())>=1 and s['new']<=cap
            and s['lag_worse']<=.5 and max(s['cv'],s['hv'])<=1)
    return bool(ok),s['new'],-s['fall']


def evaluate(src,out):
    out.mkdir(parents=True,exist_ok=True)
    assert digest((src/'Engine.h').read_bytes())=='424560b12f5570d8d6f184a3ebfeb934fbe9cb953e5bbdf64b1555d7a27987bd'
    with TemporaryDirectory() as work:
        base=offline(work,src,'v16')
        measure(base,out/'baseline')
        qualified=[]
        probes={}
        for mode in ('time','band'):
            candidate=Path(work)/(mode+'-src')
            variant(src,candidate,mode)
            probes[mode]=offline(work,candidate,mode)
            measure(probes[mode],out/mode)
            ok,n,neg=compare(out/'baseline',out/mode,'main')
            if ok:
                qualified.append((n,neg,mode))
        qualified.sort()
        if not qualified or (len(qualified)==2 and qualified[0][:2]==qualified[1][:2]):
            return 'none'
        name=qualified[0][2]
        for stage in ['hold','joined']:
            measure(base,out/(stage+'_base'),True,stage=='joined')
            measure(probes[name],out/(stage+'_'+name),True,stage=='joined')
            if not compare(out/(stage+'_base'),out/(stage+'_'+name),stage)[0]:
                return 'none'
        return name


if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('base',type=Path)
    cli.add_argument('output',type=Path)
    args=cli.parse_args()
    winner=evaluate(args.base,args.output)
    print('Selected for regression:',winner)
    (args.output/'choice.txt').write_text(winner+'\n')
