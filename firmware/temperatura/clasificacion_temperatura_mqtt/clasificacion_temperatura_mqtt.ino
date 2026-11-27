// ===== LIBRERÍAS =====
#include <WiFi.h>
#include <PubSubClient.h>
#include <DHT.h>
#include <juan_f.lopez_t-project-1_inferencing.h>

// ===== DATOS DE WIFI Y DEL SERVIDOR MQTT =====
const char *WIFI_SSID = "TU_RED_WIFI";
const char *WIFI_PASSWORD = "TU_CLAVE_WIFI";
const char *MQTT_SERVIDOR = "54.205.179.169";
const int MQTT_PUERTO = 1883;
const char *MQTT_USUARIO = "cadena_frio_iot";
const char *MQTT_CLAVE = "TU_CLAVE_MQTT";

// Si ninguna clase llega a esta confianza, no se publica el estado
constexpr float MIN_CONFIANZA = 0.60f;

// ===== SENSOR Y VENTANA DEL MODELO =====
constexpr int DHT_PIN = 4;
constexpr unsigned long SAMPLE_INTERVAL_MS = 2000;
constexpr size_t WINDOW_SAMPLES = 30;

static_assert(EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE == WINDOW_SAMPLES,
              "Se esperaba un modelo de 30 lecturas, solo temperatura.");

DHT dht(DHT_PIN, DHT22);
float temperatures[WINDOW_SAMPLES];
size_t samplesCollected = 0;
unsigned long lastReadMs = 0;

// ===== OBJETOS DE RED =====
WiFiClient clienteWifi;
PubSubClient mqtt(clienteWifi);
unsigned long ultimo_intento_mqtt = 0;

// ===== CONEXIÓN MQTT (no bloquea el programa) =====
void mantener_mqtt() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (mqtt.connected()) {
    mqtt.loop();
    return;
  }
  if (millis() - ultimo_intento_mqtt < 5000) return;
  ultimo_intento_mqtt = millis();
  if (mqtt.connect("esp32-temp", MQTT_USUARIO, MQTT_CLAVE)) {
    Serial.println("MQTT conectado");
  } else {
    Serial.printf("MQTT fallo, codigo %d\n", mqtt.state());
  }
}

// ===== PUBLICAR TEMPERATURA Y HUMEDAD =====
void publicar_lectura(float temperatura, float humedad) {
  if (!mqtt.connected()) return;
  char mensaje[16];
  snprintf(mensaje, sizeof(mensaje), "%.1f", temperatura);
  mqtt.publish("cadena_frio1/temperatura", mensaje);
  if (!isnan(humedad)) {
    snprintf(mensaje, sizeof(mensaje), "%.1f", humedad);
    mqtt.publish("cadena_frio1/humedad", mensaje);
  }
}

// ===== CLASIFICAR LA VENTANA Y PUBLICAR EL ESTADO =====
void classifyWindow() {
  signal_t signal;
  int signalError = numpy::signal_from_buffer(
      temperatures, WINDOW_SAMPLES, &signal);

  if (signalError != 0) {
    Serial.printf("Error al preparar la ventana: %d\n", signalError);
    return;
  }

  ei_impulse_result_t result = {};
  EI_IMPULSE_ERROR error = run_classifier(&signal, &result, false);

  if (error != EI_IMPULSE_OK) {
    Serial.printf("Error de inferencia: %d\n", static_cast<int>(error));
    return;
  }

  size_t bestIndex = 0;

  Serial.println("\n--- Resultado del modelo ---");
  for (size_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; ++i) {
    Serial.printf("%s: %.1f %%\n",
                  result.classification[i].label,
                  result.classification[i].value * 100.0f);

    if (result.classification[i].value >
        result.classification[bestIndex].value) {
      bestIndex = i;
    }
  }

  const char *estado = result.classification[bestIndex].label;
  const float confianza = result.classification[bestIndex].value;

  Serial.printf("Estado: %s (%.1f %%)\n\n", estado, confianza * 100.0f);

  if (confianza >= MIN_CONFIANZA && mqtt.connected()) {
    char mensaje[80];
    snprintf(mensaje, sizeof(mensaje),
             "{\"clase\": \"%s\", \"confianza\": %.2f}", estado, confianza);
    mqtt.publish("cadena_frio1/estado", mensaje);
  }
}

// ===== CONFIGURACIÓN INICIAL =====
void setup() {
  Serial.begin(115200);
  dht.begin();

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Conectando a WiFi");
  unsigned long inicio = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - inicio < 20000) {
    Serial.print(".");
    delay(500);
  }
  Serial.println();
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("WiFi conectado");
  } else {
    Serial.println("Sin WiFi: se clasifica igual, pero no se publica");
  }

  mqtt.setServer(MQTT_SERVIDOR, MQTT_PUERTO);
  mqtt.setSocketTimeout(3);

  lastReadMs = millis();
  Serial.println("Recolectando 30 lecturas para la primera prediccion...");
}

// ===== BUCLE PRINCIPAL =====
void loop() {
  mantener_mqtt();

  const unsigned long now = millis();
  if (now - lastReadMs < SAMPLE_INTERVAL_MS) {
    return;
  }
  lastReadMs = now;

  const float temperature = dht.readTemperature();
  const float humidity = dht.readHumidity();

  if (isnan(temperature)) {
    samplesCollected = 0;
    Serial.println("Lectura invalida. Reiniciando la ventana.");
    return;
  }

  publicar_lectura(temperature, humidity);

  temperatures[samplesCollected++] = temperature;
  Serial.printf("[%u/%u] Temperatura: %.1f C\n",
                static_cast<unsigned int>(samplesCollected),
                static_cast<unsigned int>(WINDOW_SAMPLES),
                temperature);

  if (samplesCollected == WINDOW_SAMPLES) {
    classifyWindow();
    samplesCollected = 0;
  }
}