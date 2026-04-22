#ifndef TTS_PLAYER_H
#define TTS_PLAYER_H

#include <stdbool.h>
#include <stdint.h>

#include "driver/gpio.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    TTS_PLAYER_STATE_UNINITIALIZED = 0,
    TTS_PLAYER_STATE_READY,
    TTS_PLAYER_STATE_PLAYING,
    TTS_PLAYER_STATE_PAUSED,
    TTS_PLAYER_STATE_ERROR,
} tts_player_state_t;

typedef struct {
    gpio_num_t bclk_gpio;
    gpio_num_t ws_gpio;
    gpio_num_t dout_gpio;
    uint8_t volume_percent;
    unsigned tts_task_priority;
    int tts_task_core;
} tts_player_config_t;

#define TTS_PLAYER_DEFAULT_CONFIG() \
    { \
        .bclk_gpio = GPIO_NUM_16, \
        .ws_gpio = GPIO_NUM_17, \
        .dout_gpio = GPIO_NUM_18, \
        .volume_percent = 70, \
        .tts_task_priority = 5, \
        .tts_task_core = 1, \
    }

esp_err_t tts_player_init(const tts_player_config_t *config);
esp_err_t tts_player_deinit(void);

esp_err_t tts_player_play_text(const char *text);
esp_err_t tts_player_stop(void);
esp_err_t tts_player_clear_queue(void);

esp_err_t tts_player_pause(void);
esp_err_t tts_player_resume(void);

esp_err_t tts_player_set_volume(uint8_t volume_percent);
uint8_t tts_player_get_volume(void);

bool tts_player_is_busy(void);
tts_player_state_t tts_player_get_state(void);
const char *tts_player_state_name(tts_player_state_t state);

esp_err_t tts_player_wait_idle(TickType_t ticks_to_wait);

#ifdef __cplusplus
}
#endif

#endif
