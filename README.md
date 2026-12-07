# Smart Pot IoT — eksperimen dua pot

Sensor 1 milik **Pot A (tanpa far-red)**. Sensor 2 milik **Pot B (dengan far-red)**. Merah, biru, dan putih tetap memakai kontrol yang sama. Arahkan keluaran far-red secara fisik ke Pot B saja.

## Firmware dan pinout

Buka [TA_Final.ino](TA_Final/TA_Final.ino) di Arduino IDE.

Pilih **ESP32 Dev Module** dan partisi **Huge APP**. Pustaka: ArduinoJson 7.x, OneWire, DallasTemperature, dan BH1750 oleh Christopher Laws. Serial Monitor 115200 baud dengan New Line.

| Perangkat | GPIO / alamat |
|---|---|
| Jarak lampu 1 | TRIG 18, ECHO 19 |
| Jarak lampu 2 | TRIG 4, ECHO 36/VP |
| Soil moisture 1 / 2 | AO 35 / 34, suplai 3,3 V |
| DS18B20 1 / 2 | DQ bersama di 13, suplai 3,3 V, satu pull-up DQ 4,7 kΩ ke 3,3 V |
| BH1750 1 / Pot A | Wire, SDA 14, SCL 33, ADDR ke GND (0x23) |
| BH1750 2 / Pot B | Wire1, SDA 22, SCL 21, ADDR ke GND (0x23) |
| Relay pompa | GPIO 23, aktif HIGH seperti sebelumnya. Firmware menahan LOW (OFF). |
| PWM merah / biru / putih / far-red | 25 / 26 / 27 / 32 |

**Ultrasonik 5 V:** satukan ground DC. Jangan sambungkan ECHO 5 V langsung ke GPIO. Gunakan level shifter 5 V → 3,3 V bila tidak memakai pembagi resistor. Jika keluaran modul memang sudah 3,3 V, periksa spesifikasinya sebelum menyambungkan. Selama ECHO belum aman, matikan daya dan putuskan jalur ECHO sebelum menghidupkan perangkat. Setelan perangkat lunak tidak melindungi pin dari tegangan berlebih.

Kedua ultrasonik aktif setiap boot. TRIG dipicu bergantian dengan jeda minimum 70 ms. `ULTRA OFF` menjeda pengukuran sampai restart atau `ULTRA ON`. Jarak lampu terpisah dari logika pompa. Ukur referensi lampu-ke-media masing-masing pot sebelum menghitung tinggi tanaman.

Pompa terkunci OFF, termasuk untuk `PUMP ON` dan `PUMP AUTO`, sampai ada pemeriksaan level air dan aturan penyiraman. GPIO 17 tidak dikonfigurasi oleh firmware ini.

## Menyiapkan dan menguji sensor

1. **DS18B20:** sambungkan probe saat daya mati, lalu nyalakan ESP32. Firmware mengisi slot kosong dengan ROM valid secara berurutan dan menyimpannya di NVS. Jalankan `STATUS` untuk melihat suhu dan ROM per slot. Hangatkan satu probe dan pastikan suhu pot yang sesuai berubah. Jika label fisik tertukar, catat ROM lewat `DS LIST`, kosongkan dua slot dengan `DS CLEAR 1` dan `DS CLEAR 2`, lalu ikat ROM yang benar dengan `DS BIND 1 <ROM>` dan `DS BIND 2 <ROM>` sebelum restart. Slot yang kosong akan diisi lagi saat boot. Jika probe yang sudah terikat dilepas, slotnya tetap tersimpan dan bacaannya kosong.
2. **Soil moisture:** lihat ADC mentah di `STATUS`. Mulai dari kalibrasi kering 3800 dan basah 1500. Ukur setiap sensor dan simpan dengan `SOIL CAL 1 <kering> <basah>` atau `SOIL CAL 2 <kering> <basah>`. Ubah kondisi media satu pot saja dan periksa kanalnya. Input analog terbuka dapat mengambang; pakai `SOIL 1 OFF` atau `SOIL 2 OFF` untuk probe yang tidak dipasang, lalu `ON` setelah tersambung. ADC pada rel 0 atau 4095 dianggap tidak valid; kelembapan terkalibrasi 0% tetap valid.
3. **BH1750:** kedua bus berjalan pada 25 kHz. Modul berbagi 3,3 V dan GND dengan empat jalur SDA/SCL terpisah. Saat boot, pastikan setiap bus menampilkan `probe 0x23 -> 0` dan `begin() OK`. Jalankan `STATUS`, tutup sensor A saja, pastikan Lux 1 turun, lalu ulangi untuk Lux 2. Lux 0 pada kondisi gelap tetap diperlihatkan. Lux BH1750 tidak memverifikasi paparan far-red 730 nm.
4. **Ultrasonik:** pastikan kedua pembagi tegangan ECHO terpasang, lalu nyalakan ESP32. Letakkan target datar pada jarak berbeda di tiap sensor dan gerakkan satu target saja. Periksa `Jarak lampu 1` dan `Jarak lampu 2` di `STATUS`. Uji satu sensor dilepas saat daya mati. Timeout dikirim sebagai null dan sensor pasangannya tetap terbaca.
5. **Pompa dan LED:** dengan beban pompa dilepas, cek relay selalu OFF saat boot serta saat mengirim `PUMP ON`. Uji empat slider dengan intensitas yang sudah aman bagi rangkaian, lalu cocokkan PWM di `STATUS` dan dashboard. `LED <R> <B> <W> <FR>` mengizinkan tes lokal dengan nilai 0–255; `LED AUTO` kembali mengikuti perintah website. Mode HST tetap mengikuti profil, tanggal tanam, dan jam WIB dari firmware yang ada.

`WIFI <SSID>|<PASSWORD>` menyimpan kredensial ke NVS dan menjadwalkan perpindahan jaringan. Firmware menuntaskan pemutusan STA lama sebelum mencoba kredensial baru. Setiap percobaan menunggu hingga 25 detik dan percobaan ulang dijadwalkan 10 detik setelah STA berhenti. Kode `[WIFI] Disconnect reason=<kode>` dicetak ke log tanpa password. Jika jaringan sudah tersimpan, ESP32 mencoba Wi-Fi dengan hemat daya dimatikan sebelum memulai sensor dan Bluetooth. Sensor dan jendela konfigurasi Bluetooth `ESP32_PlantGrowth` dimulai setelah koneksi pertama berhasil atau percobaannya selesai. Jika belum ada kredensial, sensor dan Bluetooth dimulai langsung. Jendela Bluetooth berlangsung 60 detik sebelum HTTPS dimulai. `BT OFF` mengakhiri sesi lebih awal. `STATUS` dan `HELP` tersedia lewat USB kapan saja.

## Supabase dan dashboard

Untuk database yang sudah memakai skema Smart Pot, jalankan [supabase-two-pots.sql](https://github.com/Arkbil/SmartPot_Website_TA/blob/main/supabase-two-pots.sql) sebelum upload firmware. Skema dasar dan perluasan lama dibutuhkan bila proyek Supabase masih baru. Untuk log diagnostik Wi-Fi yang belum disiapkan, jalankan [supabase-serial-monitor.sql](https://github.com/Arkbil/SmartPot_Website_TA/blob/main/supabase-serial-monitor.sql).

| Pengukuran | Pot A / sensor 1 | Pot B / sensor 2 |
|---|---|---|
| Kelembapan tanah (%) | `kelembapan_tanah` | `kelembapan_tanah_2` |
| Suhu tanah (°C) | `suhu_tanah` | `suhu_tanah_2` |
| Cahaya (lux) | `intensitas_cahaya` | `intensitas_cahaya_2` |
| Jarak lampu (cm) | `jarak_lampu_1` | `jarak_lampu_2` |

Jarak air dikirim sebagai null. Data jarak air, tajuk, dan tinggi lama tetap tersimpan. Status pompa baru selalu false. Kode dashboard ada di [SmartPot_Website_TA](https://github.com/Arkbil/SmartPot_Website_TA). Jalankan `npm start` di folder itu dan buka `http://localhost:3000/#sensors`. Cocokkan data dari `STATUS` dengan dua kartu, tabel, grafik dan CSV. Pastikan satu bacaan null tidak menghilangkan telemetri pot lain.

GET kontrol LED, POST telemetri, dan RPC log diagnostik tetap menggunakan jalur HTTPS prototipe yang sudah ada. Log jarak jauh tetap membutuhkan login dashboard.

## Diagnosis dari website

Untuk upload melalui kabel USB, lepaskan suplai step-down dari ESP32 terlebih dahulu. Setelah upload, cabut USB, sambungkan kembali step-down, lalu nyalakan ESP32. Login ke dashboard dan buka **Serial Monitor > Log ESP32 lewat Wi-Fi**. Tidak perlu tombol USB atau perintah serial. Jika konfigurasi Wi-Fi sudah tersimpan, log muncul setelah perangkat terhubung dan jendela Bluetooth 60 detik selesai.

- `[DIAG BOOT]` memuat jumlah ROM valid dan mapping kedua pot saat menyala. `[DIAG]` diperbarui setiap sekitar 15 detik. Kedua ringkasan dikirim bersama log melalui RPC yang sama.
- Untuk suhu Pot B, **slot belum dipetakan** berarti belum ada ROM yang disimpan untuk slot itu. **ROM terpetakan, sensor tidak terdeteksi** berarti ROM tersebut tidak muncul pada pencarian bus. **Konversi belum selesai** berarti bacaan pertama belum siap. **Bacaan gagal** berarti ROM ditemukan, tetapi hasil bacaan tidak valid. Status **valid** menampilkan suhu dalam °C.
- Untuk jarak Pot B, **ECHO timeout / tidak ada pulsa** berarti ESP32 tidak menerima pulsa sebelum 30 ms. Jika pulsa diterima, log menampilkan durasi dalam mikrodetik dan jarak mentah dalam cm. Jarak di luar 2–400 cm dikirim sebagai `null`.
- **POST terakhir** menampilkan kedua nilai Pot B yang dikirim dan hasil request. `HTTP 201` berarti Supabase menerima barisnya. Jika hasilnya `201` dengan `null`, cocokkan dengan diagnosis sensor. Jika hasilnya `201` dengan angka, cocokkan dengan bacaan Pot B dan waktu telemetri terbaru di dashboard.

## Diagnosis koneksi Wi-Fi dari posisi pemasangan

Buka [WifiConnectProbe.ino](diagnostics/WifiConnectProbe/WifiConnectProbe.ino). Gunakan **ESP32 Dev Module** dengan partisi **Huge APP**, matikan opsi **Erase All Flash Before Sketch Upload**, dan lepaskan suplai step-down sebelum menghubungkan USB. Upload ke board yang sama, buka Serial Monitor pada 115200 baud, lalu tekan EN sekali.

Sketch membaca SSID dan password yang sudah disimpan firmware. Baris `[SCAN]` menunjukkan apakah ESP32 melihat target, kanal, serta RSSI. Baris `[RESULT]` melaporkan koneksi atau timeout. Firmware ini khusus uji Wi-Fi. Upload kembali `TA_Final.ino` setelah pengujian untuk melanjutkan operasi Smart Pot.

Jika percobaan otomatis gagal, kirim `TEST <password hotspot>` melalui Serial Monitor dengan **New Line**. Gunakan password dari pengaturan hotspot saat ini. Sketch menampilkan apakah input sama dengan password tersimpan, lalu mencoba autentikasi ke SSID yang sama. Password baru hanya ditulis ke NVS setelah koneksi berhasil. Bagikan baris respons `[TEST]` dan `[RESULT]` saja.
