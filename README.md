# BME680 Environmental Monitor

ESP-IDF project for ESP32-S3 with BME680 environmental sensor, featuring a real-time web dashboard for monitoring temperature, humidity, pressure, gas resistance, and calculated altitude.

## Features

- Real-time BME680 sensor data collection
- WiFi connectivity with web-based configuration
- RESTful JSON API endpoints
- Modern responsive web dashboard with auto-refresh
- Dual unit displays (Celsius/Fahrenheit, meters/feet)
- Adjustable sea level pressure for accurate altitude calculations
- Persistent storage of WiFi credentials and settings in NVS
- Automatic recovery from invalid WiFi credentials
- Thread-safe data handling with FreeRTOS mutexes

## Hardware

![Project_Hardware](./hardware.jpg)

ESP32-S3 development board

BME680 environmental sensor (I2C)

Connections:
- SDA: GPIO 39
- SCL: GPIO 40

 Module I2C Address:
- 0x77 (BME680_I2C_ADDR_1)

## Development Environment Setup

Go to [https://github.com/espressif/esp-idf/releases](https://github.com/espressif/esp-idf/releases)

Run the provided script:

```bash
git clone -b v5.5.2 --recursive https://github.com/espressif/esp-idf.git esp-idf-v5.5.2
cd esp-idf-v5.5.2/
```

Run the following command to ensure you have the necessary prerequisites.
```bash
sudo apt install git wget flex bison gperf python3 python3-pip python3-venv cmake ninja-build ccache libffi-dev libssl-dev dfu-util libusb-1.0-0
```
- CMake version 3.16 or newer is required for use with ESP-IDF. Run `tools/idf_tools.py install cmake` to install a suitable version if your OS versions does not have one.

Install ESP-IDF, `cd` into `esp-idf-v5.5.2` and run:
```bash
./install.sh
```
- Run the following to export the environment to your current shell:
```bash
. ./export.sh
```
## Project Setup

Clone this repository and navigate to the project directory.

## Configuration

Depending upon your directory structure, you'll need to alter the line: `rsource "../managed_components/esp-idf-lib__i2cdev/Kconfig.i2c"` in ./main/Kconfig.projbuild so that you can execut `idf.py menuconfig`

Configure the project settings:

```bash
idf.py menuconfig
```

Navigate to `Example Configuration` and configure:

**I2C Settings:**
- `Select I2C address`: Choose `0x76` or `0x77` based on your BME680 module
- `SCL GPIO Number`: Set to your SCL pin (default: 40)
- `SDA GPIO Number`: Set to your SDA pin (default: 39)

**WiFi Settings:**
- `WiFi SSID`: Enter your WiFi network name
- `WiFi Password`: Enter your WiFi password

Save and exit menuconfig.

### Build and Flash

Set the target, build, and flash:

```bash
# Set target (ESP32-S3)
idf.py set-target esp32s3

# Build the project
idf.py build

# Flash and monitor
idf.py -p /dev/ttyUSB0 flash monitor
```

Replace `/dev/ttyUSB0` with your actual serial port.

### Accessing the Web Dashboard

After flashing, the device will connect to WiFi and display its IP address in the serial monitor:

```
I (xxxxx) bme680_app: Got IP: 192.168.1.100
```

Open a web browser and navigate to the displayed IP address:

```
http://192.168.1.100
```

You'll see a real-time dashboard displaying:
- Temperature (°C and °F)
- Humidity (%)
- Pressure (hPa)
- Gas Resistance (Ohm)
- Calculated Altitude (m and ft)

The dashboard automatically refreshes every 2 seconds.

## Browser UI

![Picture of what the UI looks like in a browser](./monitor-ui.jpg)

## Mobile UI

![Picture of what the UI looks like in a mobile browser](./mobile-ui.jpg)

- (bottom of the Mobile UI contains the same thing as seen in the Browser UI, what's shown is what fit in the viewport after navigating to the page without scrolling down at all)

### Adjusting Sea Level Pressure

The dashboard includes a control to adjust the sea level pressure for your location. This improves altitude calculation accuracy. Enter your local sea level pressure in hPa and click Update. The value is saved to non-volatile storage and persists across reboots.

Default value: 1022.0 hPa

### Changing WiFi Settings

Click the WiFi Settings link on the dashboard to access the configuration page where you can:
- Update WiFi SSID and password
- Clear saved credentials to revert to menuconfig defaults

The device will automatically restart after saving new WiFi credentials. If connection fails with saved credentials, the device will automatically clear them and restart using the menuconfig defaults.

### API Endpoints

**Get Sensor Data**

```bash
curl http://192.168.1.100/api/sensor
```

Response:
```json
{
  "temperature": 23.45,
  "humidity": 45.67,
  "pressure": 1013.25,
  "gas_resistance": 12345.00,
  "altitude": 100.50,
  "valid": true
}
```

**Get Sea Level Pressure**

```bash
curl http://192.168.1.100/api/pressure
```

Response:
```json
{
  "sea_level_pressure": 1022.00
}
```

**Update Sea Level Pressure**

```bash
curl -X POST http://192.168.1.100/api/pressure -d "pressure=1013.25"
```

Response:
```json
{
  "success": true
}
```

## Implementation Notes

This project demonstrates several ESP-IDF concepts I learned while building it:

**FreeRTOS Task Management**
- Separate task for BME680 sensor reading
- Mutex protection for shared sensor data between tasks
- Event groups for WiFi connection synchronization

**WiFi Management**
- Station mode configuration with automatic reconnection
- Event handler implementation for connection state tracking
- NVS storage for persistent WiFi credentials
- Automatic credential validation and recovery

**HTTP Server**
- Static content serving (HTML/CSS/JavaScript embedded in firmware)
- RESTful API endpoint implementation
- POST request handling with URL decoding
- CORS headers for API access

**Non-Volatile Storage (NVS)**
- Storing WiFi credentials across reboots
- Saving user-configurable settings (sea level pressure)
- Error handling and data validation

**Web Interface**
- Single-page application with vanilla JavaScript
- Auto-refresh mechanism using fetch API
- Responsive CSS grid layout
- Form submission without page reload

## I2C Troubleshooting

1. `cd` into `/esp-idf-v5.5.2/examples/peripherals/i2c/i2c_tools/`
2. `idf.py build`
3. `idf.py -p <PORT> flash monitor`
4. Use the provided tools to determine address or carry out other I2C functions.

## References

- [BME680 Datasheet](https://www.bosch-sensortec.com/products/environmental-sensors/gas-sensors/bme680/)
- [ESP-IDF Programming Guide](https://docs.espressif.com/projects/esp-idf/en/v5.5.2/esp32s3/index.html)
- [ESP-IDF I2C Master Documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/i2c.html)
- [ESP-IDF HTTP Server Documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/protocols/esp_http_server.html)
- [ESP-IDF WiFi Driver Documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/network/esp_wifi.html)
- [ESP-IDF NVS Documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/storage/nvs_flash.html)

---

&nbsp;

**466f724a616e6574**