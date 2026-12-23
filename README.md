# The Forest Trainer v1.12 — Default + VR

External trainer untuk **The Forest v1.12** (Steam), di-compile di GitHub Actions
(`windows-latest`, MSVC x64 via CMake). Mendukung dua executable game-nya:

| Profile | Executable | Keterangan |
|---|---|---|
| `v1.12 Default` | `TheForest.exe` | Flat-screen / layar biasa |
| `v1.12 VR` | `TheForestVR.exe` | VR — executable terpisah di build PCVR/SteamVR |

Trainer ini **external murni** (`ReadProcessMemory`/`WriteProcessMemory`): tanpa
DLL injection dan tanpa hook render/DirectX, jadi compositing SteamVR tidak
terganggu. Karena itu aman dipakai bareng mode VR — prosesnya memang di-attach
ke `TheForestVR.exe`, bukan ke `TheForest.exe`.

> **Single-player / offline saja.** Jangan dipakai untuk merusak permainan
> co-op orang lain. Pakai risiko sendiri — backup save dulu. Trainer ini bukan
> buatan Endnight dan tidak berafiliasi dengan mereka.

## Download

Release terbaru (zip + SHA256) ada di tab **Releases** repo ini.
Isi zip:

```
TheForestTrainer-v1.12.exe
profiles/v112-default.ini
profiles/v112-vr.ini
README.md / CHANGELOG.md / LICENSE
```

## Fitur

- **Auto-attach** ke `TheForest.exe` / `TheForestVR.exe` / `TheForest_DX11.exe`
  sesuai profile terpilih (polling otomatis, attach ulang setelah game restart).
- **6 slot preset** — Health (God Mode), Stamina, Hunger, Thirst, Sanity, Armor
  — toggle freeze pakai klik dua kali, tombol `F1`–`F6`, atau Numpad `1`–`6`.
- **Resolusi alamat berlapis** per entry (di file `profiles/*.ini`):
  1. **AOB pattern** (`Pattern=` + `PatternOffset=`) di-scan di modul utama game.
  2. **Pointer chain** (`PointerModule=` + `PointerOffsets=`, support 32/64-bit
     target — bitness dideteksi dari PE header game).
  3. **Module-relative / Value Finder** — alamat hasil scan kamu sendiri.
- **Value Finder gaya Cheat Engine**: tipe `float/double/int32/int64`, mode
  Exact / Changed / Unchanged / Increased / Decreased / Increased-by /
  Decreased-by. Scan jalan di thread terpisah (UI tidak freeze).
- **Freeze engine** menulis nilai tiap 50 ms untuk entry yang ON.
- **VR Companion Mode**: window jadi topmost; hotkey gamepad Xbox-style via
  XInput — D-Pad/X/Y/A/B toggle slot, `Start` show/hide window, `Back` toggle
  VR mode. Keyboard tetap jalan.
- **Persistensi** `trainer.ini` di folder exe: nilai freeze, status ON/OFF,
  dan entry custom yang module-relative ikut tersimpan antar sesi.
- Hotkey global: `INSERT` show/hide, `END` keluar, `F9` toggle VR mode.

## Cara pakai

1. Jalankan The Forest (atau The Forest VR lewat SteamVR), load save sampai
   masuk in-game.
2. Jalankan `TheForestTrainer-v1.12.exe`. Kalau attach gagal, **Run as
   Administrator**.
3. Pilih profile yang cocok (Default / VR). Status harus berubah jadi
   `Attached: TheForestVR.exe PID ...` (VR) atau `TheForest.exe` (Default).
4. Isi alamat tiap stat dengan Value Finder (tutorial di bawah), lalu atur
   nilai freeze-nya dan toggle ON.

### Kenapa preset awalnya "not found"?

Sengaja: trainer ini **tidak** mengarang signature AOB yang belum terverifikasi.
Signature basi yang salah match bisa menulis ke alamat yang salah. Jadi preset
kosong dulu, dan kamu isi alamatnya sekali lewat Value Finder — setelah satu
hasil ditemukan, entry-nya jadi permanen untuk sesi itu (dan tersimpan kalau
alamatnya module-relative). Kalau kamu punya AOB/pointer chain v1.12 yang
terverifikasi, tempel saja ke `profiles/*.ini` (format di bawah) — lain kali
trainer langsung resolve sendiri.

## Tutorial Value Finder (cara freeze Health, contoh)

1. Di kanan trainer: tipe `float`, isi kotak value dengan nilai Health kamu
   sekarang (cek di HUD/game; contoh `100`), klik **First Scan**.
   Semakin spesifik nilainya, semakin sedikit hasilnya.
2. Di game, buat Health berubah dengan cara yang jelas (jatuh / kena musuh →
   turun, atau makan/heal → naik). Jangan berubah lagi.
3. Balik ke trainer, mode `Decreased` (atau `Increased`), klik **Next Scan**.
4. Ulangi langkah 2–3 sampai tersisa **1 result** (atau sedikit, lalu bedakan
   dengan `Changed`/`Unchanged`).
5. Klik result-nya → **Add result to freeze list**.
6. Pilih entry baru itu, isi **Freeze value** (mis. `100`), klik
   **Apply to selected**, lalu double-click entry-nya (atau tekan `F1` dst.
   sesuai nomor slot) sampai statusnya `[ON ]`.
7. Ganti nama metodenya untuk stat lain: Stamina / Hunger / Thirst / Sanity /
   Armor — polanya sama persis, cuma momen & arah perubahannya diganti
   (lari untuk stamina, makan untuk hunger, minum untuk thirst, dll).

Tips: hasil ribuan artinya nilai awalmu umum (mis. `100` di banyak tempat).
Persempit dengan kombinasi: ubah nilai → Next Scan `Increased by`/`Decreased by`
dengan selisihnya, atau scan ulang kondisinya.

## Format profile (`profiles/*.ini`)

```ini
[Profile]
Name=v1.12 VR (TheForestVR.exe)
Processes=TheForestVR.exe,TheForest.exe,TheForest_DX11.exe
Module=TheForestVR.exe
EntryCount=6

[Entry1]
Name=Health (God Mode)
Type=float
Pattern=48 8B 05 ?? ?? ?? ??   ; AOB, "??" = wildcard. Kosongkan untuk skip.
PatternOffset=0                ; boleh negatif, mis. -8
PointerModule=                 ; mis. TheForestVR.exe (untuk pointer chain)
PointerOffsets=0x10,0x28,0x0   ; rantai offset; kosongkan untuk skip
FreezeValue=100
```

Trainer membaca `profiles/` di sebelah `.exe` (fallback: folder kerja). File
`.ini` yang diedit langsung dipakai di run berikutnya.

## Build sendiri

Butuh Windows + Visual Studio (MSVC) + CMake 3.20+:

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
./build/bin/Release/test_core.exe   # unit test logic inti (AOB, finder)
build\bin\Release\TheForestTrainer-v1.12.exe
```

CI di repo ini melakukan hal yang sama di `windows-latest` setiap push ke
`main` (workflow **Build**), dan membuat Release + zip + SHA256 setiap tag
`v*` di-push (workflow **Release**).

Struktur:

```
src/main.cpp       GUI Win32 + attach, freeze thread, finder, XInput VR hotkeys
src/core.hpp       Logic platform-independent: AOB parse/match, encode nilai, finder compare
tests/test_core.cppUnit test untuk core.hpp (dijalankan CI)
profiles/          Profile Default (TheForest.exe) & VR (TheForestVR.exe)
.github/workflows/ build.yml (tiap push) + release.yml (tiap tag v*)
```

## Troubleshooting

- **"OpenProcess failed"** → jalankan trainer sebagai Administrator; pastikan
  game sudah jalan dan profile-nya cocok (VR harus `TheForestVR.exe`).
- **Attach ke exe yang salah** → ganti combo Profile di atas; VR dan flat-screen
  adalah dua binary berbeda, alamat heap-nya tidak bisa saling pakai.
- **Hasil finder ribuan** → lihat Tips di atas; jangan Add sebelum tersisa
  sedikit hasil, nanti freeze-mu menulis ke alamat yang salah.
- **Freeze tidak berpengaruh** → pastikan entry `[ON ]`, alamatnya resolved
  (bukan `not found`), dan nilai di game memang tipe yang sama (float). Stats
  survival The Forest umumnya `float`.
- **Setelah game restart, custom (heap) hilang** → alamat heap berubah tiap
  launch; scan ulang (2 langkah). Entry module-relative & AOB/pointer tersimpan
  otomatis.

## Lisensi

MIT — lihat `LICENSE`. The Forest adalah game milik Endnight Games; repo ini
hanya alat bantu single-player buatan komunitas, bukan produk resmi.
