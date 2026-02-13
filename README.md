# ESP32 PWM Fan Controller

A smart PWM fan controller using ESP32-C3 SuperMini with temperature-based automatic control, manual override, OLED display, and Home Assistant integration.

## Features

- **Automatic temperature control** with selectable speed curves (Linear, Quadratic, Square Root, S-Curve)
- **Manual override** via physical potentiometer
- **Home Assistant integration** for remote monitoring and control
- **Real-time RPM monitoring** via tachometer
- **OLED display** showing temperature, speed, RPM, and live curve graph
- **Configurable thresholds** adjustable from Home Assistant
- **Fan failure detection** with LED indicator
- **Works standalone** - WiFi optional for remote access

## Hardware

| Component | Description |
|-----------|-------------|
| ESP32-C3 SuperMini | Main controller board |
| DHT11 | Temperature and humidity sensor |
| SSD1306 128x64 | OLED display (I2C) |
| 4-pin PWM Fan | 12V computer fan |
| Potentiometer | 10kΩ for manual speed control |
| Status LED | Fan failure indicator |
| Resistor | 4.7kΩ-10kΩ pull-up for tachometer |

## Wiring Diagram

```
                            ESP32-C3 SuperMini
                          ┌─────────────────────┐
                     3V3 ─┤ 3V3             GND ├─ GND
                          │                     │
   DHT11 Data ────────────┤ GPIO3         GPIO0 ├─── SSD1306 SDA
                          │                     │
   Potentiometer Out ─────┤ GPIO1         GPIO2 ├─── SSD1306 SCL
                          │                     │
   Fan PWM (Blue) ────────┤ GPIO6         GPIO5 ├─── Status LED (+)
                          │                     │
   Fan Tach (Green) ──┬───┤ GPIO10          5V  ├─── SSD1306 VCC
                      │   │                     │    DHT11 VCC
                      │   └─────────────────────┘
                      │
                 4.7kΩ to 3.3V (pull-up resistor)
```

### Pin Summary

| GPIO | Function | Notes |
|------|----------|-------|
| GPIO0 | I2C SDA | OLED display |
| GPIO1 | Potentiometer | ADC input |
| GPIO2 | I2C SCL | OLED display (strapping pin, OK with I2C) |
| GPIO3 | DHT11 Data | Temperature/humidity sensor |
| GPIO5 | Status LED | Fan failure indicator (add 220Ω resistor) |
| GPIO6 | Fan PWM | 25kHz PWM signal to fan |
| GPIO10 | Fan Tachometer | Needs external 4.7kΩ pull-up to 3.3V |

### 4-Pin Fan Wiring

| Wire Color | Function | Connection |
|------------|----------|------------|
| Black | Ground | GND (common) |
| Yellow | +12V | 12V power supply |
| Green | Tachometer | GPIO10 + pull-up |
| Blue | PWM Control | GPIO6 |

## Software

Two implementations are provided:

### ESPHome (Recommended)

Located in `esphome/` directory. Provides Home Assistant integration and OTA updates.

```bash
cd esphome
# Edit secrets.yaml with your WiFi credentials
esphome run fan-controller.yaml
```

### Arduino/PlatformIO

Located in `ESP32 PWM Fan Control/` directory. Standalone operation without WiFi.

```bash
cd "ESP32 PWM Fan Control"
pio run --target upload
```

## Home Assistant Configuration

The ESPHome version exposes these entities:

### Sensors
- **Temperature** - Current ambient temperature (°C)
- **Humidity** - Current humidity (%)
- **Fan RPM** - Current fan speed (RPM)
- **Fan Speed** - Current speed setting (%)

### Controls
- **Fan Start Temperature** - Temperature to start fan (default: 20°C)
- **Fan Full Speed Temperature** - Temperature for 100% speed (default: 28°C)
- **Minimum Fan Speed** - Lowest speed when running (default: 30%)
- **Manual Speed** - Direct speed control slider
- **Pulses Per Revolution** - Tachometer calibration (default: 2)
- **Control Mode** - Auto / Manual (Pot) / Manual (HA)
- **Speed Curve** - Linear / Quadratic / Square Root / S-Curve

## Speed Curves

```
Speed%
100 ┤                              ╭─── Square Root
    │                        ╭─────╯
 80 ┤                   ╭────╯         ╭──── S-Curve
    │              ╭────╯         ╭────╯
 60 ┤         ╭────╯         ╭────╯
    │    ╭────╯         ╭────╯         ╭─── Linear
 40 ┤    │         ╭────╯         ╭────╯
    │    │    ╭────╯         ╭────╯    ╭─── Quadratic
 30 ┼────┴────┴──────────────┴────────┴────
       20°C              24°C            28°C
```

| Curve | Formula | Behavior |
|-------|---------|----------|
| Linear | t | Constant rate of change |
| Quadratic | t² | Quiet at low temps, aggressive when hot |
| Square Root | √t | Quick initial response |
| S-Curve | 3t² - 2t³ | Smooth transitions at both ends |

## OLED Display Layout

```
┌─────────────────────────────────┐
│ 23.8°C          │      ╭──────│
│ 35%             │    ╭─╯      │
│ 3200 rpm        │  ╭─╯    ●   │
│ AUTO            │╭─╯          │
│                 │─────────────│
│                 │20        28 │
└─────────────────────────────────┘
  Info               Curve Graph
```

- **Left side**: Temperature, fan speed %, RPM, status
- **Right side**: Live curve graph with current position marker

## Troubleshooting

### RPM reads 0 or erratic values
- Add a 4.7kΩ-10kΩ pull-up resistor between GPIO10 and 3.3V
- Check tachometer wire connection (green wire on most fans)
- Adjust "Pulses Per Revolution" setting (try 2 or 4)

### RPM too high or too low
- Adjust "Pulses Per Revolution": 2 for most fans, 4 for server/industrial fans

### Display not working
- Check I2C connections (SDA to GPIO0, SCL to GPIO2)
- Verify display is powered (5V and GND)
- I2C address should be 0x3C

### Potentiometer not reaching 100%
- Normal - most pots don't reach full voltage
- Code compensates by mapping max to ~3.0V

### Fan not responding to PWM
- Verify blue wire is connected to GPIO6
- Check 12V power to fan
- Try setting "Invert PWM" if fan runs opposite

## License

MIT License - feel free to use and modify.

## Credits

- Original concept inspired by DroneBot Workshop
- Built with [ESPHome](https://esphome.io/) and [PlatformIO](https://platformio.org/)
