// ---------- import librerías ----------
// Wire es el bus I2C y Adafruit_MPU6050 sabe hablar con el sensor
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>

// ---------- configuración ----------
// Pines I2C del ESP32 (los mismos de tu cableado) y objeto del sensor
#define PIN_SDA 21
#define PIN_SCL 22
Adafruit_MPU6050 mpu;

// ---------- setup ----------
// Arranca el puerto serie, el bus I2C y configura el sensor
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

  // Rango de medida: +-8 g y +-500 grados/s alcanzan para golpes y volcadas
  mpu.setAccelerometerRange(MPU6050_RANGE_8_G);
  mpu.setGyroRange(MPU6050_RANGE_500_DEG);
  mpu.setFilterBandwidth(MPU6050_BAND_44_HZ);
}

// ---------- loop ----------
// Lee el sensor y escribe una linea: ax,ay,az,gx,gy,gz (unos 100 por segundo)
void loop() {
  sensors_event_t acel, giro, temp;
  mpu.getEvent(&acel, &giro, &temp);

  Serial.print(acel.acceleration.x);
  Serial.print(",");
  Serial.print(acel.acceleration.y);
  Serial.print(",");
  Serial.print(acel.acceleration.z);
  Serial.print(",");
  Serial.print(giro.gyro.x);
  Serial.print(",");
  Serial.print(giro.gyro.y);
  Serial.print(",");
  Serial.println(giro.gyro.z);

  delay(8);
}