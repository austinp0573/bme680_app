#include <stdio.h>
#include <math.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <esp_system.h>
#include <bme680.h>
#include <string.h>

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
    ESP_ERROR_CHECK(i2cdev_init());
    
    sensor_mutex = xSemaphoreCreateMutex();
    if (sensor_mutex == NULL) {
        printf("Failed to create sensor mutex\n");
        return;
    }

    xTaskCreatePinnedToCore(bme680_task, "bme680_task", configMINIMAL_STACK_SIZE * 8, NULL, 5, NULL, APP_CPU_NUM);
}
