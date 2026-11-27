/*
 * Prototipo de cadena de frio - ESP32-CAM AI Thinker (sensor GC2145)
 * Edge Impulse (3 clases) + fotografia y predicciones por HTTP.
 * Adaptado del ejemplo esp32_camera de Edge Impulse.
 * Copyright (c) 2022 EdgeImpulse Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <WebServer.h>
#include "esp_camera.h"
#include "img_converters.h"
#include <cadena-frio-esp32cam_inferencing.h>
#include "edge-impulse-sdk/dsp/image/image.hpp"

// Cambiar solamente estas dos cadenas por las del punto de acceso de 2.4 GHz.
const char *WIFI_SSID = "TU_RED_WIFI";
const char *WIFI_PASSWORD = "TU_CLAVE_WIFI";
const char *MQTT_SERVIDOR = "54.205.179.169";
const int MQTT_PUERTO = 1883;
const char *MQTT_USUARIO = "cadena_frio_iot";
const char *MQTT_CLAVE = "TU_CLAVE_MQTT";

// Pines de la AI Thinker ESP32-CAM, NO de la ESP-EYE.
#define PWDN_GPIO_NUM 32
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM 0
#define SIOD_GPIO_NUM 26
#define SIOC_GPIO_NUM 27
#define Y9_GPIO_NUM 35
#define Y8_GPIO_NUM 34
#define Y7_GPIO_NUM 39
#define Y6_GPIO_NUM 36
#define Y5_GPIO_NUM 21
#define Y4_GPIO_NUM 19
#define Y3_GPIO_NUM 18
#define Y2_GPIO_NUM 5
#define VSYNC_GPIO_NUM 25
#define HREF_GPIO_NUM 23
#define PCLK_GPIO_NUM 22

constexpr size_t CAPTURE_WIDTH = 320;
constexpr size_t CAPTURE_HEIGHT = 240;
constexpr size_t RGB_BYTES = CAPTURE_WIDTH * CAPTURE_HEIGHT * 3;
constexpr uint32_t INTERVAL_MS = 3000;
// Si ninguna clase alcanza este valor, mostramos INCIERTO (sin inventar una clase).
constexpr float MIN_CONFIDENCE = 0.65f;

WebServer server(80);
WiFiClient clienteWifi;
PubSubClient mqtt(clienteWifi);
unsigned long ultimo_intento_mqtt = 0;
uint8_t *snapshot_buf = nullptr;
uint8_t *last_jpeg = nullptr;
size_t last_jpeg_len = 0;
float probability_open = 0.0f;
float probability_closed = 0.0f;
float probability_no_box = 0.0f;
uint32_t last_capture_ms = 0;
uint32_t last_inference_ms = 0;
uint32_t inference_number = 0;
bool camera_ready = false;
bool has_prediction = false;
bool labels_valid = false;

// El buffer RGB888 se reduce en el mismo sitio a 96x96 para Edge Impulse.
static int ei_camera_get_data(size_t offset, size_t length, float *out_ptr) {
  if (!snapshot_buf) return -1;
  for (size_t i = 0; i < length; ++i) {
    const size_t j = (offset + i) * 3;
    // Conservamos el mismo orden de canales del ejemplo que ya clasificaba.
    out_ptr[i] = (snapshot_buf[j + 2] << 16) |
                 (snapshot_buf[j + 1] << 8) |
                 snapshot_buf[j];
  }
  return 0;
}

bool setupCamera() {
  camera_config_t config = {};
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer = LEDC_TIMER_0;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = 20000000;
  config.pixel_format = PIXFORMAT_RGB565; // GC2145: no JPEG nativo.
  config.frame_size = FRAMESIZE_QVGA;
  config.jpeg_quality = 12;
  config.fb_count = 1;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location = psramFound() ? CAMERA_FB_IN_PSRAM : CAMERA_FB_IN_DRAM;

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK) {
    Serial.printf("ERROR: camara 0x%x\n", err);
    return false;
  }
  sensor_t *sensor = esp_camera_sensor_get();
  if (sensor) Serial.printf("Sensor PID: 0x%x\n", sensor->id.PID);
  return true;
}

const char PAGE[] PROGMEM = R"HTML(
<!doctype html><html lang="es"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Cadena de frio - ESP32-CAM</title>
<style>
body{margin:0;background:#101827;color:#eaf1fa;font-family:Arial,sans-serif}
.wrap{max-width:840px;margin:25px auto;padding:0 15px}
.panel{background:#1b283b;border-radius:12px;padding:19px;margin-bottom:15px}
h1{font-size:24px;margin:0 0 6px}p{color:#b8c6d9}
img{display:block;width:100%;max-width:640px;aspect-ratio:4/3;object-fit:contain;
background:#0b1220;margin:auto;border-radius:8px}
.bar{height:18px;border-radius:9px;background:#344159;overflow:hidden;margin:8px 0 15px}
.fill{height:100%;width:0;transition:width .3s}.open{background:#e9a23b}.closed{background:#3ccf9e}.no-box{background:#68a4ff}
.row{display:flex;justify-content:space-between;gap:8px}
.pill{display:inline-block;background:#30445f;padding:7px 12px;border-radius:20px}
.small{font-size:13px;color:#9fb1c9}
</style></head><body><div class="wrap">
<div class="panel"><h1>Monitor de caja de frio</h1>
<p>ESP32-CAM + Edge Impulse (GC2145, modelo de 3 clases)</p><span id="state" class="pill">Esperando primera captura...</span></div>
<div class="panel"><h2>Imagen capturada</h2>
<img id="photo" alt="Captura de la caja"><p class="small">Fotografia usada para la ultima clasificacion.</p></div>
<div class="panel"><h2>Predicciones</h2>
<div class="row"><span>Caja abierta</span><strong id="popen">--</strong></div>
<div class="bar"><div id="bopen" class="fill open"></div></div>
<div class="row"><span>Caja cerrada</span><strong id="pclosed">--</strong></div>
<div class="bar"><div id="bclosed" class="fill closed"></div></div>
<div class="row"><span>Sin caja</span><strong id="pno-box">--</strong></div>
<div class="bar"><div id="bno-box" class="fill no-box"></div></div>
<p class="small" id="info">Actualizacion cada pocos segundos.</p></div></div>
<script>
let lastNumber=-1;
let busy=false;
async function refresh(){
 if(busy)return;
 busy=true;
 try{
  const res=await fetch('/status',{cache:'no-store'});
  if(!res.ok)throw Error('Sin respuesta');
  const d=await res.json();
  if(!d.ready){document.getElementById('state').textContent='Esperando primera clasificacion...';return;}
  document.getElementById('popen').textContent=(d.open*100).toFixed(1)+'%';
  document.getElementById('pclosed').textContent=(d.closed*100).toFixed(1)+'%';
  document.getElementById('pno-box').textContent=(d.no_box*100).toFixed(1)+'%';
  document.getElementById('bopen').style.width=(d.open*100)+'%';
  document.getElementById('bclosed').style.width=(d.closed*100)+'%';
  document.getElementById('bno-box').style.width=(d.no_box*100)+'%';
  const ranked=[['CAJA ABIERTA',d.open],['CAJA CERRADA',d.closed],['SIN CAJA',d.no_box]];
  ranked.sort((a,b)=>b[1]-a[1]);
  document.getElementById('state').textContent=ranked[0][1]>=0.65?ranked[0][0]:'INCIERTO';
  document.getElementById('info').textContent='Inferencia: '+d.ms+' ms | Muestra #'+d.number;
  if(d.number!==lastNumber){document.getElementById('photo').src='/image.jpg?n='+d.number;lastNumber=d.number;}
 }catch(e){document.getElementById('info').textContent='Sin conexion temporal: '+e.message;}
 finally{busy=false;}
}
refresh();setInterval(refresh,3000);
</script></body></html>
)HTML";

void handleStatus() {
  String json = "{\"ready\":";
  json += has_prediction ? "true" : "false";
  json += ",\"open\":" + String(probability_open, 6);
  json += ",\"closed\":" + String(probability_closed, 6);
  json += ",\"no_box\":" + String(probability_no_box, 6);
  json += ",\"ms\":" + String(last_inference_ms);
  json += ",\"number\":" + String(inference_number) + "}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

void handleImage() {
  if (!last_jpeg || last_jpeg_len == 0) {
    server.send(503, "text/plain", "Aun no hay imagen disponible");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.setContentLength(last_jpeg_len);
  server.send(200, "image/jpeg", "");
  server.client().write(last_jpeg, last_jpeg_len);
}

void classifyOneFrame() {
  if (!camera_ready || !snapshot_buf) return;
  camera_fb_t *fb = esp_camera_fb_get();
  if (!fb) { Serial.println("ERROR: captura fallida"); return; }

  // Guardar una vista previa JPEG del MISMO frame que se va a clasificar.
  uint8_t *new_jpeg = nullptr;
  size_t new_jpeg_len = 0;
  bool jpg_ok = frame2jpg(fb, 65, &new_jpeg, &new_jpeg_len);
  bool rgb_ok = fmt2rgb888(fb->buf, fb->len, fb->format, snapshot_buf);
  esp_camera_fb_return(fb);

  if (jpg_ok && new_jpeg && new_jpeg_len) {
    free(last_jpeg);
    last_jpeg = new_jpeg;
    last_jpeg_len = new_jpeg_len;
  } else {
    free(new_jpeg);
    Serial.println("ERROR: no se pudo preparar el JPEG; se omite esta clasificacion");
    return;
  }
  if (!rgb_ok) { Serial.println("ERROR: conversion RGB565 a RGB888"); return; }

  ei::image::processing::crop_and_interpolate_rgb888(
    snapshot_buf, CAPTURE_WIDTH, CAPTURE_HEIGHT,
    snapshot_buf, EI_CLASSIFIER_INPUT_WIDTH, EI_CLASSIFIER_INPUT_HEIGHT);

  ei::signal_t signal;
  signal.total_length = EI_CLASSIFIER_INPUT_WIDTH * EI_CLASSIFIER_INPUT_HEIGHT;
  signal.get_data = &ei_camera_get_data;
  ei_impulse_result_t result = {};
  EI_IMPULSE_ERROR err = run_classifier(&signal, &result, false);
  if (err != EI_IMPULSE_OK) {
    Serial.printf("ERROR Edge Impulse: %d\n", err);
    return;
  }

  float new_open = 0.0f, new_closed = 0.0f, new_no_box = 0.0f;
  for (size_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; ++i) {
    String label = ei_classifier_inferencing_categories[i];
    if (label == "caja_abierta") new_open = result.classification[i].value;
    if (label == "caja_cerrada") new_closed = result.classification[i].value;
    if (label == "sin_caja") new_no_box = result.classification[i].value;
  }
  probability_open = new_open;
  probability_closed = new_closed;
  probability_no_box = new_no_box;
  last_inference_ms = result.timing.dsp + result.timing.classification;
  inference_number++;
  has_prediction = true;
  const float top = max(probability_open, max(probability_closed, probability_no_box));
  const char *decision = top < MIN_CONFIDENCE ? "INCIERTO" :
      top == probability_open ? "CAJA ABIERTA" :
      top == probability_closed ? "CAJA CERRADA" : "SIN CAJA";
  Serial.printf("#%lu  abierta: %.2f%%  cerrada: %.2f%%  sin_caja: %.2f%%  => %s  tiempo: %lu ms\n",
    (unsigned long)inference_number,
    probability_open * 100.0f, probability_closed * 100.0f, probability_no_box * 100.0f,
    decision,
    (unsigned long)last_inference_ms);
    if (top >= MIN_CONFIDENCE && mqtt.connected()) {
  const char *clase = top == probability_open ? "caja_abierta" :
                      top == probability_closed ? "caja_cerrada" : "sin_caja";
  char mensaje[80];
  snprintf(mensaje, sizeof(mensaje), "{\"clase\": \"%s\", \"confianza\": %.2f}", clase, top);
  mqtt.publish("cadena_frio1/camara", mensaje);
 }
}

bool checkModelLabels() {
  if (EI_CLASSIFIER_LABEL_COUNT != 3) {
    Serial.printf("ERROR: el modelo tiene %d clases; se requieren 3.\n", EI_CLASSIFIER_LABEL_COUNT);
    return false;
  }
  bool open_found = false, closed_found = false, no_box_found = false;
  for (size_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; ++i) {
    String label = ei_classifier_inferencing_categories[i];
    Serial.printf("Etiqueta %u: %s\n", (unsigned int)i, label.c_str());
    if (label == "caja_abierta") open_found = true;
    else if (label == "caja_cerrada") closed_found = true;
    else if (label == "sin_caja") no_box_found = true;
  }
  if (!(open_found && closed_found && no_box_found)) {
    Serial.println("ERROR: etiquetas incompatibles. Instala la biblioteca nueva (1.0.2) de Edge Impulse.");
    return false;
  }
  return true;
}
// Mantiene la conexion MQTT sin bloquear la pagina web ni la clasificacion
void mantener_mqtt() {
  if (mqtt.connected()) {
    mqtt.loop();
    return;
  }
  if (millis() - ultimo_intento_mqtt < 5000) return;
  ultimo_intento_mqtt = millis();
  if (mqtt.connect("esp32-cam", MQTT_USUARIO, MQTT_CLAVE)) {
    Serial.println("MQTT conectado");
  } else {
    Serial.printf("MQTT fallo, codigo %d\n", mqtt.state());
  }
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  Serial.println("\nESP32-CAM: clasificacion + monitor web");
  Serial.printf("PSRAM: %s\n", psramFound() ? "SI" : "NO");
  labels_valid = checkModelLabels();
  if (!labels_valid) return;

  if (!psramFound()) Serial.println("AVISO: este sketch necesita PSRAM libre para procesar imagenes");
  snapshot_buf = (uint8_t *)ps_malloc(RGB_BYTES);
  if (!snapshot_buf) {
    Serial.println("ERROR: no se pudo reservar el buffer RGB888");
    return;
  }
  camera_ready = setupCamera();
  if (!camera_ready) return;

  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Conectando a WiFi");
  unsigned long started = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - started < 20000) {
    Serial.print("."); delay(500);
  }
  Serial.println();
  if (WiFi.status() != WL_CONNECTED) {
    Serial.println("ERROR WiFi: revisar SSID/clave/red 2.4 GHz. Reiniciar tras corregir.");
    return;
  }
  mqtt.setServer(MQTT_SERVIDOR, MQTT_PUERTO);
  mqtt.setSocketTimeout(3);
  server.on("/", HTTP_GET, []() { server.send_P(200, "text/html", PAGE); });
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/image.jpg", HTTP_GET, handleImage);
  server.begin();
  Serial.print("Abrir en el navegador: http://");
  Serial.println(WiFi.localIP());
}

void loop() {
  if (!camera_ready || WiFi.status() != WL_CONNECTED) { delay(500); return; }
  server.handleClient();
  mantener_mqtt(); 
  if (!last_capture_ms || millis() - last_capture_ms >= INTERVAL_MS) {
    last_capture_ms = millis();
    classifyOneFrame();
  }
  delay(3);
}

#if !defined(EI_CLASSIFIER_SENSOR) || EI_CLASSIFIER_SENSOR != EI_CLASSIFIER_SENSOR_CAMERA
#error "La biblioteca Edge Impulse instalada no corresponde a un modelo de imagen"
#endif
