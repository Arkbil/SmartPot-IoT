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
| BH1750 1 / 2 | SDA 21, SCL 22, suplai 3,3 V; ADDR ke GND untuk 0x23 / 3V3 untuk 0x5C |
| Relay pompa | GPIO 23, aktif HIGH seperti sebelumnya. Firmware menahan LOW (OFF). |
| PWM merah / biru / putih / far-red | 25 / 26 / 27 / 32 |

**Ultrasonik 5 V:** satukan ground DC. Jangan sambungkan ECHO 5 V langsung ke GPIO. Gunakan level shifter 5 V → 3,3 V bila tidak memakai pembagi resistor. Jika keluaran modul memang sudah 3,3 V, periksa spesifikasinya sebelum menyambungkan. Selama ECHO belum aman, matikan daya dan putuskan jalur ECHO sebelum menghidupkan perangkat. Setelan perangkat lunak tidak melindungi pin dari tegangan berlebih.

Kedua TRIG bergantian, dengan jeda minimum 70 ms. Kirim `ULTRA ON` hanya setelah kedua jalur ECHO dipastikan aman. Pengaktifan disimpan di NVS. `ULTRA OFF` menghentikan pemicuan. Jarak lampu tidak digunakan untuk level air atau tinggi tanaman. Ukur referensi lampu-ke-media masing-masing pot sebelum menghitung tinggi.

Pompa terkunci OFF, termasuk untuk `PUMP ON` dan `PUMP AUTO`, sampai ada pemeriksaan level air dan aturan penyiraman. GPIO 17 tidak dikonfigurasi oleh firmware ini.

## Menyiapkan dan menguji sensor

1. **DS18B20:** beri label fisik pada kedua probe. Saat daya mati, sambungkan hanya probe A. Nyalakan dan jalankan `DS LIST`; salin ROM yang muncul ke `DS BIND 1 <ROM>`. Ulangi untuk probe B dengan `DS BIND 2 <ROM>`. Sambungkan keduanya saat daya mati, nyalakan, tunggu beberapa detik, lalu jalankan `STATUS`. Hangatkan probe A saja dan pastikan suhu 1 yang berubah. Ulangi untuk B, lalu restart untuk memastikan ROM tetap pada slotnya. `DS CLEAR 1` atau `DS CLEAR 2` mengosongkan pemetaan yang salah. Probe yang belum dipetakan tampil tanpa data.
2. **Soil moisture:** lihat ADC mentah di `STATUS`. Mulai dari kalibrasi kering 3800 dan basah 1500. Ukur setiap sensor dan simpan dengan `SOIL CAL 1 <kering> <basah>` atau `SOIL CAL 2 <kering> <basah>`. Ubah kondisi media satu pot saja dan periksa kanalnya. Input analog terbuka dapat mengambang; pakai `SOIL 1 OFF` atau `SOIL 2 OFF` untuk probe yang tidak dipasang, lalu `ON` setelah tersambung. ADC pada rel 0 atau 4095 dianggap tidak valid; kelembapan terkalibrasi 0% tetap valid.
3. **BH1750:** tutup sensor A saja, pastikan lux 1 turun, lalu ulangi untuk B. Lux 0 pada kondisi gelap tetap diperlihatkan. Lux BH1750 tidak memverifikasi paparan far-red 730 nm.
4. **Ultrasonik:** setelah level ECHO aman, kirim `ULTRA ON`. Letakkan target datar pada jarak berbeda di tiap sensor dan gerakkan satu target saja. Periksa `Jarak lampu 1` dan `Jarak lampu 2`. Uji satu sensor dilepas saat daya mati. Timeout dikirim sebagai null dan pengukuran partner tetap berjalan.
5. **Pompa dan LED:** dengan beban pompa dilepas, cek relay selalu OFF saat boot serta saat mengirim `PUMP ON`. Uji empat slider dengan intensitas yang sudah aman bagi rangkaian, lalu cocokkan PWM di `STATUS` dan dashboard. `LED <R> <B> <W> <FR>` mengizinkan tes lokal dengan nilai 0–255; `LED AUTO` kembali mengikuti perintah website. Mode HST tetap mengikuti profil, tanggal tanam, dan jam WIB dari firmware yang ada.

`WIFI <SSID>|<PASSWORD>` mengonfigurasi Wi-Fi jika belum disimpan. Bluetooth `ESP32_PlantGrowth` aktif sekitar 60 detik sejak boot sebelum HTTPS dimulai. `BT OFF` mengakhiri sesi lebih awal. `STATUS` dan `HELP` tersedia lewat USB kapan saja.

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
