// ---------- import librerÃ­as ----------
// WiFi y MQTT para hablar con el servidor, el modelo de Edge Impulse y el sensor MPU6050
#include <WiFi.h>
#include <PubSubClient.h>
#include <cadena-frio-movimiento_inferencing.h>
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>

// ---------- configuraciÃ³n ----------
// Datos del WiFi (solo 2.4 GHz) y del servidor MQTT. Escribe tus datos aquÃ­
const char* WIFI_NOMBRE = "ESCRIBE_AQUI_TU_WIFI";
const char* WIFI_CLAVE = "ESCRIBE_AQUI_LA_CLAVE_DEL_WIFI";

const char* MQTT_SERVIDOR = "54.205.179.169";
const int MQTT_PUERTO = 1883;
const char* MQTT_USUARIO = "cadena_frio_iot";
const char* MQTT_CLAVE = "ESCRIBE_AQUI_LA_CLAVE_MQTT";
const char* MQTT_TEMA = "cadena_frio1/movimiento";

// Confianza mÃ­nima para publicar un resultado
const float UMBRAL = 0.60;

// Pines I2C y objeto del sensor
#define PIN_SDA 21
#define PIN_SCL 22
Adafruit_MPU6050 mpu;

// Ventana de 2 segundos: 6 valores por cada lectura
float buffer[EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE];

// Clientes WiFi y MQTT
WiFiClient clienteWifi;
PubSubClient mqtt(clienteWifi);

// ---------- entrega de datos al modelo ----------
// El modelo pide los datos por pedazos y esta funciÃ³n se los da desde el buffer
int entregar_datos(size_t desplazamiento, size_t largo, float *salida) {
  memcpy(salida, buffer + desplazamiento, largo * sizeof(float));
  return 0;
}

// ---------- conexiÃ³n WiFi ----------
// Se conecta al WiFi y espera hasta lograrlo
void conectar_wifi() {
  Serial.print("Conectando al WiFi");
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_NOMBRE, WIFI_CLAVE);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("WiFi conectado, IP: ");
  Serial.println(WiFi.localIP());
}

// ---------- conexiÃ³n MQTT ----------
// Se conecta al servidor MQTT y reintenta cada 3 segundos si falla
void conectar_mqtt() {
  while (!mqtt.connected()) {
    Serial.print("Conectando al servidor MQTT...");
    if (mqtt.connect("esp32-mpu", MQTT_USUARIO, MQTT_CLAVE)) {
      Serial.println(" conectado");
    } else {
      Serial.print(" fallo, codigo ");
      Serial.print(mqtt.state());
      Serial.println(". Reintento en 3 segundos");
      delay(3000);
    }
  }
}

// ---------- setup ----------
// Arranca el puerto serie, el sensor, el WiFi y el servidor MQTT
void setup() {
  Serial.begin(115200);
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);

  if (!mpu.begin()) {
    Serial.println("No se encontro el MPU6050, revisa los cables");
    while (true) {
      delay(1000);
    }
  }
  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
  mpu.setGyroRange(MPU6050_RANGE_500_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_44_HZ);

  conectar_wifi();
  mqtt.setServer(MQTT_SERVIDOR, MQTT_PUERTO);
  conectar_mqtt();
}

// ---------- loop ----------
// Llena una ventana de datos, corre el modelo y publica la clase si la confianza alcanza
void loop() {
  // 1. Mantener las conexiones vivas
  if (WiFi.status() != WL_CONNECTED) {
    conectar_wifi();
  }
  if (!mqtt.connected()) {
    conectar_mqtt();
  }
  mqtt.loop();

  // 2. Recolectar la ventana: una lectura cada EI_CLASSIFIER_INTERVAL_MS
  for (size_t i = 0; i < EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE; i += 6) {
    uint64_t siguiente = micros() + (uint64_t)(EI_CLASSIFIER_INTERVAL_MS * 1000);

    sensors_event_t acel, giro, temp;
    mpu.getEvent(&acel, &giro, &temp);

    buffer[i] = acel.acceleration.x;
    buffer[i + 1] = acel.acceleration.y;
    buffer[i + 2] = acel.acceleration.z;
    buffer[i + 3] = giro.gyro.x;
    buffer[i + 4] = giro.gyro.y;
    buffer[i + 5] = giro.gyro.z;

    while (micros() < siguiente) {
    }
  }

  // 3. Correr el modelo
  signal_t senal;
  senal.total_length = EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
  senal.get_data = &entregar_datos;

  ei_impulse_result_t resultado;
  EI_IMPULSE_ERROR error = run_classifier(&senal, &resultado, false);
  if (error != EI_IMPULSE_OK) {
    Serial.print("Error del modelo: ");
    Serial.println((int)error);
    return;
  }

  // 4. Buscar la clase con mayor probabilidad
  size_t mejor = 0;
  for (size_t i = 1; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
    if (resultado.classification[i].value > resultado.classification[mejor].value) {
      mejor = i;
    }
  }
  const char* clase = resultado.classification[mejor].label;
  float confianza = resultado.classification[mejor].value;

  // 5. Publicar solo si la confianza alcanza el umbral
  if (confianza >= UMBRAL) {
    char mensaje[80];
    snprintf(mensaje, sizeof(mensaje), "{\"clase\": \"%s\", \"confianza\": %.2f}", clase, confianza);
    mqtt.publish(MQTT_TEMA, mensaje);
    Serial.print("Publicado: ");
    Serial.println(mensaje);
  } else {
    Serial.print("Confianza baja (");
    Serial.print(confianza, 2);
    Serial.print(") en ");
    Serial.print(clase);
    Serial.println(", no se publica");
  }
}
