# Práctica U4: control de servo y LEDs con colas de FreeRTOS

Un ESP32 lee la luz con un LDR y mueve un servo según la lectura. Un LED indica si el servo llegó a un extremo o al centro, una pantalla OLED muestra el estado y un botón enciende y apaga el sistema.

## Índice

- [Hardware](#hardware)
- [Compilar y grabar](#compilar-y-grabar)
- [Funcionamiento](#funcionamiento)
- [Estructura del programa](#estructura-del-programa)
  - [Las tasks](#las-tasks)
  - [El event group y las tasks en el tiempo](#el-event-group-y-las-tasks-en-el-tiempo)
  - [El recorrido de una lectura](#el-recorrido-de-una-lectura)
  - [Mecanismos de comunicación y sincronización](#mecanismos-de-comunicación-y-sincronización)
- [Detalle de los drivers](#detalle-de-los-drivers)
  - [Botón](#botón-bsp_button)
  - [LDR y ADC](#ldr-y-adc-bsp_adc)
  - [Servo](#servo-bsp_servo)
  - [LED RGB](#led-rgb-bsp_rgb_led)
  - [Pantalla OLED](#pantalla-oled-bsp_display)

## Hardware

Placa: ESP32 DevKit.

| Parte | Señal | GPIO | Conexión |
|---|---|---|---|
| Botón | - | 17 | Entre el GPIO y GND, sin resistencia externa |
| LDR | Divisor | 34 | 3V3 → LDR → GPIO34 → 10 kΩ → GND |
| Servo SG90 | Señal | 18 | Alimentación de 5 V, con GND común |
| LED RGB (cátodo común) | Rojo / verde / azul | 13 / 12 / 14 | Una resistencia por color, cátodo a GND |
| OLED SSD1306 128x64 | SDA / SCL | 22 / 21 | Alimentación de 3.3 V |

Puntos a cuidar:

- **Los GPIO del ESP32 solo soportan 3.3 V.** El divisor del LDR va a 3V3. La OLED también, porque en algunos módulos las resistencias de SDA y SCL van conectadas a su alimentación.
- **El GPIO12 (verde) es un pin de arranque.** El ESP32 lo lee al encender para elegir el voltaje de la flash, y en alto puede impedir que arranque. Un LED de cátodo común solo puede llevarlo hacia GND, que es el valor correcto.

Todos los pines y valores de configuración están en [`bsp_config.h`](components/bsp/src/bsp_config.h).

## Compilar y grabar

Requiere ESP-IDF v5.5 o posterior. La primera compilación necesita internet para descargar la librería [u8g2](https://github.com/olikraus/u8g2).

```
idf.py build
idf.py -p PUERTO flash monitor
```

## Funcionamiento

El sistema arranca apagado. Cada pulsación del botón lo enciende o lo apaga.

| Ángulo del servo | LED |
|---|---|
| 0-5° o 175-180° (extremos) | Rojo |
| 85-95° (centro) | Verde |
| Cualquier otro | Apagado |

Al apagarlo, el servo se queda donde está, el LED se apaga y la pantalla muestra `SISTEMA OFF`. Encendido, muestra la lectura del LDR, el ángulo y el color del LED.

**Ajustar a la luz del lugar.** En [`system_tasks.c`](main/system_tasks.c), `LDR_RAW_DARK` es la lectura que corresponde a 0° y `LDR_RAW_BRIGHT` la de 180°. Si el LED rojo queda encendido con la luz normal, hay que medir de nuevo: la pantalla muestra la lectura (`Luz`) con el LDR tapado y con la lámpara.

## Estructura del programa

```
main/
  main.c              Inicializa la placa y arranca las tasks
  system_tasks.c/.h   Las cinco tasks y su comunicación
components/bsp/
  include/            Headers públicos: un driver por parte del hardware
  src/                Implementación y bsp_config.h (pines y configuración)
```

Cada flecha significa "usa a". Las punteadas son dependencias entre componentes (`PRIV_REQUIRES`).

```mermaid
flowchart TD
    subgraph APP["Aplicación (main)"]
        main_c["main.c"]
        tasks["system_tasks.c"]
    end

    subgraph BOARD["BSP"]
        button["bsp_button"]
        adc["bsp_adc"]
        servo["bsp_servo"]
        led["bsp_rgb_led"]
        display["bsp_display"]
    end

    subgraph IDF["ESP-IDF y librerías"]
        rtos["FreeRTOS / log"]
        drivers["esp_driver_gpio / ledc / mcpwm / i2c, esp_adc"]
        u8g2["u8g2"]
    end

    main_c --> tasks
    APP -.-> BOARD
    APP -.-> rtos
    button -.-> rtos
    BOARD -.-> drivers
    display -.-> u8g2
```

`bsp_config.h` es privado del componente `bsp`, así que la aplicación no conoce los pines.

### Las tasks

```mermaid
flowchart LR
    boton(["Botón"]) -- "interrupción<br/>y semáforo" --> button_task
    button_task -- "SYSTEM_ON" --> events{{"Event group"}}
    events --> ldr_task
    events --> oled_task

    ldr(["LDR"]) -- "ADC" --> ldr_task
    ldr_task -- "light_queue" --> servo_task
    servo_task -- "angle_queue" --> alarm_task

    servo_task --> servo(["Servo"])
    alarm_task --> led(["LED RGB"])

    servo_task -- "lectura y ángulo" --> status[("Estado<br/>con mutex")]
    alarm_task -- "color" --> status
    status --> oled_task
    oled_task --> oled(["OLED"])
```

| Task | Prioridad | Qué la despierta | Qué hace |
|---|---|---|---|
| `button_task` | 5 | El semáforo del botón | Cambia el bit `SYSTEM_ON` |
| `servo_task` | 4 | Un dato en `light_queue` | Convierte la lectura en ángulo y mueve el servo |
| `alarm_task` | 4 | Un dato en `angle_queue`, o 200 ms sin datos | Enciende el LED rojo o verde, o lo apaga |
| `ldr_task` | 3 | Cada 50 ms, si el sistema está encendido | Lee el LDR |
| `oled_task` | 1 | Cada 200 ms | Dibuja el estado |

Las prioridades siguen dos ideas: quien recibe un dato va por encima de quien lo produce, para que las colas estén casi vacías, y la pantalla va al final porque es lo más lento y lo menos urgente.

### El event group y las tasks en el tiempo

Un event group es un conjunto de bits que todas las tasks pueden consultar o esperar. Aquí se usa uno, `SYSTEM_ON`. La gráfica muestra un segundo del sistema: una pulsación lo enciende y otra lo apaga.

![Línea de tiempo del bit SYSTEM_ON y de las cinco tasks durante un segundo, con el sistema encendido entre los 130 y los 610 ms](docs/img/linea_de_tiempo_tasks.png)

Qué observar:

1. **Apagado, al inicio:** `ldr_task` duerme esperando el bit. Como no produce datos, `servo_task` también duerme.
2. **Encendido:** `button_task` pone el bit en 1 y `ldr_task` despierta en ese momento. Cada lectura, una cada 50 ms, despierta a `servo_task`, y cada ángulo a `alarm_task`.
3. **Apagado otra vez:** el bit vuelve a 0 y las lecturas se detienen. `alarm_task` espera 200 ms sin recibir nada y apaga el LED.
4. **`oled_task` nunca se detiene:** consulta el bit sin esperarlo, para mostrar también `SISTEMA OFF`. Por eso la pantalla puede tardar hasta unos 235 ms en reflejar un cambio.

### El recorrido de una lectura

En la gráfica, las tres tasks centrales parecen trabajar a la vez. En realidad cada una despierta a la siguiente:

```mermaid
sequenceDiagram
    participant B as button_task
    participant E as Event group
    participant L as ldr_task
    participant S as servo_task
    participant A as alarm_task

    Note over L: duerme esperando el bit
    Note over S: duerme esperando light_queue
    Note over A: duerme esperando angle_queue

    B->>E: SYSTEM_ON = 1
    E-->>L: despierta

    loop Cada 50 ms, mientras SYSTEM_ON = 1
        L->>L: lee el LDR (2480)
        L->>S: light_queue: 2480
        S->>S: mueve el servo a 120°
        S->>A: angle_queue: 120
        A->>A: no es extremo ni centro: LED apagado
    end

    B->>E: SYSTEM_ON = 0
    Note over L,S: sin lecturas, vuelven a dormir
    Note over A: 200 ms sin datos: apaga el LED
```

### Mecanismos de comunicación y sincronización

| Mecanismo | Dónde | Por qué ese |
|---|---|---|
| Semáforo binario | Interrupción del botón → `button_task` | Solo avisa que algo pasó, sin datos, y se puede usar desde una interrupción |
| Event group | Encendido y apagado | Varias tasks consultan o esperan el mismo estado sin consumirlo |
| Colas | Lectura y ángulo | Llevan datos en orden de una task a otra, y quien recibe duerme mientras no haya |
| Mutex | Estado para la pantalla | Evita que se lea mientras otra task lo escribe |

**Decisiones**

- *¿Por qué dos colas y no una?* Cada dato de una cola lo recibe una sola task. Si `servo_task` y `alarm_task` leyeran la misma, se repartirían las lecturas.
- *¿Cómo se entera `alarm_task` de que se apagó el sistema?* Dejan de llegar ángulos. Espera 200 ms como máximo, el tiempo de cuatro lecturas, y entonces apaga el LED.
- *¿Por qué `servo_task` no revisa si está encendido?* No hace falta: sin lecturas, duerme en la cola y el servo no se mueve.
- *¿Por qué `ldr_task` usa `vTaskDelay()` y no `vTaskDelayUntil()`?* Después de un rato apagado, `vTaskDelayUntil()` intentaría recuperar de golpe todas las lecturas perdidas.
- *¿Qué protege el mutex?* Que la lectura y el ángulo que se muestran correspondan entre sí. `servo_task` escribe los dos juntos.
- *¿Por qué `oled_task` copia el estado?* Dibujar toma unos 35 ms. Con el mutex tomado todo ese tiempo, el servo y la alarma tendrían que esperar.
- *¿Por qué un mutex y no un semáforo binario?* Por la herencia de prioridad: si `oled_task` lo tiene y `servo_task` lo necesita, FreeRTOS sube la prioridad de `oled_task` hasta que lo suelte.
- *¿La alarma usa la posición real del servo?* No, usa el ángulo que se le ordenó. El SG90 no informa su posición.

## Detalle de los drivers

### Botón (`bsp_button`)

Usa una **interrupción**: el periférico GPIO vigila el pin y, cuando cambia, la CPU detiene por un momento lo que hace para ejecutar `button_isr()`. Mientras tanto, la task que espera el botón duerme sin gastar CPU.

```
pin 1→0 ──> periférico GPIO ──> button_isr() ──semáforo──> la task despierta
```

**Configuración del pin**

| Campo | Valor | Razón |
|---|---|---|
| `pin_bit_mask` | `1ULL << 17` | Un bit por pin. Es de 64 bits porque hay GPIO hasta el 39 |
| `pull_up_en` | `GPIO_PULLUP_ENABLE` | Mantiene el pin en 1 al soltar; sin ella leería ruido |
| `intr_type` | `GPIO_INTR_NEGEDGE` | Avisa en el flanco de bajada, al presionar |

Con `POSEDGE` avisaría al soltar, con `ANYEDGE` en ambos casos y con `LOW_LEVEL` sin parar mientras esté presionado.

**La interrupción**

- `IRAM_ATTR` guarda la función en la RAM interna, más rápida que la flash.
- `xSemaphoreGiveFromISR()` es la versión para interrupciones: nunca espera.
- `task_woken` queda en `pdTRUE` si la task que despertó tiene más prioridad que la interrumpida. En ese caso, `portYIELD_FROM_ISR()` pasa directo a ella en vez de esperar al siguiente tick.

**Antirrebote.** Ejemplo de una pulsación de 200 ms con 8 ms de rebote:

| Tiempo | Qué pasa | Semáforo |
|---|---|---|
| 0 ms | Flanco: la interrupción da el semáforo y la task despierta | lleno → vacío |
| 0-8 ms | Los rebotes lo dan otra vez; solo cabe uno | lleno |
| 30 ms | La task lo vacía y lee el pin: sigue en 0, es una pulsación | vacío |
| 200 ms | Al soltar también hay rebotes: la task despierta | lleno → vacío |
| 230 ms | El pin está en 1: se ignora y vuelve a dormir | vacío |

**Decisiones**

- *¿Por qué el antirrebote no está en la interrupción?* Una interrupción no puede dormir. Esperar ahí 30 ms retrasaría las tasks y otras interrupciones del mismo núcleo.
- *¿Por qué un semáforo y no un `bool`?* El `bool` habría que revisarlo continuamente; el semáforo despierta a la task.
- *¿Por qué binario y no contador?* El contador sumaría los rebotes como pulsaciones.
- *¿Por qué no un mutex?* Un mutex protege un recurso y lo libera la misma task que lo tomó. Aquí uno avisa y otro recibe. Además, no se puede usar desde una interrupción.

### LDR y ADC (`bsp_adc`)

El ADC convierte el voltaje de un pin en un número. El driver es genérico: el LDR es una fila de la tabla `channels[]`, y agregar otro sensor analógico es agregar otra.

El LDR baja su resistencia con la luz. En el divisor, más luz significa más voltaje en el GPIO34 y una lectura mayor.

| Opción | Elegida | Razón |
|---|---|---|
| Unidad | `ADC_UNIT_1` | La unidad 2 se comparte con el WiFi |
| Canal | `ADC_CHANNEL_6` | Es el que está conectado físicamente al GPIO34 |
| Modo | *oneshot* | Una conversión cada vez que se pide. El modo continuo es para miles de muestras por segundo |
| Resolución | 12 bits | La máxima del ESP32: de 0 a 4095 |
| Atenuación | 12 dB | Permite medir hasta unos 3.1 V |

**Atenuación.** El ADC solo mide hasta cerca de 1 V. Con 12 dB el voltaje se divide entre 10^(12/20) ≈ 4 antes de medirlo. A cambio, pierde linealidad por encima de unos 2.45 V. No afecta al proyecto, porque usa límites medidos con el LDR y no voltajes.

**Promedio.** Cada lectura es el promedio de 16, para reducir el ruido. La suma máxima es 16 × 4095 = 65520, muy cerca del límite de 16 bits (65535), así que se guarda en un `uint32_t`.

**Lecturas medidas**

| Situación | Lectura |
|---|---|
| LDR muy tapado | 78-190 |
| Tapado a medias | 1250-1550 |
| Luz del cuarto | 2250-3700, según la luz del momento |
| Lámpara del celular | 3840-3907 |

### Servo (`bsp_servo`)

El servo espera un pulso cada 20 ms, y el ancho del pulso define el ángulo: 544 µs = 0° y 2400 µs = 180°.

```
pulso = 544 + ángulo × (2400 − 544) / 180        90° → 1472 µs
```

Se usa **MCPWM**, el periférico de PWM para motores. Sus piezas:

| Pieza | Función | Configuración |
|---|---|---|
| Timer | Cuenta de 0 a 20000 y vuelve a empezar | 1 MHz: 1 cuenta = 1 µs; 20000 cuentas = 20 ms |
| Operador | Une el timer con las otras piezas | Mismo grupo que el timer |
| Comparador | Guarda en qué cuenta termina el pulso | El ancho en µs, directamente |
| Generador | Maneja el pin | Alto cuando el timer está en 0, bajo al llegar al valor del comparador |

**Grupos.** El ESP32 tiene 2 grupos MCPWM, cada uno con 3 timers y 3 operadores, y cada operador con 2 comparadores y 2 generadores. Un servo usa uno de cada uno. Se eligió el grupo 0, aunque el 1 funcionaría igual. La única regla es que el timer y el operador sean del mismo grupo.

**¿Por qué no LEDC?** En el ESP32, `ledc_update_duty()` espera a que se aplique el cambio anterior, lo que a 50 Hz puede tomar unos 20 ms. MCPWM guarda el valor nuevo y el hardware lo aplica al empezar el siguiente periodo (`update_cmp_on_tez`), sin detener a la task ni cortar un pulso a la mitad.

### LED RGB (`bsp_rgb_led`)

Usa **LEDC**, el periférico de PWM para LEDs: un timer define la frecuencia y cada color tiene su propio canal con su brillo.

| Opción | Elegida | Razón |
|---|---|---|
| Modo | `LEDC_LOW_SPEED_MODE` | El único disponible en todas las variantes del ESP32 |
| Timer | `LEDC_TIMER_0` | Uno solo: los tres colores usan la misma frecuencia |
| Canales | 0, 1 y 2 | Uno por color, para que tengan brillo independiente |
| Frecuencia | 5 kHz | Muy por encima del parpadeo que percibe el ojo |
| Resolución | 8 bits | 256 niveles, igual que el rango de brillo de 0 a 255 |

El cambio se hace en dos pasos: `ledc_set_duty()` escribe el valor y `ledc_update_duty()` lo aplica.

### Pantalla OLED (`bsp_display`)

Participan tres partes:

```
aplicación ──líneas de texto──> u8g2 ──bytes──> driver I2C ──> pantalla
```

La librería u8g2 sabe dibujar letras y conoce los comandos del SSD1306, pero no sabe usar el I2C del ESP32. Para eso llama a dos funciones del driver (callbacks):

- `byte_callback()` envía bytes. `START_TRANSFER` vacía el paquete, `SEND` agrega bytes y `END_TRANSFER` lo envía.
- `gpio_and_delay_callback()` espera los milisegundos que pida u8g2.

**Variables del driver**

| Variable | Tipo | Contenido |
|---|---|---|
| `u8g2` | `u8g2_t` (struct de la librería) | El estado de u8g2: los callbacks, el modelo de pantalla, la letra y un puntero a la imagen |
| `device` | `i2c_master_dev_handle_t` (puntero a un struct privado de ESP-IDF) | A qué dispositivo del bus enviar |
| `transfer` | `uint8_t[32]` | El paquete que se está armando. El mayor es de 25 bytes: 24 de imagen y 1 de control |
| `frame_err` | `esp_err_t` | El primer error de la pantalla actual, porque los callbacks solo pueden devolver 1 o 0 |

**Configuración del bus I2C**

| Campo | Valor | Razón |
|---|---|---|
| `i2c_port` | `I2C_NUM_0` | Uno de los dos periféricos I2C; son equivalentes |
| `glitch_ignore_cnt` | 7 | Ignora pulsos de menos de 7 ciclos de 80 MHz (87 ns). Un bit dura 2500 ns |
| `enable_internal_pullup` | `true` | Solo de respaldo: el módulo trae sus propias resistencias |
| `device_address` | `0x3C` | Dirección usual de estos módulos, de 7 bits. Con el bit de escritura se envía `0x78` |
| `scl_speed_hz` | 400 kHz | El máximo del SSD1306 |

**Inicio.** El nombre de `u8g2_Setup_ssd1306_i2c_128x64_noname_f()` describe la configuración: chip, conexión, tamaño, módulo genérico y `_f` de *full buffer* (la imagen completa en RAM). Esta función solo llena el struct. Después:

1. `u8g2_InitDisplay()` envía los comandos de arranque.
2. `u8g2_ClearBuffer()` y `u8g2_SendBuffer()` borran la memoria de la pantalla, que al recibir energía tiene valores al azar y se vería como ruido.
3. `u8g2_SetPowerSave(0)` la enciende (0 = salir del ahorro de energía).
4. `u8g2_SetFont()` elige la letra de 6x10 píxeles: 21 columnas y 6 líneas.

**Envío de la imagen.** Son 128 × 64 píxeles a 1 bit = 1024 bytes. La pantalla se divide en 8 franjas de 128 bytes, donde cada byte es una columna de 8 píxeles. Cada franja se envía en 6 paquetes, 48 en total. El byte de control es `0x40` para imagen y `0x00` para comandos.

Actualizar toda la pantalla toma unos 35 ms (medido). Solo debe escribir una task, porque la imagen y el paquete son compartidos.
