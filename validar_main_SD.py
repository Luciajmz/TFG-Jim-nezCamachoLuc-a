from machine import Pin, SPI
import machine, time, socket, network, sdcard, uos, os, json
from hx711 import HX711
import neopixel
import gc

# ===== PERFILADO: ESCRITURA A SD =====
_s0 = time.ticks_us(); _s1 = time.ticks_us()
SD_OVERHEAD = time.ticks_diff(_s1, _s0)

SD_STATS = {"writes": 0, "bytes": 0, "sum": 0, "min": 10**9, "max": 0}

def _acc_sd(dt_us, nbytes):
    d = max(0, dt_us - SD_OVERHEAD)
    SD_STATS["writes"] += 1
    SD_STATS["bytes"]  += nbytes
    SD_STATS["sum"]    += d
    if d < SD_STATS["min"]: SD_STATS["min"] = d
    if d > SD_STATS["max"]: SD_STATS["max"] = d

def print_sd_stats():
    s = SD_STATS
    if s["writes"] == 0:
        print("\n== PERF: escritura SD == sin escrituras")
        return
    mean_us = s["sum"] / s["writes"]
    # kB/s = (bytes / 1024) / (tiempo_total_s)
    kbps = (s["bytes"] / 1024.0) / (s["sum"] / 1_000_000.0) if s["sum"] > 0 else 0.0
    print("\n== PERF: escritura SD ==")
    print(" writes=%d  bytes=%d  mean=%.2f ms  min=%.2f ms  max=%.2f ms  rate=%.2f kB/s"
          % (s["writes"], s["bytes"], mean_us/1000.0, s["min"]/1000.0, s["max"]/1000.0, kbps))

# --------------------------------------------------------------------------------------
# CONFIGURACIÓN GENERAL
# --------------------------------------------------------------------------------------
machine.freq(250_000_000)   # Máxima frecuencia CPU

SSID = "Xiaomi 11 Lite 5G NE"
PASSWORD = "ohrc2885"

# --- HX711 CH1 ---
HX1_SCK = 3   # Pin SCK CH1
HX1_DT  = 2   # Pin DOUT CH1

# --- HX711 CH2 ---
HX2_SCK = 5   # Pin SCK CH2
HX2_DT  = 4   # Pin DOUT CH2

HX_GAIN = 128

# Calibración por defecto (si no hay archivos)
A_DEF = 0.010238189
B_DEF = 0.0

# Muestreo
frecuencia_actual = 50      # ms por defecto (ajustable por UI)
MIN_PERIODO_MS    = 20

# Escritura a SD (lotes grandes = menos jitter)
BATCH_SD = 256

# En captura no mandamos stream para priorizar timing
MODO_HP_SIN_STREAM = True

ZERO_TRACKING_G  = 2.5
ZERO_TRACKING_MS = 2000

# --------------------------------------------------------------------------------------
# LED de estado (NeoPixel)
# --------------------------------------------------------------------------------------
pin_neopixel = Pin(28, Pin.OUT)
led_rgb = neopixel.NeoPixel(pin_neopixel, 1)

def _led_set(r, g, b):
    try:
        led_rgb[0] = (r, g, b); led_rgb.write()
    except:
        pass

LED_ROJO     = (255, 0, 0)
LED_VERDE    = (0, 255, 0)
LED_AMARILLO = (255, 180, 0)
LED_APAGADO  = (0, 0, 0)

estado_led = "off"
_blink_on = False
_blink_period = 500
_blink_last = time.ticks_ms()

def led_state_set(s):
    global estado_led, _blink_on, _blink_last
    estado_led = s; _blink_on = False; _blink_last = time.ticks_ms()
    if s == "off":         _led_set(*LED_ROJO)
    elif s == "on":        _led_set(*LED_VERDE)
    elif s == "error":     _led_set(*LED_AMARILLO)
    elif s == "capturing": _led_set(*LED_VERDE)

def led_tick():
    global _blink_on, _blink_last
    if estado_led == "capturing":
        now = time.ticks_ms()
        if time.ticks_diff(now, _blink_last) >= _blink_period:
            _blink_last = now
            _blink_on = not _blink_on
            _led_set(*(LED_VERDE if _blink_on else LED_APAGADO))

# --------------------------------------------------------------------------------------
# WiFi + UDP broadcast
# --------------------------------------------------------------------------------------
def enviar_broadcast_udp(ip):
    try:
        msg = "IP:%s" % ip
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)
        udp.sendto(msg.encode(), ("255.255.255.255", 45454))
        udp.close()
        print("IP enviada por broadcast:", msg.encode())
        time.sleep(0.1)
    except:
        pass

def conectar_wifi():
    wlan = network.WLAN(network.STA_IF)
    wlan.active(True)
    if not wlan.isconnected():
        wlan.connect(SSID, PASSWORD)
        while not wlan.isconnected():
            print("Conectando a WiFi...")
            time.sleep(0.3)
    ip = wlan.ifconfig()[0]
    print("Conectado a WiFi. IP:", ip)
    enviar_broadcast_udp(ip)
    return ip

# --------------------------------------------------------------------------------------
# SD y calibración
# --------------------------------------------------------------------------------------
def montar_sd():
    try:
        uos.listdir("/sd"); return True
    except OSError:
        pass
    try:
        # 1) Arranca SPI lento para montar con fiabilidad
        spi = SPI(1, sck=Pin(10), mosi=Pin(11), miso=Pin(12), baudrate=1_000_000)
        cs  = Pin(15, Pin.OUT)
        time.sleep(0.2)

        # 2) Crea SDCard SIN kwargs extra
        sd  = sdcard.SDCard(spi, cs)

        # 3) Monta el sistema de ficheros
        vfs = uos.VfsFat(sd)
        try:
            uos.mount(vfs, "/sd")
        except OSError:
            pass

        # 4) Comprueba acceso
        uos.listdir("/sd")

        # 5) Sube la velocidad del mismo SPI ya montado
        spi.init(baudrate=20_000_000)

        print("SD montada en /sd (SPI=20 MHz)")
        return True

    except Exception as e:
        print("No se pudo montar la SD:", e)
        return False


def obtener_espacio_sd():
    try:
        statvfs = os.statvfs('/sd')
        total = statvfs[0] * statvfs[2]
        libre = statvfs[0] * statvfs[3]
        return int((libre / total) * 100)
    except:
        return -1

def obtener_nombre_archivo_unico():
    t = time.localtime()
    return "/sd/datos_{:04}{:02}{:02}_{:02}{:02}{:02}.csv".format(
        t[0], t[1], t[2], t[3], t[4], t[5]
    )

def cargar_calibracion_hx1():
    """
    Prioridad:
      1) /sd/calib_hx1.txt con "A,B"
      2) /cal_hx.json -> {"hx1":{"a":A,"b":B}}
      3) A_DEF, B_DEF
    """
    A, B = A_DEF, B_DEF
    
    try:
        with open("/sd/calib_hx1.txt", "r") as f:
            a_str, b_str = f.read().strip().split(",")
            A = float(a_str); B = float(b_str)
            print("calib_hx1.txt -> A=%.9f  B=%.9f" % (A, B))
            return A, B
    except:
        pass
    
    try:
        with open("/cal_hx.json", "r") as f:
            data = json.loads(f.read())
            if "hx1" in data and "a" in data["hx1"] and "b" in data["hx1"]:
                A = float(data["hx1"]["a"]); B = float(data["hx1"]["b"])
                print("cal_hx.json (hx1) -> A=%.9f  B=%.9f" % (A, B))
                return A, B
    except:
        pass
    print("Usando calibración CH1 por defecto -> A=%.9f  B=%.9f" % (A, B))
    return A, B

def cargar_calibracion_hx2():
    """
    Prioridad:
      1) /sd/calib_hx2.txt con "A,B"
      2) /cal_hx.json -> {"hx2":{"a":A,"b":B}}
      3) A_DEF, B_DEF
    """
    A, B = A_DEF, B_DEF
    try:
        with open("/sd/calib_hx2.txt", "r") as f:
            a_str, b_str = f.read().strip().split(",")
            A = float(a_str); B = float(b_str)
            print("calib_hx2.txt -> A=%.9f  B=%.9f" % (A, B))
            return A, B
    except:
        pass
    try:
        with open("/cal_hx.json", "r") as f:
            data = json.loads(f.read())
            if "hx2" in data and "a" in data["hx2"] and "b" in data["hx2"]:
                A = float(data["hx2"]["a"]); B = float(data["hx2"]["b"])
                print("cal_hx.json (hx2) -> A=%.9f  B=%.9f" % (A, B))
                return A, B
    except:
        pass
    print("Usando calibración CH2 por defecto -> A=%.9f  B=%.9f" % (A, B))
    return A, B

# --------------------------------------------------------------------------------------
# HX711 utilidades
# --------------------------------------------------------------------------------------
def hx_read(hx):
    try:    return hx.read()
    except: return hx.read_average(times=1)

def media_std(vals):
    n = len(vals)
    if n == 0: return 0.0, 0.0
    s = 0.0
    for v in vals: s += v
    mu = s / n
    if n < 2: return mu, 0.0
    var = 0.0
    for v in vals:
        d = v - mu; var += d * d
    sd = (var / (n - 1)) ** 0.5
    return mu, sd

def auto_tara_hx(hx, dur_ms=2000, paso_ms=20):
    """
    Auto-tara rápida (1–2 s). Devuelve offset_en_vivo (cuentas).
    Durante este tiempo se asume que NO hay peso encima.
    """
    print("TARA_AUTOMATICA: retira peso… (%d ms)" % dur_ms)
    t0 = time.ticks_ms()
    buf = []
    while time.ticks_diff(time.ticks_ms(), t0) < dur_ms:
        buf.append(hx_read(hx))
        if len(buf) > 60: buf.pop(0)
        time.sleep_ms(paso_ms)
    mu, sd = media_std(buf)
    print("TARA_OK: offset=%.1f cuentas (sd≈%.1f)" % (mu, sd))
    return mu

# --------------------------------------------------------------------------------------
# Servidor TCP (protocolo UI existente)
# --------------------------------------------------------------------------------------
IP_ORDENADOR = "0.0.0.0"
PUERTO_ORDENADOR = 50505

# --------------------------------------------------------------------------------------
# ESTADO GLOBAL
# --------------------------------------------------------------------------------------
ui_powered_on    = False
capturando_datos = False
wifi_encendido   = True

periodo_ms       = frecuencia_actual
siguiente_tick   = time.ticks_add(time.ticks_ms(), periodo_ms)
tiempo_inicio    = time.ticks_ms()

# Buffers
buffer_sd = []

# Archivo actual
archivo_actual = None
ruta_archivo   = ""

# Calibración y offset en vivo
A1, B1 = A_DEF, B_DEF
A2, B2 = A_DEF, B_DEF
offset1_live = 0.0
offset2_live = 0.0

# SD% cada 2 s
ultimo_sd_check = time.ticks_ms()
SD_INTERVALO_MS = 2000

# --------------------------------------------------------------------------------------
# INICIO: WiFi + SD + HX1 + HX2 + TCP
# --------------------------------------------------------------------------------------
ip_local = conectar_wifi()
led_state_set("off")

sd_ok = montar_sd()
if sd_ok: print("Tarjeta SD montada correctamente.")

# Calibraciones
A1, B1 = cargar_calibracion_hx1()
A2, B2 = cargar_calibracion_hx2()

# HX711 CH1 + CH2
hx1 = HX711(Pin(HX1_SCK, Pin.OUT), Pin(HX1_DT, Pin.IN, pull=Pin.PULL_DOWN))
hx2 = HX711(Pin(HX2_SCK, Pin.OUT), Pin(HX2_DT, Pin.IN, pull=Pin.PULL_DOWN))
try: hx1.set_gain(HX_GAIN)
except: pass
try: hx2.set_gain(HX_GAIN)
except: pass

# Servidor TCP
socket_server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
socket_server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
socket_server.bind((IP_ORDENADOR, PUERTO_ORDENADOR))
socket_server.listen(1)

print("Esperando conexión desde Qt...")
conexion, direccion = socket_server.accept()
print("Conectado con:", direccion)
try: conexion.sendall(("IP:%s\n" % ip_local).encode())
except: pass
conexion.settimeout(0.0)

# Si hay calibración, avisar
try: conexion.sendall(b"CALIBRACION_CARGADA\n")
except: pass

gc.collect()
# --------------------------------------------------------------------------------------
# BUCLE PRINCIPAL
# --------------------------------------------------------------------------------------
try:
    while True:
        led_tick()

        # ---------------- 1) Comandos entrantes ----------------
        try:
            data = conexion.recv(512)
            if data:
                for raw in data.decode().split("\n"):
                    cmd = raw.strip()
                    if not cmd: continue

                    # Ganancia (aplica a ambos canales)
                    if cmd.startswith("GANANCIA:"):
                        try:
                            nueva_g = int(cmd.split(":")[1])
                            if nueva_g in (128, 64):
                                try: hx1.set_gain(nueva_g)
                                except: pass
                                try: hx2.set_gain(nueva_g)
                                except: pass
                                try: conexion.sendall(("GANANCIA_AJUSTADA:%d\n" % nueva_g).encode())
                                except: pass
                        except: pass
                        continue

                    # Frecuencia
                    if cmd.startswith("FRECUENCIA:"):
                        try:
                            nueva_f = int(cmd.split(":")[1])
                            if nueva_f < MIN_PERIODO_MS: nueva_f = MIN_PERIODO_MS
                            frecuencia_actual = nueva_f
                            periodo_ms = frecuencia_actual
                            siguiente_tick = time.ticks_add(time.ticks_ms(), periodo_ms)
                            try: conexion.sendall(("FRECUENCIA_AJUSTADA:%d\n" % frecuencia_actual).encode())
                            except: pass
                        except: pass
                        continue

                    # Listar archivos
                    if cmd == "LISTAR_ARCHIVOS":
                        try:
                            archivos = uos.listdir("/sd")
                            archivos_csv = [f for f in archivos if f.endswith(".csv")]
                            lista = ",".join(archivos_csv)
                            try: conexion.sendall(("ARCHIVOS:%s\n" % lista).encode())
                            except: pass
                            print("Archivos:", archivos_csv)
                        except Exception as e:
                            try: conexion.sendall(b"ARCHIVOS_ERROR\n")
                            except: pass
                            print("Error al listar archivos:", e)
                        continue

                    # Descargar
                    if cmd.startswith("DESCARGAR:"):
                        nombre_archivo = cmd.split(":")[1]
                        ruta = "/sd/%s" % nombre_archivo
                        try:
                            with open(ruta, "r") as f:
                                try: conexion.sendall(("DESCARGA_INICIADA:%s\n" % nombre_archivo).encode())
                                except: pass
                                while True:
                                    blk = f.read(1024)
                                    if not blk: break
                                    conexion.sendall(blk.encode() if isinstance(blk, str) else blk)
                                try: conexion.sendall(("DESCARGA_COMPLETADA:%s\n" % nombre_archivo).encode())
                                except: pass
                                print("Archivo", nombre_archivo, "enviado.")
                        except Exception as e:
                            try: conexion.sendall(("DESCARGA_ERROR:%s\n" % nombre_archivo).encode())
                            except: pass
                            print("Error al enviar", nombre_archivo, e)
                        continue

                    # Renombrar
                    if cmd.startswith("RENOMBRAR:"):
                        try:
                            _, antiguo, nuevo = cmd.split(":")
                            uos.rename("/sd/%s" % antiguo, "/sd/%s" % nuevo)
                            conexion.sendall(b"RENOMBRADO_OK\n")
                        except:
                            conexion.sendall(b"ERROR: No pude renombrar\n")
                        continue

                    # Eliminar
                    if cmd.startswith("ELIMINAR:"):
                        try:
                            _, nombre = cmd.split(":")
                            uos.remove("/sd/%s" % nombre)
                            conexion.sendall(b"ELIMINADO_OK\n")
                            print("Archivo eliminado:", nombre)
                        except Exception as e:
                            conexion.sendall(b"ELIMINADO_ERROR\n")
                            print("Error al eliminar archivo:", e)
                        continue

                    # Encendido/Apagado desde UI
                    if cmd == "ENCENDIDO":
                        ui_powered_on = True
                        led_state_set("on")
                        try:
                            porcentaje_sd = obtener_espacio_sd()
                            conexion.sendall(("SD:%d\n" % porcentaje_sd).encode())
                        except: pass
                        continue

                    if cmd == "APAGADO":
                        if capturando_datos:
                            try:
                                if archivo_actual and buffer_sd:
                                    try:
                                        payload = ''.join(buffer_sd)
                                        t0 = time.ticks_us()
                                        archivo_actual.write(payload)
                                        archivo_actual.flush()
                                        dt = time.ticks_diff(time.ticks_us(), t0)
                                        _acc_sd(dt, len(payload))
                                    except:
                                        pass

                            except: pass
                            buffer_sd = []
                            capturando_datos = False
                            if archivo_actual:
                                try: archivo_actual.close()
                                except: pass
                                archivo_actual = None
                        ui_powered_on = False
                        led_state_set("off")
                        continue

                    # Iniciar captura (AUTO-TARA de ambos canales)
                    if cmd == "INICIAR":
                        if not ui_powered_on:
                            try: conexion.sendall(b"CAPTURA_RECHAZADA_SISTEMA_APAGADO\n")
                            except: pass
                            continue
                        if not sd_ok:
                            sd_ok = montar_sd()
                            if not sd_ok:
                                try: conexion.sendall(b"CAPTURA_ERROR_SD\n")
                                except: pass
                                continue
                        if not capturando_datos:
                            try:
                                try: conexion.sendall(b"TARA_AUTOMATICA:RETIRA_PESO\n")
                                except: pass

                                # Auto-tara CH1 + CH2
                                offset1_live = auto_tara_hx(hx1, dur_ms=2000, paso_ms=20)
                                offset2_live = auto_tara_hx(hx2, dur_ms=2000, paso_ms=20)

                                # Crear archivo
                                ruta_archivo = obtener_nombre_archivo_unico()
                                archivo_actual = open(ruta_archivo, "w")
                                archivo_actual.write("Tiempo_ms,Peso1_g,Peso2_g\n")
                                archivo_actual.flush()

                                # Crono
                                tiempo_inicio = time.ticks_ms()
                                siguiente_tick = time.ticks_add(tiempo_inicio, periodo_ms)

                                # Buffers
                                buffer_sd = []

                                # Señales
                                capturando_datos = True
                                led_state_set("capturing")
                                try:
                                    # Mantengo la línea original y añado la de CH1 (si la UI no la usa, la ignora)
                                    conexion.sendall(("TARA_OK_CH1:OFFSET:%.1f\n" % offset1_live).encode())
                                    conexion.sendall(("TARA_OK:OFFSET:%.1f\n" % offset2_live).encode())  
                                    conexion.sendall(b"CAPTURA_INICIADA\n")
                                except: pass
                                print("Inicio de captura… (%d ms)" % periodo_ms)
                                gc.collect()
                            except Exception as e:
                                print("Error al iniciar captura:", e)
                                try: conexion.sendall(b"CAPTURA_ERROR\n")
                                except: pass
                        continue

                    # Detener captura
                    if cmd == "DETENER":
                        if capturando_datos:
                            try:
                                if archivo_actual and buffer_sd:
                                    try:
                                        payload = ''.join(buffer_sd)
                                        t0 = time.ticks_us()
                                        archivo_actual.write(payload)
                                        archivo_actual.flush()
                                        dt = time.ticks_diff(time.ticks_us(), t0)
                                        _acc_sd(dt, len(payload))
                                    except:
                                        pass

                            except: pass
                            buffer_sd = []
                            capturando_datos = False
                            led_state_set("on" if ui_powered_on else "off")
                            if archivo_actual:
                                try: archivo_actual.close()
                                except: pass
                                archivo_actual = None
                            try: conexion.sendall(b"CAPTURA_DETENIDA\n")
                            except: pass
                            print_sd_stats()
                            print("Captura detenida.")
                            gc.collect()
                        continue

                    # WiFi ON/OFF
                    if cmd == "WIFI_ON":
                        if not wifi_encendido:
                            conectar_wifi()
                            wifi_encendido = True
                            try: conexion.sendall(b"WIFI_ACTIVADO\n")
                            except: pass
                        continue
                    if cmd == "WIFI_OFF":
                        if wifi_encendido:
                            wlan = network.WLAN(network.STA_IF)
                            wlan.active(False)
                            wifi_encendido = False
                            try: conexion.sendall(b"WIFI_DESACTIVADO\n")
                            except: pass
                        continue

        except OSError:
            pass

        # ---------------- 2) Adquisición a periodo fijo ----------------
        if capturando_datos:
            if time.ticks_diff(time.ticks_ms(), siguiente_tick) >= 0:
                # programo siguiente tick ANTES de medir
                siguiente_tick = time.ticks_add(siguiente_tick, periodo_ms)

                # Leer CH1 + CH2
                cuentas1 = hx_read(hx1)
                cuentas2 = hx_read(hx2)

                # A*(cuentas - offset) + B
                p1 = (A1 * (cuentas1 - offset1_live))
                p2 = (A2 * (cuentas2 - offset2_live))

                t_actual = time.ticks_diff(time.ticks_ms(), tiempo_inicio)
                linea = "%d,%.6f,%.6f\n" % (t_actual, p1, p2)

                ## Guardar en SD por lotes
                if archivo_actual is not None:
                    buffer_sd.append(linea)
                    if len(buffer_sd) >= BATCH_SD:
                        try:
                            payload = ''.join(buffer_sd)
                            t0 = time.ticks_us()
                            archivo_actual.write(payload)
                            archivo_actual.flush()
                            dt = time.ticks_diff(time.ticks_us(), t0)
                            _acc_sd(dt, len(payload))
                        except:
                            pass
                        buffer_sd = []


                # Estado SD cada 2s
                if time.ticks_diff(time.ticks_ms(), ultimo_sd_check) >= SD_INTERVALO_MS:
                    ultimo_sd_check = time.ticks_ms()
                    try:
                        conexion.sendall(("SD:%d\n" % obtener_espacio_sd()).encode())
                    except: pass

except Exception as e:
    print("Error en bucle principal:", e)
    led_state_set("error")
    try:
        if archivo_actual:
            if buffer_sd:
                try:
                    archivo_actual.write(''.join(buffer_sd)); archivo_actual.flush()
                except: pass
            archivo_actual.close()
    except: pass

try:
    conexion.close()
except: pass

