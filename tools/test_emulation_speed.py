#!/usr/bin/env python3
"""Real-time pacing, deterministic state and normal-speed A/V export regression.
Usage: python3 tools/test_emulation_speed.py ./cuzebox path/to/game.uze
Clips and a JSON report remain in _obj_/speed-control/ for review.
"""
from pathlib import Path
import hashlib,json,os,shutil,socket,subprocess,sys,time
from cuzebox_api import CUzeBoxApi
ROOT=Path(__file__).resolve().parents[1]
exe=Path(sys.argv[1]).resolve();rom=Path(sys.argv[2]).resolve()
out=ROOT/'_obj_/speed-control';out.mkdir(parents=True,exist_ok=True)
shutil.copy2(rom,out/'game.uze')
config=out/'speed.cfg'
config.write_text('ResidentBootloader=0\nEmulationSpeed=100\nSpiramPagesMode=1\nSpiRamPagesMode=1\nFrameRateLimiter=1\nVideoDumpResetFirst=0\nVideoDumpAutoInc=0\n')
with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
log=(out/'emulator.log').open('w')
proc=subprocess.Popen([str(exe),'--headless','--paused','--config',str(config),'--api-port',str(port),str(out/'game.uze')],cwd=out,env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy'),stdout=log,stderr=log)
api=CUzeBoxApi(port=port,timeout=30)
def cmd(s):
 r=api.command(s);assert r.get('ok'),(s,r);return r
def run(n):
 cmd(f'RUN_FRAMES {n}');return api.wait_run_complete(30)
def probe(path):
 r=json.loads(subprocess.check_output(['ffprobe','-v','error','-count_frames','-show_streams','-of','json',str(path)]))
 v=next(s for s in r['streams'] if s['codec_type']=='video');a=next(s for s in r['streams'] if s['codec_type']=='audio')
 assert int(v['nb_read_frames'])==60,v
 assert abs(float(v['duration'])-1)<.02 and abs(float(a['duration'])-1)<.1,(v,a)
 assert a['sample_rate']=='48000',a
 hashes=[]
 for stream,args in [('video',['-map','0:v:0','-f','rawvideo','-pix_fmt','rgb24']),('audio',['-map','0:a:0','-f','s16le'])]:
  data=subprocess.check_output(['ffmpeg','-v','error','-i',str(path),*args,'-'])
  hashes.append(hashlib.sha256(data).hexdigest())
 return dict(frames=60,video_seconds=float(v['duration']),audio_seconds=float(a['duration']),decoded_hashes=hashes)
report={}
try:
 api.wait_ready(30);run(240);cmd('SAVESTATE SAVE 0')
 for bad in ('0','101','25junk','-1'):
  assert not api.command('EMU_SET emulation_speed '+bad).get('ok')
 expected=None
 for pct in (100,75,50,25):
  cmd('SAVESTATE LOAD 0');cmd(f'EMU_SET emulation_speed {pct}')
  state=cmd('EMU_STATUS');assert state['emulation_speed']==state['effective_emulation_speed']==pct
  # Pausing never advances guest time. F10/API step must still advance once.
  before=cmd('GET_STATE')['frame'];time.sleep(.12);assert cmd('GET_STATE')['frame']==before
  cmd('STEP_FRAME');api.wait_run_complete(5);assert cmd('GET_STATE')['frame']==before+1
  cmd('SAVESTATE LOAD 0')
  path=out/f'speed{pct}.MP4'
  cmd('EMU_SET video_dump_file '+str(path));cmd('EMU_SET video_dump_autoinc 0');cmd('EMU_SET video_dump_reset_first 0')
  if pct==25:cmd('INPUT_MOVIE RECORD HERE '+str(out/'slow.cic'))
  cmd('EMU_SET video_dump_active 1');start=time.monotonic();run(60);elapsed=time.monotonic()-start
  regs=cmd('READ_REGS')
  if expected is None:expected=regs
  else:assert regs==expected,('CPU state changed with speed',pct)
  cmd('EMU_SET video_dump_active 0')
  if pct==25:cmd('INPUT_MOVIE STOP')
  assert .8*100/pct<elapsed<1.35*100/pct,(pct,elapsed)
  clip=probe(path);report[str(pct)]=dict(wall_seconds=elapsed,**clip)
  assert clip['decoded_hashes']==report['100']['decoded_hashes'],('A/V changed with speed',pct)
 # Preference remains slow, but replay runs at normal speed and reproduces CPU.
 cmd('INPUT_MOVIE PLAY '+str(out/'slow.cic'))
 assert cmd('EMU_STATUS')['effective_emulation_speed']==100
 start=time.monotonic();cmd('RUN_FRAMES 1000')
 deadline=start+10
 while cmd('INPUT_MOVIE STATUS')['active']:
  assert time.monotonic()<deadline;time.sleep(.01)
 assert cmd('READ_REGS')==expected
 assert cmd('GET_STATE')['paused'] and cmd('GET_STATE')['run_frames_remaining']==0
 assert cmd('EMU_STATUS')['emulation_speed']==cmd('EMU_STATUS')['effective_emulation_speed']==25
 report['replay_wall_seconds']=time.monotonic()-start
 cmd('CONFIG SAVE');assert 'EmulationSpeed=25' in config.read_text()
 cmd('EMU_SET emulation_speed 100');cmd('CONFIG RELOAD');assert cmd('EMU_STATUS')['emulation_speed']==25
 cmd('QUIT');assert proc.wait(timeout=10)==0
 (out/'result.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report,indent=2))
finally:
 api.close()
 if proc.poll() is None:proc.terminate();proc.wait(timeout=10)
 log.close()
