#ifndef UN_RX_FILTER_H
#define UN_RX_FILTER_H
#include <stdbool.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

/* Volatile station-only policy. Zero preserves the original receive path.
 * Bit0 observes group traffic without dropping it; other bits enable drops. */
#define UN_RX_FILTER_MONITOR       0x01u
#define UN_RX_FILTER_MDNS          0x02u
#define UN_RX_FILTER_SSDP          0x04u
#define UN_RX_FILTER_LLMNR         0x08u
#define UN_RX_FILTER_NETBIOS       0x10u
#define UN_RX_FILTER_IPV4_BCAST    0x20u
#define UN_RX_FILTER_IPV4_MCAST    0x40u
#define UN_RX_FILTER_IPV6_MCAST    0x80u
#define UN_FEATURE_NO_IPV6         0x0100u
#define UN_FEATURE_NO_DISCOVERY    0x0200u
#define UN_FEATURE_NO_GARP         0x0400u
#define UN_FEATURE_NO_SOFTAP       0x0800u
#define UN_FEATURE_NO_PROVISION    0x1000u
#define UN_FEATURE_NO_SCAN         0x2000u
#define UN_FEATURE_POLICY_MASK     0x3f00u
#if defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_ESP8266)
/* Optional SDK policies currently have an ESP8266 implementation only. */
#define UN_RX_FILTER_SUPPORTED     0x00ffu
#else
#define UN_RX_FILTER_SUPPORTED     0x3fffu
#endif
#define UN_RX_FILTER_CLASSES       7u

typedef struct {
    uint32_t group_packets, broadcast_packets, multicast_packets, dropped_packets;
    uint32_t class_seen[UN_RX_FILTER_CLASSES], class_dropped[UN_RX_FILTER_CLASSES];
    uint32_t protected_packets, unclassified_packets;
} UnRxFilterStats;

bool un_rx_filter_set_mask(uint32_t mask);
/* SDK policy hooks are universal; they never identify a particular ROM. */
bool un_feature_disabled(uint32_t flag);
/* One to four bare hex digits; numeric-looking strings are still hex. */
bool un_rx_filter_parse_hex(const uint8_t *text, unsigned length, uint16_t *mask);
uint32_t un_rx_filter_get_mask(void);
void un_rx_filter_get_stats(UnRxFilterStats *out);
/* One complete Ethernet frame, before pbuf allocation. True means drop.
 * The caller retains ownership and must release its Wi-Fi buffer exactly once. */
bool un_rx_filter_input(const void *frame, uint16_t length);
#endif
