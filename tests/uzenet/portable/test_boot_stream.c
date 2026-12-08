#include "un_boot_stream.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t data[66000];
    unsigned count, capacity, budget;
    int fault;
} Sink;
static Sink uart, tcp;
static uint8_t wire[65545];
static unsigned cases;

static int emit(void *context,const uint8_t *data,size_t size)
{
    Sink *o=context;
    if(o->fault)return o->fault;
    if(size>o->capacity)size=o->capacity;
    if(size>o->budget)size=o->budget;
    assert(o->count+size<=sizeof(o->data));
    memcpy(o->data+o->count,data,size);
    o->count+=(unsigned)size;
    o->budget-=(unsigned)size;
    return (int)size;
}

static void reset(UnBootStream *s)
{
    un_boot_stream_init(s);
    memset(&uart,0,sizeof(uart));memset(&tcp,0,sizeof(tcp));
    uart.capacity=tcp.capacity=66000;
    uart.budget=tcp.budget=66000;
}

static void avr(UnBootStream *s,uint8_t b)
{
    /* Every forward byte is retried once after local network backpressure. */
    if(s->state==UB_REPLY || s->state==UB_REPLY_BODY){
        UnBootStream before=*s;
        tcp.budget=0;
        assert(un_boot_stream_avr(s,b,emit,&tcp)==0);
        assert(!memcmp(&before,s,sizeof(*s)));
    }
    tcp.budget=66000;
    assert(un_boot_stream_avr(s,b,emit,&tcp)==1);
}

static void reply(UnBootStream *s,uint8_t opcode)
{
    unsigned start=tcp.count;
    avr(s,6);
    unsigned n=opcode=='R'?514:2;
    for(unsigned i=0;i<n;++i){
        /* Explicitly exercise grants/NAKs as ordinary data, and '+' in
         * the last checksum byte, whose padding must finish the response. */
        uint8_t b=i==n-1?'+':i==0?0x11:i==1?0x15:(uint8_t)i;
        avr(s,b);
        if(b=='+'){
            assert(s->state==UB_REPLY_BODY);
            avr(s,0);
        }
    }
    assert(tcp.data[start]==6 && tcp.data[start+1]==0x11);
    assert(tcp.data[tcp.count-2]=='+' && tcp.data[tcp.count-1]==0);
}

static void transfer(unsigned length,uint8_t opcode,unsigned chunk,unsigned capacity)
{
    UnBootStream s;reset(&s);
    uart.capacity=capacity;
    wire[0]=length;wire[1]=length>>8;wire[2]=opcode;
    for(unsigned i=0;i<length;++i)wire[3+i]=(uint8_t)(i*37);
    wire[length+3]='+';wire[length+4]=0x11;
    memcpy(wire+length+5,"\0\0\x14\x55\xaa",5);
    unsigned size=length+10, fed=0;
    const unsigned ends[]={3,length+3,length+5};
    for(unsigned part=0;part<3;++part){
        if(part==1 && !length)continue;
        unsigned before=uart.count;
        /* Fill TCP storage before permitting any more UART bytes. */
        while(fed<size){
            unsigned n=size-fed;if(n>chunk)n=chunk;
            size_t accepted=un_boot_stream_feed(&s,wire+fed,n);
            fed+=(unsigned)accepted;
            if(!accepted)break;
        }
        assert(un_boot_stream_pump(&s,emit,&uart)==0 && uart.count==before);
        avr(&s,UN_BOOT_GO);
        uart.budget=0;
        assert(un_boot_stream_pump(&s,emit,&uart)==0);
        while(uart.count<ends[part]){
            if(fed<size){
                unsigned n=size-fed;if(n>chunk)n=chunk;
                fed+=(unsigned)un_boot_stream_feed(&s,wire+fed,n);
            }
            uart.budget=17; /* Physical FIFO repeatedly becomes full. */
            assert(un_boot_stream_pump(&s,emit,&uart)>=0);
            assert(uart.count<=ends[part]);
        }
        assert(un_boot_stream_pump(&s,emit,&uart)==0);
    }
    assert(s.state==UB_REPLY && uart.count==length+5);
    assert(!memcmp(uart.data,wire,uart.count) && tcp.count==0);
    /* SD can hold the batch completion indefinitely within adapter timeout.
     * Queued TCP/progress bytes must never leak into UART while it writes. */
    for(unsigned busy=0;busy<1000;++busy){
        assert(un_boot_stream_pump(&s,emit,&uart)==0);
        assert(uart.count==length+5);
    }
    reply(&s,opcode);
    int terminal=opcode=='F'||opcode=='P'||opcode=='X';
    assert(s.state==(terminal?UB_DONE:UB_HEADER_WAIT));
    if(terminal){
        assert(un_boot_stream_avr(&s,UN_BOOT_GO,emit,&tcp)==-1);
        assert(un_boot_stream_feed(&s,wire,5)==0);
        assert(un_boot_stream_pump(&s,emit,&uart)==0);
    }else{
        /* Already queued progress waits through ACK and the next grant. */
        while(fed<size)fed+=(unsigned)un_boot_stream_feed(&s,wire+fed,size-fed);
        avr(&s,UN_BOOT_GO);uart.budget=66000;
        assert(un_boot_stream_pump(&s,emit,&uart)==3);
        assert(s.state==UB_CRC_WAIT);
        avr(&s,UN_BOOT_GO);
        assert(un_boot_stream_pump(&s,emit,&uart)==2);
        reply(&s,20);
        assert(s.state==UB_HEADER_WAIT && !s.count);
        assert(uart.count==size && !memcmp(uart.data,wire,size));
    }
    ++cases;
}

int main(void)
{
    const unsigned sizes[]={0,4,519,61440,65394,65535};
    const unsigned chunks[]={1,2,3,7,511,512,1460,65545};
    const unsigned capacities[]={1,54,128,512};
    for(unsigned i=0;i<sizeof(sizes)/sizeof(*sizes);++i)
    for(unsigned j=0;j<sizeof(chunks)/sizeof(*chunks);++j)
    for(unsigned k=0;k<sizeof(capacities)/sizeof(*capacities);++k)
        transfer(sizes[i],'W',chunks[j],capacities[k]);
    transfer(4,'R',1,1);transfer(512,'F',1460,128);
    transfer(4,'P',512,54);transfer(0,'X',3,1);
    UnBootStream s;
    for(unsigned state=UB_HEADER_WAIT;state<UB_DONE;++state){
        reset(&s);s.state=state;s.count=1;
        un_boot_stream_abort(&s);
        assert(s.state==UB_FAILED && !s.count);
        assert(un_boot_stream_feed(&s,wire,5)==0);
        assert(un_boot_stream_pump(&s,emit,&uart)==-1);
        assert(un_boot_stream_avr(&s,UN_BOOT_GO,emit,&tcp)==-1);
        ++cases;
    }
    for(unsigned state=UB_HEADER_WAIT;state<=UB_REPLY;++state){
        reset(&s);s.state=state;s.count=1;
        tcp.budget=0;
        assert(un_boot_stream_avr(&s,0x15,emit,&tcp)==0 && s.state==state);
        tcp.budget=1;
        assert(un_boot_stream_avr(&s,0x15,emit,&tcp)==-1);
        assert(s.state==UB_FAILED && !s.count && tcp.count==1 && tcp.data[0]==0x15);
        ++cases;
    }
    reset(&s);avr(&s,UN_BOOT_GO);
    assert(un_boot_stream_avr(&s,UN_BOOT_GO,emit,&tcp)==-1);++cases;
    reset(&s);s.state=UB_REPLY_BODY;s.quote=1;s.reply_left=1;
    assert(un_boot_stream_avr(&s,1,emit,&tcp)==-1 && !tcp.count);++cases;
    for(int failure=-1;failure<=4;failure+=5){
        reset(&s);un_boot_stream_feed(&s,wire,5);avr(&s,UN_BOOT_GO);
        uart.fault=failure;
        assert(un_boot_stream_pump(&s,emit,&uart)==-1 && s.state==UB_FAILED);++cases;
        reset(&s);s.state=UB_REPLY;tcp.fault=failure;
        assert(un_boot_stream_avr(&s,6,emit,&tcp)==-1 && s.state==UB_FAILED);++cases;
    }
    printf("Boot grants: %u fragmentation/budget/reply/backpressure/failure cases passed\n",cases);
    return 0;
}
