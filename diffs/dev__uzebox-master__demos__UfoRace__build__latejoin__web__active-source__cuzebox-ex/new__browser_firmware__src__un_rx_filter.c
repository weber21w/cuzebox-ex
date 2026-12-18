#include "un_rx_filter.h"
#include <stddef.h>

static volatile uint32_t un_rx_filter_mask;
/* Hooks on other SDK tasks must see the requested policy during application,
 * including IPv6 output generated while restoring MLD. AT commands serialize
 * setters; the public query retains the last successfully applied mask. */
static volatile uint32_t un_feature_mask;
static volatile UnRxFilterStats un_rx_filter_stats;
extern bool un_feature_policy_apply(uint32_t, uint32_t) __attribute__((weak));

static unsigned be16(const uint8_t *p) { return (unsigned)p[0]*256u+p[1]; }
static unsigned discovery(unsigned port)
{
    return port==5353u?1u:port==1900u?2u:port==5355u?3u:
           port==137u || port==138u?4u:0u;
}
/* Return1..7 for filterable UDP classes,8 for protected control protocols,
 * and0 for anything unknown, malformed or fragmented. Unknowns pass. */
static unsigned classify(const uint8_t *p, unsigned length, bool broadcast)
{
    unsigned offset=14u,type=be16(p+12),tags=0;
    while(type==0x8100u || type==0x88a8u){
        if(++tags>2u || length-offset<4u)return 0;
        type=be16(p+offset+2);offset+=4;
    }
    if(type==0x0806u || type==0x888eu)return 8; /* ARP and EAPOL. */
    if(type==0x0800u){
        if(length-offset<20u)return 0;
        const uint8_t *ip=p+offset;
        unsigned ihl=(ip[0]&15u)*4u,total=be16(ip+2);
        if((ip[0]>>4)!=4u || ihl<20u || total<ihl || total>length-offset)return 0;
        if(ip[9]==2u)return 8; /* IGMP. */
        if(ip[9]!=17u || (be16(ip+6)&0x3fffu) || total-ihl<8u)return 0;
        const uint8_t *udp=ip+ihl;
        unsigned src=be16(udp),dst=be16(udp+2),size=be16(udp+4);
        if(size<8u || size>total-ihl)return 0;
        if(src==67u || src==68u || dst==67u || dst==68u)return 8;
        bool multicast=ip[16]>=224u && ip[16]<=239u;
        if(!broadcast && !multicast)return 0;
        unsigned known=discovery(dst);
        return known?known:broadcast?5u:6u;
    }
    if(type==0x86ddu){
        if(length-offset<40u)return 0;
        const uint8_t *ip=p+offset;
        unsigned size=be16(ip+4),next=ip[6],pos=40u,extensions=0;
        if((ip[0]>>4)!=6u || ip[24]!=0xffu || size>length-offset-40u)return 0;
        unsigned end=40u+size;
        while(next==0u || next==43u || next==60u){
            if(++extensions>4u || end-pos<8u)return 0;
            unsigned n=((unsigned)ip[pos+1]+1u)*8u;
            if(n>end-pos)return 0;
            next=ip[pos];pos+=n;
        }
        if(next==58u)return 8; /* ICMPv6: ND, RA and MLD remain intact. */
        if(next!=17u || end-pos<8u)return 0; /* Includes all IPv6 fragments. */
        const uint8_t *udp=ip+pos;
        unsigned src=be16(udp),dst=be16(udp+2),n=be16(udp+4);
        if(n<8u || n>end-pos)return 0;
        if(src==546u || src==547u || dst==546u || dst==547u)return 8;
        unsigned known=discovery(dst);
        return known?known:7u;
    }
    return 0;
}

bool un_rx_filter_parse_hex(const uint8_t *text, unsigned length, uint16_t *mask)
{
    if(!text || !mask || !length || length>4u)return false;
    uint16_t value=0;
    for(unsigned i=0;i<length;++i){
        unsigned c=text[i],digit;
        if(c>='0' && c<='9')digit=c-'0';
        else if(c>='A' && c<='F')digit=c-'A'+10u;
        else if(c>='a' && c<='f')digit=c-'a'+10u;
        else return false;
        value=(uint16_t)((value<<4)|digit);
    }
    *mask=value;
    return true;
}

bool un_rx_filter_set_mask(uint32_t mask)
{
    if(mask&~UN_RX_FILTER_SUPPORTED)return false;
    if((mask^un_rx_filter_mask)&UN_FEATURE_POLICY_MASK){
        if(!un_feature_policy_apply)return false;
        un_feature_mask=mask;
        if(!un_feature_policy_apply(un_rx_filter_mask,mask)){
            un_feature_mask=un_rx_filter_mask;
            return false;
        }
    }
    un_rx_filter_mask=mask;
    return true;
}
uint32_t un_rx_filter_get_mask(void) { return un_rx_filter_mask; }
bool un_feature_disabled(uint32_t flag) { return (un_feature_mask&flag)!=0; }

bool un_rx_filter_input(const void *frame, uint16_t length)
{
    const uint8_t *p=frame;
    uint32_t mask=un_rx_filter_mask;
    if(!mask || !p || length<14u)return false;
    if(mask&UN_FEATURE_NO_IPV6){
        unsigned offset=14u,type=be16(p+12),tags=0;
        while(type==0x8100u || type==0x88a8u){
            if(++tags>2u || length-offset<4u)return false;
            type=be16(p+offset+2u);offset+=4u;
        }
        /* Explicit protocol disable includes unicast and IPv6 control frames. */
        if(type==0x86ddu){++un_rx_filter_stats.dropped_packets;return true;}
    }
    if(!(p[0]&1u))return false;
    bool broadcast=true;
    for(unsigned i=0;i<6u;++i)broadcast&=p[i]==255u;
    ++un_rx_filter_stats.group_packets;
    if(broadcast)++un_rx_filter_stats.broadcast_packets;else ++un_rx_filter_stats.multicast_packets;
    unsigned kind=classify(p,length,broadcast);
    if(!kind){++un_rx_filter_stats.unclassified_packets;return false;}
    if(kind==8u){++un_rx_filter_stats.protected_packets;return false;}
    ++un_rx_filter_stats.class_seen[kind-1u];
    bool drop=(mask&(1u<<kind))!=0;
    /* The generic group flags also cover the named discovery classes. */
    if(!drop && kind<=4u){
        unsigned offset=14u,type=be16(p+12);
        while(type==0x8100u || type==0x88a8u){type=be16(p+offset+2u);offset+=4u;}
        drop=(mask&(type==0x86ddu?UN_RX_FILTER_IPV6_MCAST:
                    broadcast?UN_RX_FILTER_IPV4_BCAST:UN_RX_FILTER_IPV4_MCAST))!=0;
    }
    if(drop){++un_rx_filter_stats.dropped_packets;++un_rx_filter_stats.class_dropped[kind-1u];}
    return drop;
}

void un_rx_filter_get_stats(UnRxFilterStats *out)
{
    /* Each word is atomic; the snapshot is observational, not a transaction.
     * The Wi-Fi receive task is the only writer. No locks or heap on RX. */
    out->group_packets=un_rx_filter_stats.group_packets;
    out->broadcast_packets=un_rx_filter_stats.broadcast_packets;
    out->multicast_packets=un_rx_filter_stats.multicast_packets;
    out->dropped_packets=un_rx_filter_stats.dropped_packets;
    out->protected_packets=un_rx_filter_stats.protected_packets;
    out->unclassified_packets=un_rx_filter_stats.unclassified_packets;
    for(unsigned i=0;i<UN_RX_FILTER_CLASSES;++i){
        out->class_seen[i]=un_rx_filter_stats.class_seen[i];
        out->class_dropped[i]=un_rx_filter_stats.class_dropped[i];
    }
}
