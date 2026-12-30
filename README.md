# gt7-daytona-vpad

macOS 無頭（headless）PS5 虛擬類比搖桿，專用於 Gran Turismo 7 Daytona Tri-Oval 掛機刷錢。

直接連結 `chiaki-ng` 的 `libchiaki`（C），透過 PS5 Remote Play 協議以 60Hz 送出真 16-bit 類比左搖桿微調（例如右打 `8%`）與全油門（`R2 = 255`），並用 `--no-av` 關閉影音串流。

## 為什麼不用鍵盤巨集 / Chiaki GUI

- 鍵盤模擬左右鍵是 100% 滿舵，貼外牆容易反彈進草皮打滑；這裡送的是 `int16_t left_x` 真類比量（預設 `0.08`）。
- 不吃視窗焦點、不受中文輸入法（注音）干擾、不用開著 Chiaki 視窗，電視和實體手把都可以關掉。
- 憑證（`rp_regist_key` / `rp_key`）從本機 `com.chiaki.Chiaki.plist` 讀出後經由 `stdin` 傳給 C 程式並立即清零，不出現在 `ps` 參數或 log 裡。

## 系統需求

- macOS（Apple Silicon 實測通過；Intel 應可同流程編譯）
- 已配對過一次 [chiaki-ng](https://github.com/streetpea/chiaki-ng)（只需要讓它產生 `~/Library/Preferences/com.chiaki.Chiaki.plist`）
- Homebrew：`cmake ninja protobuf openssl@3 opus miniupnpc libevent json-c nghttp2 libidn2`

## 建置

```bash
brew install cmake ninja protobuf openssl@3 opus miniupnpc libevent json-c nghttp2 libidn2
./build.sh
```

`build.sh` 會拉 `chiaki-ng v1.10.1`、編出靜態庫 `libchiaki.a`（不需要 Qt6），再把 `vpad/gt7_vpad.c` 編譯成 `vpad/gt7_vpad`。

## 使用方式

先在 PS5 進入 Daytona 自訂競賽賽前畫面、游標停在「開始」：

```bash
# 單次連線測試
python3 gt7_vpad.py --host 192.168.x.x --mode once --no-av

# 喚醒待命中的 PS5
python3 gt7_vpad.py --host 192.168.x.x --mode wakeup

# 30 圈無限掛機迴圈（含 caffeinate 防休眠與短斷自動重連）
python3 gt7_vpad.py --host 192.168.x.x --loop --race-sec 2030 --steer 0.08 --start-race --no-av
```

也可以設環境變數 `export PS5_HOST=192.168.x.x` 省去 `--host`。

### 背景常駐（LaunchAgent）

參考 `launchd/com.gt7afk.vpad.plist.example`，填好路徑與 PS5 IP 後放到 `~/Library/LaunchAgents/`：

```bash
launchctl bootstrap gui/$(id -u) ~/Library/LaunchAgents/com.gt7afk.vpad.plist
# 停止
launchctl bootout gui/$(id -u)/com.gt7afk.vpad
```

## 遊戲內調校要點（實測數據）

核心機制：用低 PP 設定表鎖定高倍率自訂賽獎金 → 進賽前畫面切回高馬力設定表 → 對手全配限速 `SRT Tomahawk X VGT`。

1. **對手車：`SRT Tomahawk X VGT`（19 台）**
   - 輪胎：`CH / CH`
   - ECU 輸出調整：`70%`
   - 全自訂賽車變速箱：`最高時速 500`、`1–6 檔` 拉滿（`7.618..7.613 / 52 km/h`）、**`7 檔` 拉滿（`2.238 / 183 km/h`）**、`最終齒比 5.130`
   - 實測對手最快單圈掉到約 `1'24.7`
2. **玩家車：`Honda Beat '91`（換 `K20C1-Civic-'20` 引擎）或 `Abarth 595`**
   - **不要改寬體（Widebody）**。寬體會增加貼牆阻力，單圈會從 `~0'51` 掉到 `~1'04`，且不可逆。
   - `設定表 1`（進場鎖獎金用）：把 PP 壓到最低（`CH/CH`、低輸出、配重）→ 載入自訂賽按「開始競賽」鎖住獎金。
   - `設定表 2`（實際比賽用）：`RS / RS`、`ECU 100%`、`動力限制器 100%`、`下壓力 0/0`、`最高時速 300 km/h`、`TCS = 0`。
   - 自訂賽設定：Daytona 三角橢圓、`30 圈`、`20 台`、`第 20 位動態起跑（50m）`、`專家級`、`後車加速 無`、`損傷/輪胎/油耗 關`。
3. **時間參數（`--race-sec`）**
   - 依你的實測單圈 × 圈數 + 約 60–90 秒緩衝調整（例如寬體 Beat `1'04/圈 × 30` 用 `2030`；無寬體 `0'51/圈 × 30` 用 `1620`）。

## 賽後自動重試邏輯

`post_race_retry()` 走的是實測對應 GT7 結算狀態機的按鍵序列：

1. `× × 4`（間隔 `5.0s / 6.5s / 6.5s / 5.0s`）：依序通過名次、獎金／無碰撞加成動畫、貨幣與每日馬拉松頁，進入自動重播。
2. **跨日每日馬拉松自動判斷**：程式會追蹤本地日期（`localtime_r`）。只要完賽時跨過午夜變成新的一天（`today != last_ticket_day`），或啟動時有加 `--need-daily-ticket`，就會自動多補 1 下 `×`（共 5 下）把「獲得輪盤禮券」確認掉。
3. `○` → `×`（等 `7.5s`）：在重播列選取「離開」並等成績表載入完成。
4. `→ × 1` → `×`：從「重播」移到「重試」並直接開下一場。

## 已知限制

- **非預期的特殊通知**：日常跨日馬拉松已透過本地日期自動處理；但遇到官方更新公告、生日贈車等不定期一次性彈窗仍可能需要手動按掉一次。
- **`0x80108b15`（Remote Play on Console crashed）**：這是 PS5 主機端遙控遊玩服務當機，`gt7_vpad.py` 偵測到會直接正常退出不重試，避免狂敲主機；需在 PS5 本機重開機或進待命重置。
- 長時間連刷超過 1,500–2,000 km 記得偶爾進 GT Auto 換機油，避免馬力衰退。

## License

MIT
