# Watcher Flashing Notes

These notes document the flashing behavior observed while working on the
SenseCAP Watcher factory firmware.

## High Flash Partitions

The Watcher uses a 32 MB flash layout with partitions above 16 MB:

- `model` at `0x1910000`
- `storage` at `0x1a10000`

`storage.bin` contains the eye/avatar PNG assets stored in SPIFFS. If the
storage partition is not actually written, the firmware can boot but the avatar
assets will be missing.

Typical errors when `storage` is empty or not mounted correctly:

```text
SPIFFS: mount failed, -10025
Failed to open directory: /spiffs
PNG Load: No images found
Black Image: Created black image
```

## Flashing Rules

- App at `0x110000`: use `--no-stub`.
- Storage at `0x1a10000`: do not use `--no-stub`.
- Model at `0x1910000`: do not use `--no-stub`.
- Never touch `nvsfactory` unless doing an explicit recovery.

Use `--no-stub` for app-only flashing because it is stable on this device.
Do not use `--no-stub` for `storage.bin` or `srmodels.bin`, because those
partitions are above 16 MB.

## Flash App Only

```powershell
python -m esptool `
  --chip esp32s3 `
  --port COM3 `
  --baud 115200 `
  --before default-reset `
  --after hard-reset `
  --no-stub `
  write-flash `
  --flash-mode dio `
  --flash-freq 80m `
  --flash-size 32MB `
  0x110000 "C:\Users\pulgo\Downloads\watcher_flash\factory_firmware.bin"
```

## Flash Storage

```powershell
python -m esptool `
  --chip esp32s3 `
  --port COM3 `
  --baud 115200 `
  --before default-reset `
  --after hard-reset `
  write-flash `
  --flash-mode dio `
  --flash-freq 80m `
  --flash-size 32MB `
  0x1a10000 "C:\Users\pulgo\Downloads\watcher_flash\storage.bin"
```

## Verify Storage Readback

```powershell
python -m esptool `
  --chip esp32s3 `
  --port COM3 `
  --baud 115200 `
  --before default-reset `
  --after hard-reset `
  read-flash `
  0x1a10000 `
  0x40 `
  "C:\Users\pulgo\Downloads\watcher_flash\storage_header_readback.bin"

Format-Hex "C:\Users\pulgo\Downloads\watcher_flash\storage_header_readback.bin"
```

The expected `storage.bin` header starts with:

```text
01 80 01 00 01 00 01 00 01 00 01 00 01 00 01 00
```

If the readback shows only `FF FF FF ...`, storage is empty or was not written.
