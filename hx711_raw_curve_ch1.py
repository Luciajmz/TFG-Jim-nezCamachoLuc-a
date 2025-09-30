from machine import Pin
from hx711 import HX711
import time

# ======= Config hardware (SOLO CH1) =======
HX1_SCK  = 3     # pin SCK del HX711
HX1_DT   = 2     # pin DOUT del HX711
HX_GAIN  = 128

# ======= Parámetros de adquisición / estabilidad =======
VENTANA_ESTAB      = 25    # muestras en ventana para decidir estabilidad
PAUSA_MS           = 15    # ms entre muestras
STD_MAX_CUENTAS    = 120.0 # umbral de ruido típico (ajusta si hace falta)
CONFIRM_EXTRA      = 20    # muestras extra para confirmar estabilidad
TIMEOUT_MS         = 8000  # tiempo máx buscando estabilidad (ms)

CICLOS             = 5     # nº de ciclos (descendente + ascendente)
AUTOTARA_CADA_CICLO = False  # True si quieres auto-tara al inicio de cada ciclo


# ======= Utilidades de estadística =======
def media_std(buf):
    n = len(buf)
    if n == 0:
        return 0.0, 0.0
    s = 0.0
    for v in buf:
        s += v
    mu = s / n
    if n == 1:
        return mu, 0.0
    var = 0.0
    for v in buf:
        dv = v - mu
        var += dv * dv
    std = (var / (n - 1)) ** 0.5
    return mu, std


# ======= Lecturas HX711 =======
def hx_read_once(hx):
    try:
        return hx.read()
    except:
        return hx.read_average(times=1)


def medir_estable(hx, ventana=VENTANA_ESTAB, pausa_ms=PAUSA_MS,
                  std_max=STD_MAX_CUENTAS, timeout_ms=TIMEOUT_MS, confirm=CONFIRM_EXTRA):
    """
    Devuelve (media, std, n_total) de cuentas crudas cuando la ventana está estable.
    Si no llega a estabilizar antes del timeout, devuelve lo mejor que haya.
    """
    buf = []
    t0 = time.ticks_ms()
    n_total = 0
    while True:
        v = hx_read_once(hx)
        buf.append(v)
        n_total += 1
        if len(buf) > ventana:
            buf.pop(0)

        if len(buf) == ventana:
            mu, sd = media_std(buf)
            if sd <= std_max:
                # Confirmación extra breve para evitar falsos positivos
                extra = []
                for _ in range(confirm):
                    time.sleep_ms(pausa_ms)
                    extra.append(hx_read_once(hx))
                mu2, sd2 = media_std(extra)
                return ( (mu + mu2) / 2.0, (sd + sd2) / 2.0, n_total + confirm )

        if time.ticks_diff(time.ticks_ms(), t0) > timeout_ms:
            mu, sd = media_std(buf)
            return mu, sd, n_total

        time.sleep_ms(pausa_ms)


def autotara(hx, dur_ms=1500, paso_ms=20):
    """
    Calcula offset (cuentas promedio) con la barra descargada.
    """
    t0 = time.ticks_ms()
    acc = 0.0
    n = 0
    while time.ticks_diff(time.ticks_ms(), t0) < dur_ms:
        acc += hx_read_once(hx)
        n += 1
        time.sleep_ms(paso_ms)
    return (acc / n) if n else 0.0


# ======= Flujo principal =======
def main():
    print("== Curva cruda HX711 CH1 (CSV para Excel) ==")
    print("· Recomendado: empezar con 0 g, luego pesos grandes hasta el máximo.")
    print("· El script hará 5 ciclos: DESC (max→0) y ASC (0→max).")
    print("· Pon el peso que se pida y pulsa Enter cuando esté estable.")
    print()

    # Inicializa HX711 CH1
    hx2 = HX711(Pin(HX1_SCK, Pin.OUT), Pin(HX1_DT, Pin.IN, pull=Pin.PULL_DOWN))
    try:
        hx2.set_gain(HX_GAIN)
    except:
        pass

    # Pide lista de pesos
    s = input("Introduce lista de pesos en gramos separados por comas (ej. 0,50,100,200,501,1001): ").strip()
    if not s:
        print("Sin lista de pesos. Saliendo.")
        return

    # Parse y normaliza lista
    vals = []
    for tok in s.split(","):
        tok = tok.strip()
        if not tok:
            continue
        try:
            v = float(tok)
            vals.append(v)
        except:
            print("Ignoro token no numérico:", tok)

    if not vals:
        print("No hay pesos válidos. Saliendo.")
        return

    # Asegura que incluye 0 para ver histéresis en el retorno a cero
    if 0.0 not in vals:
        vals.append(0.0)

    # Ordena y construye secuencias base
    vals = sorted(set(vals))  # únicos y ordenados asc
    vals_asc = vals[:]        # 0 -> max
    vals_desc = vals[::-1]    # max -> 0

    print("\nLista ascendente:", vals_asc)
    print("Lista descendente:", vals_desc)

    # Autotara inicial
    input("\nRetira todo peso y pulsa Enter para AUTO-TARA (1.5 s)…")
    offset0 = autotara(hx2, dur_ms=1500, paso_ms=20)
    print("Offset inicial (cuentas) =", round(offset0, 1))
    print()

    # Cabecera CSV
    print("fase,ciclo,paso,nominal_g,cuentas_media,cuentas_std,n_muestras,cuentas_sin_tara")

    paso_global = 0
    for ciclo in range(1, CICLOS + 1):
        if AUTOTARA_CADA_CICLO:
            input("\nCiclo %d -> Retira peso y pulsa Enter para AUTO-TARA (1.0 s)..." % ciclo)
            offset0 = autotara(hx2, dur_ms=1000, paso_ms=20)
            print("Nuevo offset (cuentas) =", round(offset0, 1))

        # ---------- Fase descendente (max -> 0) ----------
        print("\n--- Fase: DESC (ciclo %d) ---" % ciclo)
        for i, nominal in enumerate(vals_desc, start=1):
            input("Coloca %.3f g y pulsa Enter cuando esté estable..." % nominal)
            mu, sd, n = medir_estable(hx2)
            cuentas_sin_tara = mu
            cuentas_tara = mu - offset0
            paso_global += 1
            # Línea CSV
            print("DESC,%d,%d,%.3f,%.3f,%.3f,%d,%.3f" %
                  (ciclo, paso_global, nominal, cuentas_tara, sd, n, cuentas_sin_tara))

        # ---------- Fase ascendente (0 -> max) ----------
        print("\n--- Fase: ASC (ciclo %d) ---" % ciclo)
        for i, nominal in enumerate(vals_asc, start=1):
            input("Coloca %.3f g y pulsa Enter cuando esté estable..." % nominal)
            mu, sd, n = medir_estable(hx2)
            cuentas_sin_tara = mu
            cuentas_tara = mu - offset0
            paso_global += 1
            # Línea CSV
            print("ASC,%d,%d,%.3f,%.3f,%.3f,%d,%.3f" %
                  (ciclo, paso_global, nominal, cuentas_tara, sd, n, cuentas_sin_tara))

    print("\n== Fin ==")
    print("Copia las líneas CSV a tu Excel. Puedes calcular:")
    print("· Curva nominal vs cuentas_tara (o sin_tara si prefieres).")
    print("· Histéresis: compara DESC vs ASC para el mismo nominal.")
    #print("· Repite con CH1 cuando lo tengas cableado (mismo procedimiento).")


# Ejecuta
main()
