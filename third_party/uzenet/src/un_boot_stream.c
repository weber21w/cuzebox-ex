#include "un_boot_stream.h"
#include <string.h>

void un_boot_stream_init(UnBootStream *s)
{
    memset(s,0,sizeof(*s));
    s->state=UB_HEADER_WAIT;
}

void un_boot_stream_abort(UnBootStream *s)
{
    s->state=UB_FAILED;
    s->count=0;
}

static int fail(UnBootStream *s)
{
    un_boot_stream_abort(s);
    return -1;
}

static void finish_reply(UnBootStream *s)
{
    s->state=(s->opcode=='F' || s->opcode=='P' || s->opcode=='X')?UB_DONE:UB_HEADER_WAIT;
}

size_t un_boot_stream_feed(UnBootStream *s,const uint8_t *data,size_t size)
{
    if(s->state>=UB_DONE)return 0;
    size_t accepted=0;
    while(accepted<size && s->count<UN_BOOT_BUFFER){
        s->data[(s->head+s->count)%UN_BOOT_BUFFER]=data[accepted++];
        ++s->count;
    }
    return accepted;
}

int un_boot_stream_avr(UnBootStream *s,uint8_t b,UnBootWrite forward,void *context)
{
    if(s->state>=UB_DONE)return -1;
    if(s->state==UB_HEADER_WAIT || s->state==UB_PAYLOAD_WAIT || s->state==UB_CRC_WAIT){
        if(b==UN_BOOT_GO){
            if(s->state==UB_HEADER_WAIT){
                s->remaining=3;s->length=0;s->header_used=0;s->quote=0;
            }else s->remaining=s->state==UB_PAYLOAD_WAIT?s->length:2;
            ++s->state;
            return 1;
        }
        if(b!=0x15)return fail(s);
        int n=forward(context,&b,1);
        if(!n)return 0;
        return fail(s);
    }
    if(s->state==UB_HEADER || s->state==UB_PAYLOAD || s->state==UB_CRC){
        /* A NAK may interrupt an admitted payload. Everything else here,
         * including another grant, violates the current byte budget. */
        if(b!=0x15)return fail(s);
        int n=forward(context,&b,1);
        if(!n)return 0;
        return fail(s);
    }
    /* ACK response bodies can contain 0x11 or 0x15. Decode only enough
     * quoting to count their original bytes; forward the original wire. */
    if(s->quote && b!=0)return fail(s);
    if(s->state==UB_REPLY && b!=6 && b!=0x15)return fail(s);
    int n=forward(context,&b,1);
    if(!n)return 0;
    if(n!=1)return fail(s);
    if(s->quote){
        s->quote=0;
        if(!s->reply_left)finish_reply(s);
        return 1;
    }
    if(b=='+')s->quote=1;
    if(s->state==UB_REPLY){
        if(b==0x15)return fail(s);
        s->reply_left=s->opcode=='R'?514:2;
        s->state=UB_REPLY_BODY;
    }else if(!--s->reply_left){
        /* A final '+' still needs its padding zero before the next phase. */
        if(s->quote)return 1;
        finish_reply(s);
    }
    return 1;
}

int un_boot_stream_pump(UnBootStream *s,UnBootWrite write_uart,void *context)
{
    if(s->state==UB_FAILED)return -1;
    int total=0;
    while(s->count && (s->state==UB_HEADER || s->state==UB_PAYLOAD || s->state==UB_CRC)){
        size_t n=s->count;
        if(n>s->remaining)n=s->remaining;
        if(n>(size_t)(UN_BOOT_BUFFER-s->head))n=UN_BOOT_BUFFER-s->head;
        int accepted=write_uart(context,s->data+s->head,n);
        if(accepted<0 || (size_t)accepted>n)return fail(s);
        if(!accepted)break;
        if(s->state==UB_HEADER){
            for(int i=0;i<accepted;++i){
                uint8_t b=s->data[s->head+i];
                if(!s->header_used)s->length=b;
                else if(s->header_used==1)s->length|=(uint16_t)b<<8;
                else s->opcode=b;
                ++s->header_used;
            }
        }
        s->head=(s->head+(unsigned)accepted)%UN_BOOT_BUFFER;
        s->count-=(uint16_t)accepted;
        s->remaining-=(uint16_t)accepted;
        total+=accepted;
        if(!s->remaining){
            if(s->state==UB_HEADER)s->state=s->length?UB_PAYLOAD_WAIT:UB_CRC_WAIT;
            else s->state=s->state==UB_PAYLOAD?UB_CRC_WAIT:UB_REPLY;
        }
    }
    return total;
}
