#!/usr/bin/env python3
"""Actual AVR DAC-rate markers through frame collection and host output.

Synthetic cartridges only; no network, devices, game assets or certificates.
Requires avr-gcc/avr-objcopy and a headless API-enabled emulator.
"""
import argparse,json,os,socket,struct,subprocess,tempfile,time,zlib
from pathlib import Path
from cuzebox_api import CUzeBoxApi


def build(work,rate,hint=True):
    slots=[1820] if rate==1 else [910,910] if rate==2 else [606,607,607]
    code=['#include <avr/io.h>', '.text', '.global _start', '_start:',
          'ldi r16,1', 'sts _SFR_MEM_ADDR(TCCR2B),r16',
          'out _SFR_IO_ADDR(DDRB),r16', 'ldi r18,19']
    if hint:
        v=0x86|(rate<<8)
        code += ['rjmp 1f',f'.word 0x4355,0x4848,{v},{v^65535}','1:']
    code+=['loop:']
    for i,cycles in enumerate(slots):
        code += ['cbi _SFR_IO_ADDR(PORTB),0' if i==0 else 'nop\nnop',
                 'subi r18,183','sts _SFR_MEM_ADDR(OCR2A),r18']
        used=5
        if i==0:
            code+=['.rept 61','nop','.endr','sbi _SFR_IO_ADDR(PORTB),0'];used=68
        code += [f'.rept {cycles-used-(2 if i==rate-1 else 0)}','nop','.endr']
    code+=['rjmp loop']
    (work/'dac.S').write_text('\n'.join(code)+'\n')
    subprocess.run(['avr-gcc','-mmcu=atmega644','-nostdlib','-Wl,-e,_start',str(work/'dac.S'),'-o',str(work/'dac.elf')],check=True)
    subprocess.run(['avr-objcopy','-O','binary',str(work/'dac.elf'),str(work/'dac.bin')],check=True)
    data=(work/'dac.bin').read_bytes();header=bytearray(512)
    header[:7]=b'UZEBOX\x01';struct.pack_into('<I',header,8,len(data));struct.pack_into('<I',header,334,zlib.crc32(data))
    rom=work/'dac.uze';rom.write_bytes(header+data);return rom


def run(exe,work,rom,frames=12):
    cfg=work/'config.cfg';cfg.write_text('ResidentBootloader=0\nSerialRoute="0"\nEspEmulationModel="0"\n')
    with socket.socket() as s:s.bind(('127.0.0.1',0));port=s.getsockname()[1]
    with (work/'emulator.log').open('w') as log:
        proc=subprocess.Popen([str(exe),'--headless','--unthrottled','--paused','--config',str(cfg),'--api-port',str(port),str(rom)],cwd=work,stdout=log,stderr=log,env=dict(os.environ,SDL_VIDEODRIVER='dummy',SDL_AUDIODRIVER='dummy'))
        api=CUzeBoxApi(port=port)
        try:
            api.wait_ready(20)
            api.command('RUN_FRAMES 3');api.wait_run_complete(20)
            api.command('AUDIO_SCOPE ENABLE');api.command('AUDIO_SCOPE CLEAR')
            start=time.monotonic();api.command(f'RUN_FRAMES {frames}');api.wait_run_complete(30);elapsed=time.monotonic()-start
            return dict(status=api.command('AUDIO_SCOPE STATUS'),source=api.command('AUDIO_SCOPE SOURCE 1024'),elapsed=elapsed)
        finally:
            try:api.command('QUIT')
            except Exception:pass
            api.close()
            try:proc.wait(5)
            except subprocess.TimeoutExpired:proc.kill();proc.wait()


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('emulator',type=Path)
    p.add_argument('--output',type=Path);a=p.parse_args();results={}
    with tempfile.TemporaryDirectory(prefix='audio-rate-avr-') as temp:
        for rate in (1,2,3):
            work=Path(temp)/str(rate);work.mkdir();rom=build(work,rate)
            result=run(a.emulator.resolve(),work,rom);data=result['source']['samples'][-500:]
            assert result['status']['source_rate']==15734*rate,result
            assert len(data)==500
            assert all((b-x)&255==73 for x,b in zip(data,data[1:])),(rate,data[:30])
            assert 8500<result['status']['output_frames_total']<11000,result['status']
            results[str(rate)]=dict(source_rate=result['status']['source_rate'],output_frames=result['status']['output_frames_total'],samples_verified=len(data))
            print('PASS: actual AVR',rate,'samples/line; every DAC update preserved through frame/audio output')
    if a.output:a.output.write_text(json.dumps(results,indent=2)+'\n')

if __name__=='__main__':main()
