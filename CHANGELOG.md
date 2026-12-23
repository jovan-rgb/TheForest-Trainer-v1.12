# Changelog

## v1.12.0

Rilis pertama trainer untuk The Forest v1.12 (Steam) — Default + VR.

- External Win32 trainer (tanpa injection/hook) dengan auto-attach ke
  `TheForest.exe` dan — lewat profile VR — ke `TheForestVR.exe`.
- 6 slot preset (Health/God Mode, Stamina, Hunger, Thirst, Sanity, Armor)
  dengan resolusi alamat berlapis: AOB pattern → pointer chain →
  module-relative hasil Value Finder.
- Value Finder gaya Cheat Engine (float/double/int32/int64; mode Exact,
  Changed, Unchanged, Increased, Decreased, Increased-by, Decreased-by)
  berjalan di thread terpisah.
- Freeze engine 50 ms; persistensi `trainer.ini` (nilai freeze, ON/OFF,
  custom module-relative).
- VR Companion Mode: window topmost + hotkey gamepad XInput (D-Pad/X/Y/A/B,
  Start show/hide, Back VR mode); deteksi pointer size target dari PE header.
- Hotkey: INSERT show/hide, END exit, F1–F6/Numpad toggle slot, F9 VR mode.
- CI GitHub Actions (`windows-latest`, MSVC x64 + CMake) membangun exe,
  menjalankan unit test `test_core`, dan menerbitkan zip + SHA256 di Release.
