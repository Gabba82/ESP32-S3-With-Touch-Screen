# ESP32-S3-LCD-1.69 HomeDash Client

Cliente embebido para mostrar HomeDash en una pantalla ESP32-S3-LCD-1.69 (240x280), con soporte para touch CST816.

## 1. Objetivo
Este firmware conecta por WiFi con el backend de HomeDash y muestra en tiempo real:

- Sistema A: CPU, RAM, temperatura, uptime, red (down/up)
- Sistema B: CPU, RAM, temperatura, uptime, red (down/up)
- Contenedores: running/total y lista scrollable
- Torrents: down/up, activos y lista con progreso
- Media (Emby): estado, sesiones, usuarios online, viewers y CPU/RAM

## 2. Hardware soportado
Placa principal prevista:

- ESP32-S3-LCD-1.69 (touch version)
- Pantalla IPS 1.69" 240x280 (ST7789)
- Touch controller CST816 por I2C
- USB-C para programación y alimentación

Especificaciones típicas (según variante comercial):

- MCU: ESP32-S3R8, dual-core @ 240 MHz
- Memoria: 16 MB Flash, 8 MB PSRAM (según modelo)
- Conectividad: WiFi 2.4 GHz + BLE

## 3. Pinout utilizado
Definido en [src/config.h](src/config.h):

### LCD (SPI)
- MOSI: GPIO7
- SCLK: GPIO6
- CS: GPIO5
- DC: GPIO4
- RST: GPIO8
- BL: GPIO15

### Touch (I2C)
- SDA: GPIO11
- SCL: GPIO10
- INT: GPIO14
- RST: GPIO13
- Dirección I2C: `0x15`

## 4. Estructura del proyecto
- [platformio.ini](platformio.ini): entorno PlatformIO, placa, libs y puertos
- [src/config.h](src/config.h): configuración de red/API/pines/intervalos
- [src/main.cpp](src/main.cpp): lógica de UI, parseo, fetch de API y control táctil

## 5. Configuración necesaria
Edita [src/config.h](src/config.h):

- `WIFI_SSID`
- `WIFI_PASS`
- `API_BASE` (sin slash final)
- `API_AUTH` (header Basic completo)
- Selectores de máquinas:
  - `MACHINE_SELECTOR_A`
  - `MACHINE_SELECTOR_B`
- Interfaz de red preferida:
  - `MACHINE_NET_IFACE_A` (ej. `enp3s0`)
  - `MACHINE_NET_IFACE_B` (ej. `eth0`)
- Selector media:
  - `MEDIA_SERVER_SELECTOR` (ej. `emby`)

## 6. API esperada (HomeDash backend)
El firmware consume:

- `GET /api/config`
- `GET /api/system/{machine_id}`
- `GET /api/containers/{machine_id}`
- `GET /api/torrents/{torrent_id}`
- `GET /api/media/{media_id}/info`
- `GET /api/media/{media_id}/sessions`

Incluye parseo robusto para variantes de payload:

- `interfaces` / `network`
- `cpu_usage`, `mem_percent`, `mem_total/mem_used`
- temperatura en objetos/arrays
- `uptime`, `uptime_seconds` y campos alternativos

## 7. Navegación y UX
### Pantallas
- Sistema A
- Sistema B
- Contenedores
- Torrents
- Media: Emby

### Controles touch
- Tap en botón inferior izquierdo: página anterior
- Tap en botón inferior derecho: página siguiente
- Swipe vertical:
  - en Contenedores: scroll lista
  - en Torrents: scroll lista

Notas:
- El swipe lateral se ha desactivado para evitar cambios múltiples no deseados.
- Se aplican cooldowns y anti-ruido I2C para mejorar estabilidad táctil.

## 8. Parseo de red (detalle)
Para evitar `0.0` falsos en tráfico:

1. Se intenta parseo estructurado del JSON (`interfaces`/`network`).
2. Se fuerza parseo raw por interfaz preferida (`rx_rate`/`tx_rate`, `rx_bytes`/`tx_bytes`).
3. Si la API no trae rates útiles, se calcula tasa por delta de bytes entre muestras.

Esto permite mostrar tráfico real incluso con respuestas parciales del backend.

## 9. Build y flash
### Requisitos
- VSCode + PlatformIO o CLI PlatformIO
- Driver USB-C del ESP32-S3

### Compilar
```powershell
platformio run -e esp32-s3-touch-lcd-169
```

### Flashear
```powershell
platformio run -e esp32-s3-touch-lcd-169 -t upload
```

### Monitor serie
```powershell
platformio device monitor -e esp32-s3-touch-lcd-169 --port COM4
```

## 10. Logs de diagnóstico
Con `DASH_DEBUG_SERIAL 1`, aparecen logs útiles:

- `[CFG]`: ids seleccionados
- `[SYS]`: tamaño/resumen de respuesta system
- `[SYSPARSE]`: valores finales parseados
- `[EMBY]`: estado de endpoints de media

## 11. Troubleshooting
### Pantalla encendida pero negra
- Verifica pinout LCD en `config.h`.
- Comprueba `PIN_LCD_BL` y alimentación.
- Prueba primero sin touch (`BOARD_HAS_TOUCH 0`) para aislar conflictos.

### Touch demasiado sensible o errático
- Ajusta:
  - `TOUCH_POLL_MS`
  - `TOUCH_TAP_COOLDOWN_MS`
  - `TOUCH_FAIL_MUTE_MS`
- Revisa ruido físico en cableado/alimentación USB.

### Errores I2C (`requestFrom ... Error -1`)
- Suele indicar no respuesta puntual del touch.
- El firmware aplica mute temporal para no saturar el bus.
- Verifica pines `SDA/SCL/INT/RST` y la variante real de placa.

### Red a 0
- Asegura interfaz correcta en:
  - `MACHINE_NET_IFACE_A`
  - `MACHINE_NET_IFACE_B`
- Confirma en backend que `rx_rate/tx_rate` o `rx_bytes/tx_bytes` existen.

### Emby sin sesiones
- Verifica `MEDIA_SERVER_SELECTOR`.
- Comprueba backend:
  - `/api/media/{id}/info`
  - `/api/media/{id}/sessions`

## 12. Estado actual del firmware
Implementado y validado:

- Render estable con buen contraste
- Datos de CPU/RAM/temperatura/uptime
- Tráfico de red real en ambas máquinas
- Contenedores y torrents con listas scrollables
- Pantalla Emby optimizada (menos solape, transcod opcional)
- Navegación por botones táctiles inferiores

## 13. Próximas mejoras sugeridas
- Ajuste fino de zonas táctiles (botones más grandes)
- Scroll inercial opcional para listas largas
- Cache visual para minimizar redraw completo
- Tema alternativo claro/oscuro con selector
