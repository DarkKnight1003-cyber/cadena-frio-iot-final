# Monitoreo de cadena de frío con IoT e inteligencia artificial

## Integrantes

| Nombre | Código |
| --- | --- |
| Juan Esteban Aristizábal García | 22601265 |
| John Angel Posso | 22615413 |
| Juan Felipe López | 22615417 |

## Descripción del caso

Las vacunas y muchos medicamentos deben mantenerse entre 2 y 8 °C desde que salen del fabricante hasta que se aplican. Si la caja de transporte se abre, se golpea, se voltea o se calienta, el producto puede dañarse sin que nadie lo note, y la pérdida se descubre tarde o nunca.

Este proyecto propone una caja inteligente que vigila su propio estado. Mide temperatura y humedad, detecta con modelos de inteligencia artificial si la caja se mueve con normalidad, recibe un golpe o se voltea, reconoce con una cámara si la tapa está abierta, y avisa por Telegram en cuanto algo sale de lo normal. Los modelos corren en las propias placas ESP32 (edge computing), y solo viajan los resultados. Un servidor en la nube los guarda, los muestra en un tablero y permite consultarlos en lenguaje natural desde cualquier asistente de IA mediante un servidor MCP.

## Arquitectura

```mermaid
flowchart LR
  A["ESP32 + MPU6050<br/>modelo de movimiento"] -->|MQTT| B
  C["ESP32 + DHT22<br/>modelo de estado térmico"] -->|MQTT| B
  D["ESP32-CAM<br/>modelo de caja abierta, cerrada o sin caja"] -->|MQTT| B
  B["Mosquitto<br/>broker MQTT"] --> E["Servicio de ingesta<br/>Python"]
  E --> F[("InfluxDB")]
  F --> G["Grafana<br/>tablero y alarmas"]
  G -->|alerta| H["Telegram"]
  F --> I["Servidor MCP<br/>Python"]
  I --> J["Asistente de IA<br/>probado con Claude Code"]
```

Cada placa ejecuta su modelo de Edge Impulse y publica el resultado por MQTT en un tema propio, con el formato `{"clase": "golpe", "confianza": 0.87}`. La temperatura y la humedad viajan como números en los temas `cadena_frio1/temperatura` y `cadena_frio1/humedad`, el estado del modelo térmico en `cadena_frio1/estado`, el movimiento en `cadena_frio1/movimiento` y la cámara en `cadena_frio1/camara`.

Un servicio de ingesta escrito en Python se suscribe al broker Mosquitto y guarda cada mensaje en InfluxDB. Grafana lee esa base de datos para mostrar el tablero y evalúa reglas de alarma cada minuto; cuando una se cumple, manda un mensaje a Telegram. Por otro lado, un servidor MCP con cuatro herramientas consulta la misma base de datos, de modo que se puede preguntar por ejemplo «¿cuál es el estado actual de la caja?» desde un asistente de IA. Lo probamos con Claude Code. Todo el servidor corre con Docker Compose en una sola máquina virtual de AWS.


## Modelos de IA

### Modelo de movimiento (MPU6050)

Este modelo reconoce cuatro situaciones de la caja: reposo (quieta), transporte (llevada con movimiento continuo y suave), golpe (impacto corto) y volcada (caja tumbada). Se entrenó en Edge Impulse, en el proyecto `cadena-frio-movimiento`, con el acelerómetro y el giroscopio de un MPU6050 conectado a una ESP32 por I2C (SDA en el GPIO 21 y SCL en el GPIO 22), leyendo los seis ejes a unos 111 Hz.

Los datos se recolectaron con el Data Forwarder de Edge Impulse a través del puerto serie, usando el programa de `firmware/mpu6050/mpu_datos`. Se grabaron movimientos reales de cada clase: caminar, subir y bajar escaleras y deslizar la placa sobre una superficie para transporte; golpes de distinta fuerza contra la mesa y la caja, en muestras de 3 segundos con un solo golpe cada una; y volcadas hacia los cinco lados, en muestras de 5 segundos. El conjunto final reúne 5 minutos y 30 segundos de datos en 62 muestras, 56 de entrenamiento y 6 de prueba. El reparto se hizo estratificado por etiqueta para que todas las clases tuvieran muestras de prueba, y las muestras que se agregaron después, para mejorar el modelo, quedaron todas en entrenamiento, por eso la proporción final es cercana a 89 % y 11 %.

![Conjunto de datos en Edge Impulse](docs/img/mpu6050-datos.png)

El impulse corta la señal en ventanas de 2 segundos que avanzan cada 200 ms. Cada ventana pasa por un bloque de Spectral Analysis (FFT de 16 puntos) que la resume en 78 características, y luego por una red neuronal pequeña con dos capas ocultas de 20 y 10 neuronas y cuatro salidas, entrenada durante 30 ciclos con una tasa de aprendizaje de 0.0005.

En la validación, el modelo llegó a una precisión de 98.5 % con una pérdida de 0.09. Ese número es optimista, porque las ventanas se solapan y ventanas casi iguales de una misma muestra pueden caer en entrenamiento y en validación. La medida que más vale es la de las 6 muestras de prueba, que el modelo nunca vio durante el entrenamiento.

![Entrenamiento y validación](docs/img/mpu6050-entrenamiento.png)

Sobre las muestras de prueba, el modelo alcanzó una precisión de 95.24 %, con un área bajo la curva ROC de 0.99 y una precisión, un recall y un F1 ponderados de 0.96, 0.95 y 0.95. Por clase, el resultado fue el siguiente.

| Clase | Aciertos | F1 |
|---|---|---|
| reposo | 100 % | 0.98 |
| transporte | 100 % | 1.00 |
| golpe | 100 % | 0.89 |
| volcada | 81.3 % | 0.90 |

La clase más débil es volcada: el 9.4 % de sus ventanas se clasificó como golpe, el 6.3 % como reposo y el 3.1 % quedó sin decisión (el modelo no llegó al 60 % de confianza en ninguna clase). Nuestra hipótesis, que no hemos comprobado, es que las muestras de volcada empiezan con la caja todavía derecha durante poco más de un segundo y esas ventanas llevan la etiqueta volcada aunque se parecen al reposo. Una mejora posible es recortar ese inicio de las muestras.

![Resultados sobre las muestras de prueba](docs/img/mpu6050-prueba.png)

El modelo se construyó en tres vueltas. La primera versión, con 30 muestras, dio 84.9 % en prueba; al agregar más volcadas en las cinco posiciones subió a 91.3 %, y al agregar más golpes llegó a 95.24 %. Hay que tomar estos números con cuidado: la prueba son solo 6 muestras, así que un solo error mueve mucho el resultado y la cifra es un estimado grueso, no una garantía.

El modelo se exportó como librería de Arduino (archivo en `modelo/mpu6050`), con el compilador EON y en versión de punto flotante. Edge Impulse estima, para un Cortex-M4F a 80 MHz, 44 ms de procesamiento en total, 6.1 KB de RAM y 17.7 KB de memoria flash. Son estimaciones y no mediciones en la ESP32, que es más rápida. El programa de `firmware/mpu6050/mpu_mqtt` junta 2 segundos de lecturas, corre el modelo y publica la clase en `cadena_frio1/movimiento` solo si la confianza es de 0.60 o más, para evitar alarmas por resultados dudosos. En pruebas reales con la placa, la caja quieta se clasificó como reposo, un roce fuerte contra la mesa se leyó como golpe, y al empezar a mover la caja a veces aparecía volcada un momento antes de pasar a transporte.

## Modelo de la cámara (ESP32-CAM)

La cámara vigila el estado de la caja y distingue tres situaciones: caja abierta, caja cerrada y sin caja. Este modelo lo entrenó John con Edge Impulse usando una ESP32-CAM AI Thinker con sensor GC2145. La cámara captura una imagen de 320x240 píxeles cada 3 segundos, la reduce a 96x96 y la clasifica dentro de la misma placa. Si ninguna clase alcanza el 65 % de confianza, la placa no publica nada, para no inventar un estado.

### Datos

El conjunto de datos tiene 428 imágenes tomadas con la propia cámara, repartidas en 346 para entrenamiento (81 %) y 82 para prueba (19 %). Las tres clases son `caja_abierta`, `caja_cerrada` y `sin_caja`.

![Datos de la cámara](docs/img/camara-datos.png)

### Entrenamiento

El modelo se entrenó con transferencia de aprendizaje y alcanzó 78.6 % de exactitud en validación, con una pérdida de 0.47 y un área bajo la curva ROC de 0.97. La matriz de confusión muestra que `caja_abierta` se reconoce bien (96.2 %) y `sin_caja` también (81.3 %), pero `caja_cerrada` es la clase más débil: solo 60.7 % de acierto, y un 39.3 % de esas imágenes se confunden con `caja_abierta`. Es razonable, porque desde la cámara una caja entreabierta y una cerrada se parecen bastante.

![Entrenamiento de la cámara](docs/img/camara-entrenamiento.png)

### Prueba

Con las 82 imágenes de prueba, que el modelo nunca vio durante el entrenamiento, la exactitud fue de 96.34 %. `caja_abierta` y `sin_caja` se clasificaron sin errores, y `caja_cerrada` acertó el 90 %, con el 10 % restante marcado como incierto (el modelo prefirió no decidir) en lugar de equivocarse. Los resultados de la prueba son mejores que los de validación; como el conjunto de prueba es pequeño y sus imágenes se parecen a las de entrenamiento, estos números hay que tomarlos con cuidado, y la verificación más honesta es la prueba en vivo con la placa conectada al servidor.

![Prueba de la cámara](docs/img/camara-prueba.png)

### Integración con el servidor

La placa publica el resultado en el tema `cadena_frio1/camara` con el formato `{"clase": "caja_abierta", "confianza": 0.93}`. El servidor guarda las tres clases en InfluxDB, el tablero de Grafana las muestra y la clase `caja_abierta` dispara la alarma de Telegram.

## Modelo de temperatura (DHT22)

Este modelo clasifica el comportamiento térmico del interior de la caja a partir de las lecturas de temperatura y humedad del sensor DHT22. Distingue cuatro estados: `normal`, `tapa_abierta`, `perdida_frio` y `congelacion`. Lo entrenó Juan F. López con Edge Impulse.

### Datos

El conjunto de datos reúne 1 hora y 36 minutos de lecturas en muestras de 2 minutos, con 44 muestras de entrenamiento y 4 de prueba (92 % y 8 %). Las muestras son **sintéticas**: se generaron perfiles de temperatura y humedad que imitan cada situación (por ejemplo, la temperatura subiendo de forma sostenida cuando la tapa se queda abierta), en lugar de grabarlas durante eventos reales de la caja. Se hizo así porque provocar una pérdida de frío o una congelación real a propósito es lento y daña el montaje.

![Datos de temperatura](docs/img/temperatura-datos.png)

### Entrenamiento

El clasificador usa como características el promedio, el mínimo y el máximo de la temperatura en cada ventana. En el entrenamiento alcanzó 100 % de exactitud, con una matriz de confusión sin errores en ninguna de las cuatro clases.

![Entrenamiento de temperatura](docs/img/temperatura-entrenamiento.png)

### Prueba

Con las 4 muestras de prueba, una por clase, el modelo acertó todas (100 %, con un área bajo la curva ROC de 1.00).

![Prueba de temperatura](docs/img/temperatura-prueba.png)

### Limitaciones

Estos resultados perfectos deben leerse con cautela. Los datos son sintéticos y las clases están bien separadas por construcción, y el conjunto de prueba tiene solo cuatro muestras, así que el 100 % demuestra que el modelo aprendió los perfiles que se le dieron, pero no garantiza que funcione igual de bien ante lecturas reales del sensor dentro de la caja, que tienen ruido y transiciones menos limpias. La validación real es la prueba en vivo con la placa conectada al servidor.

### Integración con el servidor

La placa lee el sensor cada 2 segundos y publica la temperatura y la humedad en `cadena_frio1/temperatura` y `cadena_frio1/humedad`. Cada 30 lecturas, es decir cada minuto, ejecuta el modelo y publica el estado en `cadena_frio1/estado` con el formato `{"clase": "normal", "confianza": 0.98}`, solo si la confianza es de 0.60 o más. El servidor guarda todo en InfluxDB, Grafana muestra las gráficas y el estado, y cualquier estado distinto de `normal` dispara la alarma de Telegram.

## Problemas y soluciones

### Mensajes retenidos en MQTT

Cuando un cliente publica un mensaje con la bandera de retención, el broker lo guarda y se lo entrega a cualquiera que se conecte después, aunque sea una lectura vieja. Eso hacía que el servidor, al reiniciarse, registrara datos antiguos como si fueran nuevos. Se resolvió de dos formas: el servicio de ingesta ignora los mensajes marcados como retenidos, y todas las placas publican sin retención (es el comportamiento por defecto de la librería PubSubClient). Además, cada placa usa un identificador de cliente distinto (`esp32-mpu`, `esp32-cam`, `esp32-temp`), porque si dos placas usaran el mismo, el broker desconecta a la anterior cada vez que entra la otra.

### Data Forwarder de Edge Impulse

Para recolectar los datos del MPU6050 se usó el Data Forwarder por línea de comandos. Con Node.js 26 la autenticación fallaba con el mensaje de clave incorrecta, y los comandos se quedaban pegados. Se resolvió instalando Node.js 22 con `fnm`, creando un proyecto nuevo y usando una clave de API de tipo desarrollo. Además, `npm` no ejecutaba los scripts de instalación de `serialport`, y hubo que reinstalar permitiéndolos de forma explícita. Una lección práctica: las claves de API no se pegan en chats ni en capturas; la que se expuso se eliminó.

### Placa que se cuelga durante la captura

Al tomar muestras de golpes y volcadas, la ESP32 se quedaba sin enviar datos y el forwarder reportaba cero muestras o error 400. La causa eran los cables del bus I2C, que se aflojaban con los movimientos bruscos. Se solucionó afirmando bien las conexiones y reiniciando la placa y el forwarder cada vez que ocurría. Los datos de esas muestras fallidas se descartaron.

### Confusión entre golpe y volcada

Con el primer conjunto de datos el modelo tenía 84.92 % de exactitud en prueba y confundía golpes con volcadas. Se grabaron más muestras de esas dos clases y se volvió a entrenar, y la exactitud pasó por 91.27 % hasta llegar a 95.24 %. La clase más débil sigue siendo la volcada, porque al empezar a mover la caja el modelo a veces la detecta como volcada un instante antes de pasar a transporte.

### Acceso al servidor en AWS

El servidor está en un laboratorio de AWS Academy, que se apaga solo y obliga a iniciarlo de nuevo con Start Lab. La dirección IP elástica se mantiene, así que las placas no necesitan reprogramarse. Para limitar quién puede conectarse, las reglas de entrada del grupo de seguridad (SSH, MQTT, Grafana y la API) aceptan solo direcciones concretas. El inconveniente es que cada red nueva tiene una IP pública distinta, y hay que agregarla antes de usarla. Así se añadió la red de cada compañero para las pruebas de la cámara y la temperatura.

### Alarmas de Telegram

Las alarmas de Grafana no mandan un mensaje por cada evento: se agrupan con un intervalo de varios minutos para no llenar el chat. Se probó que llegan las alertas de movimiento brusco, caja abierta y estado distinto de normal, y se decidió dejar ese comportamiento tal cual, porque evita el exceso de mensajes cuando una condición se mantiene.

### Cliente MCP en VS Code

El servidor MCP, que permite consultar los datos en lenguaje natural, funciona bien con Claude Code. Con el cliente de VS Code la conexión fallaba por autenticación (error 401) y se descartó, ya que el objetivo de poder consultar los datos desde un asistente se cumple con Claude Code.

### Datos sintéticos en el modelo de temperatura

Provocar a propósito una pérdida de frío o una congelación real en el montaje es lento y daña los materiales, así que el modelo de temperatura se entrenó con perfiles sintéticos. La consecuencia es que sus métricas son perfectas y deben leerse con cautela, como se explica en su sección.

## Cómo ejecutarlo

### 1. Servidor

El servidor corre en una máquina con Docker y Docker Compose (en este proyecto, una instancia EC2 de AWS con Ubuntu). Los puertos 22, 1883, 3000 y 8000 deben estar abiertos en el grupo de seguridad, limitados a las direcciones IP que vayan a conectarse.

1. Clona el repositorio y entra a la carpeta del servidor:

```bash
git clone https://github.com/DarkKnight1003-cyber/cadena-frio-iot-final.git
cd cadena-frio-iot-final/servidor
```

2. Crea el archivo de variables a partir del ejemplo y rellénalo con tus propias claves:

```bash
cp .env.example .env
nano .env
```

3. Prepara las carpetas de Mosquitto y copia su configuración:

```bash
mkdir -p mosquitto/config mosquitto/data
cp mosquitto/mosquitto.conf mosquitto/config/mosquitto.conf
```

4. Crea el usuario del bróker MQTT. El comando pide la contraseña, que debe ser la misma que pusiste en `MQTT_PASSWORD` dentro de `.env`:

```bash
docker run --rm -it -v "$PWD/mosquitto/config:/mosquitto/config" eclipse-mosquitto:2 mosquitto_passwd -c /mosquitto/config/passwd cadena_frio_iot
```

5. Levanta todos los servicios y comprueba que estén arriba:

```bash
docker compose up -d --build
docker compose ps
```

Deben aparecer cinco contenedores: `mosquitto`, `influxdb`, `grafana`, `ingesta` y `mcp`. Para ver qué está guardando la ingesta se usa `docker compose logs --tail 10 ingesta`. Si todavía no hay placas conectadas, el programa `ingesta/simulador.py` publica datos de prueba para ver el flujo completo.

### 2. Grafana y alarmas

1. Entra a `http://IP_DEL_SERVIDOR:3000` con el usuario `admin` y la clave de `GRAFANA_PASSWORD`.
2. Agrega una fuente de datos de tipo InfluxDB con lenguaje Flux, la dirección `http://influxdb:8086`, la organización `cadena_frio`, el bucket `lecturas_iot` y el token de `INFLUX_TOKEN`.
3. Importa el tablero desde `grafana/dashboard.json` y elige esa fuente de datos.
4. Para las alarmas, crea un punto de contacto de Telegram con el token de tu bot y el identificador del chat, y reglas de alerta para movimiento brusco (golpe o volcada), caja abierta y temperatura fuera del rango de 2 a 8 °C.

### 3. Placas

Cada placa se programa con el Arduino IDE. Antes de cargar el código hay que instalar la librería del modelo correspondiente desde `Sketch > Incluir biblioteca > Añadir biblioteca .ZIP`, usando el archivo de la carpeta `modelo` de esa placa, además de la librería PubSubClient y las que cada sketch incluya al inicio.

1. Abre el sketch de MQTT de la placa: `firmware/mpu6050/mpu_mqtt`, `firmware/camara/clasificacion_caja_web_v2MQTT` o `firmware/temperatura/clasificacion_temperatura_mqtt`.
2. Reemplaza los textos `TU_RED_WIFI`, `TU_CLAVE_WIFI` y `TU_CLAVE_MQTT` por los datos reales de tu red y de tu servidor, y la dirección del servidor por la tuya.
3. Elige la placa (ESP32 Dev Module para el MPU6050 y el DHT22, AI Thinker ESP32-CAM para la cámara), selecciona el puerto y carga el código.
4. Abre el monitor serie a 115200 baudios. Debe aparecer `MQTT conectado`; si sale un código de error, `-2` suele ser que el servidor no es alcanzable (apagado o IP no autorizada) y `5` que la clave es incorrecta.

### 4. Consulta con el servidor MCP

El servidor MCP permite preguntar por los datos en lenguaje natural desde un asistente. Con Claude Code se conecta así, usando el valor de `MCP_TOKEN`:

```bash
claude mcp add --transport http cadena-frio http://IP_DEL_SERVIDOR:8000/mcp --header "Authorization: Bearer TU_TOKEN_MCP"
```

## Resultados del sistema completo

La prueba integrada se hizo la tarde del 27 de noviembre de 2026 con las tres placas encendidas a la vez, cada una conectada por su propia red WiFi al servidor en AWS. El sensor de movimiento, la cámara y el sensor de temperatura publicaron al mismo tiempo en sus temas MQTT, y el servicio de ingesta guardó cada mensaje en InfluxDB sin pérdidas visibles en el registro: en los logs se ven llegar de forma intercalada las clases de `movimiento` y `camara`, y las lecturas de `temperatura` y `humedad`.

![Registro de la ingesta](docs/img/resultados-logs.png)

### Tablero

El tablero de Grafana mostró en tiempo real el estado de las tres fuentes: el estado que da el modelo de temperatura, la temperatura actual, el movimiento actual y la última clase de la cámara, junto con las gráficas de temperatura y humedad y el historial de clases de cada modelo.

![Tablero de Grafana](docs/img/resultados-grafana.png)

### Alarmas

Las tres reglas de alerta se dispararon y los avisos llegaron al chat de Telegram: temperatura fuera de rango a las 4:32 p. m., movimiento brusco a las 4:56 p. m. y caja abierta a las 4:57 p. m.

![Alertas en Telegram](docs/img/resultados-telegram.png)

La alarma de temperatura se disparó porque el sensor estaba a temperatura ambiente, cerca de 29 °C, fuera del rango seguro de 2 a 8 °C. Eso comprueba el camino completo de la alerta, pero no un escenario real de cadena de frío: durante la prueba la caja no tenía hielo, así que el modelo de temperatura marcó `perdida_frio` todo el tiempo y no se vio en vivo el estado `normal`.

### Consulta por lenguaje natural con MCP

Desde Claude Code se le preguntó al servidor MCP por el estado de la caja en los últimos 10 minutos (hasta las 17:04). La respuesta resumió que las 300 lecturas de temperatura estuvieron fuera del rango seguro, con un mínimo de 28.8 °C, un máximo de 29.0 °C y un promedio de 28.9 °C, y que el modelo marcó pérdida de frío en las 10 evaluaciones con confianza de 1.0. De la cámara reportó 142 detecciones: 74 de caja abierta (52 %), 35 de sin caja y 33 de caja cerrada. Del sensor de movimiento reportó 224 detecciones: 113 de reposo, 103 de volcada, 7 de golpe y 1 de transporte. En su conclusión, el asistente interpretó que la caja estaba comprometida, y aclaró que ese resultado sería coherente si la prueba se hacía en el banco sin hielo, que era el caso.

![Consulta MCP, temperatura y cámara](docs/img/resultados-mcp-1.png)
![Consulta MCP, movimiento](docs/img/resultados-mcp-2.png)
![Consulta MCP, conclusión](docs/img/resultados-mcp-3.png)

### Observaciones

En la prueba en vivo, el sensor de movimiento publicó con confianzas muy variables: en el registro aparecen clasificaciones de reposo entre 0.66 y 0.97, y volcadas con 0.67, cerca del umbral de 0.60 que se fijó para publicar. La cantidad alta de volcadas refleja que la caja se manipuló y se inclinó durante las pruebas, y coincide con la debilidad ya conocida de ese modelo al pasar entre clases. La cámara fue más estable: sus clasificaciones suelen superar el 0.90 de confianza, con algunas oscilaciones a `sin_caja` cuando la caja salió del encuadre.

## Conclusiones

El proyecto logró lo que se propuso: una caja para transportar medicinas y vacunas que vigila su propio estado con tres modelos de inteligencia artificial que corren dentro de las placas, sin depender de la nube para decidir. Cada ESP32 clasifica sus lecturas por su cuenta (movimiento, imagen y temperatura) y solo envía por MQTT el resultado, que el servidor guarda, muestra en un tablero y convierte en alertas de Telegram. Además, el servidor MCP permite preguntar por la historia de la caja en lenguaje natural, y en la prueba integrada una sola consulta bastó para obtener un resumen del estado de los tres sensores.

Los tres modelos tienen niveles de madurez distintos y conviene decirlo. El de movimiento se entrenó con datos reales, mejoró de 84.92 % a 95.24 % en prueba al agregar muestras y se comportó bien en la placa, aunque la volcada sigue siendo su clase más débil. El de la cámara llegó a 78.6 % en validación y 96.34 % en prueba, con la caja cerrada como clase más difícil, porque desde la cámara se parece a una caja entreabierta. El de temperatura obtuvo 100 %, pero con datos sintéticos y solo cuatro muestras de prueba, así que demuestra que el modelo aprendió los perfiles que se le dieron, no que funcione igual con lecturas reales.

La mayor enseñanza fue que casi todo lo difícil estuvo en la integración y no en los modelos: mensajes retenidos de MQTT, claves y direcciones IP, placas que se colgaban por cables flojos, herramientas con versiones incompatibles y un laboratorio de AWS que se apaga. Entrenar un modelo es un paso corto comparado con lograr que varias placas, un servidor y varias personas funcionen juntos de forma confiable.

Como prototipo, el sistema tiene límites claros. La conexión MQTT usa usuario y contraseña pero no cifrado, y el servidor depende de un laboratorio educativo, así que no está listo para proteger vacunas reales. La alarma de temperatura se basa en el valor del sensor y no en la clase del modelo, por lo que el modelo aporta contexto pero no decide la alerta. Y la prueba se hizo en una mesa de trabajo, a temperatura ambiente, sin hielo ni un viaje real.

Como trabajo futuro, lo primero sería reemplazar los datos sintéticos por mediciones reales dentro de una caja con hielo, recolectar más imágenes de la caja cerrada y entreabierta, y agregar una regla de alerta que use directamente el estado del modelo de temperatura. Después habría que cifrar las comunicaciones con TLS, pasar el servidor a una infraestructura permanente y medir en la placa, y no solo estimar, el tiempo de inferencia y el consumo de energía de cada modelo.