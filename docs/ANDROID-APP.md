# pemuemu Android app

Terminal Android yang hanya menjalankan `pemu` (latar hitam, teks putih, tombol bantu di bawah).
Kode app ada di `app/` (Java, terminal-view dari Termux, Apache-2.0).

## Build APK

**GitHub Actions (tanpa PC):** push ke repo, tab *Actions* -> *build-deb* -> artifact `apk-android-arm64`
(`pemu_<versi>_android_arm64.apk`). Pada tag `v*` APK ikut terlampir di Release.
Job `apk` memakai binary pemu hasil job `android` (NDK, arm64-v8a, API 24) sebagai `libpemu.so`.

**Lokal:**

    export ANDROID_NDK_HOME=/path/ke/ndk
    app/build-native.sh        # build pemu -> app/src/main/jniLibs/arm64-v8a/libpemu.so
    gradle assembleRelease     # Gradle 8.9+, JDK 17, Android SDK 34 (hasil: app/build/outputs/apk/release/app-release.apk)

## GPU untuk guest (virgl)

APK membawa server vtest dari virglrenderer (`libvirgl_test_server.so`, dibangun oleh `app/build-virgl.sh`; di CI langkah *Build virgl server*).
Server itu menggambar dengan GPU ponsel lewat EGL/GLES; guest (x86_64) memakai driver `virpipe` dari Mesa. `pemu` sendiri tidak diubah.

    x11                          # server X (layar)
    virgl                        # server virgl; `virgl stop` untuk menghentikan
    pemu login debian            # soket muncul sebagai /tmp/.virgl_test, GALLIUM_DRIVER=virpipe diset otomatis
    apt install mesa-utils && glxinfo -B     # di guest: "virgl" / "virpipe" di OpenGL renderer

- Jalankan `virgl` sebelum `pemu login`; bila server tidak berjalan, guest memakai render software seperti biasa.
- `MESA_GL_VERSION_OVERRIDE=4.0` ikut diset; opsi `-e` yang kamu beri sendiri menang.
- Log server: `~/.pemu/virgl/log`.
- Sumber virglrenderer: folder `third_party/virglrenderer` bila ada (disarankan, supaya build sama persis); kalau tidak ada, di-clone dari fork github.com/Container-On-Android/virglrenderer (cabang main). Variabel build: `VIRGL_SRC` (pohon sumber sendiri), `VIRGL_REF` (tag/branch; isi dengan tag/commit supaya tetap), `EPOXY_REF`, `ANDROID_API` (default 24). Perlu `meson` dan `ninja`.

## Catatan
- `libpemu.so` adalah binary pemu itu sendiri (hanya arm64); dinamai `.so` supaya Android mau mengekstrak dan menjalankannya. Tidak disimpan di git.
- APK release (R8 + shrinkResources), ditandatangani dengan kunci yang sama seperti sebelumnya, jadi bisa dipasang di atas versi lama. Aturan R8 ada di `app/proguard-rules.pro`.
- Font terminal 12dp seperti Termux, cubit dua jari untuk mengubah (langkah 2px, tersimpan).
- `versionName` APK diambil dari `VERSION`.
- APK ditandatangani dengan `app/pemuemu.keystore` (kunci debug publik di repo; ganti untuk rilis sungguhan).
