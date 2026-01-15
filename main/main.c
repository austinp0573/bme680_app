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
#include <bme680.h>

#define SEA_LEVEL_PRESSURE 1022.0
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

void set_sensor_data(bme680_values_float_t *values)
{
    if (xSemaphoreTake(sensor_mutex, portMAX_DELAY) == pdTRUE) {
        sensor_data.temperature = values->temperature;
        sensor_data.humidity = values->humidity;
        sensor_data.pressure = values->pressure;
        sensor_data.gas_resistance = values->gas_resistance;
        sensor_data.altitude = 44330.0 * (1.0 - pow(values->pressure / SEA_LEVEL_PRESSURE, 1.0 / 5.255));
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
".card-unit{font-size:1rem;opacity:0.6}"
".temp{color:#ff6b6b}"
".humidity{color:#4ecdc4}"
".pressure{color:#a29bfe}"
".gas{color:#55efc4}"
".altitude{color:#fd79a8}"
".footer{text-align:center;color:#fff;margin-top:30px;opacity:0.9;font-size:0.9rem}"
".status{text-align:center;color:#fff;margin-top:10px;font-size:0.85rem;opacity:0.8}"
".error{color:#ff6b6b;background:rgba(255,255,255,0.2);padding:10px;border-radius:8px;margin-top:10px}"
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
"</div>"
"</div>"
"<div class='status' id='status'>Connecting...</div>"
"<div class='footer'>ESP32-S3 BME680 Sensor Dashboard</div>"
"</div>"
"<script>"
"function updateSensorData(){"
"fetch('/api/sensor')"
".then(r=>r.json())"
".then(d=>{"
"document.getElementById('temp').textContent=d.temperature.toFixed(2);"
"document.getElementById('humidity').textContent=d.humidity.toFixed(2);"
"document.getElementById('pressure').textContent=d.pressure.toFixed(2);"
"document.getElementById('gas').textContent=d.gas_resistance.toFixed(0);"
"document.getElementById('altitude').textContent=d.altitude.toFixed(2);"
"const now=new Date();"
"document.getElementById('status').textContent='Last update: '+now.toLocaleTimeString();"
"document.getElementById('status').className='status';"
"})"
".catch(e=>{"
"document.getElementById('status').textContent='Error: '+e.message;"
"document.getElementById('status').className='status error';"
"});"
"}"
"updateSensorData();"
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

static httpd_handle_t start_webserver(void)
{
    httpd_handle_t server = NULL;
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();

    ESP_LOGI(TAG, "Starting HTTP server on port %d", config.server_port);
    
    if (httpd_start(&server, &config) == ESP_OK) {
        ESP_LOGI(TAG, "Registering URI handlers");
        httpd_register_uri_handler(server, &root_uri);
        httpd_register_uri_handler(server, &sensor_api_uri);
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

    wifi_config_t wifi_config = {
        .sta = {
            .ssid = CONFIG_EXAMPLE_WIFI_SSID,
            .password = CONFIG_EXAMPLE_WIFI_PASSWORD,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_config));
    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "WiFi init complete. Connecting to %s...", CONFIG_EXAMPLE_WIFI_SSID);

    EventBits_t bits = xEventGroupWaitBits(wifi_event_group,
            WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
            pdFALSE,
            pdFALSE,
            portMAX_DELAY);

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "Connected to WiFi SSID: %s", CONFIG_EXAMPLE_WIFI_SSID);
    } else if (bits & WIFI_FAIL_BIT) {
        ESP_LOGI(TAG, "Failed to connect to SSID: %s", CONFIG_EXAMPLE_WIFI_SSID);
    } else {
        ESP_LOGE(TAG, "Unexpected WiFi event");
    }
}

void bme680_task(void *pvParameters)
{
    bme680_t sensor;
    memset(&sensor, 0, sizeof(bme680_t));

    ESP_ERROR_CHECK(bme680_init_desc(&sensor, ADDR, PORT, CONFIG_EXAMPLE_I2C_MASTER_SDA, CONFIG_EXAMPLE_I2C_MASTER_SCL));
    ESP_ERROR_CHECK(bme680_init_sensor(&sensor));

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
