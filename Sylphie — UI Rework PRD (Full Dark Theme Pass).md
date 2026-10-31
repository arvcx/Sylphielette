# Sylphie — UI Rework PRD (Full Dark Theme Pass)

*PRD untuk AI coding agent (Claude Code / dll) — rework visual di SEMUA tab, bukan cuma Proxy. Style gelap dipertahankan, bukan rebrand total.*

## 1. Tujuan

Sylphie sudah jalan secara fungsional, tapi UI-nya terasa "bug-prone" dan nggak rapi: spacing beda-beda tiap tab, kontrol (toggle vs checkbox) nggak konsisten, ada elemen yang overlap/ke-render di tempat salah, dan teks yang kepotong di tepi panel. User suka vibe dark/minimal yang sudah ada — jadi ini BUKAN migrasi framework atau ganti skema warna total, tapi rework menyeluruh supaya setiap tab punya struktur, spacing, dan komponen yang konsisten satu sama lain.

## 2. Batasan Keras (Hard Constraints)

- Tetap pakai ImGui (atau backend UI yang sudah ada sekarang). Jangan migrasi ke Qt/lainnya.
- Jangan ubah logic/behavior apapun — murni perubahan visual/layout.
- Jangan hapus fitur yang sudah ada (lihat area/sylphie-app notes: Bots table kolom fixed, Database baca items.dat dari folder sylphie.exe, Executor baca scripts/\*.lua, dsb).
- Tema tetap gelap. Tujuannya konsistensi & kerapian, bukan rebrand warna.
- Setiap tab yang dirework WAJIB di-screenshot ulang (sebelum/sesudah) sebelum agent melaporkan selesai.
- Kalau suatu perubahan bersinggungan dengan fitur yang sudah ada, tanya dulu ke user sebelum eksekusi (sesuai aturan project yang sudah ada).

## 3. Masalah yang Ditemukan dari Review Screenshot

1. **Elemen "hantu" overlap** — kotak abu-abu mengambang di atas tab bar "Overview/Session" (Bot Detail) dan di atas "Automation". Kemungkinan child-window/highlight dengan posisi absolute yang salah.
2. **Inkonsistensi kontrol biner** — Automation pakai toggle switch (bulat geser), Proxy pakai checkbox kotak centang. Dua style berbeda untuk hal yang sama (on/off) di aplikasi yang sama.
3. **Teks terpotong di tepi panel** — di tab Proxy, baris "Failover to a healthy proxy..." teksnya kepotong jadi "...Proxy tr" tanpa wrap atau ellipsis. Ini bug layout, bukan cuma estetika.
4. **Tombol "Save" nyempil** — di Proxy mode, tombol Save ditaruh nempel langsung setelah kalimat deskripsi ("Every bot connects from this machine's own address. \[Save\]"), bukan di baris/area aksi yang jelas.
5. **Spacing antar section nggak seragam** — jarak antara "Proxy mode" → "Proxy pool" → "Health check" beda-beda, nggak pakai grid vertikal yang konsisten.
6. **Tab strip & header tiap tab beda treatment** — padding header (icon + judul + subtitle abu-abu + status chip bot aktif) sedikit beda posisi antar tab, jarak ke window control (minimize/maximize/close) nggak konsisten.
7. **Grid "Place and break" vs panel kanan "PnB Settings"** proporsinya kurang seimbang, teks kanan mepet ke tepi.
8. **Baris toggle Automation** (Enabled/AutoCollect/Ignore Gems/Ignore Essences) jarak vertikal antar baris nggak seragam.

## 4. Design System / Style Tokens

Semua tab wajib pakai token yang sama ini (taruh di satu file theme/style constants, jangan hardcode per tab):

**Warna (contoh — sesuaikan dengan palet gelap yang sudah ada sekarang, jangan ganti hue):**

- `bg.app` — background utama window (hitam/abu sangat gelap)
- `bg.panel` — background section/card, sedikit lebih terang dari bg.app
- `bg.input` — background field input/dropdown
- `border.subtle` — garis pemisah antar section (tipis, low-contrast)
- `text.primary` — teks utama (putih/hampir putih)
- `text.secondary` — subtitle, label, deskripsi (abu-abu medium)
- `text.muted` — placeholder, teks nonaktif
- `accent` — warna aksen untuk elemen aktif (toggle ON, tab aktif, link) — pakai 1 warna aksen konsisten di semua tab
- `status.success` / `status.warning` / `status.danger` — untuk status chip (connected/created/disconnected/error)

**Spacing scale (pakai salah satu skala konsisten, misal 4/8/12/16/24/32px):**

- `space.xs = 4`, `space.sm = 8`, `space.md = 12`, `space.lg = 16`, `space.xl = 24`, `space.xxl = 32`
- Padding dalam card/panel: `space.lg` di semua sisi
- Jarak antar section vertikal: `space.xl`
- Jarak antar baris form (label-control): `space.sm` vertikal

**Typography:**

- Section title: bold, ukuran lebih besar dari body, warna `text.primary`
- Section subtitle (abu-abu di samping judul, contoh "Proxy mode `how bots reach the network`"): `text.secondary`, ukuran sama dengan body
- Body/label: `text.primary` atau `text.secondary` tergantung hierarki
- Status chip text: ukuran kecil, medium weight

**Radius & border:**

- Card/panel: radius kecil konsisten (misal 6-8px)
- Input/button: radius konsisten yang sama dengan card atau setengahnya

## 5. Pola Global (berlaku di SEMUA tab, bukan cuma 1-2)

1. **Header pattern**: ikon tab + judul besar + subtitle abu-abu inline, sejajar baseline. Status chip bot aktif (nama + status) selalu di kanan atas, jarak ke window controls (\_/▢/✕) konsisten di semua tab.
2. **Sidebar nav**: item aktif dapat background highlight + opsional border kiri aksen. Konsisten di semua tab (saat ini sudah lumayan, pertahankan).
3. **Section header**: judul bold + subtitle abu-abu di baris yang sama (pattern yang sudah dipakai di "Proxy mode / how bots reach the network" — bagus, jadikan standar untuk SEMUA section di semua tab, termasuk Bots, Automation, dll).
4. **Kontrol biner (on/off)**: HANYA pakai satu jenis komponen — toggle switch bulat geser. Checkbox kotak-centang dipensiunkan untuk opsi on/off (boleh dipakai untuk multi-select, bukan untuk single on/off setting).
5. **Form row**: label kiri, kontrol kanan, tinggi baris konsisten, align vertikal center antara label dan kontrol.
6. **Overflow teks**: tidak boleh ada teks terpotong mentah. Kalau kepanjangan → wrap ke baris baru dalam container, atau ellipsis + tooltip on-hover. Terapkan ke semua deskripsi/helper text di semua tab.
7. **Tombol aksi** (Save, Add, dsb): selalu ditaruh di baris/row aksi yang jelas (align kanan atau dalam toolbar), tidak menempel langsung di akhir kalimat deskripsi.
8. **Empty state** (contoh "no proxies configured"): ikon + judul + subtitle, center, pakai pola yang sama di semua tab yang punya empty state (Bots table kosong, World tanpa data, dsb).

## 6. Scope Rework per Tab

**Bots** — rapikan jarak toolbar (Add bot/Start all/Stop all/Save) ke tabel, header stat (Bots/In world/Out/Memory/CPU) pakai spacing token yang sama, pastikan kolom tabel tetap fixed (JANGAN ubah behavior ini).

**Bot Detail** (Overview/Session/World/Inventory/Players/Automation/Logs) — hilangkan elemen overlap abu-abu yang sudah diidentifikasi, samakan padding card "Bot Information" & "Movement", rapikan grid Automation > PnB (grid kiri 3x3 vs panel kanan), samakan tinggi baris toggle.

**List** — terapkan pola section header + spacing token yang sama dengan Bots.

**Executor** — editor script tetap seperti sekarang, tapi toolbar di sekitarnya (run/stop/save script) pakai pola tombol & spacing yang sama dengan tab lain.

**Console** — pastikan filter/search bar pakai style input yang sama dengan "Filter bots by name or world" di Bots, baris log pakai padding konsisten.

**World** — terapkan pola card/section yang sama untuk info dunia & kontrol viewer.

**Proxy** — perbaiki 5 bug spesifik di atas (teks kepotong, tombol Save nyempil, checkbox→toggle, spacing antar section, alignment radio "Proxy mode").

**Switch** — rapikan kolom/toolbar sesuai catatan sebelumnya, pakai pola tabel yang sama dengan Bots.

**Database** — terapkan pola section/empty-state yang sama.

**GrowScan** — terapkan pola section header & spacing yang sama dengan tab lain.

**Sidebar/footer** (versi, update status, link LuminousHub, Discord) — rapikan jarak antar baris teks kecil ini, pastikan konsisten dengan spacing token.

## 7. Component Spec Singkat

- **Toggle switch**: state ON pakai warna `accent`, state OFF abu-abu gelap. Label selalu di kiri, switch di kanan, satu baris, align center vertikal.
- **Radio group** (contoh Proxy mode: None/Single/One per bot): tombol radio + label dalam satu row horizontal, jarak antar opsi konsisten (`space.lg`), deskripsi helper text di baris berikutnya.
- **Number stepper input** (contoh Interval seconds): field angka + tombol −/+ menempel, label unit di sebelah kanan dengan jarak `space.sm`.
- **Tabel** (Bots, Switch): header row background sedikit beda dari body, kolom tidak bisa di-drag/reorder (pertahankan), row hover highlight tipis.
- **Status chip**: dot indikator warna status + teks nama + teks status, dalam pill/container kecil.
- **Empty state block**: ikon bulat abu-abu di tengah + judul + subtitle, vertical padding cukup supaya nggak mepet ke section di atas/bawahnya.

## 8. Acceptance Criteria

- [ ] Elemen overlap/hantu di Bot Detail & Automation sudah hilang.
- [ ] Tidak ada satupun teks yang terpotong mentah di semua tab (cek khusus Proxy "Failover..." row).
- [ ] Semua kontrol on/off di semua tab pakai komponen toggle yang sama (checkbox lama diganti).
- [ ] Spacing antar section di semua tab terasa seragam (visual QA side-by-side antar tab).
- [ ] Header tiap tab (judul + subtitle + status chip) punya posisi & jarak konsisten ke window controls.
- [ ] Tombol aksi (Save, Add, dll) tidak lagi nempel di akhir kalimat deskripsi.
- [ ] Build jalan normal (debug & release), tidak ada fitur yang hilang/berubah behavior.
- [ ] Screenshot before/after untuk setiap tab dilampirkan di laporan.

## 9. Di Luar Scope

- Ganti framework UI.
- Ganti skema warna/identitas brand secara drastis.
- Menambah fitur baru yang belum diminta.
- Mengubah struktur data/protokol/jaringan apapun.
