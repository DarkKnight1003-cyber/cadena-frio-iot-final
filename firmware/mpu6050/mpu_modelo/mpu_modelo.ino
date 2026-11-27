// ---------- import librerías ----------
// Modelo de Edge Impulse (el que descargamos) y librerías del sensor MPU6050
#include <cadena-frio-movimiento_inferencing.h>
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>

// ---------- configuración ----------
// Pines I2C y objeto del sensor, igual que en el programa de recolección
#define PIN_SDA 21
#define PIN_SCL 22
Adafruit_MPU6050 mpu;

// Aquí guardamos la ventana de 2 segundos: 6 valores por cada lectura
float buffer[EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE];

// ---------- entrega de datos al modelo ----------
// El modelo pide los datos por pedazos y esta función se los da desde el buffer
int entregar_datos(size_t desplazamiento, size_t largo, float *salida) {
  memcpy(salida, buffer + desplazamiento, largo * sizeof(float));
  return 0;
}

// ---------- setup ----------
// Arranca el puerto serie, el bus I2C y el sensor con la misma configuración del entrenamiento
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

  Serial.println("Modelo listo. Clasificando cada 2 segundos...");
}

// ---------- loop ----------
// Llena una ventana de datos, corre el modelo y muestra la clase ganadora
void loop() {
  // 1. Recolectar la ventana: una lectura cada EI_CLASSIFIER_INTERVAL_MS
  for (size_t i = 0; i < EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE; i += 6) {
    uint64_t siguiente = micros() + (uint64_t)(EI_CLASSIFIER_INTERVAL_MS * 1000);

    sensors_event_t acel, giro, temp;
    mpu.getEvent(&acel, &giro, &temp);

    buffer[i]     = acel.acceleration.x;
    buffer[i + 1] = acel.acceleration.y;
    buffer[i + 2] = acel.acceleration.z;
    buffer[i + 3] = giro.gyro.x;
    buffer[i + 4] = giro.gyro.y;
    buffer[i + 5] = giro.gyro.z;

    while (micros() < siguiente) {
    }
  }

  // 2. Preparar la señal para el modelo
  signal_t senal;
  senal.total_length = EI_CLASSIFIER_DSP_INPUT_FRAME_SIZE;
  senal.get_data = &entregar_datos;

  // 3. Correr el modelo
  ei_impulse_result_t resultado;
  EI_IMPULSE_ERROR error = run_classifier(&senal, &resultado, false);
  if (error != EI_IMPULSE_OK) {
    Serial.print("Error del modelo: ");
    Serial.println((int)error);
    return;
  }

  // 4. Mostrar la probabilidad de cada clase y la ganadora
  size_t mejor = 0;
  for (size_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
    Serial.print(resultado.classification[i].label);
    Serial.print(": ");
    Serial.print(resultado.classification[i].value, 2);
    Serial.print("   ");
    if (resultado.classification[i].value > resultado.classification[mejor].value) {
      mejor = i;
    }
  }
  Serial.println();
  Serial.print(">>> Clase detectada: ");
  Serial.println(resultado.classification[mejor].label);
}