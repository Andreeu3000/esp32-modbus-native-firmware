from machine import Pin, I2C
import oled
import time

i2c = I2C(0, scl=Pin(22), sda=Pin(21), freq=400000)
d = oled.SSD1306(i2c, address=0x3c, width=128, height=64)
d.init()

# test de primitivas, fuentes, bitmaps y transferencia parcial
d.clear()
d.text("OLED NATIVE", 0, 0, True, 2)
d.text("graphics test", 0, 18)
d.rect(0, 30, 36, 28)
d.circle(52, 44, 13)
d.fill_circle(88, 44, 10)
d.triangle(105, 58, 120, 30, 127, 58, True)
d.show()

time.sleep(1)
print("status:", d.status())

# animacion de carga: solo se transfieren las paginas que cambian
for frame in range(100):
    d.clear()
    d.text("FRAME %03d" % frame, 0, 0, True, 1)
    x = frame % 128
    d.line(0, 63, x, 32)
    d.fill_circle(x, 32, 4)
    d.show()

print("test complete")
