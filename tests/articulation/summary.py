"""Summaries use matched pairs, not differences of unmatched percentiles."""
import argparse
from pathlib import Path
import numpy as np

from bench import BANDS, LENGTH, RATES, save
from compare import read


def aggregate(folder):
    results=[]
    for label,old,new in [('main','baseline','time'),('band','baseline','band'),
                          ('hold','hold_base','hold_time'),('joined','joined_base','joined_time')]:
        pairs=list(zip(read(folder/old),read(folder/new),strict=True))
        for key in ('all',*LENGTH,'initial','mid','fixed','layer',*map(str,RATES)):
            group=[(x,y) for x,y in pairs if key=='all' or key in x['id'].split('-')]
            if not group:
                continue
            assert all(a['id']==b['id'] and a['input_sha']==b['input_sha'] for a,b in group)
            def cols(k):
                return np.array([(x[k],y[k]) for x,y in group]).T
            def worst(k):
                a,b=cols(k)
                return np.max(abs(b-a))
            a,b=cols('tail')
            q=dict(set=label,scope=key,n=len(group),long_old=int(sum(a>-12)),
                   long_new=int(sum(b>-12)),tail_old=np.median(a),tail_new=np.median(b),
                   paired_drop=np.median(a-b),late_old=int(sum(cols('lag')[0]>2)),
                   late_new=int(sum(cols('lag')[1]>2)),peak=max(cols('peak')[1]),
                   limited=int(sum(cols('lim')[1])),clipped=int(sum(cols('clip')[1])),
                   nonfinite=int(sum(cols('nonfinite')[1])))
            for k in ('lag','air_ms','high_ms','cv','hv','air_tail'):
                q[k+'_old'],q[k+'_new']=np.median(cols(k),axis=1)
                q[k+'_max_abs_delta']=worst(k)
            for k in ('early','vowel'):
                for lo,hi in BANDS:
                    q[f'{k}_{lo}_{hi}']=worst(f'{k}{lo}')
            results.append(q)
            if key=='all' or (label=='main' and key in LENGTH):
                print(label,key,q['long_old'],q['long_new'],*(round(q[k],4) for k in
                      ('tail_old','tail_new','paired_drop','lag_old','lag_new','cv_old',
                       'cv_new','hv_old','hv_new','cv_max_abs_delta','hv_max_abs_delta')))
    return results


if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('folder',type=Path)
    cli.add_argument('output',type=Path)
    args=cli.parse_args()
    save(args.output,aggregate(args.folder))
