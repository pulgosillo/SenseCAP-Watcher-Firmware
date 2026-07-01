# Firmware Map

Documento de inspeccion para planificar cambios futuros sobre el firmware del SenseCAP Watcher. Este sprint no modifica codigo funcional ni CMake.

## 1. Estructura general del repositorio

- `components/`: componentes reutilizables del firmware y dependencias vendorizadas.
  - `components/sensecap-watcher/`: BSP del Watcher: LCD, LVGL, touch/knob, audio, SD/SPIFFS, energia y cliente SSCMA/Himax.
  - `components/sscma_client/`: cliente de comunicacion con el coprocesador de vision SSCMA/Himax por SPI/I2C/UART.
  - `components/lvgl/`: LVGL.
  - `components/esp_lvgl_port/`: integracion LVGL con ESP-IDF.
  - `components/rlottie/`: libreria rlottie disponible en el repo, pero no se ve usada por `factory_firmware`.
  - `components/byte_track/`, `components/esp_jpeg_simd/`, `components/esp_lcd_touch_chsc6x/`, `components/knob/`: soporte adicional.
- `examples/`: aplicaciones de ejemplo.
  - `examples/factory_firmware/`: firmware principal/factory del Watcher.
  - `examples/openai-realtime/`: ejemplo separado con Wi-Fi, HTTP y WebRTC/OpenAI Realtime; no forma parte de `factory_firmware`.
  - Otros ejemplos: `get_started`, `lvgl_demo`, `qrcode_reader`, `speech_recognize`, `sscma_client_*`, etc.
- `.github/workflows/`: CI del repo.
- `README.md`, `LICENSE`: documentacion raiz.

## 2. Ruta exacta del ejemplo factory_firmware

Ruta exacta:

```text
examples/factory_firmware
```

Archivos y carpetas clave:

- `examples/factory_firmware/CMakeLists.txt`
- `examples/factory_firmware/main/CMakeLists.txt`
- `examples/factory_firmware/main/main.c`
- `examples/factory_firmware/main/app/`
- `examples/factory_firmware/main/view/`
- `examples/factory_firmware/main/task_flow_engine/`
- `examples/factory_firmware/main/task_flow_module/`
- `examples/factory_firmware/spiffs/`

## 3. Punto de entrada principal de factory_firmware

El punto de entrada es:

```text
examples/factory_firmware/main/main.c
```

Funcion:

```c
void app_main(void)
```

Flujo observado:

1. Configura logs opcionales.
2. Imprime banner/version de app.
3. Configura hooks de `cJSON` para usar PSRAM.
4. Crea `app_event_loop_handle` con `esp_event_loop_create`.
5. Lanza `task_app_init` con `xTaskCreatePinnedToCore(..., core 1)`.
6. Entra en un bucle infinito que cada 10 s puede imprimir memoria, heap por tarea, task stats y event loop profiling si estan habilitados por Kconfig.

## 4. Sistema de inicializacion de la app

La inicializacion se divide en tres niveles dentro de `examples/factory_firmware/main/main.c`:

- `task_app_init()`
  - llama a `board_init()`
  - llama a `view_init()`
  - llama a `app_init()`
  - postea `VIEW_EVENT_INFO_OBTAIN`
  - registra eventos de shutdown/reboot
  - termina con `vTaskDelete(NULL)`
- `board_init()`
  - `storage_init()`
  - `factory_info_init()`
  - `bsp_spiffs_init(DRV_BASE_PATH_FLASH, 100)`
  - `bsp_io_expander_init()`
  - `bsp_sdcard_init_default()` si hay SD
  - `bsp_lvgl_init()`
  - `bsp_rgb_init()`
  - `bsp_codec_init()`
  - `bsp_sscma_client_init()` y `sscma_client_init()`
  - `bsp_rtc_init()`
  - `bsp_codec_volume_set(100, NULL)`
  - `app_device_info_init_early()`
- `app_init()`
  - crea el event loop por defecto de ESP-IDF con `esp_event_loop_create_default()`
  - inicializa audio, RGB, device info, SenseCraft, OTA, taskflow, voice interaction, Wi-Fi, time, AT commands, BLE, comandos y sensores.

El event loop propio de la app se declara en:

```text
examples/factory_firmware/main/event_loops.h
```

Bases de eventos:

- `VIEW_EVENT_BASE`
- `CTRL_EVENT_BASE`

## 5. Sistema grafico/UI usado

### Librerias

- LVGL: `components/lvgl/`
- Puerto LVGL para ESP: `components/esp_lvgl_port/`
- BSP LCD/touch/knob: `components/sensecap-watcher/`
- Decodificacion JPEG para preview: `components/esp_jpeg_simd/` usado via `esp_jpeg_dec.h`

`rlottie` existe en `components/rlottie/`, pero no aparece integrado en `factory_firmware/main`. Pendiente de confirmar en build final si algun componente enlazado indirectamente lo usa; la inspeccion de fuentes de `factory_firmware` no muestra llamadas a rlottie.

### Inicializacion

- BSP LVGL: `components/sensecap-watcher/sensecap-watcher.c`
  - `bsp_lvgl_init()`
  - `bsp_lvgl_init_with_cfg()`
  - `bsp_display_lcd_init()`
  - `bsp_knob_indev_init()`
  - `bsp_touch_indev_init()`
- UI app: `examples/factory_firmware/main/view/view.c`
  - `view_init()`
  - dentro de `lvgl_port_lock(0)`:
    - `ui_init()`
    - `lv_pm_init()`
    - `view_alarm_init(lv_layer_top())`
    - `view_image_preview_init(ui_Page_ViewLive)`
    - `view_pages_init()`

### Pantallas principales

Pantallas generadas bajo:

```text
examples/factory_firmware/main/view/ui/screens/
```

Pantallas relevantes:

- `ui_Page_Startup`
- `ui_Page_Loading`
- `ui_Page_Avatar`
- `ui_Page_Home`
- `ui_Page_Connect`
- `ui_Page_Network`
- `ui_Page_Notask`
- `ui_Page_Revtask`
- `ui_Page_ViewAva`
- `ui_Page_ViewLive`
- `ui_Page_Set`
- `ui_Page_OTA`
- `ui_Page_ModelOTA`
- `ui_Page_Push2talk`
- `ui_Page_Guideavatar`
- `ui_Page_Guidelive`
- `ui_Page_Battery`

La lista de fuentes de UI esta en:

```text
examples/factory_firmware/main/view/ui/CMakeLists.txt
```

### Donde se dibuja o actualiza la UI

- UI generada: `examples/factory_firmware/main/view/ui/ui.c` y `examples/factory_firmware/main/view/ui/screens/*.c`
- Cambios de pantalla:
  - `_ui_screen_change()` en `examples/factory_firmware/main/view/ui/ui_helpers.c`
  - `lv_pm_open_page()` en `examples/factory_firmware/main/view/ui_manager/pm.c`
- Handler principal de eventos visuales:
  - `__view_event_handler()` en `examples/factory_firmware/main/view/view.c`
  - registra muchos eventos en `view_init()`
- Eventos/interacciones de UI:
  - `examples/factory_firmware/main/view/ui_manager/ui_events.c`
  - `examples/factory_firmware/main/view/ui_manager/event.h`
- Preview de camara:
  - `examples/factory_firmware/main/view/view_image_preview.c`
  - `view_image_preview_flush()` decodifica base64/JPEG, actualiza `lv_img` y dibuja cajas/clases.
- Alarma visual:
  - `examples/factory_firmware/main/view/view_alarm.c`

## 6. Sistema de animaciones/assets

### Assets

Assets compilados en C:

```text
examples/factory_firmware/main/view/ui/images/
examples/factory_firmware/main/view/ui/fonts/
```

Assets en SPIFFS:

```text
examples/factory_firmware/spiffs/
```

Ejemplos de sprites/estados en SPIFFS:

- `greeting1.png`, `greeting2.png`, `greeting3.png`
- `detecting1.png` ... `detecting5.png`
- `detected1.png`, `detected2.png`
- `speaking1.png` ... `speaking3.png`
- `listening1.png`, `listening2.png`
- `analyzing1.png` ... `analyzing5.png`
- `standby1.png` ... `standby4.png`

Tambien hay audio en SPIFFS, por ejemplo `Hi.mp3`, `pushToTalk.mp3`, `alarm-default.mp3`, `echo_en_wake.wav`.

### Carga de assets

- Montaje SPIFFS: `board_init()` llama a `bsp_spiffs_init(DRV_BASE_PATH_FLASH, 100)`.
- Carga/conteo PNG: `examples/factory_firmware/main/app/app_png.c`
  - `count_png_images()`
  - `read_and_store_selected_pngs()`
  - `read_and_store_selected_customed_pngs()`
  - arrays globales `g_greet_img_dsc`, `g_detect_img_dsc`, `g_detected_img_dsc`, `g_speak_img_dsc`, `g_listen_img_dsc`, `g_analyze_img_dsc`, `g_standby_img_dsc`
- `view_init()` carga las categorias:
  - `Custom_greeting` / `greeting`
  - `Custom_detecting` / `detecting`
  - `Custom_detected` / `detected`
  - `Custom_speaking` / `speaking`
  - `Custom_listening` / `listening`
  - `Custom_analyzing` / `analyzing`
  - `Custom_standby` / `standby`

### Animacion actual

La animacion de cara/emoji usa LVGL e imagenes PNG, no canvas procedural.

Archivo principal:

```text
examples/factory_firmware/main/view/ui_manager/ui_events.c
```

Funciones:

- `emoji_timer(uint8_t emoji_type)`
- `emoji_timer_callback(lv_timer_t *timer)`
- `async_emoji_switch_scr()`
- `emoji_timer_stop()`

Mecanismo:

1. `emoji_timer()` crea un `lv_timer` de 500 ms.
2. `emoji_timer_callback()` rota indices dentro de arrays `lv_img_dsc_t`.
3. Actualiza la pantalla activa con `lv_async_call(async_emoji_switch_scr, current_img)`.
4. `async_emoji_switch_scr()` cambia el `src` de objetos `lv_img` segun pantalla: avatar, guia, standby, push-to-talk, etc.

Animaciones LVGL adicionales:

- `examples/factory_firmware/main/view/ui_manager/animation.c`
  - scroll con geometria circular (`main_scroll_cb`, `menu_scroll_cb`, `set_scroll_cb`)
  - animaciones de lineas con `lv_anim_t`

## 7. Wi-Fi/red

### Inicializacion Wi-Fi

Archivo:

```text
examples/factory_firmware/main/app/app_wifi.c
```

`app_wifi_init()`:

- crea mutex/semaforos
- registra handlers:
  - `WIFI_EVENT`
  - `IP_EVENT`
  - eventos `VIEW_EVENT_WIFI_*`
- crea tarea `app_wifi_task`

Funciones/handlers relevantes:

- `__wifi_event_handler()`
- `__ip_event_handler()`
- `__app_wifi_task()`
- `wifi_scan()`
- `__wifi_connect()`

Estado Wi-Fi hacia UI:

- `struct view_data_wifi_st` en `examples/factory_firmware/main/data_defs.h`
- eventos `VIEW_EVENT_WIFI_ST`, `VIEW_EVENT_WIFI_LIST`, `VIEW_EVENT_WIFI_CONNECT`, etc.

### Cliente HTTP/HTTPS existente

Si existe HTTP/HTTPS dentro de `factory_firmware`:

- `examples/factory_firmware/main/app/app_sensecraft.c`
  - usa `esp_http_client.h`
  - usa `esp_crt_bundle_attach`
  - funcion interna `__request()`
  - obtiene token MQTT/servicio SenseCraft por HTTPS.
- `examples/factory_firmware/main/task_flow_module/tf_module_http_alarm.c`
  - usa `esp_http_client.h`
  - usa `esp_crt_bundle_attach`
  - funcion interna `__request()`
  - envia JSON de alarma con imagen/inferencia/sensores.
- `examples/factory_firmware/main/app/app_png.c`
  - descarga PNGs/emoji por HTTP usando `esp_http_client`.
- `examples/factory_firmware/main/app/app_ota.c`
  - OTA por HTTP/HTTPS.

El ejemplo `examples/openai-realtime/src/http.cpp` tambien usa `esp_http_client`, pero esta fuera del factory firmware.

### Donde anadir `watcher_api_client`

Para una integracion futura limpia, el lugar recomendado seria un componente nuevo:

```text
components/watcher_api_client/
```

Motivo:

- evita mezclar backend LLM externo con SenseCraft/MQTT oficial;
- permite exponer una API C pequena (`watcher_api_client_init`, `watcher_api_client_post_presence`, etc.);
- puede depender de `esp_http_client`, `esp_crt_bundle`, `cJSON` y recibir eventos desde `app_state_machine` o `presence_service`.

Punto de inicializacion futuro, cuando ya toque firmware funcional:

- `app_init()` en `examples/factory_firmware/main/main.c`, despues de `app_wifi_init()` o con inicializacion independiente que espere eventos Wi-Fi.

No conviene meterlo dentro de `app_sensecraft.c`, porque ese archivo ya representa el servicio cloud oficial.

## 8. Camara/Himax/vision

### Componentes relacionados

- BSP/Himax:
  - `components/sensecap-watcher/sensecap-watcher.c`
  - `components/sensecap-watcher/include/sensecap-watcher.h`
  - pines y SPI SSCMA/Himax definidos como `BSP_SSCMA_CLIENT_*`
  - `bsp_sscma_client_init()`
  - `bsp_sscma_flasher_init()`
- Cliente SSCMA:
  - `components/sscma_client/`
  - headers como `sscma_client.h`, `sscma_client_ops.h`, `sscma_client_commands.h`
- Modulo task flow de camara:
  - `examples/factory_firmware/main/task_flow_module/tf_module_ai_camera.c`
  - `examples/factory_firmware/main/task_flow_module/tf_module_ai_camera.h`
- Preview UI:
  - `examples/factory_firmware/main/view/view_image_preview.c`
- OTA/modelos Himax:
  - `examples/factory_firmware/main/app/app_ota.c`

### Task flow de vision

Modulo:

```text
tf_module_ai_camera
```

Nombre registrado:

```c
#define TF_MODULE_AI_CAMERA_NAME "ai camera"
```

Modos:

- `TF_MODULE_AI_CAMERA_MODES_INFERENCE`
- `TF_MODULE_AI_CAMERA_MODES_SAMPLE`

Modelos:

- `TF_MODULE_AI_CAMERA_MODEL_TYPE_CLOUD`
- `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_PERSON`
- `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_APPLE`
- `TF_MODULE_AI_CAMERA_MODEL_TYPE_LOCAL_GESTURE`

Condiciones ya soportadas:

- `TF_MODULE_AI_CAMERA_CONDITION_MODE_PRESENCE_DETECTION`
- `TF_MODULE_AI_CAMERA_CONDITION_MODE_VALUE_COMPARE`
- `TF_MODULE_AI_CAMERA_CONDITION_MODE_NUM_CHANGE`

### Callbacks/eventos existentes

Callbacks SSCMA registrados en `tf_module_ai_camera_init()`:

- `sscma_on_event`
- `sscma_on_connect`

Eventos UI relacionados:

- `VIEW_EVENT_AI_CAMERA_READY`
- `VIEW_EVENT_AI_CAMERA_PREVIEW`
- `VIEW_EVENT_AI_CAMERA_SAMPLE`
- `VIEW_EVENT_TASK_FLOW_STOP`

El flujo observado de camara:

1. `tf_module_ai_camera_register()` instancia el modulo y registra `ai camera` en el motor.
2. `tf_module_ai_camera_init()` crea `ai_camera_task`, event group, timer y registra callbacks SSCMA.
3. Al arrancar un taskflow, `__start()` pone `EVENT_START`.
4. `ai_camera_task()` configura modelo local/cloud, obtiene clases y entra en preview/inferencia.
5. Para 416x416, `sscma_on_event()` extrae imagen e inferencia del reply SSCMA.
6. `view_image_preview_flush()` actualiza la pantalla live si `lv_scr_act() == ui_Page_ViewLive`.
7. `__condition_check_whith_filter()` decide si hay salida por presencia/cambio/umbral.
8. Si hay salida, se postea un evento TF a los modulos conectados por `wires`.
9. Puede pedir captura 640x480 si el output requiere imagen grande.

Pendiente de confirmar en hardware:

- disponibilidad real y version del firmware Himax para el dispositivo concreto;
- latencia y estabilidad de `sscma_client_request()` bajo Wi-Fi/HTTPS simultaneo;
- si el modelo local person cubre exactamente "presencia" para el caso futuro o si conviene un wrapper `presence_service`.

Como confirmarlo:

- arrancar `factory_firmware` con logs de `tfm.ai_camera`;
- revisar `tf_module_ai_camera_himax_version_get()`;
- ejecutar un taskflow local de human detection y observar `VIEW_EVENT_TASK_FLOW_STATUS`, `VIEW_EVENT_AI_CAMERA_READY` y preview.

## 9. Arquitectura de task flow

Motor:

- `examples/factory_firmware/main/task_flow_engine/include/tf.h`
- `examples/factory_firmware/main/task_flow_engine/include/tf_module.h`
- `examples/factory_firmware/main/task_flow_engine/src/tf.c`
- `examples/factory_firmware/main/task_flow_engine/src/tf_parse.c`

Structs principales:

- `tf_engine_t`
  - `event_handle`
  - `module_nodes`
  - `task_handle`
  - `queue_handle`
  - `event_group`
  - `cur_flow_root`
  - `p_module_head`
  - `tf_info`
  - callbacks de status
- `tf_module_t`
  - `ops`
  - `p_module`
- `tf_module_ops`
  - `start`
  - `stop`
  - `cfg`
  - `msgs_sub_set`
  - `msgs_pub_set`
- `tf_module_mgmt_t`
  - `tf_module_instance`
  - `tf_module_destroy`
- `struct app_taskflow`
  - wrapper app sobre el motor
  - guarda estado, semaforos, task propia y flags MQTT.

Conexion de modulos:

- El JSON de taskflow contiene `task_flow[]`, cada item tiene `id`, `type`, `index`, `params` y `wires`.
- `tf_parse_json_with_length()` convierte JSON en `tf_module_item_t`.
- `tf_engine` busca modulos registrados por nombre.
- Para cada modulo:
  - instancia;
  - configura parametros;
  - registra subscripcion de evento con `msgs_sub_set`;
  - registra salidas con `msgs_pub_set`;
  - arranca con `start`.
- Los modulos emiten datos con:

```c
tf_event_post(event_id, event_data, event_data_size, ticks_to_wait)
```

- Los modulos reciben datos registrando handlers con:

```c
tf_event_handler_register(event_id, handler, arg)
```

Modulos registrados por `taskflow_engine_module_init()` en `app_taskflow.c`:

- `tf_module_timer_register()`
- `tf_module_debug_register()`
- `tf_module_ai_camera_register()`
- `tf_module_img_analyzer_register()`
- `tf_module_local_alarm_register()`
- `tf_module_alarm_trigger_register()`
- `tf_module_sensecraft_alarm_register()`
- `tf_module_uart_alarm_register()`
- `tf_module_http_alarm_register()`

## 10. FreeRTOS/event loop

### Event loops

- Event loop app:
  - creado en `app_main()`
  - handle global `app_event_loop_handle`
  - task name `app_eventloop`
  - core 0
- Event loop por defecto:
  - creado en `app_init()` con `esp_event_loop_create_default()`
- Event loop taskflow:
  - creado en `tf_engine_init()`
  - handle `gp_engine->event_handle`
  - task name `tf_event_task`
  - core 1

### Tareas principales observadas

- `task_app_init`
  - creada en `app_main()`
  - core 1
  - inicializa board, view y app.
- `app_eventloop`
  - event loop propio.
- `tf_event_task`
  - event loop interno de taskflow.
- `tf_engine_task`
  - creada en `tf_engine_init()`.
  - procesa queue de flows y event group de start/stop/pause/resume/restart.
- `app_taskflow`
  - creada en `app_taskflow_init()`.
  - reporta estado y coordina eventos app/taskflow.
- `ai_camera_task`
  - creada en `tf_module_ai_camera_init()`.
  - core 1.
- `app_wifi_task`
  - creada en `app_wifi_init()`.
  - revisa conectividad con ping.
- `wifi_config`
  - creada bajo flujo de configuracion Wi-Fi.
- OTA:
  - `app_ota`
  - `mqtt_ota`
  - `ota_sscma_writer`
- Voice/audio:
  - ver `examples/factory_firmware/main/app/app_voice_interaction.c`, `app_audio_player.c`, `app_audio_recorder.c`.

### Colas, semaforos y timers relevantes

- Taskflow engine:
  - `queue_handle`: recibe `tf_flow_data_t`
  - `event_group`: `EVENT_START`, `EVENT_STOP`, `EVENT_PAUSE`, `EVENT_RESUME`, `EVENT_RESTART`
  - `sem_handle`
- AI camera:
  - `event_group`: `EVENT_START`, `EVENT_STOP`, `EVENT_SIMPLE_640_480`, `EVENT_PRVIEW_416_416`, `EVENT_START_DONE`
  - `timer_handle`: timeout para sample 640x480
  - `sem_handle`
- Wi-Fi:
  - mutexes `__g_wifi_mutex`, `__g_data_mutex`
  - semaforo `__g_net_check_sem`
  - semaforos `semaphorewificonnected`, `semaphorewifidisconnected`
- UI:
  - `lv_timer` para emoji en `ui_events.c`
  - `lv_timer` para sleep, BLE switch, push-to-talk, extension sensors
  - `esp_timer` para alarma visual en `view_alarm.c`
- OTA:
  - queues `g_Q_ota_job`, `g_Q_ota_msg`, `g_Q_ota_status`
  - event group `g_eg_globalsync`
  - semaforos `g_sem_network`, `g_sem_worker_done`, `g_sem_sscma_writer_done`

## 11. Propuesta de integracion futura

### `components/eye_engine`

Objetivo: motor procedural de ojos para LVGL, independiente de las pantallas generadas.

API futura sugerida:

- `eye_engine_init(lv_obj_t *parent)`
- `eye_engine_set_state(EYE_STATE_IDLE | EYE_STATE_LISTENING | EYE_STATE_THINKING | EYE_STATE_DETECTED | ...)`
- `eye_engine_tick()` o timer interno LVGL
- `eye_engine_deinit()`

Integracion recomendada:

- crear objetos LVGL propios sobre `ui_Page_Avatar` o un overlay dedicado;
- bloquear LVGL usando `lvgl_port_lock()` cuando se llame desde tareas no-LVGL;
- no editar la UI generada hasta tener una prueba minima.

### `components/presence_service`

Objetivo: abstraer "hay presencia/no hay presencia" sin acoplar la app futura al JSON de taskflow.

Fuentes posibles:

- taskflow local human detection existente;
- eventos del modulo `ai camera`;
- lectura directa de `sscma_client` en una etapa posterior, si se decide no depender del motor taskflow.

API futura sugerida:

- `presence_service_init()`
- `presence_service_start()`
- `presence_service_stop()`
- callback/evento `PRESENCE_EVENT_CHANGED`

Integracion inicial conservadora:

- apoyarse en el taskflow existente de human detection y traducir eventos a estado de presencia.
- evitar tocar `tf_module_ai_camera.c` hasta medir comportamiento real.

### `components/watcher_api_client`

Objetivo: cliente HTTP/HTTPS para backend LLM externo.

Debe usar:

- `esp_http_client`
- `esp_crt_bundle_attach`
- `cJSON`
- timeouts explicitos
- cola o task propia si las llamadas pueden tardar.

No mezclar con:

- `app_sensecraft.c`
- `tf_module_http_alarm.c`

Esos archivos sirven como referencia de patrones HTTP, headers, PSRAM y manejo de respuesta.

### `app_state_machine`

Objetivo: coordinar estados globales futuros:

- boot/loading
- idle eyes
- presence detected
- listening
- thinking/API request
- speaking/response
- alarm/error
- sleep/standby

Ubicacion futura posible:

```text
examples/factory_firmware/main/app/app_state_machine.c
examples/factory_firmware/main/app/app_state_machine.h
```

O como componente si se quiere desacoplar:

```text
components/app_state_machine/
```

Recomendacion: empezar como app local bajo `main/app` si depende mucho de eventos existentes; migrar a componente cuando la API este estable.

## 12. Riesgos tecnicos detectados

- UI generada: `examples/factory_firmware/main/view/ui/` parece generado por herramienta. Editarlo a mano puede dificultar regeneracion o merges.
- Concurrencia LVGL: muchas actualizaciones UI se hacen bajo `lvgl_port_lock()` o mediante `lv_async_call()`. Cualquier motor de ojos debe respetar ese modelo.
- Memoria PSRAM/heap: el firmware usa imagenes PNG, JPEG decode, audio, OTA, taskflow y HTTP. Un motor procedural debe evitar buffers grandes y medir heap.
- Himax/SSCMA compartido: `bsp_sscma_client_init()` se usa en board init y en `tf_module_ai_camera_init()`. Hay que evitar resets o `sscma_client_break()` fuera del flujo esperado.
- Wi-Fi/HTTPS concurrente con vision: `tf_module_http_alarm` ya envia imagen/inferencia por HTTP. Un cliente LLM adicional puede competir por memoria, red y CPU.
- Bug potencial en `tf_module_status_set()` en `task_flow_engine/src/tf.c`: llama al callback cuando `module_status_cb == NULL`, lo que parece invertido. No tocar en este sprint; registrar como riesgo.
- Timers multiples de UI: emoji, sleep, push-to-talk y standby cambian imagenes/pantallas. Los ojos procedurales pueden entrar en conflicto si reutilizan los mismos objetos.
- Assets en SPIFFS: el flujo actual depende de nombres y conteos de PNG; cambiar assets puede afectar onboarding/avatar/push-to-talk.
- OTA/modelos: `ai_camera_task` puede bloquear hasta 15 min esperando modelo. No mezclar pruebas de ojos con descarga de modelos.

## 13. Archivos que NO deberiamos tocar todavia

No tocar en Sprint 1/Sprint 2 minimo salvo necesidad demostrada:

- `examples/factory_firmware/main/main.c`
- `examples/factory_firmware/main/CMakeLists.txt`
- `examples/factory_firmware/CMakeLists.txt`
- `examples/factory_firmware/main/view/ui/**`
- `examples/factory_firmware/main/view/ui_manager/**`
- `examples/factory_firmware/main/task_flow_engine/**`
- `examples/factory_firmware/main/task_flow_module/tf_module_ai_camera.c`
- `examples/factory_firmware/main/task_flow_module/tf_module_ai_camera.h`
- `examples/factory_firmware/main/app/app_sensecraft.c`
- `examples/factory_firmware/main/app/app_ota.c`
- `components/sensecap-watcher/**`
- `components/sscma_client/**`
- `components/lvgl/**`
- `components/esp_lvgl_port/**`
- `examples/factory_firmware/spiffs/**`

La razon principal: son rutas sensibles de BSP, UI generada, camara, OTA, cloud oficial o assets de fabrica.

## 14. Recomendacion de Sprint 2

Cambio minimo para mostrar ojos animados sin romper el resto:

1. No reemplazar todavia `factory_firmware`.
2. Crear un ejemplo aislado nuevo basado en `examples/lvgl_demo` o `examples/get_started`, por ejemplo:

```text
examples/eye_engine_demo/
```

3. Crear un componente nuevo:

```text
components/eye_engine/
```

4. Implementar ojos procedurales LVGL sin camara, sin Wi-Fi y sin taskflow:
   - dos objetos/canvas/arc LVGL;
   - blink con `lv_timer`;
   - mirada idle con movimiento sinusoidal o random suave;
   - estados mock: idle/listening/thinking/detected.
5. Validar que compila y corre de forma independiente.
6. Solo despues integrar como overlay opcional en `factory_firmware`, preferiblemente en `ui_Page_Avatar`, sin tocar `tf_module_ai_camera` ni `app_sensecraft`.

Alternativa si se exige verlo dentro de factory en Sprint 2:

- anadir una capa `eye_engine` que se inicialice desde `view_init()` sobre `ui_Page_Avatar`;
- activar solo en una pantalla o flag de compilacion;
- no modificar taskflow, Himax, Wi-Fi, OTA ni assets SPIFFS.

Pendiente de confirmar antes de integrar en factory:

- si `lv_canvas` esta habilitado/configurado con memoria suficiente;
- si el rendimiento LVGL con animacion procedural mantiene FPS aceptable junto a preview/camara;
- si el display redondo requiere clipping/mask especial para no dibujar fuera del area visible.
