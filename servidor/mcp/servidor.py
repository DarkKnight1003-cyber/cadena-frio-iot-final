# ===== import librerías =====
import os
import hmac
from collections import Counter
from zoneinfo import ZoneInfo

import uvicorn
from influxdb_client import InfluxDBClient
from mcp.server.fastmcp import FastMCP
from mcp.server.transport_security import TransportSecuritySettings
from starlette.responses import JSONResponse

# ===== configuración (viene de las variables de entorno) =====
INFLUX_URL = os.environ["INFLUX_URL"]
INFLUX_TOKEN = os.environ["INFLUX_TOKEN"]
MCP_TOKEN = os.environ["MCP_TOKEN"]
INFLUX_ORG = "cadena_frio"
ZONA = ZoneInfo("America/Bogota")

# ===== conexión a InfluxDB =====
influx = InfluxDBClient(url=INFLUX_URL, token=INFLUX_TOKEN, org=INFLUX_ORG, timeout=10000)
api_consulta = influx.query_api()

# ===== servidor MCP =====
mcp = FastMCP(
    "cadena-frio",
    host="0.0.0.0",
    port=8000,
    transport_security=TransportSecuritySettings(enable_dns_rebinding_protection=False),
)

# ===== funciones de apoyo =====
def consulta(flux):
    """Ejecuta una consulta Flux y devuelve una lista de diccionarios simples."""
    registros = []
    for tabla in api_consulta.query(flux):
        for r in tabla.records:
            registros.append({
                "medicion": r.get_measurement(),
                "campo": r.get_field(),
                "valor": r.get_value(),
                "hora": r.get_time(),
            })
    return registros

def hora_local(fecha):
    """Convierte una fecha UTC a la hora de Colombia en texto."""
    return fecha.astimezone(ZONA).strftime("%Y-%m-%d %H:%M:%S")

def validar_minutos(minutos):
    return max(1, min(int(minutos), 1440))

# ===== herramienta 1: estado actual de la caja =====
@mcp.tool()
def estado_actual() -> dict:
    """Devuelve la última lectura de la caja de cadena de frío: temperatura,
    humedad, estado de la caja (modelo de temperatura), clase de movimiento y estado de la cámara."""
    try:
        registros = consulta('''
from(bucket: "lecturas_iot")
  |> range(start: -24h)
  |> filter(fn: (r) => r._measurement == "ambiente" or r._measurement == "estado" or r._measurement == "movimiento" or r._measurement == "camara")
  |> last()
''')
        if not registros:
            return {"mensaje": "No hay datos en las últimas 24 horas."}
        datos = {(r["medicion"], r["campo"]): r for r in registros}

        def valor(medicion, campo):
            r = datos.get((medicion, campo))
            return r["valor"] if r else None

        return {
            "temperatura_c": valor("ambiente", "temperatura"),
            "humedad_pct": valor("ambiente", "humedad"),
            "estado_caja": valor("estado", "clase"),
            "estado_caja_confianza": valor("estado", "confianza"),
            "movimiento": valor("movimiento", "clase"),
            "movimiento_confianza": valor("movimiento", "confianza"),
            "camara": valor("camara", "clase"),
            "camara_confianza": valor("camara", "confianza"),
            "ultima_actualizacion": hora_local(max(r["hora"] for r in registros)),
        }
    except Exception as error:
        return {"error": str(error)}

# ===== herramienta 2: resumen de temperatura =====
@mcp.tool()
def resumen_temperatura(minutos: int = 30) -> dict:
    """Resume la temperatura de los últimos N minutos (mínimo, máximo, promedio y
    cuántas lecturas estuvieron fuera del rango seguro de 2 a 8 grados Celsius)."""
    try:
        minutos = validar_minutos(minutos)
        registros = consulta(f'''
from(bucket: "lecturas_iot")
  |> range(start: -{minutos}m)
  |> filter(fn: (r) => r._measurement == "ambiente" and r._field == "temperatura")
''')
        valores = [r["valor"] for r in registros]
        if not valores:
            return {"mensaje": f"No hay lecturas de temperatura en los últimos {minutos} minutos."}
        return {
            "minutos_consultados": minutos,
            "lecturas": len(valores),
            "minima_c": round(min(valores), 1),
            "maxima_c": round(max(valores), 1),
            "promedio_c": round(sum(valores) / len(valores), 1),
            "lecturas_fuera_de_rango": sum(1 for v in valores if v < 2 or v > 8),
        }
    except Exception as error:
        return {"error": str(error)}

# ===== herramienta 3: conteo de eventos recientes =====
@mcp.tool()
def eventos_recientes(minutos: int = 60) -> dict:
    """Cuenta qué clases de movimiento, de cámara y de estado de la caja (modelo de
    temperatura) detectaron los modelos de IA en los últimos N minutos."""
    try:
        minutos = validar_minutos(minutos)
        registros = consulta(f'''
from(bucket: "lecturas_iot")
  |> range(start: -{minutos}m)
  |> filter(fn: (r) => (r._measurement == "movimiento" and r._field == "clase") or (r._measurement == "camara" and r._field == "clase") or (r._measurement == "estado" and r._field == "clase"))
''')
        movimiento = Counter(r["valor"] for r in registros if r["medicion"] == "movimiento")
        camara = Counter(r["valor"] for r in registros if r["medicion"] == "camara")
        estado = Counter(r["valor"] for r in registros if r["medicion"] == "estado")
        return {
            "minutos_consultados": minutos,
            "movimiento": dict(movimiento),
            "camara": dict(camara),
            "estado_caja": dict(estado),
        }
    except Exception as error:
        return {"error": str(error)}

# ===== herramienta 4: últimos eventos críticos =====
@mcp.tool()
def ultimos_eventos_criticos(limite: int = 10) -> dict:
    """Lista los últimos eventos críticos de las últimas 24 horas: golpes, volcadas,
    caja abierta, tapa abierta, pérdida de frío y congelación, del más reciente al más antiguo."""
    try:
        limite = max(1, min(int(limite), 50))
        registros = consulta('''
from(bucket: "lecturas_iot")
  |> range(start: -24h)
  |> filter(fn: (r) => r._field == "clase")
  |> filter(fn: (r) => r._value == "golpe" or r._value == "volcada" or r._value == "caja_abierta" or r._value == "perdida_frio" or r._value == "congelacion" or r._value == "tapa_abierta")
''')
        registros.sort(key=lambda r: r["hora"], reverse=True)
        eventos = [{"evento": r["valor"], "hora": hora_local(r["hora"])} for r in registros[:limite]]
        return {"total_encontrados": len(registros), "eventos": eventos}
    except Exception as error:
        return {"error": str(error)}

# ===== protección con token (solo entra quien conozca MCP_TOKEN) =====
class ProtegerConToken:
    def __init__(self, app, token):
        self.app = app
        self.token = token

    async def __call__(self, scope, receive, send):
        if scope["type"] == "http":
            cabeceras = dict(scope["headers"])
            enviado = cabeceras.get(b"authorization", b"").decode()
            if not hmac.compare_digest(enviado, f"Bearer {self.token}"):
                respuesta = JSONResponse({"error": "no autorizado"}, status_code=401)
                await respuesta(scope, receive, send)
                return
        await self.app(scope, receive, send)

# ===== arranque =====
if __name__ == "__main__":
    aplicacion = ProtegerConToken(mcp.streamable_http_app(), MCP_TOKEN)
    uvicorn.run(aplicacion, host="0.0.0.0", port=8000)
