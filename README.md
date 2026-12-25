# Desk Buddy

Kleines Tischgerät auf dem "Cheap Yellow Display" (ESP32-2432S028R, 320x240, resistiver Touch).

- Standby: animierte gelbe Augen, passend zum Wetter
- Antippen: Uhr und Wetter, das Zahnrad öffnet die Einstellungen am Handy
- Nachrichten kommen über [ntfy](https://ntfy.sh)
- Updates holt sich das Gerät selbst aus den GitHub-Releases dieses Projekts

## Aufbau

```
desk-buddy/            Arduino-Sketch (Ordner und .ino müssen gleich heißen)
  desk-buddy.ino       WLAN, Wetter, ntfy, Einstellungen, Updates, Bedienung
  display.h            alles Gezeichnete
  quick_wifi.h         WLAN-Vorschlag, Bildschirmtastatur, QR-Code
  fonts.h              erzeugte Bitmap-Schriften (Inter, OFL) - nicht von Hand ändern
  ANLEITUNG.txt        Schritt-für-Schritt-Anleitung (Arduino IDE)
```

## Bauen

Benötigt: ESP32-Core (Espressif), LovyanGFX, WiFiManager (tzapu), ArduinoJson 7.

```sh
arduino-cli compile --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs --output-dir build desk-buddy
arduino-cli upload  --fqbn esp32:esp32:esp32:PartitionScheme=min_spiffs --input-dir build -p <PORT> desk-buddy
```

Partition Scheme muss **Minimal SPIFFS** sein, sonst ist kein Platz für Updates.
Die Firmware muss unter 1.966.080 Byte bleiben.

## Release

1. `VERSION` in `desk-buddy/desk-buddy.ino` erhöhen.
2. Tag `v<VERSION>` pushen, z. B. `git tag v1.1.0 && git push origin v1.1.0`.
3. Der Workflow `.github/workflows/release.yml` baut die Firmware und hängt
   `desk-buddy.ino.bin` an das Release.

Vorher auf dem eigenen Board testen - jedes Release landet direkt auf dem verschenkten Gerät.

Ausführliche Anleitung: [desk-buddy/ANLEITUNG.txt](desk-buddy/ANLEITUNG.txt)
