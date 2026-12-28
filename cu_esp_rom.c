#include "cu_esp_rom.h"
#ifdef ENABLE_ESP_ROM
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#define CAPACITY (4u*1024u*1024u)
#define PACKET 1024u
static uint8 *flash;
static char path[1024]="esp-flash.bin";
/* 0: configured profile, 1: incomplete, 2: supported image, 3: unsupported. */
static unsigned image_state,mode,loaded;
static unsigned reboot_pending;
static uint8 packet[PACKET+24];
static unsigned used,started,escaped,discard;
static uint32 address,blocks,sequence,block_size,registers[17];
static uint32 sys_offset,sys_length,sys_pos;
/* esptool flasher stub (ESP8266), loaded by MEM_BEGIN/MEM_DATA/MEM_END. */
static unsigned stub,stub_loading,reading;
static uint32 read_offset,read_length,read_packet,read_inflight,read_sent,read_acked;
/* Stub writes: FLASH_BEGIN only records the range; FLASH_DATA erases each
 * sector as the data reaches it and writes in order, ignoring sequence. */
static unsigned writing;
static uint32 write_next,write_left,erase_next,erase_left;
static uint8 write_error;
static unsigned identify(void);

static uint32 get32(const uint8 *p){return (uint32)p[0]|((uint32)p[1]<<8)|((uint32)p[2]<<16)|((uint32)p[3]<<24);}
static void put32(uint8 *p,uint32 v){for(unsigned i=0;i<4;i++){p[i]=(uint8)v;v>>=8;}}
static int load(void){
 if(loaded)return flash!=NULL;
 loaded=1;flash=malloc(CAPACITY);if(!flash)return 0;
 memset(flash,255,CAPACITY);
 FILE *f=fopen(path,"rb");if(!f){if(errno!=ENOENT)image_state=1;return 1;}
 uint8 h[16];image_state=1;
 if(fread(h,1,16,f)==16&&!memcmp(h,"CUEROM01",8)&&get32(h+8)==CAPACITY&&h[12]<=3&&
    fread(flash,1,CAPACITY,f)==CAPACITY&&fgetc(f)==EOF)image_state=h[12];
 fclose(f);if(image_state==2&&identify()!=2)image_state=1;return 1;
}
static int save(uint32 offset,uint32 length){
 uint8 h[16]={0};memcpy(h,"CUEROM01",8);put32(h+8,CAPACITY);h[12]=(uint8)image_state;
 FILE *f=fopen(path,"r+b");
 if(f){
  if(fseek(f,0,SEEK_END)||ftell(f)!=(long)(16+CAPACITY)){fclose(f);f=NULL;}
  else rewind(f);
 }
 if(!f){f=fopen(path,"wb");offset=0;length=CAPACITY;}
 if(!f)return 0;
 int ok=fwrite(h,1,16,f)==16&&fseek(f,16+(long)offset,SEEK_SET)==0&&fwrite(flash+offset,1,length,f)==length;
 if(fclose(f))ok=0;
 return ok;
}
void cu_esp_rom_set_path(const char *config){
 free(flash);flash=NULL;loaded=image_state=mode=0;sys_length=reboot_pending=0;
 if(config&&*config){
  if(snprintf(path,sizeof(path),"%s.esp-flash.bin",config)>=(int)sizeof(path))path[0]=0;
 }else strcpy(path,"esp-flash.bin");
}
/* ESP8266 image checksum covers segment data, with a 16-byte aligned trailer. */
static int image_ok(uint32 offset){
 if(offset>CAPACITY-8||flash[offset]!=0xe9||!flash[offset+1]||flash[offset+1]>16)return 0;
 unsigned segments=flash[offset+1];uint32 pos=offset+8;uint8 checksum=0xef;
 for(unsigned i=0;i<segments;i++){
  if(pos>CAPACITY-8)return 0;
  uint32 n=get32(flash+pos+4);pos+=8;if(n>CAPACITY-pos)return 0;
  while(n--)checksum^=flash[pos++];
 }
 pos|=15u;return pos<CAPACITY&&flash[pos]==checksum;
}
static unsigned identify(void){
 if(!image_ok(0)||!image_ok(0x10000))return 1;
 static const char marker[]="+UZFW:4,1";
 for(uint32 i=0x10000;i<0xe0000-sizeof(marker);i++)
  if(!memcmp(flash+i,marker,sizeof(marker)-1))return 2;
 return 3;
}
int cu_esp_rom_reset(int gpio0_low){
 sys_length=reboot_pending=0;
 used=started=escaped=discard=0;blocks=sequence=0;memset(registers,0,sizeof(registers));
 stub=stub_loading=reading=writing=0;
 if(!load()){image_state=1;mode=0;return 1;}
 mode=gpio0_low!=0;return mode?4:(int)image_state;
}
int cu_esp_rom_active(void){return mode!=0;}
int cu_esp_rom_blocked(void){return mode||image_state==1||image_state==3;}
int cu_esp_rom_reboot_pending(void){return reboot_pending!=0;}
int cu_esp_rom_partition(const char *name,uint32 *offset,uint32 *size){
 if(!load()||strlen(name)>16)return 0;
 for(uint32 table=0xe0000;table<=0xf0000;table+=0x10000){
  for(uint32 pos=table;pos<table+3072;pos+=32){
   const uint8 *p=flash+pos;
   if(p[0]!=0xaa||p[1]!=0x50)break;
   if(!strncmp((const char*)p+12,name,16)){
    *offset=get32(p+4);*size=get32(p+8);
    return *offset<CAPACITY&&*size<=CAPACITY-*offset;
   }
  }
 }
 if(!image_state){ /* Built-in firmware profile has the default PKI layout. */
  static const char *names[]={"client_cert","client_key","client_ca"};
  for(unsigned i=0;i<3;i++)if(!strcmp(name,names[i])){*offset=0xf8000+i*8192;*size=8192;return 1;}
 }
 return 0;
}
const uint8 *cu_esp_rom_read(uint32 offset,uint32 size){
 return load()&&offset<CAPACITY&&size<=CAPACITY-offset?flash+offset:NULL;
}
int cu_esp_rom_erase(uint32 offset,uint32 size){
 if(!load()||offset%4096||size%4096||offset>=CAPACITY||size>CAPACITY-offset)return 0;
 memset(flash+offset,255,size);return save(offset,size);
}
int cu_esp_rom_write_begin(uint32 offset,uint32 size){
 if(!load()||!size||offset>=CAPACITY||size>CAPACITY-offset)return 0;
 sys_offset=offset;sys_length=size;sys_pos=0;return 1;
}
int cu_esp_rom_write_byte(uint8 byte){
 if(!sys_length)return 0;
 flash[sys_offset+sys_pos++]&=byte;
 if(sys_pos==sys_length){
  int ok=save(sys_offset,sys_length);sys_length=0;
  const char *text=ok?"\r\nOK\r\n":"\r\nERROR\r\n";
  cu_esp_rom_output((const uint8*)text,(unsigned)strlen(text));
 }
 return 1;
}
int cu_esp_rom_program(uint32 offset,const uint8 *data,uint32 size){
 if(!load()||!data||offset>=CAPACITY||size>CAPACITY-offset)return 0;
 if(!size)return 1;
 for(uint32 i=0;i<size;i++)flash[offset+i]&=data[i];
 return save(offset,size);
}
const uint8 *cu_esp_rom_pki(const char *name,unsigned slot,unsigned *size){
 uint32 offset,length;if(!cu_esp_rom_partition(name,&offset,&length)||length<8)return NULL;
 const uint8 *p=flash+offset;
 if(p[0]!=0xf1||p[1]!=0xf1)return NULL;
 unsigned count=p[2]|p[3]<<8;uint32 total=get32(p+4);
 if(total>length-8||count>8)return NULL;
 uint32 pos=8,end=8+total;
 for(unsigned i=0;i<count;i++){
  if(end-pos<4)return NULL;
  unsigned n=p[pos+2]|p[pos+3]<<8;unsigned record=p[pos+1];pos+=4;
  uint32 padded=(n+3u)&~3u;if(!n||padded>end-pos)return NULL;
  if(record==slot){*size=n;return p+pos;}
  pos+=padded;
 }
 return NULL;
}
static void slip_frame(const uint8 *p,unsigned n){
 uint8 out[2*PACKET+2];unsigned k=0;out[k++]=0xc0;
 for(unsigned i=0;i<n;i++){
  if(p[i]==0xc0||p[i]==0xdb){out[k++]=0xdb;out[k++]=p[i]==0xc0?0xdc:0xdd;}
  else out[k++]=p[i];
 }
 out[k++]=0xc0;cu_esp_rom_output(out,k);
}
/* RFC 1321 MD5, for the stub's SPI_FLASH_MD5 and READ_FLASH digests. */
static void md5(const uint8 *msg,uint32 len,uint8 digest[16]){
 static const uint32 K[64]={
  0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
  0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,0x6b901122,0xfd987193,0xa679438e,0x49b40821,
  0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
  0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
  0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
  0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
  0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
  0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391};
 static const uint8 R[16]={7,12,17,22,5,9,14,20,4,11,16,23,6,10,15,21};
 uint32 h[4]={0x67452301,0xefcdab89,0x98badcfe,0x10325476};
 uint64_t total=(uint64_t)len*8u;uint32 pos=0;int done=0,padded=0;
 while(!done){
  uint8 block[64];uint32 n=len-pos>64?64:len-pos;
  memcpy(block,msg+pos,n);pos+=n;
  if(n<64){
   if(!padded){block[n++]=0x80;padded=1;}
   if(n>56){memset(block+n,0,64-n);n=64;}
   else{memset(block+n,0,56-n);for(unsigned i=0;i<8;i++)block[56+i]=(uint8)(total>>(8*i));done=1;}
  }
  uint32 a=h[0],b=h[1],c=h[2],d=h[3];
  for(unsigned i=0;i<64;i++){
   uint32 f;unsigned g;
   if(i<16){f=(b&c)|(~b&d);g=i;}
   else if(i<32){f=(d&b)|(~d&c);g=(5*i+1)&15;}
   else if(i<48){f=b^c^d;g=(3*i+5)&15;}
   else{f=c^(b|~d);g=(7*i)&15;}
   uint32 t=d;d=c;c=b;
   uint32 x=a+f+K[i]+get32(block+4*g);unsigned r=R[(i>>4)*4+(i&3)];
   b=b+((x<<r)|(x>>(32-r)));a=t;
  }
  h[0]+=a;h[1]+=b;h[2]+=c;h[3]+=d;
 }
 for(unsigned i=0;i<4;i++)put32(digest+4*i,h[i]);
}
/* Stub responses: header, optional data, then two status bytes. */
static void stub_reply(uint8 op,const uint8 *data,unsigned n,uint8 error){
 uint8 p[8+64+2]={1,op,(uint8)(n+2),0,0,0,0,0};
 if(n)memcpy(p+8,data,n);
 p[8+n]=error!=0;p[9+n]=error;slip_frame(p,10+n);
}
/* READ_FLASH: keep at most read_inflight bytes unacknowledged. */
static void read_pump(void){
 while(read_sent<read_length&&read_sent-read_acked<read_inflight){
  uint32 n=read_length-read_sent>read_packet?read_packet:read_length-read_sent;
  slip_frame(flash+read_offset+read_sent,n);read_sent+=n;
 }
 if(read_acked>=read_length){
  uint8 digest[16];md5(flash+read_offset,read_length,digest);slip_frame(digest,16);reading=0;
 }
}
static void reply(uint8 op,uint32 value,uint8 error){
 uint8 p[10]={1,op,2,0,0,0,0,0,0,0},out[22];unsigned n=0;
 put32(p+4,value);p[8]=error!=0;p[9]=error;out[n++]=0xc0;
 for(unsigned i=0;i<10;i++){
  if(p[i]==0xc0||p[i]==0xdb){out[n++]=0xdb;out[n++]=p[i]==0xc0?0xdc:0xdd;}
  else out[n++]=p[i];
 }
 out[n++]=0xc0;cu_esp_rom_output(out,n);
}
static void command(void){
 uint8 op=packet[1],error=0;uint32 value=0;unsigned n=used-8;uint8 *p=packet+8;
 if(packet[0]||n!=(unsigned)(packet[2]|packet[3]<<8)){reply(op,0,5);return;}
 if(stub){
  switch(op){
  case 0xd2: /* READ_FLASH offset,length,packet,inflight */
   if(n!=16){stub_reply(op,0,0,1);return;}
   read_offset=get32(p);read_length=get32(p+4);read_packet=get32(p+8);read_inflight=get32(p+12);
   if(!read_length||!read_packet||read_packet>PACKET||read_inflight<read_packet||
      read_offset>=CAPACITY||read_length>CAPACITY-read_offset){stub_reply(op,0,0,1);return;}
   stub_reply(op,0,0,0);read_sent=read_acked=0;reading=1;read_pump();return;
  case 0x13:{ /* SPI_FLASH_MD5 address,size: binary digest */
   if(n!=16){stub_reply(op,0,0,1);return;}
   uint32 a=get32(p),z=get32(p+4);uint8 digest[16];
   if(a>=CAPACITY||z>CAPACITY-a){stub_reply(op,0,0,1);return;}
   md5(flash+a,z,digest);stub_reply(op,digest,16,0);return;
  }
  case 0x0f: /* CHANGE_BAUDRATE new,old: ROM-mode UART follows the AVR. */
   stub_reply(op,0,0,n==8?0:1);return;
  case 2:{ /* FLASH_BEGIN size,blocks(ignored),0x4000,offset */
   if(n!=16){stub_reply(op,0,0,0xc0);return;}
   if(get32(p+8)!=0x4000){stub_reply(op,0,0,0xc2);return;}
   uint32 size=get32(p),offset=get32(p+12);
   if(offset>=CAPACITY||size>CAPACITY-offset){stub_reply(op,0,0,0xc4);return;}
   writing=1;write_next=offset;write_left=size;write_error=0;
   erase_next=offset/4096;erase_left=(offset%4096+size+4095)/4096;
   stub_reply(op,0,0,0);return;
  }
  case 3:{ /* FLASH_DATA: acknowledged before the write, which reports later */
   uint8 error=writing?write_error:0xc6,sum=0xef;
   if(writing){
    if(n<16||get32(p)!=n-16)error=0xc0;
    for(unsigned i=16;i<n;i++)sum^=p[i];
    if(sum!=packet[4])error=0xc1;
   }
   stub_reply(op,0,0,error);
   if(error)return;
   uint32 length=n-16>write_left?write_left:n-16,last=(write_next+length)/4096;
   if(!length)return;
   if(erase_left&&erase_next<=last){image_state=1;if(!save(0,0))write_error=0xc4;}
   while(erase_left&&erase_next<=last){
    memset(flash+erase_next*4096,255,4096);
    if(!save(erase_next*4096,4096))write_error=0xc4;
    erase_next++;erase_left--;
   }
   memcpy(flash+write_next,p+16,length);
   if(!save(write_next,length))write_error=0xc4;
   write_next+=length;write_left-=length;
   if(!write_left){image_state=identify();if(!save(0,0)){image_state=1;write_error=0xc4;}}
   return;
  }
  case 4:{ /* FLASH_END flag: 0 reboots, 1 stays in the stub */
   if(n!=4){stub_reply(op,0,0,0xc0);return;}
   uint8 error=!writing?0xc6:write_left?0xc8:write_error;
   writing=0;stub_reply(op,0,0,error);
   if(!error&&!get32(p))reboot_pending=1;
   return;
  }
  case 0xd0: /* ERASE_FLASH */
  case 0xd1:{ /* ERASE_REGION addr,len: both 4 KiB aligned */
   uint32 a=0,z=CAPACITY;
   if(op==0xd1){
    if(n!=8){stub_reply(op,0,0,0xc0);return;}
    a=get32(p);z=get32(p+4);
    if(a%4096){stub_reply(op,0,0,0x32);return;}
    if(z%4096){stub_reply(op,0,0,0x33);return;}
    if(a>CAPACITY||z>CAPACITY-a){stub_reply(op,0,0,0xc4);return;}
   }else if(n){stub_reply(op,0,0,0xc0);return;}
   image_state=1;memset(flash+a,255,z);
   stub_reply(op,0,0,save(0,0)&&save(a,z)?0:0xc4);return;
  }
  case 9:
  case 10:break; /* READ_REG/WRITE_REG: as in ROM */
  default:stub_reply(op,0,0,0xc3);return;
  }
 }
 switch(op){
 case 8:
  if(n!=36||memcmp(p,"\x07\x07\x12\x20",4)){error=5;break;}
  for(unsigned i=4;i<36;i++)if(p[i]!=0x55)error=5;
  break;
 case 2:{
  if(n!=16){error=1;break;}
  uint32 count=get32(p+4),size=get32(p+8),offset=get32(p+12);
  if(!count&&!get32(p))break; /* Attach flash for RDID. */
  if(!count||size!=PACKET||offset%4096||offset>=CAPACITY||count>(CAPACITY-offset)/size){error=1;break;}
  address=offset;blocks=count;block_size=size;sequence=0;
  uint32 length=(count*size+4095u)&~4095u;
  if(length>CAPACITY-offset){blocks=0;error=1;break;}
  image_state=1;
  /* Mark incomplete before erasing so a host interruption cannot fake boot. */
  if(!save(0,0)){blocks=0;error=8;break;}
  memset(flash+offset,255,length);
  if(!save(offset,length)){blocks=0;error=8;}
  break;
 }
 case 3:{
  if(n!=16+PACKET||get32(p)!=PACKET||get32(p+8)||get32(p+12)){error=1;break;}
  uint32 seq=get32(p+4);uint8 sum=0xef;
  for(unsigned i=16;i<n;i++)sum^=p[i];
  if(sum!=packet[4]){error=7;break;}
  if(!blocks||seq>=blocks||seq>sequence){error=1;break;}
  uint32 offset=address+seq*block_size;
  if(seq<sequence){
   if(memcmp(flash+offset,p+16,PACKET))error=8;
   else if(sequence==blocks){image_state=identify();if(!save(0,0)){image_state=1;error=8;}}
   break;
  }
  memcpy(flash+offset,p+16,PACKET);
  if(!save(offset,PACKET)){error=8;break;}
  sequence++;
  if(sequence==blocks){image_state=identify();if(!save(0,0)){image_state=1;error=8;}}
  break;
 }
 case 4:
  /* ROM-only clients should reset the module after programming. */
  if(n!=4||sequence!=blocks||!blocks)error=1;
  else if(get32(p)==0)reboot_pending=1;
  else error=1;
  break;
 case 9:
 case 10:{
  if(n!=(op==9?16u:4u)){error=1;break;}
  uint32 reg=get32(p);
  if(op==10&&reg==0x40001000){value=0xfff0c101;break;}
  if(reg<0x60000200||reg>0x60000240||(reg&3)){error=1;break;}
  unsigned index=(reg-0x60000200)/4;
  if(op==9){uint32 mask=get32(p+8);registers[index]=(registers[index]&~mask)|(get32(p+4)&mask);
   if(index==0&&(registers[0]&(1u<<18))){
    if((registers[9]&255)==0x9f)registers[16]=0x1640ef; /* Winbond, 4 MiB */
    else if((registers[9]&255)==3){ /* READ: address MSB first in W0, 32 bits back */
     uint32 w=registers[16],a=((w&255)<<16)|(w&0xff00)|((w>>16)&255);
     registers[16]=a<=CAPACITY-4?get32(flash+a):0xffffffff;
    }
    registers[0]&=~(1u<<18);
   }
  }else value=registers[index];
  break;
 }
 case 5: /* MEM_BEGIN size,blocks,blocksize,offset */
  if(n!=16){error=1;break;}
  stub_loading=1;break;
 case 7: /* MEM_DATA: no Xtensa execution; the stub is modelled. */
  if(n<16||!stub_loading||get32(p)!=n-16){error=1;break;}
  break;
 case 6: /* MEM_END flag,entry: jump to the stub, which greets "OHAI". */
  if(n!=8||!stub_loading){error=1;break;}
  reply(op,0,0);stub=1;stub_loading=0;
  {static const uint8 ohai[4]={'O','H','A','I'};slip_frame(ohai,4);}
  return;
 default:error=1;break;
 }
 reply(op,value,error);
}
void cu_esp_rom_byte(uint8 b){
 if(!mode)return;
 if(b==0xc0){
  /* During READ_FLASH the host sends bare 4-byte acknowledgements. */
  if(started&&!discard&&!escaped&&reading&&used==4){read_acked=get32(packet);read_pump();}
  else if(started&&!discard&&!escaped&&used>=8)command();
  started=1;used=escaped=discard=0;return;
 }
 if(!started||discard)return;
 if(escaped){
  if(b==0xdc)b=0xc0;else if(b==0xdd)b=0xdb;else{discard=1;return;}
  escaped=0;
 }else if(b==0xdb){escaped=1;return;}
 if(used==sizeof(packet)){discard=1;return;}
 packet[used++]=b;
}
#endif
