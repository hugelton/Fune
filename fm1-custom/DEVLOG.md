# FM-1 客製韌體開發紀錄

用途：記錄每次嘗試的做法、結果與失敗原因，之後修正時從這裡接續。新的紀錄加在「嘗試紀錄」最後。

## 目前狀態（2026-12-27）

- 可行性：可行。Fune 是 FM-1 的開源韌體，可修改、可重編。
- 已完成：杰理（JieLi）編譯器與 AC79 SDK 已取得；**未修改的 Fune 已編出安裝檔 `kreisel.fwsc`**（見嘗試 11）。
- **尚未完成**：沒有在實機上測試任何東西。
- GitHub：https://github.com/erichuang2013/Fune 的 `fm1-custom` 分支（見嘗試 12、13）。
- 目前目標：先走完端到端開發流程；功能需求之後再提。
- 機器現況：原廠韌體（版本與 flash 晶片型號未確認）。
- 驗證方式（使用者 2026-12-27 決定）：之後的修改都用電腦版模擬檢查（截圖、錄影、錄音量測），不編關閉 bootloader 檢查的版本。
- 第一項需求：鋼琴入門練習（先右手、再左手、學五線譜），需求書草案 `fm1-custom/PIANO_REQUIREMENTS.md`，**等使用者同意後才實作**。實機刷入暫不進行，步驟保留在 `fm1-custom/E2E_TEST.md`。

## 基準版本

| 專案 | commit | 日期 |
| --- | --- | --- |
| hugelton/Fune（0.0.4 Alpha） | 7f9386df2dd4f05f29d579cffad910728881e714 | 2026-12-22 |
| hugelton/fune-plugins（子模組） | 5537b33f4354f5a61b63b1441ef0a6159621f199 | 2026-11-29 |
| hugelton/Felucca（前身，只參考工具鏈腳本） | b8e9fde1197b7491d96a0f1cd992a5b0729f3ff4 | 2026-12-22 |
| 杰理編譯器（clang 4.0.1，pi32v2） | jieli-linux-toolchains-20260730.1 | — |
| 杰理 AC79 SDK（V1.2.1） | d179b4484759423312073f5fbb232501aa491047 | 2023-12-13 |

電腦端環境：Linux x86-64、GCC 13.3.0、CMake 3.28.3。

## 硬體與韌體重點（讀原始碼與文件所得）

- 晶片為杰理 AC79 系列（wl82），指令集 pi32v2，**沒有 FPU**：DSP 要用整數運算。
- 螢幕 240x240（ST7789）；14 顆按鈕、7 個編碼器、MASTER 旋鈕、27 鍵。
- 音訊 44.1 kHz；Fune 在 FM-1 上為 4 軌，全部軌道合計 16 聲部；沒有取樣器。
- 程式空間上限 0x8DFBC（581,564 bytes）。未修改版用掉 548,392 bytes，**只剩 33,172 bytes** 可加功能。
- RAM（.data+.bss）：未修改版用掉 375,820 / 442,368 bytes，剩 66,548 bytes。
- 外掛區：flash 0x097000–0x0DFFFF（292 KiB）；所有外掛共用 2 KiB RAM。
- 歌曲與音色區：0xEA000–0xFC000，更新 Fune 時保留；安裝原廠或 Felucca 會覆寫。
- CPU 有勘誤：64 位元乘法不可緊鄰 16 位元讀取，建置腳本會檢查。

## 兩種客製方式

1. **外掛（.kpl）**：新增合成引擎或效果，不動主韌體，風險較低。
2. **改主韌體（.fwsc）**：改介面、按鍵、音序器、內建音色等。

主要檔案：
- 按鍵、旋鈕、LED：`platforms/fm1hw/fm1_main.c`
- 介面：`src/ui/`；配色：`src/theme.c`
- 內建音色：`src/presets_factory.c`
- 音序器：`src/kreisel_step.c`、`src/kreisel_seqtool.c`
- 外掛範例：`plugins/beep/beep.c`；說明：`docs/PLUGIN_SDK.md`
- 裝置設定：`platforms/targets/fm1.toml`

## 安全與還原

- 只能搭配原廠 bootloader；偵測到改過的 bootloader，Fune 會拒絕寫入。
- README 說只在較早的 flash 晶片（Puya P25Q80，id 856014）的機器測過；較新的 UC25HQ80（id B36014）應可用但未測。
- 連續兩次開機沒撐到正常狀態（2 秒），會進入 UBOOT 更新模式。
- 開機時按住 HOME：安全啟動，不載入歌曲、外掛與聲音。
- 還原：用 M-VAVE 官方更新程式裝回原廠韌體。
- 專案另有 `fm1_rescue.sh`（僅 macOS），使用前先讀檔頭說明；它對新晶片的寫入尚未在實機試過。
- 刷機前先備份原本的歌曲與音色。

## 授權

- 主程式 MPL-2.0：若散布修改版，改過的檔案要公開原始碼。自用不受此影響。
- 不可用 Fune 名稱與標誌發布自己的版本，要另取名稱；可寫「based on Fune」。

## 編譯方法（已驗證可用）

網路需放行：`pkgman.jieliapp.com`、`jl-update.oss-cn-shenzhen.aliyuncs.com`、`gitee.com`。

```
pip install pillow fonttools
git submodule update --init --depth 1
# 在 Felucca 目錄：編譯器裝到 ~/.jieli/toolchain
tools/get_toolchain.sh
# 以下在本專案目錄：SDK 裝到 ~/.jieli/ac79-sdk，並核對檔案雜湊
SDK_URL=https://gitee.com/Jieli-Tech/fw-AC79_AIoT_SDK.git third_party/felucca-bsp/tools/get_sdk.sh
platforms/fm1hw/build.sh
```

產物：`build/fm1/kreisel.fwsc`。

## 嘗試紀錄

### 1. 取得原始碼：成功
- `git clone --depth 1 https://github.com/hugelton/fune`
- `git submodule update --init --depth 1`（少了這步，FM-1 版會缺內建外掛）

### 2. 編譯共用核心：成功
```
pip install pillow fonttools
cmake -S . -B build -DKREISEL_BUILD_SDL=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
```
- 關閉了 SDL，所以沒有編桌面視窗版，也沒跑它的面板測試。

### 3. 執行測試：成功
- `ctest --test-dir build -j4`：44/44 通過。
- 限制：這是在電腦上測的，不能證明 FM-1 上的時序、音訊或刷機沒問題。

### 4. 杰理編譯器（第一次）：失敗，已於嘗試 11 解決
- 來源：Felucca 的 `tools/get_toolchain.sh`，下載自 `https://pkgman.jieliapp.com/s/linux-toolchain`。
- HTTP 403：工作環境的網路設定不允許這個網域，不是該網站拒絕。
- 系統內建的 clang 18 不支援 pi32v2，不能代替。

### 5. 杰理 AC79 SDK（第一次）：失敗，已於嘗試 11 解決
- 來源：`https://github.com/Jieli-Tech/fw-AC79_AIoT_SDK`。`git ls-remote` 被要求登入；加入儲存庫時回覆需要先連結 GitHub 帳號。
- 影響：缺 SDK 仍可編出程式本體，但無法打包成 `.fwsc`。

### 6. Docker：無法使用，但不影響
- 有 Docker 指令，但服務沒有執行。Linux x86-64 可直接跑杰理編譯器，不需要 Docker。

### 7. 查詢 GitHub 最新發行頁：失敗
- 讀取服務當時達到流量上限，沒有讀到，因此未確認最新發行版內容。

### 8. 杰理編譯器（第二次）：失敗，已於嘗試 11 解決
- `pkgman.jieliapp.com` 已可連線，但會 302 轉址到 `jl-update.oss-cn-shenzhen.aliyuncs.com`，該網域當時未放行。

### 9. 杰理 SDK（第二次）：失敗，已於嘗試 11 解決
- GitHub 版本讀不到（可能下架、改名或私有，無法確定），改用 Gitee；`gitee.com` 當時未放行。
- 打包只用到 SDK 的三個檔案（都在 `cpu/wl82/tools/`）。SHA-256 出自 `get_sdk.sh`：
  - `uboot.boot`：4e3b4c220dc96641cb5a723f41e68ce41d5261ae9434bb33fbd7f2c59976ded4
  - `cfg_tool.bin`：276579954f076886a6a7694f65dc71c034a63a2c204b76749065c0ac7b010d1b
  - `cfg/eq_cfg_hw.bin`：41167491bffed4651750719c973d2758adeb9021a5670d02d6a53c85ed80ea7d

### 10. FM-1 建置的前置步驟：成功
- 4 個標頭檔都能產生；47 個原始檔與 4 個內建外掛都齊全。

### 11. 編出未修改的 Fune：成功（2026-12-27）
- 基準：Fune 7f9386d、fune-plugins 5537b33，原始碼未修改。
- 使用者放行另外兩個網域後，編譯器（24.8 MB）與 SDK 都下載成功，SDK 檔案雜湊核對通過。
- `platforms/fm1hw/build.sh`：約 21 秒完成，0 個警告；內建的 CPU 勘誤、浮點、RAM 程式檢查都通過。
- 產物（SHA-256）：
  - `kreisel.fwsc`，612,223 bytes，識別 FM-1_1300：b76fb2f0ab80de63187d7f182ceaee58913a72dc967f065fb7295519f85d058a
  - `kreisel.bin`，548,392 bytes：7a8eba8e7d3c82171f1619c747418cff4ef3c23184adefa7c38c00749a4f6baa
  - `loader/ota.bin`，9,067 bytes：2fb524631f0f9b4ab08389b25bc7eecc38d7ce7c06a7070288d1ecf6481d7194
- 實機結果：**尚未刷入，未測試**。

### 12. 用 API 建立 GitHub 儲存庫：失敗，改用嘗試 13
- 工作環境的 GitHub 權限只限已存在的儲存庫，用 API 建立新的回覆 403。
- 改由使用者自行建立。

### 13. 推送到使用者的 fork（2026-12-27）
- 使用者已 fork Fune：https://github.com/erichuang2013/Fune
- 客製內容放在 `fm1-custom` 分支；`main` 不動，保持與原專案一致，方便同步更新。
- 紀錄與安裝檔在 `fm1-custom/`；未修改版安裝檔在 `fm1-custom/builds/0001-unmodified/`。
- 編譯器與 SDK 不放入儲存庫，依「編譯方法」下載。

### 14. 端到端流程測試版 e2e-1：電腦端成功，實機待測（2026-12-27）
- 想達成什麼：用最小的修改驗證整條流程。
- 改動：只改 `src/kreisel_version.h` 的版本文字，`0.0.4 Alpha` → `0.0.4 e2e-1`；設定頁 ABOUT 會顯示。
- 編譯：成功，程式大小與未修改版相同（548,392 bytes）。
- 電腦端測試：44/44 通過；模擬安裝全部通過（只證明安裝檔與傳輸協定正確，不能代替實機）。
- `fm1-e2e-1.fwsc` SHA-256：46d798d79abdb9dd9094c84f0ed57c23246cadce1f7c309c6d99fcbb2ac3cdc7
- 安裝檔直接交給使用者，不放進公開的 fork：修改版若要公開發布，需先另取名稱（TRADEMARK.md）。
- 刷入工具用 `third_party/felucca-bsp/tools/fm1_install.py`；尚未在 Windows 搭配實機試過。
- 注意：正面螢幕下方有 M-VAVE 標誌的機器，flash 晶片可能不同（來源：Adafruit FM-1 Firmware Flasher 教學），刷入前先確認。
- 實機結果：待填。

### 15. 開 PR 檢視工作流程：PR 成功，自動測試未執行（2026-12-27）
- PR：https://github.com/erichuang2013/Fune/pull/1（`fm1-custom` → 同一個 fork 的 `main`，不是送到原專案）。
- 開 PR 約 25 秒後查詢：GitHub Actions 的工作流程數與執行數都是 0。fork 的 Actions 預設停用，推測是這個原因；需由使用者在 Actions 頁面啟用。
- `.github/workflows/ci.yml` 有 4 組工作：core、sdl、release、tracks8。都只測電腦端程式，**不會編譯 FM-1 韌體**。
- 合併到 `main` 後，`main` 就不再與原專案完全一致；同步原作者更新時需要合併。

### 16. 沒有硬體時如何驗證畫面與聲音：電腦版成功，模擬器未執行（2026-12-27）
- 電腦版（同一份介面與音訊原始碼，編成 PC 程式）：
  - 編譯：`cmake -S . -B ../sdl -DCMAKE_BUILD_TYPE=Release`（需 libsdl2-dev、libasound2-dev）
  - 畫面：`kreisel_shots DIR` 產生 205 張截圖，其中 FM-1（240x240）104 張。
  - 聲音：`kreisel_audio_meas DIR` 產生 40 個 WAV，並列出混疊、雜訊、峰值等數值，可在修改前後比較。
- 模擬器 fm1-emu（https://github.com/joakimeriksson/fm1-emu ，MIT）：依其說明可直接執行 `.fwsc`，支援截圖、錄音、操作按鍵，`FM1_STRICT=1` 會模擬實機時序。**尚未編譯或執行**：該步驟被 Claude 的自動模式擋下，等使用者決定。
  - Fune 說明模擬器要用 `KREISEL_FM1_BOOTCHECK=0` 的版本；這種版本關閉了 bootloader 檢查，**絕不可刷入實機**。
- 仍需實機確認：實際音質與雜音、螢幕色彩與可讀性、旋鈕手感、發熱與耗電、刷機。

### 17. 錄下畫面與聲音：電腦版成功；模擬器被 bootloader 檢查擋下（2026-12-27）
- fm1-emu（commit 80943d6，v0.6.1）已編譯成功：`cargo build --release -p fm1-live`。更正嘗試 16 的「尚未編譯或執行」。
- 直接執行正常的 `fm1-e2e-1.fwsc`：能開機，但停在「Unknown bootloader」，沒有聲音。原因：模擬器用的是安裝檔內附的開機檔，不是 M-VAVE 原廠 bootloader，Fune 的檢查因此正常擋下。
- 若要在模擬器跑完整韌體，要另編 `KREISEL_FM1_BOOTCHECK=0` 的模擬器專用版（使用者決定不編）。
- 電腦版錄影成功：`fm1-custom/tools/record.sh examples/coldwire.krs 45 OUT.mp4`。
  - 使用 FM-1 的編譯設定（4 軌、44.1 kHz、16 位元色彩、整數運算）與同一份介面、音訊原始碼。
  - 45 秒，示範曲 COLDWIRE；峰值 0.446，沒有削波。
  - 不包含：真實 CPU 速度、螢幕更新速度、喇叭與 DAC 的音色。

## 下一步

1. 等使用者確認鋼琴練習需求書。
2. 每次只改一項：改程式碼 → 編譯 FM-1 韌體（確認大小與內建檢查）→ 44 項測試 → 電腦版截圖或錄音，附修改前後對照 → 記錄 → 推送。
3. 要刷入實機時，再依 `fm1-custom/E2E_TEST.md` 從確認機型開始。電腦版通過不代表實機的速度、音質與刷機沒問題。

## 之後每次嘗試的紀錄格式

- 日期／版本／基準 commit：
- 想達成什麼：
- 改了哪些檔案與內容：
- 編譯與測試結果：
- 實機結果（畫面、聲音、按鍵、錯誤訊息）：
- 失敗原因與下一步：
