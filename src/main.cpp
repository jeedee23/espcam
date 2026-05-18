#include <Arduino.h>
#include <WiFi.h>
#include "esp_camera.h"
#include "esp_http_server.h"

// Wi-Fi credentials
const char *ssid = "MEAM-Internet";
const char *wifi_password = "MEAMbv2025";

// Web access password (login page)
const char *web_password = "changeme";

// Freenove ESP32-S3 WROOM-1 camera pins (matches CAMERA_MODEL_ESP32S3_EYE)
#define PWDN_GPIO_NUM -1
#define RESET_GPIO_NUM -1
#define XCLK_GPIO_NUM 15
#define SIOD_GPIO_NUM 4
#define SIOC_GPIO_NUM 5

#define Y2_GPIO_NUM 11
#define Y3_GPIO_NUM 9
#define Y4_GPIO_NUM 8
#define Y5_GPIO_NUM 10
#define Y6_GPIO_NUM 12
#define Y7_GPIO_NUM 18
#define Y8_GPIO_NUM 17
#define Y9_GPIO_NUM 16

#define VSYNC_GPIO_NUM 6
#define HREF_GPIO_NUM 7
#define PCLK_GPIO_NUM 13

static const char *kCookieName = "auth";
static const char *kStreamBoundary = "frame";

static bool hasAuthCookie(httpd_req_t *req)
{
  char value[128];
  if (httpd_req_get_hdr_value_str(req, "Cookie", value, sizeof(value)) != ESP_OK)
  {
    return false;
  }

  return strstr(value, "auth=1") != nullptr;
}

static void sendLoginPage(httpd_req_t *req, const char *message)
{
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");

  httpd_resp_sendstr_chunk(req, "<!doctype html><html><head><meta charset=\"utf-8\">"
                                "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                                "<title>Camera Login</title>"
                                "<style>body{font-family:Arial,Helvetica,sans-serif;margin:24px;max-width:420px;}"
                                "label,input,button{display:block;width:100%;}input,button{padding:10px;margin-top:8px;}"
                                "small{color:#666}</style></head><body>"
                                "<h2>Camera Access</h2>");

  if (message && message[0] != '\0')
  {
    httpd_resp_sendstr_chunk(req, "<p style=\"color:#b00020\">" );
    httpd_resp_sendstr_chunk(req, message);
    httpd_resp_sendstr_chunk(req, "</p>");
  }

  httpd_resp_sendstr_chunk(req, "<form method=\"post\" action=\"/login\">"
                                "<label>Password</label>"
                                "<input type=\"password\" name=\"password\" autofocus required>"
                                "<button type=\"submit\">Enter</button>"
                                "</form><small>Contact support if you don't have access.</small>"
                                "</body></html>");

  httpd_resp_sendstr_chunk(req, nullptr);
}

static void sendStreamPage(httpd_req_t *req)
{
  httpd_resp_set_type(req, "text/html");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_send(req,
                  "<!doctype html><html><head><meta charset=\"utf-8\">"
                  "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
                  "<title>Live Camera</title>"
                  "<style>body{margin:0;background:#111;color:#fff;font-family:Arial,Helvetica,sans-serif;}"
                  "header{padding:10px 14px;background:#1b1b1b;}img{width:100%;height:auto;display:block;}</style>"
                  "</head><body><header>Live Camera</header>"
                  "<img src=\"/stream\" alt=\"live camera\"></body></html>",
                  HTTPD_RESP_USE_STRLEN);
}

static esp_err_t indexHandler(httpd_req_t *req)
{
  if (!hasAuthCookie(req))
  {
    sendLoginPage(req, nullptr);
    return ESP_OK;
  }

  sendStreamPage(req);
  return ESP_OK;
}

static esp_err_t loginHandler(httpd_req_t *req)
{
  char body[128];
  int received = httpd_req_recv(req, body, sizeof(body) - 1);
  if (received <= 0)
  {
    sendLoginPage(req, "Invalid request.");
    return ESP_OK;
  }

  body[received] = '\0';
  const char *key = "password=";
  char *value = strstr(body, key);
  if (!value)
  {
    sendLoginPage(req, "Password required.");
    return ESP_OK;
  }

  value += strlen(key);
  char password[64];
  size_t i = 0;
  while (value[i] != '\0' && value[i] != '&' && i < sizeof(password) - 1)
  {
    password[i] = value[i];
    i++;
  }
  password[i] = '\0';

  if (strcmp(password, web_password) != 0)
  {
    sendLoginPage(req, "Wrong password.");
    return ESP_OK;
  }

  httpd_resp_set_status(req, "303 See Other");
  httpd_resp_set_hdr(req, "Location", "/");
  httpd_resp_set_hdr(req, "Set-Cookie", "auth=1; Max-Age=86400; Path=/");
  httpd_resp_send(req, "OK", HTTPD_RESP_USE_STRLEN);
  return ESP_OK;
}

static esp_err_t streamHandler(httpd_req_t *req)
{
  if (!hasAuthCookie(req))
  {
    httpd_resp_set_status(req, "303 See Other");
    httpd_resp_set_hdr(req, "Location", "/");
    httpd_resp_send(req, "Auth required", HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
  }

  httpd_resp_set_type(req, "multipart/x-mixed-replace; boundary=frame");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store, no-cache, must-revalidate, max-age=0");
  char header[128];

  while (true)
  {
    camera_fb_t *fb = esp_camera_fb_get();
    if (!fb)
    {
      continue;
    }

    int header_len = snprintf(header, sizeof(header),
                              "--%s\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n\r\n",
                              kStreamBoundary, fb->len);

    if (httpd_resp_send_chunk(req, header, header_len) != ESP_OK)
    {
      esp_camera_fb_return(fb);
      break;
    }

    if (httpd_resp_send_chunk(req, (const char *)fb->buf, fb->len) != ESP_OK)
    {
      esp_camera_fb_return(fb);
      break;
    }

    if (httpd_resp_send_chunk(req, "\r\n", 2) != ESP_OK)
    {
      esp_camera_fb_return(fb);
      break;
    }

    esp_camera_fb_return(fb);
  }

  httpd_resp_send_chunk(req, nullptr, 0);
  return ESP_OK;
}

static void startWebServer()
{
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = 80;

  httpd_handle_t server = nullptr;
  if (httpd_start(&server, &config) != ESP_OK)
  {
    Serial.println("Failed to start HTTP server");
    return;
  }

  httpd_uri_t index_uri = {
      .uri = "/",
      .method = HTTP_GET,
      .handler = indexHandler,
      .user_ctx = nullptr};

  httpd_uri_t login_uri = {
      .uri = "/login",
      .method = HTTP_POST,
      .handler = loginHandler,
      .user_ctx = nullptr};

  httpd_uri_t stream_uri = {
      .uri = "/stream",
      .method = HTTP_GET,
      .handler = streamHandler,
      .user_ctx = nullptr};

  httpd_register_uri_handler(server, &index_uri);
  httpd_register_uri_handler(server, &login_uri);
  httpd_register_uri_handler(server, &stream_uri);
}

static bool initCamera()
{
  camera_config_t config;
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
  config.xclk_freq_hz = 10000000;
  config.frame_size = FRAMESIZE_VGA;
  config.pixel_format = PIXFORMAT_JPEG;
  config.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.jpeg_quality = 12;
  config.fb_count = 2;

  if (psramFound())
  {
    config.jpeg_quality = 10;
    config.fb_count = 2;
    config.grab_mode = CAMERA_GRAB_LATEST;
  }
  else
  {
    config.fb_count = 1;
    config.fb_location = CAMERA_FB_IN_DRAM;
  }

  esp_err_t err = esp_camera_init(&config);
  if (err != ESP_OK)
  {
    Serial.printf("Camera init failed with error 0x%x\n", err);
    return false;
  }

  sensor_t *s = esp_camera_sensor_get();
  s->set_vflip(s, 0);
  s->set_brightness(s, 1);
  s->set_saturation(s, 0);

  return true;
}

void setup()
{
  Serial.begin(115200);
  Serial.println();

  if (!initCamera())
  {
    return;
  }

  WiFi.begin(ssid, wifi_password);
  WiFi.setSleep(false);
  while (WiFi.status() != WL_CONNECTED)
  {
    delay(500);
  }

  Serial.print("Camera Ready! Use http://");
  Serial.println(WiFi.localIP());

  startWebServer();
}

void loop()
{
  delay(1000);
}

