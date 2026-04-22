#include "tts_player.h"

#include <stdint.h>
#include <string.h>

#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "picotts.h"

#define TTS_STEREO_CHUNK_FRAMES 256
#define TTS_I2S_DMA_DESC_NUM 8

static const char *TAG = "tts_player";

static tts_player_config_t s_config = TTS_PLAYER_DEFAULT_CONFIG();
static i2s_chan_handle_t s_i2s_tx;
static SemaphoreHandle_t s_idle_sem;

static int16_t s_stereo_buf[TTS_STEREO_CHUNK_FRAMES * 2];
static volatile tts_player_state_t s_state = TTS_PLAYER_STATE_UNINITIALIZED;
static volatile uint8_t s_volume_percent = 70;
static volatile bool s_initialized;
static volatile bool s_paused;
static volatile bool s_stop_requested;

static void tts_player_set_state(tts_player_state_t state)
{
    s_state = state;
}

static int16_t apply_volume(int16_t sample)
{
    int32_t value = ((int32_t)sample * s_volume_percent) / 100;

    if (value > INT16_MAX) {
        return INT16_MAX;
    }
    if (value < INT16_MIN) {
        return INT16_MIN;
    }
    return (int16_t)value;
}

static void drain_idle_signal(void)
{
    if (!s_idle_sem) {
        return;
    }

    while (xSemaphoreTake(s_idle_sem, 0) == pdTRUE) {
    }
}

static void write_silence(void)
{
    if (!s_i2s_tx) {
        return;
    }

    memset(s_stereo_buf, 0, sizeof(s_stereo_buf));
    size_t bytes_written = 0;
    (void)i2s_channel_write(
        s_i2s_tx,
        s_stereo_buf,
        sizeof(s_stereo_buf),
        &bytes_written,
        pdMS_TO_TICKS(100));
}

static void tts_output_cb(int16_t *samples, unsigned count)
{
    while (count > 0) {
        while (s_paused && !s_stop_requested) {
            vTaskDelay(pdMS_TO_TICKS(20));
        }

        if (s_stop_requested) {
            return;
        }

        unsigned frames = count > TTS_STEREO_CHUNK_FRAMES ? TTS_STEREO_CHUNK_FRAMES : count;

        for (unsigned i = 0; i < frames; ++i) {
            int16_t sample = apply_volume(samples[i]);
            s_stereo_buf[i * 2] = sample;
            s_stereo_buf[i * 2 + 1] = sample;
        }

        size_t bytes_written = 0;
        esp_err_t err = i2s_channel_write(
            s_i2s_tx,
            s_stereo_buf,
            frames * 2 * sizeof(int16_t),
            &bytes_written,
            portMAX_DELAY);

        if (err != ESP_OK) {
            ESP_LOGE(TAG, "I2S write failed: %s", esp_err_to_name(err));
            tts_player_set_state(TTS_PLAYER_STATE_ERROR);
            return;
        }

        samples += frames;
        count -= frames;
    }
}

static void tts_idle_cb(void)
{
    if (s_state == TTS_PLAYER_STATE_PLAYING || s_state == TTS_PLAYER_STATE_PAUSED) {
        tts_player_set_state(TTS_PLAYER_STATE_READY);
    }

    if (s_idle_sem) {
        xSemaphoreGive(s_idle_sem);
    }

    ESP_LOGI(TAG, "TTS playback finished");
}

static void tts_error_cb(void)
{
    tts_player_set_state(TTS_PLAYER_STATE_ERROR);

    if (s_idle_sem) {
        xSemaphoreGive(s_idle_sem);
    }

    ESP_LOGE(TAG, "PicoTTS task stopped after an internal error");
}

static esp_err_t i2s_init(void)
{
    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = TTS_I2S_DMA_DESC_NUM;
    chan_cfg.dma_frame_num = TTS_STEREO_CHUNK_FRAMES;

    esp_err_t err = i2s_new_channel(&chan_cfg, &s_i2s_tx, NULL);
    if (err != ESP_OK) {
        return err;
    }

    i2s_std_config_t std_cfg = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(PICOTTS_SAMPLE_FREQ_HZ),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
            I2S_DATA_BIT_WIDTH_16BIT,
            I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {
            .mclk = I2S_GPIO_UNUSED,
            .bclk = s_config.bclk_gpio,
            .ws = s_config.ws_gpio,
            .dout = s_config.dout_gpio,
            .din = I2S_GPIO_UNUSED,
            .invert_flags = {
                .mclk_inv = false,
                .bclk_inv = false,
                .ws_inv = false,
            },
        },
    };

    err = i2s_channel_init_std_mode(s_i2s_tx, &std_cfg);
    if (err != ESP_OK) {
        i2s_del_channel(s_i2s_tx);
        s_i2s_tx = NULL;
        return err;
    }

    err = i2s_channel_enable(s_i2s_tx);
    if (err != ESP_OK) {
        i2s_del_channel(s_i2s_tx);
        s_i2s_tx = NULL;
        return err;
    }

    ESP_LOGI(
        TAG,
        "I2S ready: BCLK=%d WS=%d DOUT=%d rate=%d Hz",
        s_config.bclk_gpio,
        s_config.ws_gpio,
        s_config.dout_gpio,
        PICOTTS_SAMPLE_FREQ_HZ);

    return ESP_OK;
}

static void i2s_deinit(void)
{
    if (!s_i2s_tx) {
        return;
    }

    (void)i2s_channel_disable(s_i2s_tx);
    (void)i2s_del_channel(s_i2s_tx);
    s_i2s_tx = NULL;
}

static esp_err_t picotts_start(void)
{
    if (!picotts_init(s_config.tts_task_priority, tts_output_cb, s_config.tts_task_core)) {
        return ESP_FAIL;
    }

    picotts_set_idle_notify(tts_idle_cb);
    picotts_set_error_notify(tts_error_cb);
    return ESP_OK;
}

esp_err_t tts_player_init(const tts_player_config_t *config)
{
    if (s_initialized) {
        return ESP_OK;
    }

    if (config) {
        if (config->volume_percent > 100) {
            return ESP_ERR_INVALID_ARG;
        }
        s_config = *config;
    }

    s_volume_percent = s_config.volume_percent;
    s_paused = false;
    s_stop_requested = false;

    if (!s_idle_sem) {
        s_idle_sem = xSemaphoreCreateBinary();
        if (!s_idle_sem) {
            return ESP_ERR_NO_MEM;
        }
    }

    esp_err_t err = i2s_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2S init failed: %s", esp_err_to_name(err));
        tts_player_set_state(TTS_PLAYER_STATE_ERROR);
        return err;
    }

    err = picotts_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "PicoTTS init failed. Check PSRAM and picotts partitions.");
        i2s_deinit();
        tts_player_set_state(TTS_PLAYER_STATE_ERROR);
        return err;
    }

    s_initialized = true;
    tts_player_set_state(TTS_PLAYER_STATE_READY);

    ESP_LOGI(TAG, "TTS player ready");
    return ESP_OK;
}

esp_err_t tts_player_deinit(void)
{
    if (!s_initialized) {
        return ESP_OK;
    }

    s_stop_requested = true;
    s_paused = false;

    picotts_shutdown();
    i2s_deinit();

    s_initialized = false;
    s_stop_requested = false;
    tts_player_set_state(TTS_PLAYER_STATE_UNINITIALIZED);

    return ESP_OK;
}

esp_err_t tts_player_play_text(const char *text)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!text) {
        return ESP_ERR_INVALID_ARG;
    }

    size_t len = strlen(text);
    if (len == 0) {
        return ESP_OK;
    }

    drain_idle_signal();
    s_stop_requested = false;
    s_paused = false;
    tts_player_set_state(TTS_PLAYER_STATE_PLAYING);

    picotts_add(text, len + 1);
    return ESP_OK;
}

esp_err_t tts_player_stop(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }

    s_stop_requested = true;
    s_paused = false;

    picotts_shutdown();
    write_silence();

    esp_err_t err = picotts_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "PicoTTS restart failed after stop");
        i2s_deinit();
        s_initialized = false;
        s_stop_requested = false;
        tts_player_set_state(TTS_PLAYER_STATE_ERROR);
        return err;
    }

    s_stop_requested = false;
    drain_idle_signal();
    tts_player_set_state(TTS_PLAYER_STATE_READY);

    ESP_LOGI(TAG, "TTS stopped");
    return ESP_OK;
}

esp_err_t tts_player_clear_queue(void)
{
    return tts_player_stop();
}

esp_err_t tts_player_pause(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_state != TTS_PLAYER_STATE_PLAYING) {
        return ESP_ERR_INVALID_STATE;
    }

    s_paused = true;
    tts_player_set_state(TTS_PLAYER_STATE_PAUSED);
    return ESP_OK;
}

esp_err_t tts_player_resume(void)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_state != TTS_PLAYER_STATE_PAUSED) {
        return ESP_ERR_INVALID_STATE;
    }

    s_paused = false;
    tts_player_set_state(TTS_PLAYER_STATE_PLAYING);
    return ESP_OK;
}

esp_err_t tts_player_set_volume(uint8_t volume_percent)
{
    if (volume_percent > 100) {
        return ESP_ERR_INVALID_ARG;
    }

    s_volume_percent = volume_percent;
    return ESP_OK;
}

uint8_t tts_player_get_volume(void)
{
    return s_volume_percent;
}

bool tts_player_is_busy(void)
{
    return s_state == TTS_PLAYER_STATE_PLAYING || s_state == TTS_PLAYER_STATE_PAUSED;
}

tts_player_state_t tts_player_get_state(void)
{
    return s_state;
}

const char *tts_player_state_name(tts_player_state_t state)
{
    switch (state) {
    case TTS_PLAYER_STATE_UNINITIALIZED:
        return "uninitialized";
    case TTS_PLAYER_STATE_READY:
        return "ready";
    case TTS_PLAYER_STATE_PLAYING:
        return "playing";
    case TTS_PLAYER_STATE_PAUSED:
        return "paused";
    case TTS_PLAYER_STATE_ERROR:
        return "error";
    default:
        return "unknown";
    }
}

esp_err_t tts_player_wait_idle(TickType_t ticks_to_wait)
{
    if (!s_initialized) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!tts_player_is_busy()) {
        return ESP_OK;
    }

    return xSemaphoreTake(s_idle_sem, ticks_to_wait) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}
