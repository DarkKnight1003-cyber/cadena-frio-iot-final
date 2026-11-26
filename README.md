# Monitoreo de cadena de frío con IoT e inteligencia artificial

## Descripción del caso

Las vacunas y muchos medicamentos deben mantenerse entre 2 y 8 °C desde que salen del fabricante hasta que se aplican. Si la caja de transporte se abre, se golpea, se voltea o se calienta, el producto puede dañarse sin que nadie lo note, y la pérdida se descubre tarde o nunca.

Este proyecto propone una caja inteligente que vigila su propio estado. Mide temperatura y humedad, detecta con modelos de inteligencia artificial si la caja se mueve con normalidad, recibe un golpe o se voltea, reconoce con una cámara si la tapa está abierta, y avisa por Telegram en cuanto algo sale de lo normal. Los modelos corren en las propias placas ESP32 (edge computing), y solo viajan los resultados. Un servidor en la nube los guarda, los muestra en un tablero y permite consultarlos en lenguaje natural desde cualquier asistente de IA mediante un servidor MCP.

## Arquitectura

```mermaid
flowchart LR
  A["ESP32 + MPU6050<br/>modelo de movimiento"] -->|MQTT| B
  C["ESP32 + DHT22<br/>modelo de estado térmico"] -->|MQTT| B
  D["ESP32-CAM<br/>modelo de caja abierta o cerrada"] -->|MQTT| B
  B["Mosquitto<br/>broker MQTT"] --> E["Servicio de ingesta<br/>Python"]
  E --> F[("InfluxDB")]
  F --> G["Grafana<br/>tablero y alarmas"]
  G -->|alerta| H["Telegram"]
  F --> I["Servidor MCP<br/>Python"]
  I --> J["Claude, Gemini, ChatGPT, VS Code"]
```

Cada placa ejecuta su modelo de Edge Impulse y publica el resultado por MQTT en un tema propio, con el formato `{"clase": "golpe", "confianza": 0.87}`. La temperatura y la humedad viajan como números en los temas `cadena_frio1/temperatura` y `cadena_frio1/humedad`, el estado del modelo térmico en `cadena_frio1/estado`, el movimiento en `cadena_frio1/movimiento` y la cámara en `cadena_frio1/camara`.

Un servicio de ingesta escrito en Python se suscribe al broker Mosquitto y guarda cada mensaje en InfluxDB. Grafana lee esa base de datos para mostrar el tablero y evalúa reglas de alarma cada minuto; cuando una se cumple, manda un mensaje a Telegram. Por otro lado, un servidor MCP con cuatro herramientas consulta la misma base de datos, de modo que se puede preguntar por ejemplo «¿cuál es el estado actual de la caja?» desde Claude, Gemini, ChatGPT o VS Code. Todo el servidor corre con Docker Compose en una sola máquina virtual de AWS.