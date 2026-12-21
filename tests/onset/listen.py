"""Create a randomized level-matched A/B and a separate evaluation kit."""
import argparse
from pathlib import Path
import secrets
import shutil
import subprocess
from tempfile import TemporaryDirectory
import zipfile
import numpy as np
from scipy.io import wavfile

from stimuli import b, suite
from measure import AIR, read
from listening import integrated

# Take complete blocks of four phonemes. Include the high-latency /s/ and
# difficult 6 ms spacing, irrespective of which version wins a given item.
PICKS = [('main','initial',0,'fixed'), ('main','mid',1,'layer'),
         ('pairs','same',2,'fixed'), ('pairs','cross',6,'layer'),
         ('pairs','cross',10,'fixed'), ('joined','initial',0,'fixed')]


def pick(key,group):
    c,pos,voice,rate,midi,*rest=key.split('-')
    if rate!='48000':
        return None
    spec=(group,pos,int(rest[0] if rest else voice),midi)
    return (PICKS.index(spec),c) if spec in PICKS else None


def raw_file(path,rate,x):
    wavfile.write(path,rate,x)
    r,value=wavfile.read(path)
    assert rate==r and value.tobytes()==x.tobytes()


def collect(out,kit):
    items={}
    events=[]
    for group in ['main','pairs','hold','joined']:
        folders=[out/v/group for v in ('old','new')]
        tables=[read(f) for f in folders]
        for case,old,new in zip(suite(group),*tables,strict=True):
            key,x,ev,t,r,prefix=case
            idx=pick(key,group)
            if idx is None:
                continue
            path=kit/'raw'/group/key
            path.mkdir(parents=True)
            raw_file(path/'input.wav',r,x)
            if prefix is not None:
                raw_file(path/'no_second.wav',r,prefix)
            events.append(dict(pair=idx[0]+1,case=key,rate=r,notes=ev,
                               label_ms=t[0],end_ms=t[1],vowel_ms=t[2]))
            for j,(d,row) in enumerate(zip(folders,[old,new])):
                arr=np.load(d/(key+'.npy'))
                stereo=arr[:,:2]
                assert key==row['id'] and b.digest(stereo.tobytes())==row['stereo_sha']
                raw_file(path/('v1.7.wav' if j==0 else 'v1.8.wav'),r,stereo)
                # Analysis-only sound. Isolate the target response by subtraction.
                air=arr[:,AIR].astype('d')
                if prefix is not None:
                    air-=np.load(d/(key+'_null.npy'))
                a,stop,v=[b.ms(t0,r) for t0 in t]
                air[:a]=0
                air[v+b.ms(20,r):]=0
                air*=10**((-32.-b.db(air[a:stop]))/20.)
                assert abs(b.db(air[a:stop])+32.)<1.e-6
                items[idx[0],j,idx[1]]=stereo,air.astype('f')
    assert len(items)==48 and len(events)==24
    b.save(kit/'input_midi.csv',events)
    return items


def deliver(out,dest,kit):
    items=collect(out,kit)
    order=[0,1]*3
    secrets.SystemRandom().shuffle(order)
    all_audio=[]
    isolated=[]
    timeline=[]
    answers=[]
    def pad(seconds):
        n=round(48000*seconds)
        all_audio.append(np.zeros((n,2),'f'))
        isolated.append(np.zeros(n,'f'))
    for i,spec in enumerate(PICKS):
        pair_i=[]
        for letter,version in zip('AB',(order[i],1-order[i])):
            pad(.10 if i==0 and letter=='A' else 1.05 if letter=='A' else .45)
            start=sum(len(x) for x in all_audio)
            raw=np.concatenate([items[i,version,c][0] for c in b.LENGTH])
            noise=np.concatenate([items[i,version,c][1] for c in b.LENGTH])
            original=integrated(raw)
            y=raw.astype('d')*10**((-24.-original)/20.)
            # Measure again after rounding, correcting only by a constant.
            refine=-24.-integrated(y)
            y=(y*10**(refine/20.)).astype('f')
            all_audio.append(y)
            isolated.append(noise)
            meter=integrated(y)
            pair_i.append(meter)
            answers.append(dict(pair=i+1,take=letter,version=('v1.7','v1.8')[version],
                                before_lufs=original,gain_db=-24.-original+refine,after_lufs=meter))
            timeline.append(dict(pair=i+1,take=letter,start_s=start/48000,end_s=(start+len(y))/48000,
                                 series=spec[0],type=spec[1],gap_ms=spec[2] if spec[0]=='pairs' else '',
                                 midi=spec[3],onset='',articulation='',held_note='',vowel='',preference=''))
        assert abs(pair_i[0]-pair_i[1])<=.08 and max(abs(x+24.) for x in pair_i)<=.08
    pad(.1)
    b.save(kit/'OPEN_AFTER_LISTENING.csv',answers)
    b.save(kit/'listening_sheet.csv',timeline)
    x=np.concatenate(all_audio)
    air=np.concatenate(isolated)
    assert len(x)==len(air) and max(abs(air))<.95 and abs(x).max()<.95
    raw_file(kit/'Blind-air-only-RMS.wav',48000,air)
    path=dest/'KASANE-R02-Blind-AB.wav'
    subprocess.run(['ffmpeg','-v','error','-y','-f','f32le','-ar','48000','-ac','2',
                    '-i','pipe:0','-map_metadata','-1','-bitexact','-c:a','pcm_s24le',str(path)],
                   input=x.tobytes(),check=True)
    pcm=subprocess.check_output(['ffmpeg','-v','error','-i',str(path),'-f','f32le','pipe:1'])
    decoded=np.frombuffer(pcm,'<f4').reshape(-1,2)
    assert abs(decoded-x).max()<1.3e-7
    meters=[integrated(decoded[round(q['start_s']*48000):round(q['end_s']*48000)]) for q in timeline]
    print('A/B sec',[(q['pair'],q['take'],q['start_s']) for q in timeline],len(x)/48000)
    print('Decoded LUFS',meters,'max delta',max(abs(a-b) for a,b in zip(meters[::2],meters[1::2])))
    assert max(abs(a-b) for a,b in zip(meters[::2],meters[1::2]))<=.08
    for label in ('old','new'):
        for g in ('main','pairs','hold','joined'):
            shutil.copyfile(out/label/g/'trace.csv',kit/(label+'_'+g+'.csv'))
    for f in ('controls.csv','store.csv','pairs.csv'):
        shutil.copyfile(out/f,kit/f)
    (kit/'README.txt').write_text("""KASANE R02　試聴と検証資料

別添のブラインドWAVは全6組。各組は A、B の順で、組ごとに割り付けを変えています。
最後の子音は /s/、/sh/、/t/、/k/ の順です。3〜5組では先行する子音があります。
1 語頭、2 母音間と保持音、3 同種2 ms、4 異種6 msと保持音、5 異種10 ms、6 母音直結。
音量の設定を変えずに、立ち上がり、耳につく感じ、前の声と母音の響きを別々に
listening_sheet.csv に残してください。差が分からない場合はそのまま記録します。
回答は OPEN_AFTER_LISTENING.csv にあります。
各テイクは全体に一定のゲインを掛けて−24 LUFSに整合。48 kHz、24ビットPCMです。

Blind-air-only-RMS.wav は同じ順序と時間配置の診断用モノ音です。対象子音の
無声音だけを区間ごとに−32 dBFS RMSへ調整し、続発時は先行音だけの対照を引きました。
区間外は切り出してあるので、音色の好みと尾の採点には全体版を使ってください。

raw は試聴に選んだ24入力と各版のステレオ未調整出力、続発時の対照入力です。
全て48 kHzのfloat32 WAVです。input_midi.csv のノートはサンプル位置、番号、強さで、
強さ0はノートオフです。全素材は合成で、LinuxのオフラインDSPから生成しました。
実声、Windows、実プラグイン、DAWでの出力は含みません。
old と new のCSVはv1.7とv1.8です。mainは基本系列、pairsは続発、holdは別系列、
joinedは母音直結。pairs.csv は全416件の対応差と判定、controls.csv は陰性対照と回帰、
store.csv は保存の確認です。判定は未調整の信号と子音区間をそろえた信号で確認しました。
""",encoding='utf-8-sig')
    files=sorted(f for f in kit.rglob('*') if f.is_file())
    sums=kit/'SHA256SUMS.txt'
    sums.write_text(''.join(b.digest(f.read_bytes())+'  '+f.relative_to(kit).as_posix()+'\n' for f in files))
    target=dest/'KASANE-R02-Listening-and-Results.zip'
    with zipfile.ZipFile(target,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=4) as z:
        for file in files+[sums]:
            z.write(file,file.relative_to(kit))
    with zipfile.ZipFile(target) as z:
        assert not z.testzip()
        for line in z.read('SHA256SUMS.txt').decode().splitlines():
            sha,f=line.split('  ')
            assert b.digest(z.read(f))==sha
    print('Verified',len(files),'files',target.stat().st_size)


if __name__=='__main__':
    p=argparse.ArgumentParser()
    p.add_argument('out',type=Path)
    p.add_argument('dest',type=Path)
    a=p.parse_args()
    a.dest.mkdir(parents=True,exist_ok=True)
    with TemporaryDirectory() as work:
        deliver(a.out,a.dest,Path(work))
