/* The SR badge keeps code in flash to leave room for MultiNet. NVS and
 * gallery I/O can then suspend both flash and PSRAM cache access. Forward
 * only external-stack callers, below the NVS/gallery locks. The worker
 * never acquires those locks or calls back into the application. */
#include "esp_memory_utils.h"
#include "esp_partition.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

typedef enum { READ, WRITE, READ_RAW, WRITE_RAW, ERASE } operation_t;
typedef struct {
    operation_t op;
    const esp_partition_t *part;
    size_t offset;
    size_t length;
    void *buffer;
    esp_err_t result;
    SemaphoreHandle_t done;
} request_t;

static QueueHandle_t requests;
static StaticQueue_t queue;
static request_t *slots[4];
static StaticTask_t task;
static StackType_t stack[3584 / sizeof(StackType_t)] __attribute__((aligned(16)));

extern esp_err_t __real_esp_partition_read(const esp_partition_t *, size_t, void *, size_t);
extern esp_err_t __real_esp_partition_write(const esp_partition_t *, size_t, const void *, size_t);
extern esp_err_t __real_esp_partition_read_raw(const esp_partition_t *, size_t, void *, size_t);
extern esp_err_t __real_esp_partition_write_raw(const esp_partition_t *, size_t, const void *, size_t);
extern esp_err_t __real_esp_partition_erase_range(const esp_partition_t *, size_t, size_t);

static esp_err_t execute(const request_t *r)
{
    switch (r->op) {
    case READ: return __real_esp_partition_read(r->part, r->offset, r->buffer, r->length);
    case WRITE: return __real_esp_partition_write(r->part, r->offset, r->buffer, r->length);
    case READ_RAW: return __real_esp_partition_read_raw(r->part, r->offset, r->buffer, r->length);
    case WRITE_RAW: return __real_esp_partition_write_raw(r->part, r->offset, r->buffer, r->length);
    case ERASE: return __real_esp_partition_erase_range(r->part, r->offset, r->length);
    }
    return ESP_ERR_INVALID_ARG;
}

static void flash_worker(void *arg)
{
    request_t *r;
    for (;;) {
        if (xQueueReceive(requests, &r, portMAX_DELAY) == pdTRUE) {
            r->result = execute(r);
            xSemaphoreGive(r->done);
        }
    }
}

void badge_flash_init(void)
{
    requests = xQueueCreateStatic(4, sizeof(request_t *), (uint8_t *)slots, &queue);
    if (!requests || !xTaskCreateStatic(flash_worker, "badge_flash", sizeof(stack), NULL,
                                        7, stack, &task)) {
        requests = NULL;
        ESP_ERROR_CHECK(ESP_ERR_NO_MEM);
    }
}

static esp_err_t dispatch(operation_t op, const esp_partition_t *p, size_t off, void *buf, size_t len)
{
    request_t job = {.op=op, .part=p, .offset=off, .buffer=buf, .length=len};
    if (!esp_ptr_external_ram(&job)) return execute(&job);
    if (!requests) return ESP_ERR_INVALID_STATE;
    /* Keep both request and buffer alive until the worker is finished. */
    StaticSemaphore_t completion;
    job.done = xSemaphoreCreateBinaryStatic(&completion);
    request_t *ptr = &job;
    if (xQueueSend(requests, &ptr, portMAX_DELAY) != pdTRUE) return ESP_ERR_TIMEOUT;
    while (xSemaphoreTake(job.done, portMAX_DELAY) != pdTRUE) {}
    return job.result;
}

esp_err_t __wrap_esp_partition_read(const esp_partition_t *p, size_t off, void *buf, size_t n)
{
    return dispatch(READ, p, off, buf, n);
}
esp_err_t __wrap_esp_partition_write(const esp_partition_t *p, size_t off, const void *buf, size_t n)
{
    return dispatch(WRITE, p, off, (void *)buf, n);
}
esp_err_t __wrap_esp_partition_read_raw(const esp_partition_t *p, size_t off, void *buf, size_t n)
{
    return dispatch(READ_RAW, p, off, buf, n);
}
esp_err_t __wrap_esp_partition_write_raw(const esp_partition_t *p, size_t off, const void *buf, size_t n)
{
    return dispatch(WRITE_RAW, p, off, (void *)buf, n);
}
esp_err_t __wrap_esp_partition_erase_range(const esp_partition_t *p, size_t off, size_t n)
{
    return dispatch(ERASE, p, off, NULL, n);
}
