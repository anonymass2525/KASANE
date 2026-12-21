"""Make listening pairs and a separate archive of exact raw input and output."""
import argparse
import json
import secrets
import shutil
import subprocess
import zipfile
from pathlib import Path
import numpy as np
from scipy.io import wavfile
from bench import LENGTH, digest, rows, save
from compare import read

SETS = {'main': ('baseline','time','band'), 'hold': ('hold_base','hold_time'),
        'joined': ('joined_base','joined_time')}
PICKS = [('main','initial',0,'fixed'), ('main','mid',1,'layer'),
         ('hold','mid',0,'fixed'), ('joined','initial',0,'fixed')]


def integrated(y):
    # Use FFmpeg only as a meter. Discard its audio and apply one scalar in NumPy.
    cmd=['ffmpeg','-hide_banner','-nostats','-f','f32le','-ar','48000','-ac','2',
         '-i','pipe:0','-af','loudnorm=I=-24:TP=-2:LRA=11:print_format=json',
         '-f','null','-']
    log=subprocess.run(cmd,input=y.astype('<f4').tobytes(),capture_output=True,check=True).stderr
    return float(json.loads(log[log.rindex(b'{'):log.rindex(b'}')+1])['input_i'])


def blind(out,dest,private):
    labels=[0,0,1,1]
    secrets.SystemRandom().shuffle(labels)
    answer=[]
    timeline=[]
    track=[]
    def silence(seconds):
        return np.zeros((round(48000*seconds),2),'f')
    for i,(stage,pos,speaker,midi) in enumerate(PICKS):
        order=SETS[stage][:2][::-1] if labels[i] else SETS[stage][:2]
        meters=[]
        for name,condition in zip('AB',order):
            ids=[f'{c}-{pos}-{speaker}-48000-{midi}' for c in LENGTH]
            clip=np.concatenate([np.load(out/condition/(key+'.npy'))[:,:2] for key in ids])
            before=integrated(clip)
            gain=-24.-before
            y=(clip.astype('d')*10**(gain/20)).astype('<f4')
            assert np.max(abs(y))<.8
            after=integrated(y)
            meters.append(after)
            answer.append(dict(pair=i+1,take=name,render=condition,lufs_in=before,
                               gain_db=gain,lufs_out=after,peak=float(np.max(abs(y)))))
            track.append(silence(1.10 if i and name=='A' else .43 if name=='B' else .10))
            start=sum(len(z) for z in track)/48000
            timeline.append(dict(pair=i+1,take=name,start_sec=start,stop_sec=start+len(y)/48000,
                                 set=stage,input=' '.join(ids),clarity='',tail='',vowel='',preference=''))
            track.append(y)
        assert max(abs(v+24.) for v in meters)<=.08 and abs(meters[1]-meters[0])<=.08
    save(private/'OPEN_AFTER_LISTENING.csv',answer)
    save(private/'listening_sheet.csv',timeline)
    # 24-bit PCM keeps the audio accessible in DAWs and phone players.
    path=dest/'KASANE-R01-Blind-AB.wav'
    pcm=np.concatenate(track+[silence(.1)])
    subprocess.run(['ffmpeg','-v','error','-y','-f','f32le','-ar','48000','-ac','2',
                    '-i','pipe:0','-map_metadata','-1','-bitexact','-c:a','pcm_s24le',str(path)],
                   input=pcm.tobytes(),check=True)
    raw=subprocess.check_output(['ffmpeg','-v','error','-i',str(path),'-f','f32le','pipe:1'])
    check=np.frombuffer(raw,'<f4').reshape(-1,2)
    assert check.shape==pcm.shape and np.max(abs(check-pcm))<1.3e-7
    for row,meter in zip(timeline,answer):
        clip=check[round(row['start_sec']*48000):round(row['stop_sec']*48000)]
        assert abs(integrated(clip)-meter['lufs_out'])<=.03
    print('timeline',[(r['pair'],r['take'],r['start_sec']) for r in timeline])
    print('LUFS', [r['lufs_out'] for r in answer], 'duration',len(pcm)/48000, 'peak',abs(check).max())


def archive(out,dest,private):
    index=[]
    for stage,versions in SETS.items():
        tables={v:{row['id']:row for row in read(out/v)} for v in versions}
        for tag,x,events,(C,E,V),r in rows(stage!='main',stage=='joined'):
            directory=private/'raw'/stage/tag
            directory.mkdir(parents=True,exist_ok=True)
            signals={'input':x}
            sha=digest(np.array(events,'<i4').tobytes()+x.tobytes())
            for ver in versions:
                y=np.load(out/ver/(tag+'.npy'))[:,:2]
                row=tables[ver][tag]
                assert digest(y.tobytes())==row['output_sha'] and sha==row['input_sha']
                signals[ver]=y
            for ver,signal in signals.items():
                path=directory/(ver+'.wav')
                wavfile.write(path,r,signal)
                rate,z=wavfile.read(path)
                assert rate==r and z.tobytes()==signal.tobytes()
            index.append(dict(set=stage,id=tag,rate=r,samples=len(x),start_ms=C,end_ms=E,
                              vowel_ms=V,midi_sample_key_velocity=json.dumps(events),input_sha=sha))
    save(private/'input_and_midi.csv',index)
    for versions in SETS.values():
        for ver in versions:
            for file in (out/ver).glob('*.csv'):
                shutil.copyfile(file,private/(ver+'_'+file.name))
    shutil.copyfile(out/'regression.csv',private/'controls.csv')
    (private/'readme.txt').write_text("""KASANE　APO-KAS-R01　オフライン試聴資料

まず別添のブラインド試聴WAVを再生してください。全4組、各組はAのあとBです。
各テイクは /s/、/sh/、/t/、/k/ の順です。語頭と母音間の違い、尾、次の母音、
低い保持音に注目してください。試聴中はモニター音量を固定してください。
listening_sheet.csv に記入し、聴き終わってから OPEN_AFTER_LISTENING.csv で照合します。
ブラインド版は4子音を一つのまとまりとし、各テイクに定数ゲインだけを適用しました。
目標 −24 LUFS、48 kHz、ステレオ、24ビットPCMです。波形の圧縮やピーク制限は加えていません。

raw 内は未調整の32ビット浮動小数点WAVです。入力と各出力の先頭を揃えてあります。
main は基本96条件、hold は異なる合成声の96条件、joined は隙間を除く32条件です。
input は合成歌唱。baseline と末尾 _base は v1.6、time と末尾 _time は時間制御、
band は共振帯域調整です。全てLinux上でEngine.hを直接処理したオフライン音源です。
人間の録音、Windows実機、実際のVST3やDAWの書き出しは含みません。
入力ごとのイベントは input_and_midi.csv にサンプル番号、MIDIキー、強さで記録しました。
強さ0はノートオフです。fixed はノート64、layer は48に67を加えたものです。
指標、回帰結果、未調整波形、回答表を分けています。採点欄は未記入です。
""",encoding='utf-8-sig')
    files=sorted(p for p in private.rglob('*') if p.is_file())
    manifest=private/'SHA256SUMS.txt'
    manifest.write_text(''.join(digest(p.read_bytes())+'  '+p.relative_to(private).as_posix()+'\n'
                                for p in files))
    destfile=dest/'KASANE-R01-Raw-and-Results.zip'
    with zipfile.ZipFile(destfile,'w',compression=zipfile.ZIP_DEFLATED,compresslevel=4) as z:
        for path in files+[manifest]:
            z.write(path,path.relative_to(private))
    with zipfile.ZipFile(destfile) as z:
        assert z.testzip() is None and len(z.namelist())==len(files)+1
    print('verified',len(index),'sources',len(list(private.rglob('*.wav'))),'WAVs',destfile.stat().st_size)


if __name__=='__main__':
    cli=argparse.ArgumentParser()
    cli.add_argument('output',type=Path)
    cli.add_argument('dest',type=Path)
    args=cli.parse_args()
    folder=args.output/'waveforms'
    folder.mkdir(exist_ok=True)
    args.dest.mkdir(parents=True,exist_ok=True)
    blind(args.output,args.dest,folder)
    archive(args.output,args.dest,folder)
