/*
 * Sound output: takes music or call sound from Bluetooth, runs it through
 * the equalizer and the volume control, and sends it to the DAC (the chip
 * that turns the digital sound into the signal the radio plays). During a
 * call it also reads the microphone and hands that sound to the phone.
 */

#include "audio_output.h"
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include "esp_log.h"
#include "eq_processor.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/ringbuf.h"
#include "driver/i2s_std.h"
#include "driver/i2s_common.h"
#include "esp_a2dp_api.h"

#define TAG "AUDIO_OUT"

/* Music sound has its own background task. Bluetooth only drops each
 * received piece of sound into a waiting buffer and returns at once; the
 * task does the equalizer, the volume and the sending to the DAC. This way
 * slow sound work can never hold up (or crash) the Bluetooth side. */
#define AUDIO_RINGBUF_BYTES (16 * 1024)   /* waiting buffer: about 90 ms of music */
#define AUDIO_SCRATCH_BYTES 4096          /* biggest single piece of sound accepted */
#define AUDIO_TASK_STACK 4096
#define AUDIO_TASK_PRIO 10
/* How long a write to the DAC may wait for room, in milliseconds. (This
 * value is in milliseconds, not in system ticks. An earlier version
 * converted it to ticks by mistake, which made the wait 10 times shorter
 * than the time the DAC needs to play one buffer, so about 7% of the music
 * was lost.) */
#define AUDIO_I2S_WRITE_TIMEOUT_MS 50
#define AUDIO_SCO_IO_TIMEOUT_MS 20        /* the same for call sound and the microphone */

/* Everything the sound output keeps track of. */
struct audio_output_t {
i2s_chan_handle_t tx_handle;            /* sound going out to the DAC */
i2s_chan_handle_t rx_handle;            /* microphone sound coming in (calls only) */
SemaphoreHandle_t mutex;                /* lets only one task at a time use or change the DAC link */
RingbufHandle_t a2dp_ring;              /* music waiting to be played */
TaskHandle_t audio_task;
int16_t *a2dp_scratch;                  /* work copy of the piece of music being played */
size_t scratch_bytes;
volatile bool task_running;
_Atomic uint32_t processed_count;       /* pieces of music played (for status) */
_Atomic uint32_t drop_count;            /* pieces of music lost (for status) */
uint32_t rate;                          /* current sample rate (samples per second) */
uint32_t a2dp_rate;     /* sample rate the phone chose for music */
bool is_a2dp_mode;                      /* true = music, false = call */
bool initialized;                       /* the DAC link is set up and running */
uint8_t volume;                         /* 0-100 % */
bool muted;
int16_t sco_stereo_buf[480];            /* call sound copied to both left and right */
eq_processor_t *eq;                     /* equalizer (may be NULL) */
};

/* (Re)starts the link to the DAC at the given sample rate. a2dp = true sets
 * it up for stereo music (output only); false sets it up for a call (8 or
 * 16 kHz) with the microphone input as well. Returns false on failure. */
static bool i2s_configure(audio_output_t *ao, uint32_t rate, bool a2dp)
{
    if (ao->mutex) xSemaphoreTake(ao->mutex, portMAX_DELAY);

    if (ao->tx_handle != NULL) {
        i2s_channel_disable(ao->tx_handle);
        i2s_del_channel(ao->tx_handle);
        ao->tx_handle = NULL;
    }
    if (ao->rx_handle != NULL) {
        i2s_channel_disable(ao->rx_handle);
        i2s_del_channel(ao->rx_handle);
        ao->rx_handle = NULL;
    }
    ao->initialized = false;

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
    chan_cfg.auto_clear_after_cb = true;
    i2s_chan_handle_t *rx_handle_ptr = a2dp ? NULL : &ao->rx_handle;
    esp_err_t ret = i2s_new_channel(&chan_cfg, &ao->tx_handle, rx_handle_ptr);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2S new channel failed: %s", esp_err_to_name(ret));
        if (ao->mutex) xSemaphoreGive(ao->mutex);
        return false;
    }

    i2s_std_clk_config_t clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    i2s_std_slot_config_t slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
    i2s_std_gpio_config_t gpio_cfg = {
        .mclk = ORANGEBUS_I2S_MCLK,
        .bclk = ORANGEBUS_I2S_BCK,
        .ws   = ORANGEBUS_I2S_WS,
        .dout = ORANGEBUS_I2S_DATA,
        .din  = ORANGEBUS_I2S_MIC_DATA,
        .invert_flags = {0},
    };

    i2s_std_config_t std_cfg = {
        .clk_cfg  = clk_cfg,
        .slot_cfg = slot_cfg,
        .gpio_cfg = gpio_cfg,
    };

    ret = i2s_channel_init_std_mode(ao->tx_handle, &std_cfg);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2S init std mode failed: %s", esp_err_to_name(ret));
        i2s_del_channel(ao->tx_handle);
        ao->tx_handle = NULL;
        if (ao->mutex) xSemaphoreGive(ao->mutex);
        return false;
    }

    ret = i2s_channel_enable(ao->tx_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "I2S TX enable failed: %s", esp_err_to_name(ret));
        i2s_del_channel(ao->tx_handle);
        if (ao->rx_handle) {
            i2s_del_channel(ao->rx_handle);
            ao->rx_handle = NULL;
        }
        ao->tx_handle = NULL;
        if (ao->mutex) xSemaphoreGive(ao->mutex);
        return false;
    }

    if (ao->rx_handle != NULL && !a2dp) {
        ret = i2s_channel_init_std_mode(ao->rx_handle, &std_cfg);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "I2S RX init failed: %s", esp_err_to_name(ret));
            i2s_channel_disable(ao->tx_handle);
            i2s_del_channel(ao->tx_handle);
            i2s_del_channel(ao->rx_handle);
            ao->tx_handle = NULL;
            ao->rx_handle = NULL;
            if (ao->mutex) xSemaphoreGive(ao->mutex);
            return false;
        }
        ret = i2s_channel_enable(ao->rx_handle);
        if (ret != ESP_OK) {
            ESP_LOGE(TAG, "I2S RX enable failed: %s", esp_err_to_name(ret));
            i2s_channel_disable(ao->tx_handle);
            i2s_del_channel(ao->tx_handle);
            i2s_channel_disable(ao->rx_handle);
            i2s_del_channel(ao->rx_handle);
            ao->tx_handle = NULL;
            ao->rx_handle = NULL;
            if (ao->mutex) xSemaphoreGive(ao->mutex);
            return false;
        }
    }

    ao->is_a2dp_mode = a2dp;
    ao->rate = rate;
    ao->initialized = true;
    ESP_LOGI(TAG, "I2S configured: %luHz %s", rate, (ao->rx_handle != NULL) ? "stereo (TX+RX)" : "stereo (TX only)");

    if (ao->mutex) xSemaphoreGive(ao->mutex);
    return true;
}

/* Creates the sound output (volume 70 %, music mode). Returns NULL if there
 * is not enough memory. */
audio_output_t *audio_output_create(void)
{
    audio_output_t *ao = calloc(1, sizeof(audio_output_t));
    if (!ao) return NULL;
    ao->mutex = xSemaphoreCreateMutex();
    ao->volume = 70;
    ao->a2dp_rate = 44100;
    ao->is_a2dp_mode = true;
    ao->scratch_bytes = AUDIO_SCRATCH_BYTES;
    ao->a2dp_scratch = calloc(1, AUDIO_SCRATCH_BYTES);
    if (!ao->a2dp_scratch) {
        if (ao->mutex) vSemaphoreDelete(ao->mutex);
        free(ao);
        return NULL;
    }
    return ao;
}

/* Stops the sound output and frees everything it used. */
void audio_output_destroy(audio_output_t *ao)
{
    if (!ao) return;
    ao->task_running = false;
    if (ao->audio_task) {
        vTaskDelete(ao->audio_task);
        ao->audio_task = NULL;
    }
    if (ao->a2dp_ring) {
        vRingbufferDelete(ao->a2dp_ring);
        ao->a2dp_ring = NULL;
    }
    if (ao->tx_handle) {
        i2s_channel_disable(ao->tx_handle);
        i2s_del_channel(ao->tx_handle);
    }
    if (ao->rx_handle) {
        i2s_channel_disable(ao->rx_handle);
        i2s_del_channel(ao->rx_handle);
    }
    if (ao->a2dp_scratch) free(ao->a2dp_scratch);
    if (ao->mutex) vSemaphoreDelete(ao->mutex);
    free(ao);
}

/* Background task that plays music: takes each waiting piece of sound,
 * applies the equalizer and the volume, and sends it to the DAC. Because
 * this happens here and not inside Bluetooth's own task, slow sound work
 * cannot hold up Bluetooth or trigger the watchdog reset. */
static void audio_out_task(void *arg)
{
    audio_output_t *ao = (audio_output_t *)arg;
    while (ao->task_running) {
        size_t item_len = 0;
        uint8_t *item = (uint8_t *)xRingbufferReceive(ao->a2dp_ring, &item_len,
                                                      pdMS_TO_TICKS(100));
        if (!item) continue;
        uint32_t frame_len = (uint32_t)item_len;
        if (frame_len == 0 || frame_len > ao->scratch_bytes) {
            vRingbufferReturnItem(ao->a2dp_ring, item);
            atomic_fetch_add(&ao->drop_count, 1);
            continue;
        }
        memcpy(ao->a2dp_scratch, item, frame_len);
        vRingbufferReturnItem(ao->a2dp_ring, item);

        /* Read the current settings under the lock, then let it go while
         * the sound is being worked on. Holding it the whole time would make
         * Bluetooth wait when it switches between music and a call. */
        eq_processor_t *eq = NULL;
        uint8_t volume = 100;
        uint32_t rate = 0;
        if (ao->mutex) xSemaphoreTake(ao->mutex, portMAX_DELAY);
        /* Check again that we are still in music mode: a call may have
         * started (and switched the DAC to call settings) after this piece
         * of music arrived. Music played at call settings sounds badly
         * distorted. */
        bool ready = ao->initialized && ao->tx_handle != NULL && !ao->muted
            && ao->is_a2dp_mode;
        if (ready) {
            eq = ao->eq;
            volume = ao->volume;
            rate = ao->rate;
        }
        if (ao->mutex) xSemaphoreGive(ao->mutex);
        if (!ready) continue;

        int16_t *samples = ao->a2dp_scratch;
        uint32_t sample_count = frame_len / 2;

        /* Always pass the sound to the equalizer, even when it is off or
         * flat: it then leaves the sound untouched, but it needs to see
         * every piece to fade setting changes in and out smoothly instead
         * of switching with a click. */
        if (eq) {
            eq_processor_set_sample_rate(eq, rate);
            eq_processor_process(eq, samples, sample_count / 2);
        }

        if (volume < 100) {
            float scale = volume / 100.0f;
            for (uint32_t i = 0; i < sample_count; i++) {
                samples[i] = (int16_t)(samples[i] * scale);
            }
        }

        /* Take the lock again only for the write to the DAC (which waits at
         * most AUDIO_I2S_WRITE_TIMEOUT_MS), so a switch to call mode never
         * waits longer than that. */
        size_t written = 0;
        esp_err_t ret;
        if (ao->mutex) xSemaphoreTake(ao->mutex, portMAX_DELAY);
        if (ao->initialized && ao->tx_handle != NULL) {
            ret = i2s_channel_write(ao->tx_handle, samples, frame_len,
                                    &written, AUDIO_I2S_WRITE_TIMEOUT_MS);
        } else {
            ret = ESP_ERR_INVALID_STATE;
        }
        if (ao->mutex) xSemaphoreGive(ao->mutex);
        atomic_fetch_add(&ao->processed_count, 1);
        uint32_t done = atomic_load(&ao->processed_count);
        if (done % 500 == 0) {
            ESP_LOGD(TAG, "A2DP frames processed=%lu dropped=%lu last_len=%lu",
                     done, atomic_load(&ao->drop_count), frame_len);
        }
        if (ret != ESP_OK) {
            /* Log at most one line per second (with a count of the ones
             * skipped), so a stuck DAC cannot flood the log - or, with
             * LOG:ON, the Bluetooth debug link. */
            static uint32_t suppressed = 0;
            static TickType_t lastLog = 0;
            static bool logged = false;
            TickType_t nowTicks = xTaskGetTickCount();
            if (!logged || (nowTicks - lastLog) >= pdMS_TO_TICKS(1000)) {
                ESP_LOGE(TAG, "I2S write failed: %s (written=%u/%lu, +%lu not logged)",
                         esp_err_to_name(ret), written, frame_len, (unsigned long)suppressed);
                suppressed = 0;
                lastLog = nowTicks;
                logged = true;
            } else {
                suppressed++;
            }
        }
    }
    vTaskDelete(NULL);
}

/* Creates the music waiting buffer and starts the playing task (once). */
static bool audio_pipeline_start(audio_output_t *ao)
{
    if (!ao || ao->audio_task) return true;
    if (!ao->a2dp_ring) {
        ao->a2dp_ring = xRingbufferCreate(AUDIO_RINGBUF_BYTES, RINGBUF_TYPE_BYTEBUF);
        if (!ao->a2dp_ring) {
            ESP_LOGE(TAG, "A2DP ringbuffer create failed");
            return false;
        }
    }
    ao->task_running = true;
    BaseType_t ok = xTaskCreate(audio_out_task, "audio_out", AUDIO_TASK_STACK,
                                ao, AUDIO_TASK_PRIO, &ao->audio_task);
    if (ok != pdPASS) {
        ESP_LOGE(TAG, "audio_out task create failed");
        ao->task_running = false;
        ao->audio_task = NULL;
        return false;
    }
    return true;
}

/* Sets up the DAC link at the given sample rate (above 16 kHz means music,
 * otherwise a call) and starts the playing task. */
esp_err_t audio_output_init(audio_output_t *ao, uint32_t rate)
{
    if (!ao) return ESP_ERR_INVALID_ARG;
    if (rate > 16000) ao->a2dp_rate = rate;
    if (!i2s_configure(ao, rate, rate > 16000)) return ESP_FAIL;
    if (!audio_pipeline_start(ao)) return ESP_FAIL;
    return ESP_OK;
}

/* Connects the equalizer that music passes through. */
void audio_output_set_eq(audio_output_t *ao, eq_processor_t *eq)
{
    if (ao) ao->eq = eq;
}

/* Switches to music mode (for example after a call ends). */
void audio_output_switch_a2dp(audio_output_t *ao)
{
    if (!ao) return;
    uint32_t rate = ao->a2dp_rate;
    if (!ao->is_a2dp_mode || !ao->initialized || ao->rate != rate) {
        i2s_configure(ao, rate, true);
    }
}

/* Turns the phone's sample rate code (for the standard SBC music format)
 * into samples per second. 0 = not understood. */
static uint32_t sbc_rate_hz(uint8_t sampFreq)
{
    if (sampFreq & ESP_A2D_SBC_CIE_SF_48K) return 48000;
    if (sampFreq & ESP_A2D_SBC_CIE_SF_44K) return 44100;
    if (sampFreq & ESP_A2D_SBC_CIE_SF_32K) return 32000;
    if (sampFreq & ESP_A2D_SBC_CIE_SF_16K) return 16000;
    return 0;
}

/* Called when the phone tells us which music format and sample rate it
 * will send. */
void audio_output_set_a2dp_codec(audio_output_t *ao, uint8_t codecType, uint8_t sbcSampFreq)
{
    if (!ao) return;
    uint32_t rate = (codecType == ESP_A2D_MCT_SBC) ? sbc_rate_hz(sbcSampFreq) : 0;
    if (rate == 0) {
        ESP_LOGW(TAG, "A2DP codec type %u / freq bits 0x%X not understood, keeping %lu Hz",
                 codecType, sbcSampFreq, (unsigned long)ao->a2dp_rate);
        return;
    }
    ESP_LOGI(TAG, "A2DP codec: SBC %lu Hz", (unsigned long)rate);
    ao->a2dp_rate = rate;
    /* If music is already playing at another rate, switch right away.
     * During a call, the new rate is used when the call ends. */
    if (ao->is_a2dp_mode && ao->initialized && ao->rate != rate) {
        i2s_configure(ao, rate, true);
    }
}

/* Current sample rate (samples per second). */
uint32_t audio_output_get_rate(const audio_output_t *ao)
{
    return ao ? ao->rate : 0;
}

/* Switches to call mode: 16 kHz for wide-band (better quality) calls, 8 kHz
 * for normal ones. */
void audio_output_switch_sco(audio_output_t *ao, bool msbc)
{
    if (!ao) return;
    uint32_t rate = msbc ? 16000 : 8000;
    if (!ao->is_a2dp_mode && ao->initialized && ao->rate == rate) return;
    i2s_configure(ao, rate, false);
}

/* Sets the volume, 0-100 %. */
void audio_output_set_volume(audio_output_t *ao, uint8_t vol)
{
    if (!ao) return;
    if (vol > 100) vol = 100;
    ao->volume = vol;
}

/* Raises or lowers the volume by delta %, staying within 0-100 %. */
void audio_output_adjust_volume(audio_output_t *ao, int8_t delta)
{
    if (!ao) return;
    int16_t v = (int16_t)ao->volume + delta;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    ao->volume = (uint8_t)v;
}

/* Mutes or unmutes the sound. */
void audio_output_set_mute(audio_output_t *ao, bool mute)
{
    if (ao) ao->muted = mute;
}

/* Mutes if the sound is on, unmutes if it is muted. */
void audio_output_toggle_mute(audio_output_t *ao)
{
    if (ao) ao->muted = !ao->muted;
}

uint8_t audio_output_get_volume(const audio_output_t *ao)
{
    return ao ? ao->volume : 0;
}

bool audio_output_is_muted(const audio_output_t *ao)
{
    return ao ? ao->muted : true;
}

bool audio_output_is_a2dp_mode(const audio_output_t *ao)
{
    return ao ? ao->is_a2dp_mode : true;
}

uint32_t audio_output_get_drop_count(const audio_output_t *ao)
{
    return ao ? atomic_load(&ao->drop_count) : 0;
}

uint32_t audio_output_get_processed_count(const audio_output_t *ao)
{
    return ao ? atomic_load(&ao->processed_count) : 0;
}

/* Called by Bluetooth (in its own task) with each piece of music. It must
 * not change the data or wait for anything: the piece is copied into the
 * waiting buffer and the function returns at once. The playing task does
 * the rest. */
void audio_output_a2dp_data_cb(audio_output_t *ao, const uint8_t *data, uint32_t len)
{
    if (!ao || !data || len == 0) return;
    if (!ao->a2dp_ring || !ao->task_running) return;
    if (ao->muted) return;
    /* During a call the DAC runs at call settings. Music sent to it then
     * would badly distort the call, so it is thrown away. */
    if (!ao->is_a2dp_mode) return;
    if (len > ao->scratch_bytes) {
        atomic_fetch_add(&ao->drop_count, 1);
        return;
    }
    /* Never wait: if the waiting buffer is full, the piece is lost (and
     * counted) rather than holding up Bluetooth. */
    if (xRingbufferSend(ao->a2dp_ring, data, len, 0) != pdTRUE) {
        atomic_fetch_add(&ao->drop_count, 1);
    }
}

/* Called by Bluetooth with each piece of call sound from the phone. The
 * sound is mono, so it is copied to both the left and right channel, set
 * to the current volume and sent straight to the DAC. */
void audio_output_hfp_recv_cb(audio_output_t *ao, const uint8_t *data, uint32_t len)
{
    if (!ao || !data || len == 0) return;
    if (ao->mutex && !xSemaphoreTake(ao->mutex, pdMS_TO_TICKS(10))) return;
    /* Check under the lock that we really are in call mode, so call sound
     * can never reach the DAC while it is set up for music. */
    if (ao->muted || !ao->initialized || ao->tx_handle == NULL || ao->is_a2dp_mode) {
        if (ao->mutex) xSemaphoreGive(ao->mutex);
        return;
    }

    uint32_t mono_samples = len / 2;
    if (mono_samples > 240) mono_samples = 240;
    uint32_t stereo_len = mono_samples * 4;

    const int16_t *mono = (const int16_t *)data;
    float scale = ao->volume / 100.0f;
    for (uint32_t i = 0; i < mono_samples; i++) {
        int16_t scaled = (int16_t)(mono[i] * scale);
        ao->sco_stereo_buf[i * 2]     = scaled;
        ao->sco_stereo_buf[i * 2 + 1] = scaled;
    }
    /* We are in Bluetooth's task and hold the lock, so the wait is limited
     * (to AUDIO_SCO_IO_TIMEOUT_MS). One piece of call sound lasts 15 ms, so
     * sound is only lost if the DAC is really stuck. */
    size_t written = 0;
    i2s_channel_write(ao->tx_handle, ao->sco_stereo_buf, stereo_len, &written, AUDIO_SCO_IO_TIMEOUT_MS);

    if (ao->mutex) xSemaphoreGive(ao->mutex);
}

/* Called by Bluetooth when it wants microphone sound to send to the phone.
 * Reads the microphone, keeps only one channel (the phone expects mono) and
 * fills the buffer; sends silence if the microphone is not available. */
uint32_t audio_output_hfp_send_cb(audio_output_t *ao, uint8_t *data, uint32_t len)
{
    if (!data || len == 0) return 0;
    if (!ao || !ao->initialized || ao->rx_handle == NULL) {
        memset(data, 0, len);
        return len;
    }

    uint32_t mono_samples = len / 2;
    if (mono_samples == 0) {
        memset(data, 0, len);
        return len;
    }

    size_t stereo_bytes = mono_samples * 4;
    if (stereo_bytes > 960) {
        stereo_bytes = 960;
        mono_samples = 240;
    }

    int16_t stereo_buf[240 * 2];
    size_t bytes_read = 0;
    esp_err_t ret = i2s_channel_read(ao->rx_handle, stereo_buf, stereo_bytes, &bytes_read, AUDIO_SCO_IO_TIMEOUT_MS);
    if (ret != ESP_OK || bytes_read < stereo_bytes) {
        memset(data, 0, len);
        return len;
    }

    int16_t *mono = (int16_t *)data;
    for (uint32_t i = 0; i < mono_samples; i++) {
        mono[i] = stereo_buf[i * 2];
    }

    return len;
}
