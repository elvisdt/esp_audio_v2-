# ESP32-S3 PicoTTS Audio Player

Proyecto base para generar voz TTS en un ESP32-S3 usando PicoTTS y reproducirla por I2S hacia un DAC PCM5102. La salida analogica del PCM5102 se conecta a un amplificador PAM8403.

## Hardware usado

- ESP32-S3 con flash de 8 MB.
- PSRAM recomendada y practicamente necesaria para PicoTTS.
- DAC I2S PCM5102.
- Amplificador PAM8403.
- Parlante de 4 u 8 ohm, segun el modulo PAM8403.
- Fuente estable para el PAM8403, normalmente 5 V.

## Importante: I2S, no I2C

El PCM5102 no recibe audio por I2C. Recibe audio digital por I2S:

- `BCLK` o `BCK`: reloj de bits.
- `LRCK`, `LCK`, `WS` o `WSEL`: seleccion izquierda/derecha.
- `DIN`, `DATA` o `SD`: datos de audio.

I2C solo seria necesario si agregas otro modulo, por ejemplo una pantalla, botones, expansor GPIO o algun codec que tenga registros de control. Para este DAC PCM5102, el audio sale por I2S.

## Conexiones

### ESP32-S3 a PCM5102

Configuracion actual del codigo:

| ESP32-S3 | PCM5102 | Funcion |
| --- | --- | --- |
| GPIO16 | BCK / BCLK | I2S bit clock |
| GPIO17 | LCK / LRCK / WS | I2S word select |
| GPIO18 | DIN / DATA | I2S data out |
| 3V3 | VCC / VIN | Alimentacion del DAC |
| GND | GND | Tierra comun |

Notas:

- Si tu modulo PCM5102 acepta 5 V en `VIN`, tambien puede alimentarse con 5 V, pero la opcion mas segura para senales con ESP32-S3 es 3.3 V si el modulo lo permite.
- `MCLK` o `SCK` no se usa en este proyecto. Muchos modulos PCM5102 funcionan sin MCLK. Si tu placa expone `SCK`, revisa el silk/manual del modulo; normalmente se deja sin conectar o fijo segun el diseno del modulo.
- Todos los GND deben estar unidos: ESP32-S3, PCM5102, PAM8403 y fuente.

### PCM5102 a PAM8403

| PCM5102 | PAM8403 | Funcion |
| --- | --- | --- |
| LOUT / L | L-IN | Audio analogico izquierdo |
| ROUT / R | R-IN | Audio analogico derecho |
| GND | GND / audio GND | Tierra de audio |

### PAM8403 a parlantes y alimentacion

| PAM8403 | Conexion |
| --- | --- |
| VCC | 5 V recomendado |
| GND | GND comun |
| L+ / L- | Parlante izquierdo |
| R+ / R- | Parlante derecho |

No conectes `L-` o `R-` a GND. En el PAM8403 las salidas de parlante son diferenciales.

## Configuracion de pines

Los pines estan definidos en [main/tts_player.h](main/tts_player.h) como configuracion por defecto:

```c
#define TTS_PLAYER_DEFAULT_CONFIG() \
    { \
        .bclk_gpio = GPIO_NUM_16, \
        .ws_gpio = GPIO_NUM_17, \
        .dout_gpio = GPIO_NUM_18, \
        .volume_percent = 70, \
        .tts_task_priority = 5, \
        .tts_task_core = 1, \
    }
```

Tambien se pueden cambiar desde [main/main.c](main/main.c):

```c
tts_player_config_t player_config = TTS_PLAYER_DEFAULT_CONFIG();
player_config.bclk_gpio = GPIO_NUM_16;
player_config.ws_gpio = GPIO_NUM_17;
player_config.dout_gpio = GPIO_NUM_18;
player_config.volume_percent = 70;

ESP_ERROR_CHECK(tts_player_init(&player_config));
```

## Tabla de particiones

El proyecto usa [partitions.csv](partitions.csv) para flash de 8 MB:

```csv
# Name,     Type, SubType, Offset,   Size,     Flags
nvs,        data, nvs,     0x9000,   0x6000,
phy_init,   data, phy,     0xf000,   0x1000,
factory,    app,  factory, 0x10000,  0x300000,
picotts_ta, 0x40, 0x0,     0x310000, 0x0A0000,
picotts_sg, 0x40, 0x1,     0x3B0000, 0x0D0000,
storage,    data, spiffs,  0x480000, 0x380000,
```

PicoTTS necesita dos recursos binarios:

- `picotts_ta`: recurso de analisis de texto.
- `picotts_sg`: recurso de generacion de senal.

Estos recursos se flashean como particiones separadas para no hacer crecer demasiado el binario principal.

## Como funciona el codigo

La aplicacion esta separada en dos partes:

- [main/tts_player.c](main/tts_player.c): modulo del reproductor. Inicializa I2S, arranca PicoTTS, recibe muestras PCM y las escribe al DAC.
- [main/main.c](main/main.c): ejemplo de uso. Solo configura el reproductor e invoca funciones como play, pause, resume y stop.

Flujo interno:

1. `tts_player_init()` configura I2S en modo master.
2. PicoTTS genera audio PCM mono de 16 bits a 16000 Hz.
3. El callback `tts_output_cb()` recibe las muestras generadas.
4. El codigo duplica cada muestra mono a los canales izquierdo y derecho.
5. Las muestras estereo se envian por I2S al PCM5102.
6. El PCM5102 convierte el audio digital a audio analogico.
7. El PAM8403 amplifica la senal analogica para mover los parlantes.

## API del reproductor

Declarada en [main/tts_player.h](main/tts_player.h):

```c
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
```

Ejemplo minimo:

```c
tts_player_config_t config = TTS_PLAYER_DEFAULT_CONFIG();

ESP_ERROR_CHECK(tts_player_init(&config));
ESP_ERROR_CHECK(tts_player_set_volume(70));
ESP_ERROR_CHECK(tts_player_play_text("Hola desde Pico TTS."));
ESP_ERROR_CHECK(tts_player_wait_idle(pdMS_TO_TICKS(15000)));
```

Ejemplo de control:

```c
ESP_ERROR_CHECK(tts_player_play_text("Texto largo de prueba."));
vTaskDelay(pdMS_TO_TICKS(1000));

ESP_ERROR_CHECK(tts_player_pause());
vTaskDelay(pdMS_TO_TICKS(1000));

ESP_ERROR_CHECK(tts_player_resume());
vTaskDelay(pdMS_TO_TICKS(1000));

ESP_ERROR_CHECK(tts_player_stop());
```

Nota sobre `stop` y `clear_queue`: la libreria `jmattsson/picotts` no expone una funcion nativa para limpiar la cola. Por eso este modulo implementa `stop` haciendo `picotts_shutdown()` y luego reiniciando PicoTTS. Asi se corta la voz actual y se descarta cualquier texto pendiente.

## Compilar y flashear

Este proyecto fue probado con ESP-IDF 5.5.4.

Primero carga el entorno de ESP-IDF:

```bash
source /home/elv/.espressif/v5.5.4/esp-idf/export.sh
```

Luego compila:

```bash
cd /home/elv/malek/esp-idf/esp_audio_v2
idf.py build
```

Flashea y abre monitor:

```bash
idf.py -p /dev/ttyACM0 flash monitor
```

Si el puerto no es `/dev/ttyACM0`, revisa:

```bash
ls /dev/ttyACM* /dev/ttyUSB*
```

El comando de flash debe incluir tambien los recursos de PicoTTS:

```text
0x310000 build/esp-idf/jmattsson__picotts/picotts_ta.bin
0x3b0000 build/esp-idf/jmattsson__picotts/picotts_sg.bin
```

## Dependencia PicoTTS

La dependencia esta en [main/idf_component.yml](main/idf_component.yml):

```yaml
dependencies:
  jmattsson/picotts: "^1.1.3"
```

Si `idf.py` no existe en la terminal, falta cargar el entorno:

```bash
source /home/elv/.espressif/v5.5.4/esp-idf/export.sh
```

## PSRAM

PicoTTS necesita alrededor de 1.1 MB de RAM para inicializar el motor. En un ESP32-S3 sin PSRAM puede fallar con:

```text
PicoTTS init failed. Check PSRAM and picotts partitions.
```

Si aparece ese error:

1. Verifica que tu modulo ESP32-S3 tenga PSRAM fisica.
2. Verifica si tu PSRAM es Octal o Quad.
3. Ajusta la configuracion en `idf.py menuconfig` si el modo no coincide.
4. Confirma que las particiones `picotts_ta` y `picotts_sg` se flashearon.

## Problemas comunes

### No se escucha nada

- Revisa que `GND` sea comun entre todos los modulos.
- Revisa `BCLK`, `LRCK/WS` y `DIN`.
- Revisa que el PCM5102 este alimentado.
- Revisa que la entrada del PAM8403 venga desde `LOUT/ROUT` del PCM5102, no desde pines I2S.
- Sube el volumen con `tts_player_set_volume(80)`.

### Hay ruido fuerte

- Baja el volumen del TTS.
- Revisa alimentacion del PAM8403.
- Usa cables cortos para audio analogico.
- Manten separada la alimentacion del amplificador si mete ruido al ESP32-S3.

### El build falla con `idf.py: command not found`

Carga ESP-IDF antes de compilar:

```bash
source /home/elv/.espressif/v5.5.4/esp-idf/export.sh
```

### El build falla con otra version de IDF

Usa ESP-IDF 5.5.4 para este proyecto:

```bash
source /home/elv/.espressif/v5.5.4/esp-idf/export.sh
idf.py build
```
