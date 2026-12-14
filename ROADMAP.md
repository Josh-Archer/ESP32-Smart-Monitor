# ESP32 Smart Monitor Roadmap

## Core Reliability & Performance
- ~~OTA Rollback Support: Allow firmware rollback if a new OTA update fails to boot or connect.~~ **Done (v2.6.2)** — automatic rollback after 10 failed boots; see "OTA Rollback Protection" in the README.
- ~~Self-Healing WiFi: Automatic WiFi reconnection and fallback to secondary networks if the primary fails.~~ **Done (v2.10.0 / #28)**
- Adaptive DNS Monitoring: Use AI/ML to detect patterns in DNS failures and proactively switch DNS or alert users before outages.

## Web & User Experience
- Real-Time Web Dashboard: Live graphs for signal, memory, DNS, and MQTT status with historical trends.
- Mobile-First PWA: Enhance the web UI for mobile, including push notifications and offline diagnostics.
- ~~QR Code Device Setup: Generate a QR code for easy onboarding to WiFi/Home Assistant.~~ **Done (#42)** — `web/setup.html` and device `GET /setup`. The Wi-Fi password stays in the browser.

## Automation & Integrations
- Home Assistant Device Triggers: Expose device triggers for automations (e.g., “DNS down for 10 min”).
- IFTTT/Webhooks: Integrate with IFTTT or custom webhooks for broader automation.
- Auto-Discovery for Multiple Devices: Seamless management and monitoring of multiple ESP32 devices from a single dashboard.

## Security & Maintenance
- ~~Encrypted OTA Updates: Add support for signed/encrypted firmware updates.~~ **Done** — see `docs/OTA_SIGNING.md` (#29).
- ~~Build on espressif32 9 / Arduino-ESP32 4: Move OTA hashing and signature checks off the removed `mbedtls/sha256.h`.~~ **Done (#60 / #61)** — OTA crypto uses PSA Crypto and `src/ota_sha256.*`.
- ~~Unpin the combined build: move `esp32-c3-devkitm-1-both` off `espressif32@8.0.0` once the image fits the 1.25 MB OTA slot on platform 9.~~ **Done (#63 / #65)** — every env builds on platform 9; size trims in `platformio.ini` and `scripts/check_image_size.py` keep the image inside the slot.
- Device Health Self-Test: Periodic self-diagnostics with reporting to Home Assistant.
- Remote Log Download: Download device logs from the web UI for troubleshooting.

## Advanced Monitoring
- ~~Network Latency & Jitter Tracking: Monitor and report network quality, not just connectivity.~~ **Done (#30)** — HTTP RTT latency/jitter sensors + configurable probe target.
- Smart Power Management: Sleep/wake cycles based on network activity or Home Assistant commands.
- Sensor Expansion: Plug-and-play support for additional sensors (e.g., temperature, humidity, air quality).

## Developer & DevOps
- One-Click Local Dev Environment: Scripted setup for Windows/macOS/Linux, including all dependencies.
- GitHub Actions: Hardware-in-the-Loop CI: Automated tests on real hardware for every PR.
- Customizable Alert Templates: User-editable notification templates for Pushover, email, etc.

## Community & Documentation
- Interactive Setup Wizard: Step-by-step onboarding for new users in the web UI.
- In-UI Documentation: Contextual help and troubleshooting directly in the web interface.
- Community Plugin System: Allow users to contribute and load custom monitoring/automation plugins.
