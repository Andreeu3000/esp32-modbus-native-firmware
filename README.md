# ESP32 Modbus + SSD1306 Native Firmware

MicroPython **v1.26.1** para ESP32-WROOM-32 (ESP32 clásico), compilado con ESP-IDF 5.4.2. Integra dos módulos C nativos: `oled` y `modbus`.

## OLED SSD1306

Controlador I2C 128x64 / 128x32. El bus I2C sigue siendo propiedad de MicroPython.

```python
from machine import Pin, I2C
import oled

i2c = I2C(0, scl=Pin(22), sda=Pin(21), freq=400000)
d = oled.SSD1306(i2c, address=0x3c, width=128, height=64)
d.init()
d.clear()
d.text("hola mundo", 0, 0, True, 2)  # escala 2x
d.draw_circle(64, 32, 20)
d.fill_circle(100, 32, 8)
d.draw_triangle(5, 55, 30, 20, 55, 55, True, True)
d.show()
```

### API gráfica

| Método | Descripción |
|---|---|
| `clear()`, `fill(color)` | Limpia o rellena el framebuffer |
| `pixel(x,y[,color])`, `draw_pixel(...)` | Leer/escribir píxel |
| `line(x0,y0,x1,y1[,color])` | Línea Bresenham |
| `rect(x,y,w,h[,filled[,color]])` | Rectángulo |
| `circle(x,y,r[,color])` | Circunferencia |
| `fill_circle(x,y,r[,color])` | Círculo relleno |
| `triangle(x1,y1,x2,y2,x3,y3[,filled[,color]])` | Triángulo |
| `draw_bitmap(x,y,w,h,data[,format[,color]])` | Bitmap binario |
| `draw_xbm(x,y,w,h,data[,color])` | Bitmap XBM (bits LSB) |
| `text(str,x,y[,color[,scale]])` | Fuente ASCII 5x7 escalable 1x a 8x |
| `text_width(str[,scale])` | Medición horizontal del texto |
| `set_clip(x,y,w,h)`, `reset_clip()` | Región de recorte |
| `scroll(dx,dy)` | Desplaza el framebuffer |
| `contrast(0..255)`, `invert(bool)`, `power(bool)` | Control del panel |
| `status()` | Estado del framebuffer y pantalla |
| `show()` | Envía únicamente las páginas modificadas |

### Formatos bitmap

- `oled.BITMAP_VLSB` (0): columnas verticales, bit menos significativo primero; formato nativo del framebuffer SSD1306.
- `oled.BITMAP_HMSB` (1): filas horizontales, bit más significativo primero.
- `oled.BITMAP_HLSB` (2): filas horizontales, bit menos significativo primero (XBM).

Ejemplo:
```python
# imagen debe ser un bytes/bytearray con el formato elegido
d.draw_bitmap(10, 10, 16, 16, imagen, oled.BITMAP_HMSB, True)
```

### Rendimiento y límites actuales

- Framebuffer nativo C de 1024 bytes para 128x64 (512 bytes usados en 128x32).
- Operaciones de dibujo ejecutadas en C, sin bucles de píxeles en Python.
- Seguimiento de páginas modificadas: `show()` transmite páginas sucias en bloques de 128 bytes en vez de reenviar siempre los 1024 bytes.
- Recorte de dibujo configurable.
- El framebuffer es monocromo; no hay alpha blending ni color.
- La fuente incluida es ASCII 5x7 escalable por duplicación de píxeles. No incluye todavía familias tipográficas externas ni UTF-8.
- Las primitivas de spritesheet, colisiones, tilemaps, cámara, UI animada y motor de juegos completo quedan para una siguiente capa; no se presentan como implementadas en esta versión.

## Modbus nativo en C

El protocolo y el transporte Modbus/TCP se ejecutan en C dentro del firmware, usando sockets lwIP. No hay sockets ni construcción de tramas en Python. La asociación WiFi sigue usando `network.WLAN`, como corresponde al sistema de red de MicroPython.

### API TCP disponible

```python
import network, modbus

w = network.WLAN(network.STA_IF)
w.active(True)
w.connect("SSID", "PASSWORD")

# lectura: host, puerto, unit id, función, dirección, cantidad, timeout_ms
regs = modbus.tcp_read("192.168.100.210", 502, 1, 3, 0, 10, 2000)
inputs = modbus.tcp_read("192.168.100.210", 502, 1, 4, 0, 4)
coils = modbus.tcp_read("192.168.100.210", 502, 1, 1, 0, 8)

# escritura FC5 (coil: 0 o 0xff00) y FC6 (registro)
modbus.tcp_write("192.168.100.210", 502, 1, 6, 0, 1234)
modbus.tcp_write("192.168.100.210", 502, 1, 5, 0, 0xff00)
```

Cada llamada abre una conexión TCP, envía una petición MBAP/PDU, valida transaction ID, protocol ID, unit ID y longitud, recibe la respuesta y cierra el socket. Timeout por defecto: 2000 ms. Funciones de lectura 01/02/03/04 y escritura simple 05/06. También se conservan las primitivas de codec RTU/MBAP.

**Pendiente para completar la biblioteca:** conexión persistente/objeto cliente, escritura múltiple 0F/10, mask write 16, read-write multiple 17, servidor TCP, transporte RTU por UART/RS485 y sus servidores. No se anuncian como implementados todavía. El objetivo es portar la cobertura funcional de Modbus ESP8266 a C nativo, adaptada a MicroPython y ESP-IDF.

## Compilar

GitHub Actions → **Build ESP32 Modbus Native Firmware**. El workflow compila `ESP32_GENERIC` con MicroPython v1.26.1 y genera los artefactos:
- `bootloader.bin`
- `partition-table.bin`
- `micropython.bin`
- `sdkconfig`

## Flashear

Para un ESP32-WROOM-32 clásico de 4 MB, los offsets habituales de ESP-IDF/MicroPython son:
- bootloader: `0x1000`
- partition table: `0x8000`
- aplicación: `0x10000`

Verifica siempre el mapa de particiones del artefacto de esa compilación antes de flashear. Si vienes de otro firmware, respalda los datos y borra flash solo si es necesario.

## Referencias y licencias

- [MicroPython](https://github.com/micropython/micropython)
- [ThingPulse SSD1306](https://github.com/ThingPulse/esp8266-oled-ssd1306) (referencia de comportamiento; no se importa código Arduino directamente)
- [Modbus ESP8266](https://github.com/emelianov/modbus-esp8266) (referencia de protocolo)

Los módulos de este repositorio son implementaciones propias para MicroPython. Las bibliotecas de referencia conservan sus licencias originales.
