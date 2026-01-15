#include <stdio.h>
#include <math.h>
#include <string.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <freertos/event_groups.h>
#include <esp_system.h>
#include <esp_wifi.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_http_server.h>
#include <nvs_flash.h>
#include <nvs.h>
#include <bme680.h>

#define DEFAULT_SEA_LEVEL_PRESSURE 1022.0
#define PORT 0

#if defined(CONFIG_EXAMPLE_I2C_ADDRESS_0)
#define ADDR BME680_I2C_ADDR_0
#endif
#if defined(CONFIG_EXAMPLE_I2C_ADDRESS_1)
#define ADDR BME680_I2C_ADDR_1
#endif

#ifndef APP_CPU_NUM
#define APP_CPU_NUM PRO_CPU_NUM
#endif

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT BIT1
#define WIFI_MAX_RETRY 5
#define NVS_NAMESPACE "wifi_config"
#define MAX_SSID_LEN 32
#define MAX_PASSWORD_LEN 64
#define MIN(a, b) ((a) < (b) ? (a) : (b))

static const char *TAG = "bme680_app";

typedef struct {
    float temperature;
    float humidity;
    float pressure;
    float gas_resistance;
    float altitude;
    bool valid;
} sensor_data_t;

static sensor_data_t sensor_data = {0};
static SemaphoreHandle_t sensor_mutex = NULL;
static EventGroupHandle_t wifi_event_group;
static int wifi_retry_num = 0;
static bool using_nvs_creds = false;
static float sea_level_pressure = DEFAULT_SEA_LEVEL_PRESSURE;

void set_sensor_data(bme680_values_float_t *values)
{
    if (xSemaphoreTake(sensor_mutex, portMAX_DELAY) == pdTRUE) {
        sensor_data.temperature = values->temperature;
        sensor_data.humidity = values->humidity;
        sensor_data.pressure = values->pressure;
        sensor_data.gas_resistance = values->gas_resistance;
        sensor_data.altitude = 44330.0 * (1.0 - pow(values->pressure / sea_level_pressure, 1.0 / 5.255));
        sensor_data.valid = true;
        xSemaphoreGive(sensor_mutex);
    }
}

void get_sensor_data(sensor_data_t *data)
{
    if (xSemaphoreTake(sensor_mutex, portMAX_DELAY) == pdTRUE) {
        memcpy(data, &sensor_data, sizeof(sensor_data_t));
        xSemaphoreGive(sensor_mutex);
    }
}

static esp_err_t nvs_read_wifi_config(char *ssid, char *password)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) return err;

    size_t ssid_len = MAX_SSID_LEN;
    size_t pass_len = MAX_PASSWORD_LEN;
    
    err = nvs_get_str(handle, "ssid", ssid, &ssid_len);
    if (err == ESP_OK) {
        err = nvs_get_str(handle, "password", password, &pass_len);
    }
    
    nvs_close(handle);
    return err;
}

static esp_err_t nvs_write_wifi_config(const char *ssid, const char *password)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    err = nvs_set_str(handle, "ssid", ssid);
    if (err == ESP_OK) {
        err = nvs_set_str(handle, "password", password);
        if (err == ESP_OK) {
            err = nvs_commit(handle);
        }
    }
    
    nvs_close(handle);
    return err;
}

static int hex_to_int(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
}

static void url_decode(char *dst, const char *src)
{
    char *d = dst;
    const char *s = src;
    
    while (*s) {
        if (*s == '%' && s[1] && s[2]) {
            *d++ = (hex_to_int(s[1]) << 4) | hex_to_int(s[2]);
            s += 3;
        } else if (*s == '+') {
            *d++ = ' ';
            s++;
        } else {
            *d++ = *s++;
        }
    }
    *d = '\0';
}

static esp_err_t nvs_read_sea_level_pressure(float *pressure)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READONLY, &handle);
    if (err != ESP_OK) return err;

    uint32_t pressure_int;
    err = nvs_get_u32(handle, "sea_level_p", &pressure_int);
    if (err == ESP_OK) {
        *pressure = *((float*)&pressure_int);
    }
    
    nvs_close(handle);
    return err;
}

static esp_err_t nvs_write_sea_level_pressure(float pressure)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err != ESP_OK) return err;

    uint32_t pressure_int = *((uint32_t*)&pressure);
    err = nvs_set_u32(handle, "sea_level_p", pressure_int);
    if (err == ESP_OK) {
        err = nvs_commit(handle);
    }
    
    nvs_close(handle);
    return err;
}

static const char index_html[] = 
"<!DOCTYPE html>"
"<html>"
"<head>"
"<meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>BME680 Sensor Dashboard</title>"
"<style>"
"*{margin:0;padding:0;box-sizing:border-box}"
"body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,Oxygen,Ubuntu,Cantarell,sans-serif;background:linear-gradient(135deg,#667eea 0%,#764ba2 100%);min-height:100vh;padding:20px;color:#333}"
".container{max-width:1200px;margin:0 auto}"
"h1{text-align:center;color:#fff;margin-bottom:30px;font-size:2.5rem;text-shadow:2px 2px 4px rgba(0,0,0,0.2)}"
".grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(250px,1fr));gap:20px;margin-bottom:20px}"
".card{background:#fff;border-radius:16px;padding:24px;box-shadow:0 10px 30px rgba(0,0,0,0.2);transition:transform 0.3s ease,box-shadow 0.3s ease}"
".card:hover{transform:translateY(-5px);box-shadow:0 15px 40px rgba(0,0,0,0.3)}"
".card-title{font-size:0.9rem;text-transform:uppercase;letter-spacing:1px;margin-bottom:12px;opacity:0.7}"
".card-value{font-size:2.5rem;font-weight:700;margin-bottom:4px;transition:opacity 0.3s}"
".card-value-secondary{font-size:1.5rem;font-weight:600;opacity:0.7;margin-top:8px}"
".card-unit{font-size:1rem;opacity:0.6}"
".card-unit-secondary{font-size:0.85rem;opacity:0.5;margin-top:4px}"
".temp{color:#ff6b6b}"
".humidity{color:#4ecdc4}"
".pressure{color:#a29bfe}"
".gas{color:#55efc4}"
".altitude{color:#fd79a8}"
".footer{text-align:center;color:#fff;margin-top:30px;opacity:0.9;font-size:0.9rem}"
".status{text-align:center;color:#fff;margin-top:10px;font-size:0.85rem;opacity:0.8}"
".error{color:#ff6b6b;background:rgba(255,255,255,0.2);padding:10px;border-radius:8px;margin-top:10px}"
".config-link{text-align:center;margin-top:15px}"
".config-link a{color:#fff;text-decoration:none;opacity:0.8;font-size:0.85rem;transition:opacity 0.3s}"
".config-link a:hover{opacity:1}"
".pressure-control{max-width:400px;margin:20px auto;background:rgba(255,255,255,0.15);padding:16px;border-radius:12px;backdrop-filter:blur(10px)}"
".pressure-control h3{color:#fff;font-size:0.9rem;margin-bottom:12px;text-align:center}"
".pressure-form{display:flex;gap:8px;align-items:center}"
".pressure-form input{flex:1;padding:8px 12px;border:2px solid rgba(255,255,255,0.3);border-radius:8px;background:rgba(255,255,255,0.9);font-size:14px}"
".pressure-form button{padding:8px 16px;background:#fff;color:#667eea;border:none;border-radius:8px;font-weight:600;cursor:pointer;transition:all 0.3s}"
".pressure-form button:hover{background:#f0f0f0;transform:scale(1.05)}"
"@media(max-width:768px){h1{font-size:1.8rem}.card-value{font-size:2rem}}"
"</style>"
"</head>"
"<body>"
"<div class='container'>"
"<h1>BME680 Environmental Monitor</h1>"
"<div class='grid'>"
"<div class='card'>"
"<div class='card-title temp'>Temperature</div>"
"<div class='card-value temp' id='temp'>--</div>"
"<div class='card-unit'>°C</div>"
"<div class='card-value-secondary temp' id='temp_f'>--</div>"
"<div class='card-unit-secondary'>°F</div>"
"</div>"
"<div class='card'>"
"<div class='card-title humidity'>Humidity</div>"
"<div class='card-value humidity' id='humidity'>--</div>"
"<div class='card-unit'>%</div>"
"</div>"
"<div class='card'>"
"<div class='card-title pressure'>Pressure</div>"
"<div class='card-value pressure' id='pressure'>--</div>"
"<div class='card-unit'>hPa</div>"
"</div>"
"<div class='card'>"
"<div class='card-title gas'>Gas Resistance</div>"
"<div class='card-value gas' id='gas'>--</div>"
"<div class='card-unit'>Ohm</div>"
"</div>"
"<div class='card'>"
"<div class='card-title altitude'>Altitude</div>"
"<div class='card-value altitude' id='altitude'>--</div>"
"<div class='card-unit'>m</div>"
"<div class='card-value-secondary altitude' id='altitude_ft'>--</div>"
"<div class='card-unit-secondary'>ft</div>"
"</div>"
"</div>"
"<div class='pressure-control'>"
"<h3>Sea Level Pressure (hPa)</h3>"
"<div class='pressure-form'>"
"<input type='number' id='pressure_input' step='0.01' min='900' max='1100' placeholder='1013.25'>"
"<button onclick='updatePressure()'>Update</button>"
"</div>"
"</div>"
"<div class='status' id='status'>Connecting...</div>"
"<div class='config-link'><a href='/config'>⚙️ WiFi Settings</a></div>"
"<div class='footer'>ESP32-S3 BME680 Sensor Dashboard</div>"
"</div>"
"<script>"
"function updateSensorData(){"
"fetch('/api/sensor')"
".then(r=>r.json())"
".then(d=>{"
"document.getElementById('temp').textContent=d.temperature.toFixed(2);"
"document.getElementById('temp_f').textContent=(d.temperature*9/5+32).toFixed(2);"
"document.getElementById('humidity').textContent=d.humidity.toFixed(2);"
"document.getElementById('pressure').textContent=d.pressure.toFixed(2);"
"document.getElementById('gas').textContent=d.gas_resistance.toFixed(0);"
"document.getElementById('altitude').textContent=d.altitude.toFixed(2);"
"document.getElementById('altitude_ft').textContent=(d.altitude*3.28084).toFixed(2);"
"const now=new Date();"
"document.getElementById('status').textContent='Last update: '+now.toLocaleTimeString();"
"document.getElementById('status').className='status';"
"})"
".catch(e=>{"
"document.getElementById('status').textContent='Error: '+e.message;"
"document.getElementById('status').className='status error';"
"});"
"}"
"function loadPressure(){"
"fetch('/api/pressure')"
".then(r=>r.json())"
".then(d=>{"
"document.getElementById('pressure_input').value=d.sea_level_pressure.toFixed(2);"
"})"
".catch(e=>console.error('Failed to load pressure',e));"
"}"
"function updatePressure(){"
"const pressure=document.getElementById('pressure_input').value;"
"fetch('/api/pressure',{method:'POST',body:'pressure='+pressure})"
".then(r=>r.json())"
".then(d=>{"
"if(d.success){"
"document.getElementById('status').textContent='Sea level pressure updated!';"
"document.getElementById('status').className='status';"
"setTimeout(()=>updateSensorData(),500);"
"}"
"})"
".catch(e=>{"
"document.getElementById('status').textContent='Failed to update pressure';"
"document.getElementById('status').className='status error';"
"});"
"}"
"updateSensorData();"
"loadPressure();"
"setInterval(updateSensorData,2000);"
"</script>"
"</body>"
"</html>";

static esp_err_t root_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, index_html, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t sensor_api_handler(httpd_req_t *req)
{
    sensor_data_t data;
    get_sensor_data(&data);

    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    char json_buffer[256];
    snprintf(json_buffer, sizeof(json_buffer),
             "{\"temperature\":%.2f,\"humidity\":%.2f,\"pressure\":%.2f,"
             "\"gas_resistance\":%.2f,\"altitude\":%.2f,\"valid\":%s}",
             data.temperature, data.humidity, data.pressure,
             data.gas_resistance, data.altitude,
             data.valid ? "true" : "false");

    httpd_resp_send(req, json_buffer, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t pressure_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");

    char json_buffer[64];
    snprintf(json_buffer, sizeof(json_buffer), "{\"sea_level_pressure\":%.2f}", sea_level_pressure);

    httpd_resp_send(req, json_buffer, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t pressure_post_handler(httpd_req_t *req)
{
    char buf[64];
    int ret = httpd_req_recv(req, buf, MIN(req->content_len, sizeof(buf) - 1));
    if (ret <= 0) {
        if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
            httpd_resp_send_408(req);
        }
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    char *pressure_start = strstr(buf, "pressure=");
    if (pressure_start) {
        pressure_start += 9;
        float new_pressure = atof(pressure_start);
        
        if (new_pressure > 0 && new_pressure < 1200) {
            sea_level_pressure = new_pressure;
            if (nvs_write_sea_level_pressure(new_pressure) == ESP_OK) {
                ESP_LOGI(TAG, "Sea level pressure updated to %.2f hPa", new_pressure);
                httpd_resp_send(req, "{\"success\":true}", HTTPD_RESP_USE_STRLEN);
                return ESP_OK;
            }
        }
    }

    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid pressure value");
    return ESP_FAIL;
}

static const char config_html[] =
"<!DOCTYPE html><html><head><meta charset='UTF-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>WiFi Configuration</title><style>"
"*{margin:0;padding:0;box-sizing:border-box}"
"body{font-family:-apple-system,BlinkMacSystemFont,'Segoe UI',Roboto,sans-serif;"
"background:linear-gradient(135deg,#667eea 0%,#764ba2 100%);min-height:100vh;padding:20px}"
".container{max-width:500px;margin:50px auto;background:#fff;border-radius:16px;"
"padding:32px;box-shadow:0 10px 30px rgba(0,0,0,0.2)}"
"h1{color:#667eea;margin-bottom:24px;text-align:center}"
"form{display:flex;flex-direction:column;gap:16px}"
"label{font-weight:600;color:#333;margin-bottom:4px}"
"input{padding:12px;border:2px solid #e0e0e0;border-radius:8px;font-size:16px;"
"transition:border 0.3s}input:focus{outline:none;border-color:#667eea}"
"button{padding:14px;background:#667eea;color:#fff;border:none;border-radius:8px;"
"font-size:16px;font-weight:600;cursor:pointer;transition:background 0.3s}"
"button:hover{background:#5568d3}"
".clear-btn{background:#ff6b6b;margin-top:8px}"
".clear-btn:hover{background:#ff5252}"
".info{background:#f0f0f0;padding:12px;border-radius:8px;"
"font-size:14px;color:#666;margin-top:16px}.back{text-align:center;margin-top:16px}"
"a{color:#667eea;text-decoration:none;font-weight:600}</style></head><body>"
"<div class='container'><h1>WiFi Configuration</h1>"
"<form method='POST' action='/config'><div><label>SSID:</label>"
"<input type='text' name='ssid' maxlength='31' required></div><div>"
"<label>Password:</label><input type='password' name='password' maxlength='63' required>"
"</div><button type='submit'>Save & Restart</button></form>"
"<form method='GET' action='/clear_config'><button type='submit' class='clear-btn'>Clear Saved Config</button></form>"
"<div class='info'>Note: Device will restart after saving. Clear config to use menuconfig credentials.</div>"
"<div class='back'><a href='/'>← Back to Dashboard</a></div></div></body></html>";

static esp_err_t config_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html");
    httpd_resp_send(req, config_html, HTTPD_RESP_USE_STRLEN);
    return ESP_OK;
}

static esp_err_t clear_config_handler(httpd_req_t *req)
{
    nvs_handle_t handle;
    esp_err_t err = nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle);
    if (err == ESP_OK) {
        nvs_erase_all(handle);
        nvs_commit(handle);
        nvs_close(handle);
        ESP_LOGI(TAG, "NVS WiFi config cleared");
        
        const char *resp = "<!DOCTYPE html><html><head><meta http-equiv='refresh' content='3;url=/'>"\
                          "<style>body{font-family:sans-serif;text-align:center;padding:50px;"\
                          "background:linear-gradient(135deg,#667eea,#764ba2);color:#fff}"\
                          "</style></head><body><h1>Config Cleared!</h1>"\
                          "<p>Device will restart and use menuconfig credentials...</p></body></html>";
        httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);
        
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
        return ESP_OK;
    }
    
    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to clear config");
    return ESP_FAIL;
}

static esp_err_t config_post_handler(httpd_req_t *req)
{
    char buf[256];
    int ret, remaining = req->content_len;

    if (remaining >= sizeof(buf)) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Content too long");
        return ESP_FAIL;
    }

    ret = httpd_req_recv(req, buf, MIN(remaining, sizeof(buf)));
    if (ret <= 0) {
        if (ret == HTTPD_SOCK_ERR_TIMEOUT) {
            httpd_resp_send_408(req);
        }
        return ESP_FAIL;
    }
    buf[ret] = '\0';

    char ssid[MAX_SSID_LEN] = {0};
    char password[MAX_PASSWORD_LEN] = {0};
    char temp_ssid[MAX_SSID_LEN] = {0};
    char temp_pass[MAX_PASSWORD_LEN] = {0};
    
    char *ssid_start = strstr(buf, "ssid=");
    char *pass_start = strstr(buf, "password=");
    
    if (ssid_start && pass_start) {
        ssid_start += 5;
        char *ssid_end = strchr(ssid_start, '&');
        if (ssid_end) {
            int ssid_len = ssid_end - ssid_start;
            if (ssid_len < MAX_SSID_LEN) {
                strncpy(temp_ssid, ssid_start, ssid_len);
                url_decode(ssid, temp_ssid);
            }
        }
        
        pass_start += 9;
        int pass_len = strlen(pass_start);
        if (pass_len < MAX_PASSWORD_LEN) {
            strncpy(temp_pass, pass_start, pass_len);
            url_decode(password, temp_pass);
        }
    }

    if (strlen(ssid) > 0) {
        ESP_LOGI(TAG, "Saving WiFi config - SSID: %s", ssid);
        if (nvs_write_wifi_config(ssid, password) == ESP_OK) {
            ESP_LOGI(TAG, "WiFi config saved successfully, restarting...");
            const char *resp = "<!DOCTYPE html><html><head><meta http-equiv='refresh' content='3;url=/'>"\
                              "<style>body{font-family:sans-serif;text-align:center;padding:50px;"\
                              "background:linear-gradient(135deg,#667eea,#764ba2);color:#fff}"\
                              "</style></head><body><h1>Configuration Saved!</h1>"\
                              "<p>Device will restart in 3 seconds...</p></body></html>";
            httpd_resp_send(req, resp, HTTPD_RESP_USE_STRLEN);
            
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
            return ESP_OK;
        }
        ESP_LOGE(TAG, "Failed to save WiFi config to NVS");
    }

    httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to save configuration");
    return ESP_FAIL;
}

static const httpd_uri_t root_uri = {
    .uri       = "/",
    .method    = HTTP_GET,
    .handler   = root_get_handler,
    .user_ctx  = NULL
};

static const httpd_uri_t sensor_api_uri = {
    .uri       = "/api/sensor",
    .method    = HTTP_GET,
    .handler   = sensor_api_handler,
    .user_ctx  = NULL
};

static const httpd_uri_t config_get_uri = {
    .uri       = "/config",
    .method    = HTTP_GET,
    .handler   = config_get_handler,
    .user_ctx  = NULL
};

static const httpd_uri_t config_post_uri = {
    .uri       = "/config",
    .method    = HTTP_POST,
    .handler   = config_post_handler,
    .user_ctx  = NULL
};

static const httpd_uri_t clear_config_uri = {
    .uri       = "/clear_config",
    .method    = HTTP_GET,
    .handler   = clear_config_handler,
    .user_ctx  = NULL
};

static const httpd_uri_t pressure_get_uri = {
    .uri       = "/api/pressure",
    .method    = HTTP_GET,
    .handler   = pressure_get_handler,
    .user_ctx  = NULL
};

static const httpd_uri_t pressure_post_uri = {
    .uri       = "/api/pressure",
    .method    = HTTP_POST,
    .handler   = pressure_post_handler,
    .user_ctx  = NULL
};

static httpd_handle_t start_webserver(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    ESP_LOGI(TAG, "Starting HTTP server on port %d", config.server_port);
    
    if (httpd_start(&server, &config) == ESP_OK) {
        ESP_LOGI(TAG, "Registering URI handlers");
        httpd_register_uri_handler(server, &root_uri);
        httpd_register_uri_handler(server, &sensor_api_uri);
        httpd_register_uri_handler(server, &pressure_get_uri);
        httpd_register_uri_handler(server, &pressure_post_uri);
        httpd_register_uri_handler(server, &config_get_uri);
        httpd_register_uri_handler(server, &config_post_uri);
        httpd_register_uri_handler(server, &clear_config_uri);
        return server;
    }

    ESP_LOGE(TAG, "Failed to start HTTP server");
    return NULL;
}

static void wifi_event_handler(void* arg, esp_event_base_t event_base,
                                int32_t event_id, void* event_data)
{
    if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (event_base == WIFI_EVENT && event_id == WIFI_EVENT_STA_DISCONNECTED) {
        if (wifi_retry_num < WIFI_MAX_RETRY) {
            esp_wifi_connect();
            wifi_retry_num++;
            ESP_LOGI(TAG, "Retrying WiFi connection...");
        } else {
            xEventGroupSetBits(wifi_event_group, WIFI_FAIL_BIT);
        }
        ESP_LOGI(TAG, "WiFi connection failed");
    } else if (event_base == IP_EVENT && event_id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = (ip_event_got_ip_t*) event_data;
        ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        wifi_retry_num = 0;
        xEventGroupSetBits(wifi_event_group, WIFI_CONNECTED_BIT);
    }
}

void wifi_init_sta(void)
{
    wifi_event_group = xEventGroupCreate();

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t instance_any_id;
    esp_event_handler_instance_t instance_got_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT,
                                                        ESP_EVENT_ANY_ID,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        &instance_any_id));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT,
                                                        IP_EVENT_STA_GOT_IP,
                                                        &wifi_event_handler,
                                                        NULL,
                                                        &instance_got_ip));

    wifi_config_t wifi_config = {0};
    char nvs_ssid[MAX_SSID_LEN] = {0};
    char nvs_password[MAX_PASSWORD_LEN] = {0};
    
    if (nvs_read_wifi_config(nvs_ssid, nvs_password) == ESP_OK && strlen(nvs_ssid) > 0) {
        ESP_LOGI(TAG, "Using WiFi credentials from NVS");
        ESP_LOGI(TAG, "NVS SSID: %s (len=%d)", nvs_ssid, strlen(nvs_ssid));
        ESP_LOGI(TAG, "NVS Password length: %d", strlen(nvs_password));
        strcpy((char*)wifi_config.sta.ssid, nvs_ssid);
        strcpy((char*)wifi_config.sta.password, nvs_password);
        using_nvs_creds = true;
    } else {
        ESP_LOGI(TAG, "Using WiFi credentials from menuconfig");
        ESP_LOGI(TAG, "Config SSID: %s", CONFIG_EXAMPLE_WIFI_SSID);
        strcpy((char*)wifi_config.sta.ssid, CONFIG_EXAMPLE_WIFI_SSID);
        strcpy((char*)wifi_config.sta.password, CONFIG_EXAMPLE_WIFI_PASSWORD);
        using_nvs_creds = false;
    }
    wifi_config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "WiFi init complete. Connecting to %s...", wifi_config.sta.ssid);

    EventBits_t bits = xEventGroupWaitBits(wifi_event_group,
            WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
            pdFALSE,
            pdFALSE,
            portMAX_DELAY);

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "Connected to WiFi SSID: %s", wifi_config.sta.ssid);
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGI(TAG, "Failed to connect to SSID: %s", wifi_config.sta.ssid);
        
        if (using_nvs_creds) {
            ESP_LOGW(TAG, "NVS credentials failed, clearing and restarting with menuconfig credentials...");
            nvs_handle_t handle;
            if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &handle) == ESP_OK) {
                nvs_erase_all(handle);
                nvs_commit(handle);
                nvs_close(handle);
            }
            vTaskDelay(pdMS_TO_TICKS(2000));
            esp_restart();
        }
    } else {
        ESP_LOGE(TAG, "Unexpected WiFi event");
    }
}

void bme680_task(void *pvParameters)
{
    bme680_t sensor;
    memset(&sensor, 0, sizeof(bme680_t));
    bool sensor_initialized = false;

    while (!sensor_initialized) {
        esp_err_t err = bme680_init_desc(&sensor, ADDR, PORT, CONFIG_EXAMPLE_I2C_MASTER_SDA, CONFIG_EXAMPLE_I2C_MASTER_SCL);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "BME680 descriptor init failed: %s. Retrying in 5 seconds...", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        err = bme680_init_sensor(&sensor);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "BME680 sensor init failed: %s. Retrying in 5 seconds...", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(5000));
            continue;
        }

        sensor_initialized = true;
        ESP_LOGI(TAG, "BME680 sensor initialized successfully");
    }

    bme680_set_oversampling_rates(&sensor, BME680_OSR_4X, BME680_OSR_4X, BME680_OSR_2X);
    bme680_set_filter_size(&sensor, BME680_IIR_SIZE_7);
    bme680_set_heater_profile(&sensor, 0, 200, 100);
    bme680_use_heater_profile(&sensor, 0);
    bme680_set_ambient_temperature(&sensor, 10);

    uint32_t duration;
    bme680_get_measurement_duration(&sensor, &duration);

    TickType_t last_wakeup = xTaskGetTickCount();
    bme680_values_float_t values;

    while (1) {
        if (bme680_force_measurement(&sensor) == ESP_OK) {
            vTaskDelay(duration);

            if (bme680_get_results_float(&sensor, &values) == ESP_OK) {
                set_sensor_data(&values);
                
                printf("BME680 Sensor: %.2f °C, %.2f %%, %.2f hPa, %.2f Ohm\n",
                       values.temperature, values.humidity, values.pressure, values.gas_resistance);
                printf("Altitude: %.2f m\n", sensor_data.altitude);
            }
        }
        vTaskDelayUntil(&last_wakeup, pdMS_TO_TICKS(1000));
    }
}

void app_main()
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    float loaded_pressure;
    if (nvs_read_sea_level_pressure(&loaded_pressure) == ESP_OK) {
        sea_level_pressure = loaded_pressure;
        ESP_LOGI(TAG, "Loaded sea level pressure from NVS: %.2f hPa", sea_level_pressure);
    } else {
        ESP_LOGI(TAG, "Using default sea level pressure: %.2f hPa", sea_level_pressure);
    }

    wifi_init_sta();

    start_webserver();

    ESP_ERROR_CHECK(i2cdev_init());
    
    sensor_mutex = xSemaphoreCreateMutex();
    if (sensor_mutex == NULL) {
        printf("Failed to create sensor mutex\n");
        return;
    }

    xTaskCreatePinnedToCore(bme680_task, "bme680_task", configMINIMAL_STACK_SIZE * 8, NULL, 5, NULL, APP_CPU_NUM);
}
