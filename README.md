# BME680 Environmental Monitor

Project using Espressif Systems' ESP-IDF SDK to create a simple app using an  ESP32-S3-DevKitC-1-N16R8 and a Bosch BME680 to display module output data via a simple web interface.


## Hardware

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

Run the following to grap the basics for a reading bme680 data and printing it to the console:
```bash
idf.py create-project-from-example "esp-idf-lib/bme680=1.0.7:default"
```

Rename the `default` directory if you want.

`cd` into your project directory.

Depending upon your directory structure, you'll need to alter the line: `rsource "../managed_components/esp-idf-lib__i2cdev/Kconfig.i2c"` in ./main/Kconfig.projbuild so that you can execut `idf.py menuconfig`

Run the following to set up the project for your chosen I2C pins and the address of your bme680 (look below for instructions on how to find a device I2C Address):

```bash
idf.py menuconfig
```

- `Example Configuration` -> `Select I2C address` and choose based on if your module is at `0x76` or `0x77`
- Then set your `SCL GPIO Number` & `SDA GPIO Number` based on the your connections.

Make the necessary changes to `main.c`. So far I've added:
- hPa output
- a statically set value for the current pressure in my location at sea level
- a formula to use the enabled hPa output value to calculate the the altitude at my location (I manually checked and this value is VERY ACCURATE)
- a print to display that data in the console

Sample of current output:
```bash
BME680 Sensor: 25.84 °C, 21.58 %, 987.93 hPa, 42728.00 Ohm
Altitude: 285.09 m
BME680 Sensor: 25.84 °C, 21.74 %, 987.93 hPa, 42903.00 Ohm
Altitude: 285.09 m
BME680 Sensor: 25.84 °C, 21.85 %, 987.91 hPa, 42816.00 Ohm
Altitude: 285.26 m
```

Terminal commands to build, flash, & monitor the output:

```bash
# Set Target
idf.py set-target <your_target>

# Build
idf.py build

# Flash and monitor
idf.py -p /dev/ttyUSB0 flash monitor
```

Replace `/dev/ttyUSB0` with your actual serial port.

## I2C troubleshooting

1. `cd` into `/esp-idf-v5.5.2/examples/peripherals/i2c/i2c_tools/`
2. `idf.py build`
3. `idf.py -p <PORT> flash monitor`
4. Use the provided tools to determine address or carry out other **I2C** functions.


## References

- [BME680 Datasheet](https://www.bosch-sensortec.com/products/environmental-sensors/gas-sensors/bme680/)
- [ESP-IDF I2C Master Documentation](https://docs.espressif.com/projects/esp-idf/en/latest/esp32/api-reference/peripherals/i2c.html)

---

&nbsp;

**466f724a616e6574**