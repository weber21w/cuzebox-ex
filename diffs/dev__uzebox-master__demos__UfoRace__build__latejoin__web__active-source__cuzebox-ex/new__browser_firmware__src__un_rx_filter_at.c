/* The pinned ESP-AT core requires quotes for string parameters. Adapt only
 * complete AT+F=HEX command lines at its parser boundary, without rewriting
 * UART bytes, buffering partial lines or looking at transparent/binary data.
 * The pinned parser synchronously copies input into its own command record.
 * apply_overlay.py pins the exact core archive before enabling this shim. */
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if (defined(CONFIG_UN_ENABLE) && defined(CONFIG_IDF_TARGET_ESP8266)) || defined(UN_RX_FILTER_AT_HOST_TEST)
#include "un_rx_filter.h"
#include <string.h>
extern uint32_t __real_at_cmd_parse(const uint8_t *, uint32_t, void *);

uint32_t __wrap_at_cmd_parse(const uint8_t *line, uint32_t length, void *record)
{
    if(line && record && length>=6u && length<=12u &&
       (line[0]=='A' || line[0]=='a') && (line[1]=='T' || line[1]=='t') &&
       line[2]=='+' && (line[3]=='F' || line[3]=='f') && line[4]=='='){
        unsigned end=length;
        if(line[end-1u]==0)--end;
        if(end>=2u && line[end-2u]=='\r' && line[end-1u]=='\n')end-=2u;
        uint16_t value;
        if(end>=5u && un_rx_filter_parse_hex(line+5u,end-5u,&value)){
            uint8_t quoted[14];
            memcpy(quoted,line,5u);quoted[5]='"';
            memcpy(quoted+6u,line+5u,end-5u);quoted[end+1u]='"';
            memcpy(quoted+end+2u,line+end,length-end);
            return __real_at_cmd_parse(quoted,length+2u,record);
        }
    }
    return __real_at_cmd_parse(line,length,record);
}
#endif
