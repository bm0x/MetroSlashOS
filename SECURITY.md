# Política de Seguridad — MetroSlashOS

## Versión soportada

| Versión | Soporte |
| :--- | :--- |
| 3.1.x | ✅ Activo |
| < 3.1.0 | ⚠️ Actualiza: sin token API en el puente HTTP y sin verificación SHA-256 OTA |

## Reportando una vulnerabilidad

**No abras un issue público para vulnerabilidades.**

1. Envía un reporte privado a través de [GitHub Security Advisories](https://github.com/bm0x/MetroSlashOS/security/advisories/new) ("Report a vulnerability").
2. Incluye: versión firmware (`v3.1.0`), pasos de reproducción, impacto estimado y, si aparaece, un PoC.
3. Respuesta esperada: acuse en ≤ 72 h, evaluación en ≤ 7 días.

Si GitHub Advisory no está disponible, contacta al mantenedor por privado en GitHub ([@bm0x](https://github.com/bm0x)).

## Alcance

Incluye: el puente HTTP (`ytm_bridge.h` / `dev_bridge.h`), BLE GATT (`0xFFF0–0xFFF2`), OTA (`ota_updater.h`), almacenamiento (NVS/MicroSD) y el flujo de CI/Release.

**Fuera de alcance** (reportes bienvenidos igualmente, pero sin compromiso de confidencialidad):
- Denegación de servicio por agotamiento físico de batería/energía.
- Ataques que requieran acceso USB/serial físico (el acceso físico se considera confiado: `DEV:TOKEN` es intencionalmente legible por serial).
- Vulnerabilidades en dependencias de terceros (reportalas upstream; ver "Terceros" en `LICENSE`).

## Modelo de amenazas resumido

- **Red local (Wi-Fi)**: el HTTP es en claro por diseño (dispositivo hobby LAN). Desde v3.1.0 todos los endpoints de control/telemetría exigen **token por dispositivo** (32 hex, NVS) vía cabecera `X-Metro-Token` o `?token=`, y las acciones son **POST** (anti-CSRF). `/api/notify` y `/api/meta` quedan abiertos para integraciones (MacroDroid/Tasker) pero **sanitizan** sus campos (longitud, sin caracteres de control, escape de salida).
- **OTA**: la imagen se valida con `0xE9` + tamaño + **SHA-256 contra `latest.json`** antes de tocar Flash. Un manifiesto sin hash válido se rechaza con aviso.
- **MicroSD**: la contraseña Wi-Fi **no se escribe** en `/data/config_backup.json` (los backups antiguos se leen una vez por compatibilidad y se reescriben sin ella).
- **Bluetooth**: BLE HID/GATT no autentica emparejamiento a nivel de aplicación; el emparejamiento lo gestiona el stack BLE del teléfono.

## Directrices para parches

- Los fixes de seguridad van en un commit aparte, referenciando el advisory.
- Actualiza `CURRENT_VERSION`/`CHANGELOG.md` y, si el advisory es serio, considera forzar re-check OTA.
