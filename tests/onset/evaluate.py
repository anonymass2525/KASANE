"""Pair, level-match, verify the two onset measures and apply the frozen rules."""
import argparse
from pathlib import Path
import numpy as np
from measure import (b, read, t20, AIR, SOFTL, PRE, ENV, GATE, OPEN)
from stimuli import suite

GROUPS = ('main','pairs','hold','joined')


def check_pair(root,group,old,new,case):
    key,x,ev,t,r,prefix=case
    C,E,V=t
    assert key==old['id']==new['id']
    assert old['input_sha']==new['input_sha'] and old['bank_sha']==new['bank_sha']
    path=[root/v/group for v in ('old','new')]
    waves=[np.load(d/(key+'.npy')) for d in path]
    a,z=waves
    # All voice sums, shared analysis, tail gain and gate inputs are immutable.
    assert a[:,SOFTL:PRE].tobytes()==z[:,SOFTL:PRE].tobytes()
    assert a[:,GATE:OPEN+1].tobytes()==z[:,GATE:OPEN+1].tobytes()
    c=slice(b.ms(C,r),b.ms(E,r))
    e=slice(b.ms(E+4,r),b.ms(E+16,r))
    response=[]
    for y,d in zip(waves,path):
        q=y[:,AIR].astype('d')
        if prefix is not None:
            q-=np.load(d/(key+'_null.npy'))
        response.append(q)
    db_gain=b.db(response[0][c])-b.db(response[1][c])
    # Measure the actual new response after a constant gain match.
    matched=response[1]*10**(db_gain/20)
    assert abs(b.db(response[0][c])-b.db(matched[c]))<1.e-8
    assert b.onset(matched,r,C,E)==new['response_ms']
    assert abs(t20(matched,r,C,E)-new['air_t20'])<1.e-6
    assert old['wave_ms']==new['wave_ms']
    d=old['delay']-new['delay']
    de=old['air_t20']-new['air_t20']
    rec=dict(id=key,group=group,label_ms=C,wave_ms=old['wave_ms'],first_1pct=old['input_1pct'],
             old=old['delay'],new=new['delay'],earlier=d,old_t20=old['air_t20'],
             new_t20=new['air_t20'],earlier_t20=de,match_db=db_gain,
             improved=int(d>=.25 and de>=.10),later=int(d<0),new_failure=int(old['delay']<=2<new['delay']),
             old_long=int(old['tail']>-12),new_long=int(new['tail']>-12),
             old_tail=old['tail'],new_tail=new['tail'],old_high=old['high_response'],
             new_high=new['high_response'],peak=new['peak'],lim=new['lim'],clip=new['clip'],
             nonfinite=new['nonfinite'],gate_overlap=int(old['residual_ms']>0),
             tail_equal=int(a[e,AIR].tobytes()==z[e,AIR].tobytes()),
             head_equal=int(a[b.ms(V,r):b.ms(V+40,r),:2].tobytes()==z[b.ms(V,r):b.ms(V+40,r),:2].tobytes()),
             body_equal=int(a[b.ms(V+40,r):b.ms(V+110,r),:2].tobytes()==z[b.ms(V+40,r):b.ms(V+110,r),:2].tobytes()))
    for k in ['air_tail','cv','hv','air_c','c','v','high_ms','air_ms',
              *[p+str(f) for p in ('head','body') for f in (0,200,900,2300,3500)]]:
        rec['d_'+k]=new[k]-old[k]
    return rec


def aggregate(group,scope,part):
    def col(k):
        return np.array([x[k] for x in part])
    def worst(p):
        return max(np.max(np.abs(col(k))) for k in part[0] if k.startswith('d_'+p))
    q=dict(group=group,scope=scope,n=len(part),improved=int(sum(col('improved'))),
           later=int(sum(col('later'))),t20_later=int(sum(col('earlier_t20')<0)),
           new_failures=int(sum(col('new_failure'))),median_shift=np.median(col('earlier')),
           t20_shift=np.median(col('earlier_t20')),peak=max(col('peak')),
           max_cv=worst('cv'),max_hv=worst('hv'),max_head=worst('head'),max_body=worst('body'),
           max_tail_rise=max(col('d_air_tail')),gate_overlap=int(sum(col('gate_overlap'))),
           tail_equal=int(sum(col('tail_equal'))),head_equal=int(sum(col('head_equal'))),
           body_equal=int(sum(col('body_equal'))),
           bad=int(sum(col('clip')+col('lim')+col('nonfinite'))))
    for ver in ('old','new'):
        v=col(ver)
        q[ver+'_median']=np.median(v)
        q[ver+'_worst']=max(v)
        q[ver+'_late']=int(sum(v>2))
        q[ver+'_long']=int(sum(col(ver+'_long')))
        q[ver+'_high']=np.median(col(ver+'_high'))
    return q


def evaluate(root):
    all_rows=[]
    summary=[]
    for group in GROUPS:
        records=[read(root/ver/group) for ver in ('old','new')]
        paired=[check_pair(root,group,a,z,case) for a,z,case in zip(*records,suite(group),strict=True)]
        all_rows.extend(paired)
        assert len(paired)==dict(main=96,pairs=192,hold=96,joined=32)[group]
        for key in ('all','initial','mid','same','cross','short','2','6','10','20',
                    *b.LENGTH,'fixed','layer','44100','48000','96000'):
            def matches(name):
                p=name.split('-')
                if key=='all':
                    return True
                if key=='short':
                    return len(p)>5 and int(p[5])<=10
                if key in b.LENGTH:
                    return p[0]==key
                return key in p[1:6]
            subset=[row for row in paired if matches(row['id'])]
            if subset:
                q=aggregate(group,key,subset)
                summary.append(q)
                if key in ('all','same','cross','short','initial','mid') or (group=='main' and key in b.LENGTH):
                    print(group,key,*(q[k] for k in ('n','old_median','new_median','old_worst','new_worst',
                          'old_late','new_late','improved','later','t20_later','old_long','new_long')))
    b.save(root/'pairs.csv',all_rows)
    b.save(root/'summary.csv',summary)
    for s in summary:
        g,k=s['group'],s['scope']
        if k=='all':
            assert s['bad']==0 and s['max_head']<=.25 and s['max_body']<=.10,s
            assert s['max_tail_rise']<=.1,s
            if g=='main':
                assert s['old_late']==68 and s['new_late']<=60 and s['new_long']<=44,s
                assert s['old_median']-s['new_median']>=.50 and s['old_worst']>=s['new_worst'],s
                assert max(s['max_cv'],s['max_hv'])<=1.5,s
            if g in ('main','hold'):
                assert s['improved']>=48,s
        if k in ('all','same','cross','initial','mid',*b.LENGTH):
            assert s['new_median']<=s['old_median'] and s['new_late']<=s['old_late'],s
        if k in ('all',*b.LENGTH):
            assert s['new_long']<=s['old_long'],s
    print('PASS onset, matched levels, tail and voice checks')


if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('output',type=Path)
    evaluate(cli.parse_args().output)
