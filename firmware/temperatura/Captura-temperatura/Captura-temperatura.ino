#include <DHT.h>
#include <juan_f.lopez_t-project-1_inferencing.h>  // Reemplaza por el encabezado de tu librería

constexpr int DHT_PIN = 4;
constexpr unsigned long SAMPLE_INTERVAL_MS = 2000;
constexpr size_t WINDOW_SAMPLES = 30;

static_assert(EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE == WINDOW_SAMPLES,
              "Se esperaba un modelo de 30 lecturas, solo temperatura.");

DHT dht(DHT_PIN, DHT22);
float temperatures[WINDOW_SAMPLES];
size_t samplesCollected = 0;
unsigned long lastReadMs = 0;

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

  Serial.printf("Estado: %s (%.1f %%)\n\n",
                result.classification[bestIndex].label,
                result.classification[bestIndex].value * 100.0f);
}

void setup() {
  Serial.begin(115200);
  dht.begin();
  lastReadMs = millis();
  Serial.println("Recolectando 30 lecturas para la primera prediccion...");
}

void loop() {
  const unsigned long now = millis();
  if (now - lastReadMs < SAMPLE_INTERVAL_MS) {
    return;
  }
  lastReadMs = now;

  const float temperature = dht.readTemperature();

  if (isnan(temperature)) {
    samplesCollected = 0;
    Serial.println("Lectura invalida. Reiniciando la ventana.");
    return;
  }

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