// obd_trace.c — raw ELM327 exchange trace on the SD card. Contract: obd_trace.h.
#include "bsp_obd_dsp/obd_trace.h"

#include <dirent.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/stream_buffer.h"

#include "app_obd_dsp/storage_util.h"
#include "bsp_obd_dsp/sd_card.h"

static const char *TAG = "obd_trace";

#define BUF_BYTES       (64 * 1024)
#define LINE_MAX_BYTES  192
#define FILE_MAX_BYTES  (16 * 1024 * 1024)
#define FILE_COUNT_MAX  1000
#define FILE_NAME_LEN   10      /* OBDnnn.TXT */
#define FILES_KEPT      20

static StreamBufferHandle_t s_buf;
static uint32_t s_lost;          /* producer only */
static char     s_path[sizeof(SD_DIR_EXPORT) + 16];
static size_t   s_written;
static uint8_t  s_chunk[2048];   /* internal RAM: SDMMC cannot DMA from PSRAM */

void obd_trace_init(void)
{
    if (s_buf) return;
    s_buf = xStreamBufferCreateWithCaps(BUF_BYTES, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_buf) ESP_LOGW(TAG, "no memory, trace disabled");
}

static bool send_line(char tag, const char *text, size_t len)
{
    char line[LINE_MAX_BYTES];
    int head = snprintf(line, sizeof(line), "%lu %c ",
                        (unsigned long)(esp_timer_get_time() / 1000), tag);
    size_t n = (size_t)head;

    for (size_t i = 0; i < len && n < sizeof(line) - 2; i++) {
        char c = text[i];
        line[n++] = (c == '\r' || c == '\n') ? '|' : (c < 0x20 || c > 0x7E) ? '?' : c;
    }
    line[n++] = '\r';
    line[n++] = '\n';
    if (xStreamBufferSpacesAvailable(s_buf) < n) return false;
    xStreamBufferSend(s_buf, line, n, 0);
    return true;
}

void obd_trace_put(char tag, const char *text, size_t len)
{
    if (!s_buf) return;
    if (s_lost) {
        char msg[40];
        int n = snprintf(msg, sizeof(msg), "trace lines lost: %lu", (unsigned long)s_lost);
        if (!send_line('I', msg, (size_t)n)) {
            s_lost++;
            return;
        }
        s_lost = 0;
    }
    if (!send_line(tag, text, len)) s_lost++;
}

static void trace_path(char *path, size_t cap, int index)
{
    snprintf(path, cap, SD_DIR_EXPORT "/OBD%03d.TXT", index);
}

/* Numbers wrap around after FILE_COUNT_MAX - 1. The newest file is the one
 * followed by the longest run of free numbers. */
static int newest_file(const bool *present)
{
    int newest = FILE_COUNT_MAX - 1;
    int longest = 0;
    for (int i = 0; i < FILE_COUNT_MAX; i++) {
        if (!present[i]) continue;
        int gap = 0;
        while (gap < FILE_COUNT_MAX && !present[(i + 1 + gap) % FILE_COUNT_MAX]) gap++;
        if (gap > longest) {
            longest = gap;
            newest = i;
        }
    }
    return newest;
}

/* Choose the next file and delete the oldest ones, so that FILES_KEPT remain with it. */
static bool pick_file(void)
{
    bool *present = calloc(FILE_COUNT_MAX, sizeof(*present));
    DIR *dir = present ? opendir(SD_DIR_EXPORT) : NULL;
    if (!dir) {
        free(present);
        return false;
    }
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        int index;
        int end = 0;
        if (sscanf(entry->d_name, "OBD%3d.TXT%n", &index, &end) == 1 &&
            end == FILE_NAME_LEN && entry->d_name[end] == '\0' && index >= 0) {
            present[index] = true;
        }
    }
    closedir(dir);

    int newest = newest_file(present);
    int kept = 1;   /* the file about to be created */
    for (int n = 0; n < FILE_COUNT_MAX; n++) {
        int i = (newest - n + FILE_COUNT_MAX) % FILE_COUNT_MAX;
        if (!present[i] || ++kept <= FILES_KEPT) continue;
        char old[sizeof(s_path)];
        trace_path(old, sizeof(old), i);
        if (sd_card_remove(old) != ESP_OK) ESP_LOGW(TAG, "delete %s failed", old);
    }
    free(present);

    trace_path(s_path, sizeof(s_path), (newest + 1) % FILE_COUNT_MAX);
    ESP_LOGI(TAG, "tracing to %s", s_path);
    return true;
}

void obd_trace_flush(void)
{
    if (!s_buf || s_written >= FILE_MAX_BYTES || xStreamBufferIsEmpty(s_buf) ||
        !sd_card_is_mounted() || !storage_job_lock(0)) {
        return;
    }
    if (s_path[0] || pick_file()) {
        /* Reopened on every flush: the ignition can cut the power at any time. */
        FILE *f = fopen(s_path, "ab");
        if (f) {
            size_t n;
            while (s_written < FILE_MAX_BYTES &&
                   (n = xStreamBufferReceive(s_buf, s_chunk, sizeof(s_chunk), 0)) > 0) {
                if (sd_card_write(f, s_chunk, n) != n) {
                    ESP_LOGW(TAG, "write failed");
                    break;
                }
                s_written += n;
            }
            fclose(f);
        } else {
            ESP_LOGW(TAG, "open %s failed", s_path);
        }
    }
    storage_job_unlock();
}

esp_err_t obd_trace_read(int index, uint32_t offset, char *buf, size_t cap,
                         size_t *len, uint32_t *size)
{
    if (index < 0 || index >= FILE_COUNT_MAX) return ESP_ERR_NOT_FOUND;
    if (!sd_card_is_mounted()) return ESP_ERR_INVALID_STATE;
    if (!storage_job_lock(pdMS_TO_TICKS(1000))) return ESP_ERR_TIMEOUT;

    char path[sizeof(s_path)];
    trace_path(path, sizeof(path), index);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    FILE *f = sd_card_exists(path) ? fopen(path, "rb") : NULL;
    if (f) {
        long end = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
        err = ESP_FAIL;
        if (end >= 0) {
            size_t want = offset < (uint32_t)end ? (uint32_t)end - offset : 0;
            if (want > cap) want = cap;
            *size = (uint32_t)end;
            *len = want;
            if (want == 0 || (fseek(f, (long)offset, SEEK_SET) == 0 &&
                              sd_card_read(f, buf, want) == want)) {
                err = ESP_OK;
            }
        }
        fclose(f);
    }
    storage_job_unlock();

    for (size_t i = 0; err == ESP_OK && i < *len; i++) {
        char c = buf[i];
        if (c != '\r' && c != '\n' && (c < 0x20 || c > 0x7E)) buf[i] = '?';
    }
    return err;
}
