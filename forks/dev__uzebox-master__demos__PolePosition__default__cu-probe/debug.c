/* Headless CUzebox CPU/video check. Arguments: binary nm frames [play]. */
#include "cu_avr.h"
#include "cu_ctr.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned main_pc, step_pc, finish_pc, game_addr;
static unsigned started, steps, finished, min_sp=0x10ff;
static unsigned char shot[272][2032];
void pole_probe(unsigned pc, unsigned sp) {
    if(pc==main_pc) started=1;
    if(pc==step_pc) steps++;
    if(pc==finish_pc) finished++;
    if(started && sp<min_sp) min_sp=sp;
}
int main(int argc,char **argv) {
    if(argc<4) return 2;
    cu_state_cpu_t *cpu=cu_avr_get_state();
    memset(cpu->crom,255,sizeof(cpu->crom));
    FILE *f=fopen(argv[1],"rb"); if(!f) return 2;
    size_t size=fread(cpu->crom,1,sizeof(cpu->crom),f); fclose(f);
    if(!size) return 2;
    f=fopen(argv[2],"r"); if(!f) return 2;
    char line[256],name[160],type; unsigned address;
    while(fgets(line,sizeof(line),f)) if(sscanf(line,"%x %c %159s",&address,&type,name)==3) {
        if(!strcmp(name,"main")) main_pc=address;
        if(!strcmp(name,"RunGameFrame")) step_pc=address;
        if(!strcmp(name,"FinishFrame")) finish_pc=address;
        if(!strcmp(name,"game")) game_addr=address&4095;
    }
    fclose(f);
    cu_avr_autofuse(FALSE); cu_avr_reset(); cu_ctr_reset();
    unsigned frames=0, bad=0, syncerr=0, steady_syncerr=0, maxdev=0;
    while(frames<(unsigned)atoi(argv[3])) {
        unsigned r=cu_avr_run();
        if(r&CU_SYNCERR) {syncerr++; if(frames>2) steady_syncerr++;}
        const cu_row_t *row=cu_avr_get_row();
        if((r&CU_GET_ROW) && row->pno<272) memcpy(shot[row->pno],row->pixels,2032);
        if(!(r&CU_GET_FRAME)) continue;
        const cu_frameinfo_t *fi=cu_avr_get_frameinfo(); unsigned count=0;
        for(unsigned i=0;i<271;i++) {
            int a=fi->pulse[i].fall==CU_NOSYNC?0:(int)fi->pulse[i].fall;
            int b=fi->pulse[i].rise==CU_NOSYNC?0:(int)fi->pulse[i].rise;
            if(frames>2 && (a||b)) {count++; if((unsigned)abs(a)>maxdev)maxdev=abs(a); if((unsigned)abs(b)>maxdev)maxdev=abs(b);}
        }
        if(count) { bad++; if(bad<8) {printf("sync deviation frame=%u:",frames); for(unsigned i=0;i<271;i++) {int a=fi->pulse[i].fall==CU_NOSYNC?0:(int)fi->pulse[i].fall; int b=fi->pulse[i].rise==CU_NOSYNC?0:(int)fi->pulse[i].rise; if(a||b)printf(" p%u=%d/%d",i,a,b);} puts("");}}
        frames++;
        if(frames%10==0 && frames<100){
            printf("state f=%u ticks=%u gear=%02x input=%02x frame=%u speed=%u timer=%02x SRAM:",frames,steps,cpu->sram[game_addr+5],cpu->sram[game_addr+116],cpu->sram[game_addr+99],cpu->sram[game_addr+8],cpu->sram[game_addr+92]);
            for(unsigned k=0;k<8;k++)printf(" %02x",cpu->sram[game_addr+k]);puts("");
        }
        if(argc>4 && !strcmp(argv[4],"play")) cu_ctr_setsnes(0,started && steps<4?CU_CTR_SNES_M_B:CU_CTR_SNES_M_DOWN);
        if(frames%300==0) {
            printf("frame=%u steps=%u finished=%u speed=%u timer=%02x\n",frames,steps,finished,cpu->sram[(game_addr+8)&4095],cpu->sram[(game_addr+92)&4095]); fflush(stdout);
            char path[128];snprintf(path,sizeof(path),"default/cu-probe/frame-%u.rgb332",frames);
            f=fopen(path,"wb"); if(f){fwrite(shot,1,sizeof(shot),f);fclose(f);}
        }
    }
    printf("CUzebox frames=%u steps=%u finished=%u minSP=%04x bad_sync_frames=%u max_deviation=%u sync_errors=%u steady_sync_errors=%u\n",frames,steps,finished,min_sp,bad,maxdev,syncerr,steady_syncerr);
    return bad?1:0;
}
/* No keyboard/mouse expansion is attached in this controller-only test. */
uint8 cu_kbd_enabled;
auint cu_kbd_process(auint prev,auint curr){(void)prev;(void)curr;return 0;}
auint cu_kbd_get_enabled(void){return 0;}
auint cu_mouse_get_enabled(void){return 0;}
void cu_esp_uzebox_write(uint8 v,auint c){(void)v;(void)c;}
auint cu_esp_uzebox_read(auint c){(void)c;return 0;}
auint cu_esp_uzebox_read_ready(auint c){(void)c;return 0;}
auint cu_esp_uzebox_write_ready(auint c){(void)c;return 0x20;}
void cu_esp_uzebox_modify(auint p,auint v,auint c){(void)p;(void)v;(void)c;}
void cu_esp_reset_pin(uint8 s,auint c){(void)s;(void)c;}


