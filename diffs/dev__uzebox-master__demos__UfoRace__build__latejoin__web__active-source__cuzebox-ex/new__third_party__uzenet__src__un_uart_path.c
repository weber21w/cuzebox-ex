#include "un_uart_path.h"
#include <string.h>
static unsigned ack_be16(const uint8_t *p){return (unsigned)p[0]*256u+p[1];}
int unut_ack_tcp(const void *data,size_t available,size_t total,uint32_t *ack){
 const uint8_t *p=data;if(available<20||total<20||ack_be16(p)!=18081||!(p[13]&16))return 0;
 unsigned h=(unsigned)(p[12]>>4)*4u;if(h<20||h>total)return 0;
 *ack=((uint32_t)ack_be16(p+8)<<16)|ack_be16(p+10);return 1;
}
int unut_ack_ethernet(const void *data,size_t length,uint32_t *ack){
 const uint8_t *p=data;if(length<34||ack_be16(p+12)!=0x800||(p[14]>>4)!=4)return 0;
 unsigned h=(unsigned)(p[14]&15)*4u,total=ack_be16(p+16);
 if(h<20||total<h||total>length-14||p[23]!=6||(ack_be16(p+20)&0x3fff))return 0;
 return unut_ack_tcp(p+14+h,total-h,total-h,ack);
}
static uint32_t crc_byte(uint32_t c,uint8_t b){c^=b;for(unsigned i=0;i<8;i++)c=(c>>1)^((c&1u)?UINT32_C(0xedb88320):0);return c;}
uint32_t unut_crc(const uint8_t *p,size_t n){uint32_t c=UINT32_MAX;while(n--)c=crc_byte(c,*p++);return ~c;}
void unut_init(UnUartStream *s){memset(s,0,sizeof(*s));s->first_bad=UINT32_MAX;}
static uint8_t expected(UnUartStream *s){
 unsigned at=s->at;uint8_t b;
 if(!at){s->rng=UINT32_C(0x1336597c)^(s->sequence*UINT32_C(0x9e3779b9))^UINT32_C(0xa1105678);if(!s->rng)s->rng=1;s->crc=UINT32_MAX;}
 if(at<12){static const uint8_t prefix[6]={'U','Z','U','1',1,0};if(at<6)b=prefix[at];else if(at<10)b=(uint8_t)(s->sequence>>(8u*(at-6u)));else b=at==10?0:2;}
 else if(at<524){uint32_t x=s->rng;x^=x<<13;x^=x>>17;x^=x<<5;s->rng=x;b=0x80u|(uint8_t)(x&0x7fu);}
 else b=(uint8_t)((~s->crc)>>(8u*(at-524u)));
 if(at<524)s->crc=crc_byte(s->crc,b);
 if(++s->at==528){s->at=0;s->sequence++;}
 return b;
}
void unut_generate(UnUartStream *s,uint8_t *out,size_t n){while(n--)*out++=expected(s);}
static void compare(UnUartStream *s,uint8_t b,uint32_t now){
 uint8_t want=expected(s);
 if(want!=b&&s->first_bad==UINT32_MAX){s->first_bad=s->bytes;s->bad_word=(uint32_t)want|((uint32_t)b<<8);s->bad_at=now;}
 s->bytes++;if(!s->at&&s->first_bad==UINT32_MAX)s->frames++;
}
void unut_feed(UnUartStream *s,const uint8_t *p,size_t n,uint32_t now){
 static const uint8_t first[12]={'U','Z','U','1',1,0,0,0,0,0,0,2};
 while(n--){uint8_t b=*p++;
  if(s->finished)continue;
  if(!s->armed){
   if(b==first[s->match])s->match++;else s->match=b==first[0]?1:0;
   if(s->match==sizeof(first)){s->armed=1;for(unsigned i=0;i<sizeof(first);i++)compare(s,first[i],now);}
   continue;
  }
  if(s->first_bad!=UINT32_MAX){s->bytes++;continue;}
  /* Delay four bytes at a frame boundary to recognize the final UZR1 record.
   * It is not upload data and must not create a false corruption event. */
  if(!s->at){
   s->prefix[s->prefix_n++]=b;
   if(s->prefix_n<4)continue;
   s->prefix_n=0;
   if(!memcmp(s->prefix,"UZR1",4)){s->finished=1;continue;}
   for(unsigned i=0;i<4;i++)compare(s,s->prefix[i],now);
  }else compare(s,b,now);
 }
}

/* Fixed headers only; available may exclude options/payload in chained pbufs. */
int unut_packet_tcp(const void *data,size_t available,size_t total,int receive,UnPacketHeader *out){
 const uint8_t *p=data;if(!p||available<20||total<20)return -1;
 if(ack_be16(p+(receive?0:2))!=18081)return 0;
 unsigned h=(unsigned)(p[12]>>4)*4u;if(h<20||h>total)return -1;
 out->seq=((uint32_t)ack_be16(p+4)<<16)|ack_be16(p+6);
 out->ack=((uint32_t)ack_be16(p+8)<<16)|ack_be16(p+10);
 out->length=total-h;out->flags=p[13];return 1;
}
int unut_packet_ethernet(const void *data,size_t available,size_t total,int receive,UnPacketHeader *out){
 const uint8_t *p=data;if(!p||available<14)return -1;
 if(ack_be16(p+12)!=0x800)return 0;
 if(available<34||(p[14]>>4)!=4)return -1;
 unsigned h=(p[14]&15)*4u,n=ack_be16(p+16);
 if(h<20||n<h||total<14||n>total-14||(ack_be16(p+20)&0x3fff))return -1;
 if(p[23]!=6)return 0;
 if(available<14+h)return -1;
 return unut_packet_tcp(p+14+h,available-14-h,n-h,receive,out);
}
