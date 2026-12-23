# Changelog

## v1.12.7

Fixes dari laporan "trainer tidak bekerja" (diperiksa langsung dari proses
yang sedang jalan):

- **Log trainer kosong total** (bug): `EM_REPLACESEL` pada edit
  `ES_READONLY` diam-diam gagal. Log sekarang ditulis via `WM_SETTEXT`
  sehingga semua pesan attach/resolve tampil.
- **Base modul `0x0` permanen** bila attach tepat saat game baru dibuat:
  attach kini mensyaratkan enumerasi modul berhasil (selain itu retry
  tiap timer sampai base ketemu), dan status menampilkan ringkasan
  preset yang belum resolved.
- **Plugin stat binding diperbaiki** sesuai layout `PlayerStats` asli:
  `Health+HealthTarget`, `Stamina+Energy`, Hunger=`Fullness` (skala 0–1,
  default freeze 1), Thirst (0–1, default 0), Sanity=
  `SanityData.CurrentSanity` (nested), Armor=int (default 2000).
  Mekanisme utama plugin sekarang flag resmi game
  `Cheats.GodMode/InfiniteEnergy/NoSurvival` yang dicek `PlayerStats`
  tiap frame.

## v1.12.6

- **Add Item pakai nama**: plugin BepInEx kini mendukung
  `Items.AddItemName` (didahulukan dari `AddItemId`, diresolve via
  `ItemDatabase.ItemIdByName`); trainer external mendapat checkbox
  "Kirim pakai nama" sehingga command yang diketik ke dev console
  memakai nama item (multi-kata pun jalan, parser console menggabungkan
  ulang argumennya) alih-alih ID.

## v1.12.5

- **Add Item (bisa pilih item)**: plugin BepInEx — config
  `Items.AddItemId`/`AddItemAmount` + hotkey `F10`, memanggil
  `PlayerInventory.AddItem(id, amount, ...)` yang sama dengan console
  `additem`, nama divalidasi dari `ItemDatabase` game. Trainer external —
  dropdown ±230 item (nama + ID) dan tombol Add Item yang mengetik
  `additem <id>` ke dev console game (perlu Allow Cheats +
  `developermodeon`, ada checkbox gate di UI).

## v1.12.4

- **Build No Resource + Instant Build (BuildHack)**: memakai flag game
  aslinya `Cheats.Creative` (yang di-toggle command console `buildhack`).
  Plugin BepInEx: `F8`/`F9` + config `BuildNoResource`/`InstantBuild`,
  di-OR ke satu field `Cheats.Creative` via reflection. Trainer external:
  slot `F8`/`F9` type byte (tipe byte/bool baru di Value Finder) untuk
  flag yang sama; VR toggle pindah `F9` → `F10`. Keduanya memang satu
  switch di game: tanpa resource dan pengisian blueprint super cepat
  saat tombol Build ditahan.

## v1.12.3

- Rilis: plugin BepInEx kini juga tersedia sebagai asset terpisah langsung
  di halaman rilis — `TheForestTrainer-BepInEx.zip` (+ `.sha256`) dan
  `TheForestTrainer.dll` standalone, selain tetap ada di dalam zip utama.
  Versi plugin (BepInPlugin) naik ke 1.12.3.

## v1.12.2

- **Versi plugin BepInEx (copy-file)**: `BepInEx/plugins/TheForestTrainer.dll`
  di dalam zip rilis — copy ke `The Forest\BepInEx\plugins\`, dimuat BepInEx
  saat game start. Cheat sama (F1 God, F2 Stamina, F3 Hunger, F4 Thirst,
  F5 Sanity, F6 Armor, F7 Fly), nilai & kecepatan Fly diatur di
  `BepInEx/config/jovanrgb.theforesttrainer.cfg`. Plugin membaca
  `PlayerStats`/input/player lewat reflection, jadi di-compile di CI tanpa
  file game proprietari (referensi BepInEx resmi + stub UnityEngine
  compile-time yang tidak ikut di-ship). Target `TheForest.exe` (BepInEx
  Mono); VR tetap lewat trainer external.
- `INSTALL-BepInEx.txt` di zip rilis berisi langkah pasang copy-file.

## v1.12.1

- **Fly Mode (F7)**: temukan alamat Player Y dari koordinat overlay F2 game
  lewat XYZ scan (triple float X/Y/Z, toleransi +/-1.5), refine dengan pindah
  tempat + re-scan, lalu "Use XYZ result as Fly Y". Fly menulis Y di ~100 Hz:
  `Space` naik, `Ctrl/C` turun, kecepatan (m/s) bisa diatur; arah horizontal
  tetap kontrol game (WASD/stick). VR Companion: gamepad `RB` toggle Fly,
  `A` naik, `B` turun. Alternatif: pakai entry Y hasil Value Finder lewat
  "Use selected entry as Fly Y".
- Dokumentasi: bagian keamanan Steam (VAC/server/save) dan perbedaan sistem
  trainer external vs mod copy-file (BepInEx Pack / Mods).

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
