#ifndef UN_NETWORK_POLICY_H
#define UN_NETWORK_POLICY_H
/* Awake hooks run during initialization and Wi-Fi events. The inactivity
 * API uses blocking SDK IPC, so only the normal worker may call it after a
 * station-start event. No saved settings are written. */
static uint32_t un_network_applications,un_network_failures;
static uint8_t un_network_awake;
#if defined(CONFIG_UN_BEACON_INACTIVE_SECONDS) && CONFIG_UN_BEACON_INACTIVE_SECONDS != 6
static volatile uint8_t un_beacon_started,un_beacon_pending;
static uint32_t un_beacon_attempt_at;
static void un_network_beacon_ready(uint8_t ready){
    un_beacon_started=ready;
    if(ready)un_beacon_pending=1;
}
static void un_network_beacon_service(void){
    uint32_t now=(uint32_t)xTaskGetTickCount()*portTICK_PERIOD_MS;
    if(!un_beacon_started || !un_beacon_pending || now-un_beacon_attempt_at<1000)return;
    /* Clear before IPC, preserving a new event arriving while IPC waits. */
    taskENTER_CRITICAL();un_beacon_pending=0;un_beacon_attempt_at=now;taskEXIT_CRITICAL();
    uint16_t seconds=0;
    int result=ESP_OK;
    if(esp_wifi_get_inactive_time(WIFI_IF_STA,&seconds)!=ESP_OK || seconds!=CONFIG_UN_BEACON_INACTIVE_SECONDS)
        result=esp_wifi_set_inactive_time(WIFI_IF_STA,CONFIG_UN_BEACON_INACTIVE_SECONDS);
    if(result!=ESP_OK){
        taskENTER_CRITICAL();un_beacon_pending=1;++un_network_failures;taskEXIT_CRITICAL();
    }
}
#else
#define un_network_beacon_ready(ready) ((void)(ready))
#define un_network_beacon_service() ((void)0)
#endif
static void un_network_apply(void){
    int result=esp_wifi_set_ps(WIFI_PS_NONE);
    taskENTER_CRITICAL();
    ++un_network_applications;
    if(result!=ESP_OK)++un_network_failures;
#if defined(CONFIG_UN_BEACON_INACTIVE_SECONDS) && CONFIG_UN_BEACON_INACTIVE_SECONDS != 6
    un_beacon_pending=1;
#endif
    taskEXIT_CRITICAL();
}
static void un_network_init(void){
    if(!un_network_awake){esp_sleep_lock();un_network_awake=1;}
    un_network_apply();
}
#endif
