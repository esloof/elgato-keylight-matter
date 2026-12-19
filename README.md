# Elgato Key Light Air to Matter bridge

Control an Elgato Key Light Air from Alexa with an ESP32-C6. The board presents itself as a Matter Color Temperature Light over Wi-Fi and forwards every change to the lamp's local HTTP API.

![Architecture](docs/images/architecture.png)

## Features

- On/off, brightness and colour temperature.
- Two-way sync: the lamp is read every 3 seconds, so changes made elsewhere show up in Matter.
- No Wi-Fi password in the code. The controller app supplies it over Bluetooth LE during pairing.
- BOOT button: click to toggle the lamp, hold for 5 seconds to remove the pairing.

Paired and tested with Alexa. Other Matter controllers should work but have not been tested.

## Requirements

- An ESP32-C6 board with 4 MB of flash (built on an ESP32-C6-DevKitC)
- An Elgato Key Light Air with a fixed IP address (DHCP reservation)
- A Matter controller, such as a compatible Amazon Echo
- [arduino-cli](https://arduino.github.io/arduino-cli/) and the `esp32:esp32` core (built with 4.0.0)

## Build and flash

Set `KEYLIGHT_IP` at the top of [KeyLightBridge.ino](KeyLightBridge/KeyLightBridge.ino), then run the following, with your own serial port:

```bash
FQBN=esp32:esp32:esp32c6:PartitionScheme=matter,CDCOnBoot=cdc
arduino-cli compile --fqbn $FQBN KeyLightBridge
arduino-cli upload -p /dev/cu.usbmodem101 --fqbn $FQBN KeyLightBridge
arduino-cli monitor -p /dev/cu.usbmodem101 --config baudrate=115200
```

The `matter` partition scheme is required: the firmware is about 2.9 MB.

## Pairing

The serial monitor prints a pairing code and a QR code URL. Add a Matter device in the Alexa app and enter the code. Use 2.4 GHz Wi-Fi.

If the board still has an old pairing, hold BOOT for 5 seconds once it has been running for about 15 seconds. You can also erase the stored settings, including the Wi-Fi details:

```bash
esptool --chip esp32c6 -p /dev/cu.usbmodem101 erase-region 0x9000 0x5000
```

## How it works

![Sync flow](docs/images/sync-flow.png)

![Flash layout](docs/images/flash-layout.png)

## Limitations

- The lamp's IP address is set at compile time.
- The lamp supports 143 to 344 mireds (about 7000 K to 2900 K). Requests outside that range are clamped, and the controller may keep showing the requested value.
- A failed request to the lamp is not retried.
- There is no room for over-the-air updates. Flash new versions over USB.
- It uses the Matter library's default test identity and pairing code and is not certified.

## License

[MIT](LICENSE)

This is an independent project, not affiliated with Elgato or Amazon.
