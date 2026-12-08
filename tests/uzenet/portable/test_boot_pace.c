#include "un_boot_pace.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* UART queue at 4 us/byte. Enqueueing returns before the UART finishes, so a
 * missing drain or a delay measured from enqueue time makes these checks fail.
 */
static uint8_t output[65560];
static unsigned ends[65560], count, now, wire_end, writes, drains;
static unsigned fail_write, fail_drain;
static int emit(void *unused, const uint8_t *data, size_t size)
{
    (void)unused;
    if(++writes == fail_write) return 0;
    while(size--){
        if(wire_end < now) wire_end = now;
        wire_end += 4;
        assert(count < sizeof(output));
        ends[count] = wire_end;
        output[count++] = *data++;
    }
    return 1;
}
static int drain(void *unused)
{
    (void)unused;
    if(++drains == fail_drain) return 0;
    now = wire_end;
    return 1;
}
static void delay(void *unused, unsigned us) { (void)unused; now += us; }
static const UnBootPaceIO io = {0, emit, drain, delay};
static void reset(void)
{
    count=now=wire_end=writes=drains=fail_write=fail_drain=0;
}
static void verify(const uint8_t *data, unsigned size)
{
    assert(count == size && !memcmp(output,data,size));
    unsigned pos=0;
    while(pos<size){
        unsigned n=data[pos] | (unsigned)data[pos+1]<<8;
        assert(ends[pos+1]-ends[pos] >= 84);
        assert(ends[pos+2]-ends[pos+1] >= 84);
        assert(ends[pos+3]-ends[pos+2] >= 1004);
        for(unsigned i=1;i<n;++i) assert(ends[pos+3+i]-ends[pos+2+i] == 4);
        if(n) assert(ends[pos+3+n]-ends[pos+2+n] >= 84);
        assert(ends[pos+4+n]-ends[pos+3+n] >= 84);
        pos += n+5;
        if(pos<size) assert(ends[pos]-ends[pos-1] >= 84);
    }
    assert(pos == size);
}
int main(void)
{
    static uint8_t data[65545];
    unsigned tested=0;
    for(unsigned length=0;length<=65535;length=length==0?4:length==4?518:length==518?61440:length==61440?65535:65536){
        data[0]=length; data[1]=length>>8; data[2]='W';
        for(unsigned i=0;i<length;++i)data[3+i]=(uint8_t)(i*37);
        data[3+length]=0x1b;data[4+length]=0x2b;
        memcpy(data+5+length,"\0\0\x14\x55\xAA",5);
        unsigned size=length+10;
        const unsigned chunks[]={1,2,3,5,32,1460,4000,65545};
        for(unsigned k=0;k<sizeof(chunks)/sizeof(chunks[0]);++k){
            UnBootPace p;un_boot_pace_init(&p);reset();
            for(unsigned offset=0;offset<size;){
                unsigned n=size-offset;if(n>chunks[k])n=chunks[k];
                assert(un_boot_pace_feed(&p,&io,data+offset,n));offset+=n;
            }
            assert(p.state==0 && !p.failed);
            verify(data,size);++tested;
        }
    }
    const uint8_t small[]={4,0,'F',1,2,3,4,0x2b,0x1b,0,0,'X',0,0};
    for(unsigned split=0;split<=sizeof(small);++split){
        UnBootPace p;un_boot_pace_init(&p);reset();
        assert(un_boot_pace_feed(&p,&io,small,split));
        now += 10000; /* TCP jitter must add a pause, never a catch-up burst. */
        assert(un_boot_pace_feed(&p,&io,small+split,sizeof(small)-split));
        assert(count==sizeof(small) && !memcmp(output,small,sizeof(small)));
        ++tested;
    }
    for(unsigned kind=0;kind<2;++kind)for(unsigned fault=1;fault<=6;++fault){
        UnBootPace p;un_boot_pace_init(&p);reset();
        if(kind)fail_drain=fault;else fail_write=fault;
        assert(!un_boot_pace_feed(&p,&io,small,sizeof(small)));
        unsigned before=count;
        assert(!un_boot_pace_feed(&p,&io,small,sizeof(small)) && count==before && p.failed);
        ++tested;
    }
    printf("Boot UART pacing: %u coalescing/fragmentation/length/jitter/failure cases passed\n",tested);
    return 0;
}
