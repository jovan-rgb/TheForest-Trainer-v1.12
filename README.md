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
TheForestTrainer-v1.12.exe                 <- trainer external (Default + VR)
profiles/v112-default.ini
profiles/v112-vr.ini
BepInEx/plugins/TheForestTrainer.dll       <- plugin BepInEx (copy-file, TheForest.exe)
INSTALL-BepInEx.txt                        <- cara pasang plugin-nya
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
- **Fly Mode (`F7`)**: alamat Player Y ditemukan dari koordinat overlay `F2`
  game lewat XYZ scan, lalu Y ditulis di ~100 Hz (`Space` naik, `Ctrl/C` turun,
  kecepatan m/s bisa diatur; gamepad VR: `RB` toggle, `A`/`B` naik/turun).
- **VR Companion Mode**: window jadi topmost; hotkey gamepad Xbox-style via
  XInput — D-Pad/X/Y/A/B toggle slot, `Start` show/hide window, `Back` toggle
  VR mode. Keyboard tetap jalan.
- **Persistensi** `trainer.ini` di folder exe: nilai freeze, status ON/OFF,
  dan entry custom yang module-relative ikut tersimpan antar sesi.
- **BuildHack (`F8`/`F9`)**: No Resource + Instant Build — satu flag game
  yang sama (`Cheats.Creative`, seperti command console `buildhack`).
  `F8` Build No Resource, `F9` Instant Build; di external trainer keduanya
  menyalakan/mematikan flag yang sama (game memang hanya punya satu flag).
- **Add Item (pilih item)**: dropdown ±230 item di trainer external
  (command `additem <id>` lewat dev console game), atau config
  `Items.AddItemId` + `F10` di plugin BepInEx.
- Hotkey global: `INSERT` show/hide, `END` keluar, `F10` toggle VR mode
  (sebelumnya F9), `F7` Fly.

## Fly Mode (F7)

Trainer menulis/membekukan koordinat **Y** pemain saja; gerakan horizontal
tetap dari kontrol game (WASD / stick), jadi kamu terbang sambil berjalan
seperti biasa.

1. Aktifkan debug overlay koordinat game: di menu utama ketik
   `developermodeon`, masuk game, tekan `F2` — catat angka **X/Y/Z**-nya.
2. Di trainer, isi X/Y/Z di baris **FLY** dengan angka itu, klik
   **Scan / Re-scan XYZ**. Trainer mencari triple float (X,Y,Z berurutan,
   toleransi ±1.5 karena overlay membulatkan angka) di memori game.
3. Jalanlah ke tempat lain beberapa meter, update X/Y/Z dari `F2`, klik
   **Scan / Re-scan XYZ** lagi untuk menyaring kandidat. Ulangi sampai
   tersisa **1 kandidat**, lalu klik **Use XYZ result as Fly Y**
   (double-click kandidatnya juga bisa).
   Alternatif: temukan Y lewat Value Finder seperti stat lain, jadikan entry,
   pilih entry-nya, lalu klik **Use selected entry as Fly Y**.
4. Tekan **`F7`** (atau tombol Toggle Fly) untuk mulai terbang:
   `Space` = naik, `Ctrl`/`C` = turun, tanpa tombol = melayang diam.
   Kecepatan naik/turun diatur di kotak **Speed (m/s)**.
   Di VR Companion Mode: gamepad `RB` toggle Fly, tahan `A` naik, `B` turun.
5. Tekan `F7` lagi untuk mendarat. Nyalaikan juga **God Mode (F1)** supaya
   tidak mati kena fall damage saat mendarat.

Catatan: alamat Y hasil scan bersifat sesi (heap) — setelah game ditutup
biasanya harus scan XYZ ulang. Jangan klik freeze untuk entry
`Fly: Player Y`; entry itu khusus penanda alamat Fly, bukan freeze biasa.

## Build No Resource + Instant Build (BuildHack)

Dua fitur ini di game aslinya **satu flag yang sama**: `Cheats.Creative`,
yang juga di-toggle command console `buildhack on/off`. Flag itu yang
membuat blueprint tidak memeriksa/memakan resource, dan membuat
pengisian ingredient jadi sangat cepat saat tombol Build ditahan
(kira-kira per 0,065 detik per ingredient — itulah "instant" versi game).

- **Plugin BepInEx**: `F8` = Build No Resource, `F9` = Instant Build
  (atau toggle `BuildNoResource`/`InstantBuild` di config). Keduanya
  di-OR ke `Cheats.Creative`, jadi salah satu ON saja sudah mengaktifkan
  keduanya — persis seperti `buildhack on` di console game.
- **Trainer external**: slot `F8`/`F9` juga satu switch yang sama.
  Sekali saja temukan alamat byte flag-nya:
  1. Di game, aktifkan dev console (`developermodeon` di menu utama,
     `F1` in-game) lalu ketik `buildhack off` (pastikan mati dulu).
  2. Di trainer, Value Finder tipe **byte/bool**, value `0` → **First Scan**.
  3. Di game ketik `buildhack on` → di trainer mode **Exact** value `1` →
     **Next Scan**. Balik `buildhack off` → Next Scan exact `0`, ulangi
     sampai tersisa 1 hasil.
  4. Tambahkan hasil itu ke freeze list dengan nilai `1` — atau tempel
     alamatnya ke slot Build lewat profile `.ini` bila sudah dapat
     pattern/pointer-nya.
  
  Setelah itu `F8`/`F9` (atau entry byte itu) menyalakan flag-nya;
  mematikannya menulis `0` lagi sehingga biaya resource normal kembali.

## Add Item - pilih item (bukan cuma semua item)

Item bisa **dipilih satu-satu pakai ID**, sama seperti command console
game `additem <itemId>`:

- **Plugin BepInEx**: atur `Items.AddItemId` dan `Items.AddItemAmount`
  di `BepInEx/config/jovanrgb.theforesttrainer.cfg`, lalu tekan **`F10`**
  in-game. Amount `0` = penuh seperti console `additem` (100000, game
  yang membatasi sesuai storage). Nama item divalidasi dari database
  game (`ItemDatabase`) dan ditulis ke log. **Pakai nama juga bisa**:
  isi `Items.AddItemName` (mis. `katana` atau `crafted bow`, tidak
  case-sensitive) — nama didahulukan dari ID dan diresolve ke ID lewat
  `ItemDatabase.ItemIdByName` game. Kosongkan untuk memakai ID.
- **Trainer external**: panel **ADD ITEM** berisi dropdown ±230 item
  (nama + ID, dari tabel publik commands.gg/theforest/items). Pilih item
  berdasarkan namanya, tick **"Dev console aktif"**, klik **Add Item** —
  secara default trainer mengirim ID, tapi dengan checkbox
  **"Kirim pakai nama"** ia mengirim nama itemnya (console game memang
  menerima `additem <itemName|itemId>`, termasuk nama multi-kata).
  Trainer akan focus ke
  window game, membuka dev console, mengetik `additem <id>`, Enter, lalu
  menutup console. Syaratnya sama seperti memakai console sendiri:
  *Options > Gameplay = Allow Cheats ON* dan ketik `developermodeon`
  di menu utama. Jumlahnya selalu penuh seperti console `additem`.

Ini beda dengan **Item Hack** (`itemhack on` di game: item yang sudah
dimiliki minimal 1 tidak akan habis terpakai) dan beda dengan
**addallitems** (semua item sekaligus).

## Aman dipakai di Steam?

- **VAC ban**: The Forest **bukan game VAC-secured** — tidak ada fitur
  anti-cheat/VAC di halaman Steam-nya dan VAC tidak aktif untuk game ini,
  jadi trainer single-player ini tidak memicu VAC ban di profil Steam.
  (Bandingkan CS2/Rust/dll yang memang VAC-secured.)
- **Tetap ada risikonya, jadi pakai begini:**
  - **Single-player / co-op privat dengan izin host saja.** Host server
    bisa kick/ban SteamID kamu dari world/server-nya kapan pun kalau tidak
    suka — itu ban per-server, bukan ban Steam. Jangan pakai di server
    publik/dedicated milik orang tanpa izin.
  - **Tutup trainer ini sebelum main game lain** yang memakai anti-cheat
    (EAC / BattlEye / Vanguard / VAC). Jangan biarkan terbuka di background
    saat membuka game online kompetitif.
  - **Backup save dulu** (folder save lokal; hati-hati Steam Cloud bisa
    menimpa backup). Freeze ke alamat yang salah bisa merusak save/crash.
- Ini alat komunitas untuk single-player, bukan jaminan dari Valve/Endnight —
  tidak ada tool pihak ketiga yang bisa dijanjikan "100% aman" secara mutlak.

## Bedanya dengan mod sistem copy-file (BepInEx Pack / Mods)

Trainer ini **bukan** mod copy-file. Sistemnya beda:

| | Trainer ini (external) | Mod BepInEx / ModAPI / MelonLoader |
|---|---|---|
| Bentuk | `TheForestTrainer-v1.12.exe` + folder `profiles/` | File `.dll` (BepInEx/MelonLoader) atau `.mod` (ModAPI) |
| Cara pasang | Ekstrak zip di folder mana pun (mis. Desktop), jalankan exe-nya. **Tidak ada yang di-copy ke folder game**, file game tidak diubah. | Copy isi pack ke folder game `...\steamapps\common\The Forest\`, lalu copy DLL mod ke `BepInEx\plugins\` (BepInEx) / folder `Mods\` (MelonLoader) / `.mod` ke `mods\TheForest\` di folder ModAPI (ModAPI). Loader-nya yang memuat DLL saat game start. |
| Kerja | Proses terpisah, membaca/menulis memori game dari luar | Kode jalan **di dalam** proses game |
| Uninstall | Hapus folder trainer saja | Hapus file dari folder game / `Verify integrity` di Steam |

Jadi kalau yang kamu maksud "pasang di BepInEx pack pakai copy file", itu
jalur lain yang tidak dipakai trainer external ini — trainer external
sengaja tidak menyentuh file game sama sekali dan tetap jalan di VR.

Tapi rilis ini sekarang menyediakan **kedua versi**: selain exe external,
ada juga **`BepInEx/plugins/TheForestTrainer.dll`** — plugin BepInEx 5
(copy-file) dengan cheat yang sama (F1–F7: God, Stamina, Hunger, Thirst,
Sanity, Armor, Fly), diatur lewat
`BepInEx/config/jovanrgb.theforesttrainer.cfg`. Pasangnya persis sistem
copy-file di atas: copy DLL itu ke folder game
`...\The Forest\BepInEx\plugins\`, jalankan game lewat Steam.
Detailnya ada di `INSTALL-BepInEx.txt` di dalam zip rilis. Di halaman
Release, plugin ini juga tersedia sebagai asset terpisah
`TheForestTrainer-BepInEx.zip` dan DLL standalone `TheForestTrainer.dll`,
jadi bisa diunduh langsung tanpa mengambil zip utama.
Plugin ini menargetkan `TheForest.exe` (BepInEx Mono); untuk VR tetap
pakai trainer external di atas, yang memang dibuat attach ke
`TheForestVR.exe`.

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
- **Attached, F1–F6 di-ON tapi tidak terjadi apa-apa (external)** → preset
  `F1–F6` tidak punya alamat bawaan: `Pattern=` di profile memang kosong,
  jadi preset harus diresolve dulu (AOB/pointer di `.ini`, atau temukan
  alamatnya pakai Value Finder lalu tambahkan sebagai entry Custom).
  Kotak Log trainer sekarang menampilkan alasan persisnya per entry.
  Log juga sempat kosong total di versi lama (bug `ES_READONLY`) dan base
  modul bisa `0x0` kalau attach tepat saat game baru dibuat — keduanya
  sudah diperbaiki; bila status masih `Base 0x0`, restart trainer-nya.
  Untuk multiplayer, sebagian stat adalah milik host — freeze lokal bisa
  ditimpa host. Jalur yang paling reliable adalah plugin BepInEx
  (flag resmi `Cheats.GodMode/InfiniteEnergy/NoSurvival` + field asli
  `Health/Stamina/Fullness/Thirst/Sanity.CurrentSanity/Armor`), tetap
  hanya untuk co-op privat seizin host.
- **Setelah game restart, custom (heap) hilang** → alamat heap berubah tiap
  launch; scan ulang (2 langkah). Entry module-relative & AOB/pointer tersimpan
  otomatis.

## Lisensi

MIT — lihat `LICENSE`. The Forest adalah game milik Endnight Games; repo ini
hanya alat bantu single-player buatan komunitas, bukan produk resmi.
