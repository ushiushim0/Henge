# Henge for Android（移植作業中）

Henge（https://github.com/Leviidev/Henge 、GPL-2.0-or-later）のエンジンを Android arm64 で動かすための
ホスト層です。上流のエンジン（`core/`・`devices/`・`host/`）はそのまま使い、Apple 固有の部分だけを
このフォルダで補っています。

- **フォーク元**: `17e9ed9de5dd2aead31468c55ad4af0cd8df7a9b`（2026-11-09、upstream/main）
- **対象**: Galaxy Z Fold7（Snapdragon、Android 16）。adb shell から CLI で動かす段階です。
- **範囲外**: GPU（`devices/pvg_metal.m`）、サウンド、ネットワーク（libslirp）。いずれもスタブです。

## 構成

| 場所 | 中身 |
|---|---|
| `android/compat/` | Apple のヘッダの代わり（`mach_absolute_time`、`os_unfair_lock`、CommonCrypto、`__ulock_*`、`dispatch_async_f` など）。`-Iandroid/compat` で上流のソースから見えるようにする |
| `android/host/main_android.c` | `hengevm` CLI（Mac 版 `host/main.c` の Android 版）。`--fetch-rom`、`--download`、`--make-machine` もここ |
| `android/host/curl_shim_android.c` | 復元ツールが使う libcurl の一部を、同梱 mbedtls の TLS とソケットで実装（iOS の `curl_shim.m` に相当） |
| `android/host/rom.c` | 起動 ROM（AVPBooter）を Apple の macOS 14.6.1 復元イメージから範囲指定で取得・展開・SHA-256 照合（iOS の `BootROM.swift` に相当） |
| `android/host/stubs.c` | GPU・サウンド・ネットワークのスタブ |
| `android/third_party/lzfse/` | ROM 展開用の lzfse デコーダ（BSD-3-Clause、無改変） |
| `android/tools/macho2elf.sh` | 上流の Mach-O 用アセンブリを ELF 用に変換（ビルド時に自動） |
| `android/restore_config/config.h` | 復元スタックの設定（bionic 向けの差分） |
| `android/build_restore.sh` | 復元スタック（idevicerestore ほか）を NDK でビルド |
| `android/device/` | 端末へのコピーとテスト実行のスクリプト |

## 上流ソースへの変更（すべて `#ifdef` で Apple 側の動作は不変）

- `core/translate.c`: ゲストのカウンタ読み出し。macOS の commpage の代わりに `CNTVCT_EL0` を読み、
  19.2MHz のときは `x + (x >> 2)` で 24MHz に合わせる
- `core/dispatch.c`: 統計表示のスレッド CPU 時間（Mach の `thread_info` → `CLOCK_THREAD_CPUTIME_ID`）
- `devices/vmapple.c`: iOS 専用のメモリ台帳外 RAM 確保を Apple 限定に
- `devices/virtio_balloon.c`: `F_PUNCHHOLE`/`MADV_FREE_REUSABLE` → `fallocate(PUNCH_HOLE)`/`MADV_FREE`
- `host/disk.c`: `F_NOCACHE`/`F_BARRIERFSYNC` を Apple 限定に（Linux は `fdatasync`）
- `host/jit_region.c`: Linux 用の JIT 領域（memfd を RX と RW で2回 mmap。拒否されたら RWX 1枚）
- `host/vm.c`: シグナルハンドラのレジスタ参照（`ucontext`）と、ポインタ用シリアルキューの初期化
- `tests/harness.S`: ネイティブ実行の前後で x18（Android の shadow call stack）を退避

## ビルド（Windows の Git Bash で確認）

```bash
export PATH="$PWD/../toolchain/android-ndk-r28c/prebuilt/windows-x86_64/bin:$PATH"   # NDK 同梱の make
make -f android/Makefile NDK=../toolchain/android-ndk-r28c -j8
```

`build/android/` に `hengevm` とテスト8本ができます。復元スタックは初回に `android/build_restore.sh` が
自動でビルドします（libzip のために CMake を使います）。

## 端末での実行

```bash
ADB=../toolchain/platform-tools/adb android/device/push.sh      # /data/local/tmp/henge へコピー
adb shell /data/local/tmp/henge/run_tests.sh                     # テスト
adb shell /data/local/tmp/henge/hengevm --check-cpu              # ゲストに見せる CPU 機能の有無
```

インストールと起動（端末上、`/data/local/tmp/henge` で）:

```bash
./hengevm --fetch-rom AVPBooter.vmapple2.bin
./hengevm --download https://updates.cdn-apple.com/2025SummerFCS/fullrestores/093-10809/CFD6DD38-DAF0-40DA-854F-31AAD1294C6F/UniversalMac_15.6.1_24G90_Restore.ipsw macos.ipsw
./install.sh macos.ipsw mac 2048 2     # 新しいマシンを作り、adb から切り離してインストール（ログは mac/*.log）
```

インストール済みの macOS を起動し、カーネルのログを pl011（標準出力）に出す:

```bash
HV_KERNEL_BOOT_ARGS="serial=3 -v" ./hengevm --rom AVPBooter.vmapple2.bin --disk mac/disk.img \
    --aux mac/auxiliary.bin --ecid <ECID> --ram 2048 --cpus 2
```

### 注意（分かったこと）

- **boot-args**: 本番構成の iBoot は、許可リストにない boot-args をカーネルに渡しません。復元起動では
  idevicerestore が `serial=3 -v` を付けても、カーネルが受け取るのは `rd=md0 -progress -restore` だけです
  （`HV_RESTORE_BOOT_ARGS` は効きません）。`HV_KERNEL_BOOT_ARGS` は、iBoot がカーネルに渡す boot_args
  （実行時の受け渡しデータで、署名の対象外）のコマンドラインに、ホスト側から語を書き足すデバッグ用の機能です。
- **adb から起動したプロセス**: `setsid nohup` で切り離しても、adbd の cgroup に残ります。USB の構成が変わって
  adbd が再起動すると（Fold Display がアクセサリモードに切り替えたときなど）、一緒に終了させられます。
  インストール中は USB のモードを変えないでください。
- **実行中のダンプ**: `touch mac/disk.img.dump` で、起動画面・カーネルのコマンドライン・`HV_RAM_GREP` を
  install.log に書き出します（シグナルはインストーラの usbmuxd に取られるため使えません）。
- **前のインストールが途中で止まったディスク**には、そのまま入れ直せません（`newfs_apfs: Resource busy`）。
  マシンを作り直してください。

## ライセンス

上流と同じ GPL-2.0-or-later です。移植版を配布する場合はソースの公開が必要です。
macOS の使用許諾が仮想化を認めているのは Apple 製ハードウェア上だけなので、公開・配布の前に確認してください。
