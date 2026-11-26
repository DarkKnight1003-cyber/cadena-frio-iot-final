# ===== import librerías =====
import os
import json
from datetime import datetime, timezone

import paho.mqtt.client as mqtt
from influxdb_client import InfluxDBClient, Point
from influxdb_client.client.write_api import SYNCHRONOUS

# ===== configuración (viene de las variables de entorno) =====
MQTT_HOST = os.environ["MQTT_HOST"]
MQTT_USER = os.environ["MQTT_USER"]
MQTT_PASSWORD = os.environ["MQTT_PASSWORD"]
INFLUX_URL = os.environ["INFLUX_URL"]
INFLUX_TOKEN = os.environ["INFLUX_TOKEN"]
INFLUX_ORG = "cadena_frio"
INFLUX_BUCKET = "lecturas_iot"

# ===== conexión a InfluxDB =====
influx = InfluxDBClient(url=INFLUX_URL, token=INFLUX_TOKEN, org=INFLUX_ORG)
write_api = influx.write_api(write_options=SYNCHRONOUS)

# ===== función para guardar un dato con la hora actual =====
def guardar(punto):
    punto.time(datetime.now(timezone.utc))
    write_api.write(bucket=INFLUX_BUCKET, org=INFLUX_ORG, record=punto)

# ===== qué hacer al conectarse al bróker =====
def on_connect(client, userdata, flags, reason_code, properties):
    if reason_code == 0:
        print("MQTT conectado", flush=True)
        client.subscribe("cadena_frio1/#")
    else:
        print("Error MQTT:", reason_code, flush=True)

# ===== qué hacer con cada mensaje que llega =====
def on_message(client, userdata, msg):
    if msg.retain:
        return
    tema = msg.topic.split("/")[-1]
    texto = msg.payload.decode()
    try:
        if tema in ("temperatura", "humedad"):
            punto = Point("ambiente").field(tema, float(texto))
        elif tema == "alerta":
            punto = (Point("alerta")
                     .field("activa", 1 if texto == "ALERTA" else 0)
                     .field("estado", texto))
        elif tema in ("movimiento", "camara", "estado"):
            datos = json.loads(texto)
            punto = (Point(tema)
                     .field("clase", datos["clase"])
                     .field("confianza", float(datos["confianza"])))
        else:
            return
        guardar(punto)
        print("Guardado:", msg.topic, texto, flush=True)
    except Exception as error:
        print("Error con", msg.topic, texto, "->", error, flush=True)

# ===== cliente MQTT =====
cliente = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="ingesta-cadena-frio")
cliente.username_pw_set(MQTT_USER, MQTT_PASSWORD)
cliente.on_connect = on_connect
cliente.on_message = on_message
cliente.connect(MQTT_HOST, 1883, 60)
cliente.loop_forever()
