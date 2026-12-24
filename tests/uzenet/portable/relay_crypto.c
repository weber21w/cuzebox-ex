#include "un_relay.h"
#include <openssl/hmac.h>
#include <string.h>
int ur_mac(const uint8_t key[32],uint8_t domain,const uint8_t *body,size_t bytes,uint8_t tag[16]) {
    uint8_t input[UV3_PACKET_MAX+1],output[32];unsigned n=0;
    if(bytes+1>sizeof(input))return 0;
    input[0]=domain;memcpy(input+1,body,bytes);
    if(!HMAC(EVP_sha256(),key,32,input,bytes+1,output,&n) || n!=32)return 0;
    memcpy(tag,output,16);return 1;
}
