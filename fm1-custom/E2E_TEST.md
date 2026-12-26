# 端到端流程測試（Windows，FM-1 目前為原廠韌體）

目的：走完一次「改程式碼 → 編譯 → 測試 → 刷入 → 實機確認 → 還原」。
編譯與電腦端測試已完成；以下是需要實機的部分。**Windows 上的刷入步驟尚未在實機試過。**

## 0. 先確認，任何一項不符就先停

- 螢幕下方正面若印有 M-VAVE 標誌，可能是較新的 flash 晶片（UC25HQ80）。Fune 在這種機器上未測過，先不要刷。
- 有想保留的自製音色，先抄下或錄下來；換韌體後原廠的設定與音色可能被覆寫。
- 使用可傳資料的 USB 線；關閉 DAW 與其他 MIDI 軟體。

## 1. 準備還原用的原廠韌體（刷入前必做）

從 M-VAVE 官網 https://www.m-vave.com/product?id=fm-1 下載官方更新程式與韌體。
指令還原則需要官方 V15 的 `FM-1.fwsc`（連結出自專案的 fm1_rescue.sh）：
https://yms-file-store.oss-cn-hongkong.aliyuncs.com/software/firmware/FM-1.fwsc

放進本資料夾，核對雜湊：

    Get-FileHash .\FM-1.fwsc -Algorithm SHA256

必須是 `DB1642B2B6FA5C2CCCB11FFD13878068BB28601678D3644049F99DC40E7EDB8A`。不符就不要用這個檔案。

## 2. 安裝工具（一次即可，在本資料夾開 PowerShell）

    python -m venv venv
    .\venv\Scripts\pip install mido python-rtmidi

## 3. 只讀取，不寫入

    .\venv\Scripts\python fm1_install.py --info

應顯示 FM-1 的識別文字。記下完整內容。讀不到就停在這裡。

## 4. 刷入未修改版

    .\venv\Scripts\python fm1_install.py fm1-unmodified.fwsc

輸入 y 後開始。過程中會重新啟動，**看到 done 之前不要拔線或關機**。
結束時應顯示 `done: the FM-1 runs FM-1_1300`。
若中途斷線，機器會停在更新模式，重跑同一行即可接續。

第一次開機：按住 HOME 再開電源（安全啟動，無聲），確認畫面與按鍵燈；再正常開機，確認有聲音。
HOME + GLO 開啟設定，ABOUT 應為 `Fune 0.0.4 Alpha`。

## 5. 刷入修改版

    .\venv\Scripts\python fm1_install.py fm1-e2e-1.fwsc

ABOUT 變成 `Fune 0.0.4 e2e-1`，就代表自己改的程式碼已在機器上執行。

## 6. 還原原廠

    .\venv\Scripts\python fm1_install.py FM-1.fwsc

這會裝回 V15；若原本是 V16，請用 M-VAVE 官方更新程式。

## 開不了機時

- 連續兩次開機沒撐過 2 秒，會進入 UBOOT 更新模式。先重跑安裝指令。
- 仍不行就停下，記錄畫面與訊息。專案的救援腳本只支援 macOS。

## 回報

步驟 3、4、5、6 的完整文字輸出、ABOUT 顯示、畫面／聲音／按鍵是否正常。
