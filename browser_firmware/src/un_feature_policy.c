/* Universal volatile AT+F controls. There is deliberately no application ID. */
#include "un_rx_filter.h"
#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if defined(CONFIG_IDF_TARGET_ESP8266) || defined(UN_FEATURE_POLICY_HOST_TEST)
#ifndef UN_FEATURE_POLICY_HOST_TEST
#include "esp_wifi.h"
#include "esp_smartconfig.h"
#include "esp_wps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "lwip/tcpip.h"
#endif

extern int un_lwip_feature_policy(uint32_t, uint32_t);
extern int un_mdns_feature_policy(int) __attribute__((weak));
extern esp_err_t __real_esp_wifi_set_mode(wifi_mode_t);
extern esp_err_t __real_esp_wifi_set_storage(wifi_storage_t);
extern esp_err_t __real_esp_smartconfig_start(const smartconfig_start_config_t *);
extern esp_err_t __real_esp_smartconfig_stop(void);
extern esp_err_t __real_esp_wifi_wps_enable(const esp_wps_config_t *);
extern esp_err_t __real_esp_wifi_wps_disable(void);
extern esp_err_t __real_esp_wifi_wps_start(int);
extern esp_err_t __real_esp_wifi_scan_start(const wifi_scan_config_t *, bool);
static wifi_storage_t storage=WIFI_STORAGE_FLASH;
static wifi_mode_t saved_mode;
static bool mode_saved,smartconfig_active,wps_active;

esp_err_t __wrap_esp_wifi_set_storage(wifi_storage_t value)
{
    esp_err_t e=__real_esp_wifi_set_storage(value);
    if(e==ESP_OK)storage=value;
    return e;
}
/* Current Wi-Fi driver persistence, so a temporary change can be undone. */
wifi_storage_t un_wifi_storage(void){return storage;}
esp_err_t __wrap_esp_wifi_set_mode(wifi_mode_t mode)
{
    if(un_feature_disabled(UN_FEATURE_NO_SOFTAP) && (mode&WIFI_MODE_AP))return ESP_ERR_INVALID_STATE;
    esp_err_t e=__real_esp_wifi_set_mode(mode);
    if(e==ESP_OK && mode_saved)saved_mode=mode;
    return e;
}
esp_err_t __wrap_esp_smartconfig_start(const smartconfig_start_config_t *cfg)
{
    if(un_feature_disabled(UN_FEATURE_NO_PROVISION))return ESP_ERR_INVALID_STATE;
#if defined(CONFIG_UN_NANO) && !defined(CONFIG_AT_SMARTCONFIG_COMMAND_SUPPORT)
    (void)cfg;return ESP_ERR_NOT_SUPPORTED;
#else
    esp_err_t e=__real_esp_smartconfig_start(cfg);if(e==ESP_OK)smartconfig_active=true;return e;
#endif
}
esp_err_t __wrap_esp_smartconfig_stop(void)
{
#if defined(CONFIG_UN_NANO) && !defined(CONFIG_AT_SMARTCONFIG_COMMAND_SUPPORT)
    return ESP_OK;
#else
    esp_err_t e=__real_esp_smartconfig_stop();if(e==ESP_OK)smartconfig_active=false;return e;
#endif
}
esp_err_t __wrap_esp_wifi_wps_enable(const esp_wps_config_t *cfg)
{
    if(un_feature_disabled(UN_FEATURE_NO_PROVISION))return ESP_ERR_INVALID_STATE;
#if defined(CONFIG_UN_NANO) && !defined(CONFIG_AT_WPS_COMMAND_SUPPORT)
    (void)cfg;return ESP_ERR_NOT_SUPPORTED;
#else
    esp_err_t e=__real_esp_wifi_wps_enable(cfg);if(e==ESP_OK)wps_active=true;return e;
#endif
}
esp_err_t __wrap_esp_wifi_wps_disable(void)
{
#if defined(CONFIG_UN_NANO) && !defined(CONFIG_AT_WPS_COMMAND_SUPPORT)
    return ESP_OK;
#else
    esp_err_t e=__real_esp_wifi_wps_disable();if(e==ESP_OK)wps_active=false;return e;
#endif
}
esp_err_t __wrap_esp_wifi_wps_start(int timeout)
{
    if(un_feature_disabled(UN_FEATURE_NO_PROVISION))return ESP_ERR_INVALID_STATE;
#if defined(CONFIG_UN_NANO) && !defined(CONFIG_AT_WPS_COMMAND_SUPPORT)
    (void)timeout;return ESP_ERR_NOT_SUPPORTED;
#else
    return __real_esp_wifi_wps_start(timeout);
#endif
}
esp_err_t __wrap_esp_wifi_scan_start(const wifi_scan_config_t *cfg,bool block)
{
    if(un_feature_disabled(UN_FEATURE_NO_SCAN))return ESP_ERR_INVALID_STATE;
    return __real_esp_wifi_scan_start(cfg,block);
}
static bool volatile_mode(wifi_mode_t mode)
{
    /* Preserve the caller's persistence policy; AT+F itself never writes NVS. */
    if(__real_esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK)return false;
    esp_err_t e=__real_esp_wifi_set_mode(mode);
    esp_err_t restore=__real_esp_wifi_set_storage(storage);
    return e==ESP_OK && restore==ESP_OK;
}
#ifndef UN_FEATURE_POLICY_HOST_TEST
bool un_wifi_set_sta_config_ram(wifi_config_t *cfg)
{
    /* Apply volatile fast-connect hints in RAM without altering flash NVS. */
    if(__real_esp_wifi_set_storage(WIFI_STORAGE_RAM)!=ESP_OK)return false;
    esp_err_t e=esp_wifi_set_config(WIFI_IF_STA,cfg);
    esp_err_t restore=__real_esp_wifi_set_storage(storage);
    return e==ESP_OK && restore==ESP_OK;
}
#endif
struct change { uint32_t old,next; SemaphoreHandle_t done; int result; };
static void tcpip_change(void *arg)
{
    struct change *c=arg;c->result=un_lwip_feature_policy(c->old,c->next);xSemaphoreGive(c->done);
}
static bool lwip_change(uint32_t old,uint32_t next)
{
    struct change c={old,next,NULL,0};c.done=xSemaphoreCreateBinary();if(!c.done)return false;
    if(tcpip_callback(tcpip_change,&c)!=ERR_OK){vSemaphoreDelete(c.done);return false;}
    /* AT task only. No Wi-Fi event callback, IRQ masking or busy wait. */
    xSemaphoreTake(c.done,portMAX_DELAY);vSemaphoreDelete(c.done);return c.result==1;
}
bool un_feature_policy_apply(uint32_t old,uint32_t next)
{
    wifi_mode_t before=WIFI_MODE_NULL;
    bool change_ap=((old^next)&UN_FEATURE_NO_SOFTAP)!=0;
    if(change_ap){
        if(esp_wifi_get_mode(&before)!=ESP_OK)return false;
        wifi_mode_t target=(next&UN_FEATURE_NO_SOFTAP)?(wifi_mode_t)(before&~WIFI_MODE_AP):saved_mode;
        if(!(next&UN_FEATURE_NO_SOFTAP) && !mode_saved)return false;
        if(target!=before && !volatile_mode(target)){
            (void)volatile_mode(before);return false;
        }
    }
    if((next&~old)&UN_FEATURE_NO_PROVISION){
        if(smartconfig_active && __wrap_esp_smartconfig_stop()!=ESP_OK)goto failed;
        if(wps_active){if(__wrap_esp_wifi_wps_disable()!=ESP_OK)goto failed;}
    }
    if((next&~old)&UN_FEATURE_NO_SCAN){
        esp_err_t e=esp_wifi_scan_stop();
        if(e!=ESP_OK && e!=ESP_ERR_WIFI_NOT_STARTED)goto failed;
    }
    if(((old^next)&UN_FEATURE_NO_DISCOVERY) && un_mdns_feature_policy){
        if(un_mdns_feature_policy((next&UN_FEATURE_NO_DISCOVERY)!=0)!=ESP_OK)goto failed;
    }
    if(!lwip_change(old,next)){
        if(((old^next)&UN_FEATURE_NO_DISCOVERY) && un_mdns_feature_policy)
            (void)un_mdns_feature_policy((old&UN_FEATURE_NO_DISCOVERY)!=0);
        goto failed;
    }
    if(change_ap){
        if(next&UN_FEATURE_NO_SOFTAP){saved_mode=before;mode_saved=true;}
        else mode_saved=false;
    }
    return true;
failed:
    if(change_ap)(void)volatile_mode(before);
    return false;
}
#else
/* Unsupported platforms keep the old eight packet-filter bits only. */
bool un_feature_policy_apply(uint32_t old,uint32_t next)
{ (void)old;return !(next&0x3f00u); }
#endif
