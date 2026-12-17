// Offline, opt-in console for the Waveshare S3 175C. No router or cloud required.
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_http_server.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "lwip/sockets.h"
#include "lwip/inet.h"
#include <net/if.h>
#include "muse_state.h"
#include "muse_settings.h"
#include "muse_gallery.h"
#include "muse_blex.h"
#include "badge_control.h"
#include "badge_jpeg.h"
#include "wofi_web.h"

#define WEB_SECONDS 600
#define AP_HOST "192.168.4.1"
extern const uint8_t page_start[] asm("_binary_console_html_start");
extern const uint8_t page_end[] asm("_binary_console_html_end");
static atomic_bool running, online, stop, selected;
static atomic_int remain;
static char name[20], password[13];
static esp_netif_t *ap;

static bool active(void)
{
    return online && !stop && remain > 0;
}

// No requests from the STA interface. Require a same-origin browser fetch for
// every API, including reads. Never enable cross-origin response headers.
static bool allowed(httpd_req_t *r)
{
    char host[32], marker[8];
    return active() &&
        httpd_req_get_hdr_value_str(r, "Host", host, sizeof(host)) == ESP_OK &&
        (!strcmp(host, AP_HOST) || !strcmp(host, AP_HOST ":80")) &&
        httpd_req_get_hdr_value_str(r, "X-Wofi", marker, sizeof(marker)) == ESP_OK &&
        !strcmp(marker, "1");
}

static esp_err_t reject(httpd_req_t *r, const char *status, const char *reason)
{
    httpd_resp_set_status(r, status);
    httpd_resp_set_type(r, "text/plain; charset=utf-8");
    httpd_resp_sendstr(r, reason);
    return ESP_FAIL; // close the connection, including any unread request body
}

static esp_err_t page(httpd_req_t *r)
{
    if (!active()) return ESP_FAIL;
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
    httpd_resp_set_hdr(r, "Content-Security-Policy",
        "default-src 'self'; script-src 'unsafe-inline'; style-src 'unsafe-inline'; img-src 'self' blob: data:; frame-ancestors 'none'; base-uri 'none'");
    return httpd_resp_send(r, (const char *)page_start, page_end - page_start);
}

static esp_err_t state(httpd_req_t *r)
{
    muse_power_t p = muse_state_power();
    char data[1536];
    uint8_t order[MUSE_GALLERY_SLOTS];
    size_t count = muse_gallery_get_order(order, sizeof(order));
    unsigned mask = 0;
    for (int i = 1; i <= MUSE_GALLERY_SLOTS; i++)
        if (muse_gallery_slot_available(i)) mask |= 1u << (i - 1);
    size_t at = snprintf(data, sizeof(data),
        "{\"battery\":%d,\"charging\":%d,\"slot\":%d,\"brightness\":%d,\"mute\":%d,"
        "\"period\":%u,\"seconds\":%d,\"available\":%u,\"items\":[",
        p.battery_pct, !!p.charging, muse_gallery_current_slot(), muse_settings_brightness(),
        !muse_settings_speaker_on(), (unsigned)muse_gallery_carousel(), atomic_load(&remain), mask);
    for (size_t i = 0; i < count; ++i) {
        uint32_t crc;
        bool jpeg;
        if (!muse_gallery_descriptor(order[i], &crc, &jpeg))
            return reject(r, "409 Conflict", "gallery changed");
        if (at >= sizeof(data)) return ESP_FAIL;
        at += snprintf(data + at, sizeof(data) - at,
            "%s{\"id\":%u,\"crc\":\"%08x\",\"jpeg\":%d}", i ? "," : "",
            (unsigned)order[i], (unsigned)crc, jpeg);
    }
    if (at + 3 > sizeof(data)) return ESP_FAIL;
    strcpy(data + at, "]}");
    httpd_resp_set_type(r, "application/json");
    return httpd_resp_sendstr(r, data);
}

// Format is <slot>,<eight hexadecimal CRC digits>. No partial conversions.
static int image_id(const char *q, uint32_t *crc)
{
    unsigned id = 0;
    if (*q < '1' || *q > '9') return 0;
    while (*q >= '0' && *q <= '9') {
        id = id * 10 + (*q++ - '0');
        if (id > MUSE_GALLERY_SLOTS) return 0;
    }
    if (*q++ != ',' || strlen(q) != 8) return 0;
    *crc = 0;
    for (; *q; ++q) {
        const char *hex = "0123456789abcdef";
        const char *d = strchr(hex, *q);
        if (!d) return 0;
        *crc = (*crc << 4) | (unsigned)(d - hex);
    }
    return (int)id;
}

static esp_err_t download(httpd_req_t *r, int id, uint32_t crc)
{
    uint8_t *buf = heap_caps_malloc(MUSE_GALLERY_JPEG_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return reject(r, "503 Service Unavailable", "memory");
    size_t size = 0;
    size_t n = muse_gallery_read_jpeg(id, 0, buf, MUSE_GALLERY_JPEG_MAX, &size);
    esp_err_t result;
    if (!n || n != size || muse_gallery_crc16(buf, n) != crc)
        result = reject(r, "409 Conflict", "refresh gallery");
    else {
        httpd_resp_set_type(r, "image/jpeg");
        result = httpd_resp_send(r, (const char *)buf, n);
    }
    heap_caps_free(buf);
    return result;
}

static esp_err_t upload(httpd_req_t *r, int id, uint32_t crc)
{
    size_t n = r->content_len;
    if (n < 64 || n > MUSE_GALLERY_JPEG_MAX)
        return reject(r, "413 Payload Too Large", "image length");
    char format[24];
    if (httpd_req_get_hdr_value_str(r, "Content-Type", format, sizeof(format)) != ESP_OK ||
        strcmp(format, "image/jpeg")) return reject(r, "415 Unsupported Media Type", "JPEG only");
    if (!muse_gallery_slot_available(id) || muse_gallery_slot_has(id))
        return reject(r, "409 Conflict", "slot not empty");
    uint8_t *buf = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) return reject(r, "503 Service Unavailable", "memory");
    size_t at = 0;
    int64_t start = esp_timer_get_time();
    while (at < n && active() && esp_timer_get_time() - start < 15000000) {
        int got = httpd_req_recv(r, (char *)buf + at, n - at);
        if (got <= 0) break;
        at += (size_t)got;
    }
    esp_err_t result;
    if (at != n || muse_gallery_crc16(buf, n) != crc) {
        result = reject(r, "400 Bad Request", "length or CRC");
    } else {
        uint16_t *pixels = heap_caps_malloc(466 * 466 * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        bool allocated = pixels != NULL;
        bool valid = allocated && badge_jpeg_decode(buf, n, pixels);
        heap_caps_free(pixels);
        if (!allocated) result = reject(r, "503 Service Unavailable", "memory");
        else if (!valid) result = reject(r, "400 Bad Request", "invalid JPEG");
        else if (!active() || muse_blex_upload_busy() || !muse_gallery_add_jpeg(id, buf, n))
            result = reject(r, "409 Conflict", "refresh gallery");
        else result = httpd_resp_sendstr(r, "OK stored");
    }
    heap_caps_free(buf);
    return result;
}

enum route { STATE, IMAGE, ADD, REMOVE, CONTROL };

static esp_err_t api(httpd_req_t *r)
{
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    if (!allowed(r)) return reject(r, "403 Forbidden", "session closed");
    enum route route = (enum route)(intptr_t)r->user_ctx;
    if (route != ADD && r->content_len) return reject(r, "400 Bad Request", "unexpected body");
    if (route == STATE) return state(r);
    char q[24];
    if (httpd_req_get_url_query_str(r, q, sizeof(q)) != ESP_OK)
        return reject(r, "400 Bad Request", "missing parameter");
    if (route != IMAGE && (muse_blex_upload_busy() || muse_gallery_upload_cap()))
        return reject(r, "409 Conflict", "transfer busy");
    if (route == CONTROL) {
        char result[48];
        badge_control(q, result, sizeof(result));
        if (strncmp(result, "OK ", 3)) return reject(r, "409 Conflict", result);
        if (q[0] == 'S') selected = true;
        return httpd_resp_sendstr(r, result);
    }
    uint32_t crc;
    int id = image_id(q, &crc);
    if (!id) return reject(r, "400 Bad Request", "invalid image reference");
    if (route == IMAGE) return download(r, id, crc);
    if (route == ADD) return upload(r, id, crc);
    if (!muse_gallery_remove_if_idle(id, crc))
        return reject(r, "409 Conflict", "keep current or last picture");
    return httpd_resp_sendstr(r, "OK removed");
}

static bool start_http(httpd_handle_t *server)
{
    struct ifreq iface = {0};
    if (esp_netif_get_netif_impl_name(ap, iface.ifr_name) != ESP_OK) return false;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.if_name = &iface;
    cfg.max_open_sockets = 3;
    cfg.lru_purge_enable = true;
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 4;
    cfg.send_wait_timeout = 4;
    if (httpd_start(server, &cfg) != ESP_OK) return false;
    const httpd_uri_t routes[] = {
        {.uri="/", .method=HTTP_GET, .handler=page},
        {.uri="/api/state", .method=HTTP_GET, .handler=api, .user_ctx=(void *)STATE},
        {.uri="/api/image", .method=HTTP_GET, .handler=api, .user_ctx=(void *)IMAGE},
        {.uri="/api/image", .method=HTTP_POST, .handler=api, .user_ctx=(void *)ADD},
        {.uri="/api/remove", .method=HTTP_POST, .handler=api, .user_ctx=(void *)REMOVE},
        {.uri="/api/control", .method=HTTP_POST, .handler=api, .user_ctx=(void *)CONTROL},
    };
    for (size_t i = 0; i < sizeof(routes)/sizeof(routes[0]); ++i)
        if (httpd_register_uri_handler(*server, &routes[i]) != ESP_OK) return false;
    return true;
}

static void worker(void *unused)
{
    (void)unused;
    httpd_handle_t server = NULL;
    wifi_mode_t mode;
    bool changed = false;
    if (esp_wifi_get_mode(&mode) != ESP_OK || mode != WIFI_MODE_STA) goto done;
    if (!ap) ap = esp_netif_create_default_wifi_ap();
    if (!ap || esp_wifi_set_mode(WIFI_MODE_APSTA) != ESP_OK) goto done;
    changed = true;
    wifi_config_t cfg = {0};
    strcpy((char *)cfg.ap.ssid, name);
    strcpy((char *)cfg.ap.password, password);
    cfg.ap.authmode = WIFI_AUTH_WPA2_PSK;
    cfg.ap.channel = 1;
    cfg.ap.max_connection = 1;
    if (esp_wifi_set_config(WIFI_IF_AP, &cfg) != ESP_OK) goto done;
    esp_wifi_deauth_sta(0);
    esp_netif_ip_info_t ip;
    if (esp_netif_get_ip_info(ap, &ip) != ESP_OK || ip.ip.addr != inet_addr(AP_HOST)) goto done;
    if (stop || !start_http(&server)) goto done;
    int64_t deadline = esp_timer_get_time() + WEB_SECONDS * 1000000LL;
    remain = WEB_SECONDS;
    online = true;
    while (!stop) {
        int64_t left = deadline - esp_timer_get_time();
        if (left <= 0) break;
        remain = (int)((left + 999999) / 1000000);
        vTaskDelay(pdMS_TO_TICKS(250));
    }
done:
    online = false;
    remain = 0;
    if (server) httpd_stop(server);
    if (changed) esp_wifi_set_mode(WIFI_MODE_STA);
    running = false;
    vTaskDelete(NULL);
}

void wofi_web_open(void)
{
    if (atomic_exchange(&running, true)) return;
    stop = false;
    selected = false;
    snprintf(name, sizeof(name), "WOFI-%04X", (unsigned)(esp_random() & 0xffff));
    const char alphabet[] = "23456789ABCDEFGHJKLMNPQRSTUVWXYZ";
    for (size_t i = 0; i < sizeof(password)-1; i++) password[i] = alphabet[esp_random() & 31];
    if (xTaskCreate(worker, "wofi_ap", 4608, NULL, 4, NULL) != pdPASS) running = false;
}

bool wofi_web_take_selection(void) { return atomic_exchange(&selected, false); }
void wofi_web_close(void) { stop = true; }
bool wofi_web_running(void) { return running && !stop; }

int wofi_web_info(char *ssid, size_t ns, char *key, size_t nk)
{
    if (!running || stop) return -1;
    if (!active()) return 0;
    snprintf(ssid, ns, "%s", name);
    snprintf(key, nk, "%s", password);
    return remain;
}
