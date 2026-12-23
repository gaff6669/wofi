#include "ww_runner.h"

#include <cstring>
#include <cstdlib>

#include "esp_log.h"
#include "model_path.h"
#include "esp_wn_models.h"
#include "esp_wn_iface.h"

static const char *TAG = "muse_wake_sr";
static const char *MODEL_NAME = "wn9_xiaoyaxiaoya_tts2";

struct ww_runner {
    srmodel_list_t *models;
    const esp_wn_iface_t *iface;
    model_iface_data_t *data;
    int chunk;
    int16_t *pending;
    size_t pending_frames;
    int warmup_samples;
    bool listening;
    bool suppressed;
    bool ok;
};

ww_runner_t *ww_runner_create(const ww_config_t *) {
    ww_runner *r = (ww_runner *)calloc(1, sizeof(*r));
    if (!r) return nullptr;
    r->models = esp_srmodel_init("model");
    if (!r->models) {
        ESP_LOGE(TAG, "model partition unavailable");
        free(r);
        return nullptr;
    }
    r->iface = esp_wn_handle_from_name(MODEL_NAME);
    if (!r->iface) {
        ESP_LOGE(TAG, "WakeNet model %s not found", MODEL_NAME);
        esp_srmodel_deinit(r->models);
        free(r);
        return nullptr;
    }
    r->data = r->iface->create(MODEL_NAME, DET_MODE_90);
    if (!r->data) {
        esp_srmodel_deinit(r->models);
        free(r);
        return nullptr;
    }
    r->chunk = r->iface->get_samp_chunksize(r->data);
    if (r->chunk <= 0 || r->chunk > 4096) {
        r->iface->destroy(r->data);
        esp_srmodel_deinit(r->models);
        free(r);
        return nullptr;
    }
    r->pending = (int16_t *)calloc((size_t)r->chunk, sizeof(int16_t));
    if (!r->pending) {
        r->iface->destroy(r->data);
        esp_srmodel_deinit(r->models);
        free(r);
        return nullptr;
    }
    r->ok = true;
    ESP_LOGI(TAG, "WakeNet ready: %s, chunk=%d, rate=%d", MODEL_NAME, r->chunk,
             r->iface->get_samp_rate(r->data));
    return r;
}

void ww_runner_destroy(ww_runner_t *r) {
    if (!r) return;
    if (r->data && r->iface) r->iface->destroy(r->data);
    if (r->models) esp_srmodel_deinit(r->models);
    free(r->pending);
    free(r);
}

void ww_runner_reset(ww_runner_t *r) {
    if (!r || !r->data) return;
    r->pending_frames = 0;
    // WakeNet9 tts2 clean() faults in dl_convq_queue_bzero on ESP-SR 2.5.2.
    // Replace stale context with live frames before accepting a new wake.
    r->warmup_samples = r->iface->get_samp_rate(r->data);
    r->ok = true;
}

ww_event_t ww_runner_feed(ww_runner_t *r, const int16_t *pcm, size_t frames) {
    if (!r || !r->ok || !r->listening || r->suppressed || !pcm) return WW_EVENT_NONE;
    ww_event_t event = WW_EVENT_NONE;
    while (frames) {
        size_t take = (size_t)r->chunk - r->pending_frames;
        if (take > frames) take = frames;
        memcpy(r->pending + r->pending_frames, pcm, take * sizeof(int16_t));
        r->pending_frames += take;
        pcm += take;
        frames -= take;
        if (r->pending_frames == (size_t)r->chunk) {
            int result = r->iface->detect(r->data, r->pending);
            r->pending_frames = 0;
            if (r->warmup_samples > 0) {
                r->warmup_samples -= r->chunk;
            } else if (result == WAKENET_DETECTED) {
                event = WW_EVENT_WAKE;
                ww_runner_reset(r);
                break;
            }
        }
    }
    return event;
}

void ww_runner_set_listening(ww_runner_t *r, bool on) { if (r) r->listening = on; }
void ww_runner_set_suppressed(ww_runner_t *r, bool on) { if (r) r->suppressed = on; }
bool ww_runner_ok(ww_runner_t *r) { return r && r->ok; }
void ww_runner_set_score_hook(ww_runner_t *, void (*)(void *, float), void *) {}
