#include "un_boot_pace.h"

enum { LENGTH_LO, LENGTH_HI, OPCODE, PAYLOAD, CRC_LO, CRC_HI };

void un_boot_pace_init(UnBootPace *p)
{
    p->remaining = 0;
    p->state = LENGTH_LO;
    p->failed = 0;
}

int un_boot_pace_feed(UnBootPace *p, const UnBootPaceIO *io,
                      const uint8_t *data, size_t size)
{
    if(p->failed) return 0;
    while(size){
        size_t n = 1;
        unsigned pause = UN_BOOT_CONTROL_US;
        if(p->state == PAYLOAD){
            n = size < p->remaining ? size : p->remaining;
            p->remaining -= (uint16_t)n;
            pause = 0;
            if(!p->remaining){
                p->state = CRC_LO;
                pause = UN_BOOT_CONTROL_US;
            }
        }else{
            switch(p->state){
            case LENGTH_LO: p->remaining = *data; p->state = LENGTH_HI; break;
            case LENGTH_HI: p->remaining |= (uint16_t)*data << 8; p->state = OPCODE; break;
            case OPCODE:
                p->state = p->remaining ? PAYLOAD : CRC_LO;
                pause = UN_BOOT_HEADER_US;
                break;
            case CRC_LO: p->state = CRC_HI; break;
            case CRC_HI: p->state = LENGTH_LO; break;
            default: p->failed = 1; return 0;
            }
        }
        if(!io->write(io->context, data, n) || (pause && !io->drain(io->context))){
            p->failed = 1;
            return 0;
        }
        if(pause) io->delay(io->context, pause);
        data += n;
        size -= n;
    }
    return 1;
}
