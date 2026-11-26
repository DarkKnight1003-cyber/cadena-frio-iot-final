# ===== import librerías =====
import os
import json
import time
import random

import paho.mqtt.client as mqtt

# ===== conexión al bróker =====
cliente = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="simulador-cadena-frio")
cliente.username_pw_set(os.environ["MQTT_USER"], os.environ["MQTT_PASSWORD"])
cliente.connect(os.environ["MQTT_HOST"], 1883, 60)
cliente.loop_start()

# ===== función para armar un resultado de modelo =====
def resultado(clase):
    return json.dumps({"clase": clase, "confianza": round(random.uniform(0.7, 0.99), 2)})

# ===== enviar datos falsos cada 5 segundos =====
print("Simulador enviando datos. Ctrl+C para parar.", flush=True)
while True:
    temperatura = 9.5 if random.random() < 0.15 else round(random.uniform(2.5, 7.5), 1)
    humedad = round(random.uniform(55, 70), 1)

    # el "modelo" de temperatura: clasifica el estado de la caja
    if temperatura > 8:
        estado = "perdida_frio"
    elif temperatura < 2:
        estado = "congelacion"
    else:
        estado = random.choice(["normal"] * 9 + ["tapa_abierta"])

    movimiento = random.choice(["reposo", "transporte", "golpe", "volcada"])
    camara = random.choice(["caja_cerrada", "caja_abierta"])

    cliente.publish("cadena_frio1/temperatura", str(temperatura))
    cliente.publish("cadena_frio1/humedad", str(humedad))
    cliente.publish("cadena_frio1/estado", resultado(estado))
    cliente.publish("cadena_frio1/movimiento", resultado(movimiento))
    cliente.publish("cadena_frio1/camara", resultado(camara))
    print("Enviado:", temperatura, humedad, estado, movimiento, camara, flush=True)
    time.sleep(5)
