#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "tts_player.h"

static const char *TAG = "main";

static void speak_example(void)
{
    ESP_ERROR_CHECK(tts_player_play_text(
        "Hola. El reproductor de voz esta funcionando con ESP32 S3, Pico TTS y salida I dos S."));
    ESP_ERROR_CHECK(tts_player_wait_idle(pdMS_TO_TICKS(15000)));

    ESP_ERROR_CHECK(tts_player_play_text("Ahora voy a pausar la reproduccion."));
    vTaskDelay(pdMS_TO_TICKS(900));
    ESP_ERROR_CHECK_WITHOUT_ABORT(tts_player_pause());
    vTaskDelay(pdMS_TO_TICKS(1200));
    ESP_ERROR_CHECK_WITHOUT_ABORT(tts_player_resume());
    ESP_ERROR_CHECK(tts_player_wait_idle(pdMS_TO_TICKS(15000)));

    ESP_ERROR_CHECK(tts_player_play_text("Esta frase se va a detener antes de terminar."));
    vTaskDelay(pdMS_TO_TICKS(900));
    ESP_ERROR_CHECK(tts_player_stop());
}

void app_main(void)
{
    ESP_LOGI(TAG, "Free internal heap: %u bytes", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    ESP_LOGI(TAG, "Free PSRAM heap: %u bytes", heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    tts_player_config_t player_config = TTS_PLAYER_DEFAULT_CONFIG();
    player_config.bclk_gpio = GPIO_NUM_16;
    player_config.ws_gpio = GPIO_NUM_17;
    player_config.dout_gpio = GPIO_NUM_18;
    player_config.volume_percent = 70;

    ESP_ERROR_CHECK(tts_player_init(&player_config));

    speak_example();

    while (true) {
        ESP_LOGI(TAG, "TTS state: %s", tts_player_state_name(tts_player_get_state()));
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
