# gt7-daytona-vpad

[繁體中文](#繁體中文) | [English](#english)

## 繁體中文

macOS 無頭（headless）PS5 虛擬類比搖桿，專用於 Gran Turismo 7 Daytona Tri-Oval 掛機刷錢。

直接連結 chiaki-ng 的 `libchiaki`（C），透過 PS5 Remote Play 協議以 60Hz 送出真 16-bit 類比左搖桿微調（例如右打 8%）與全油門（`R2 = 255`），並用 `--no-av` 關閉影音串流。

### 為什麼不用鍵盤巨集 / Chiaki GUI

- 鍵盤模擬左右鍵是 100% 滿舵，貼外牆容易反彈進草皮打滑；這裡送的是 `int16_t left_x` 真類比量（預設 `0.08`）。
- 不吃視窗焦點、不受中文輸入法（注音）干擾、不用開著 Chiaki 視窗，電視和實體手把都可以關掉。
- 憑證（`rp_regist_key` / `rp_key`）從本機 `com.chiaki.Chiaki.plist` 讀出後經由 `stdin` 傳給 C 程式並立即清零，不出現在 `ps` 參數或 log 裡。

### 系統需求

- macOS（Apple Silicon 實測通過；Intel 應可同流程編譯）
- 已配對過一次 chiaki-ng（只需要讓它產生 `~/Library/Preferences/com.chiaki.Chiaki.plist`）
- Homebrew：`cmake ninja protobuf openssl@3 opus miniupnpc libevent json-c nghttp2 libidn2`

### 建置

```bash
brew install cmake ninja protobuf openssl@3 opus miniupnpc libevent json-c nghttp2 libidn2
./build.sh
```

`build.sh` 會拉 `chiaki-ng` v1.10.1、編出靜態庫 `libchiaki.a`（不需要 Qt6），再把 `vpad/gt7_vpad.c` 編譯成 `vpad/gt7_vpad`。

### 使用方式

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

### 遊戲內調校要點（實測數據）

核心機制：用低 PP 設定表鎖定高倍率自訂賽獎金 → 進賽前畫面切回高馬力設定表 → 對手全配限速 SRT Tomahawk X VGT。

- **對手車：SRT Tomahawk X VGT（19 台）**
  - 輪胎：CH / CH
  - ECU 輸出調整：70%
  - 全自訂賽車變速箱：最高時速 500、1–6 檔拉滿（7.618..7.613 / 52 km/h）、7 檔拉滿（2.238 / 183 km/h）、最終齒比 5.130
  - 實測對手最快單圈掉到約 `1'24.7`
- **玩家車：Honda Beat '91（換 K20C1-Civic-'20 引擎）或 Abarth 595**
  - **不要改寬體（Widebody）**。寬體會增加貼牆阻力，單圈會從 `~0'51` 掉到 `~1'04`，且不可逆。
  - 設定表 1（進場鎖獎金用）：把 PP 壓到最低（CH/CH、低輸出、配重）→ 載入自訂賽按「開始競賽」鎖住獎金。
  - 設定表 2（實際比賽用）：RS / RS、ECU 100%、動力限制器 100%、下壓力 0/0、最高時速 300 km/h、TCS = 0。
- **自訂賽設定**：Daytona 三角橢圓、30 圈、20 台、第 20 位動態起跑（50m）、專家級、後車加速 無、損傷/輪胎/油耗 關。
- **時間參數（`--race-sec`）**：依你的實測單圈 × 圈數 + 約 60–90 秒緩衝調整（例如寬體 Beat `1'04`/圈 × 30 用 `2030`；無寬體 `0'51`/圈 × 30 用 `1620`）。

### 賽後自動重試邏輯

`post_race_retry()` 走的是實測對應 GT7 結算狀態機的按鍵序列：

1. `×` × 4（間隔 `5.0s` / `6.5s` / `6.5s` / `5.0s`）：依序通過名次、獎金／無碰撞加成動畫、貨幣與每日馬拉松頁，進入自動重播。
2. **跨日每日馬拉松自動判斷**：程式會追蹤本地日期（`localtime_r`）。只要完賽時跨過午夜變成新的一天（`today != last_ticket_day`），或啟動時有加 `--need-daily-ticket`，就會自動多補 1 下 `×`（共 5 下）把「獲得輪盤禮券」確認掉。
3. `○` → `×`（等 `7.5s`）：在重播列選取「離開」並等成績表載入完成。
4. `→` × 1 → `×`：從「重播」移到「重試」並直接開下一場。

### 已知限制

- **非預期的特殊通知**：日常跨日馬拉松已透過本地日期自動處理；但遇到官方更新公告、生日贈車等不定期一次性彈窗仍可能需要手動按掉一次。
- **`0x80108b15`（Remote Play on Console crashed）**：這是 PS5 主機端遙控遊玩服務當機，`gt7_vpad.py` 偵測到會直接正常退出不重試，避免狂敲主機；需在 PS5 本機重開機或進待命重置。
- 長時間連刷超過 1,500–2,000 km 記得偶爾進 GT Auto 換機油，避免馬力衰退。

### 授權條款

MIT

---

## English

Headless PS5 virtual analog controller on macOS built for Gran Turismo 7 Daytona Tri-Oval AFK credit farming.

Links directly against `libchiaki` (C) from `chiaki-ng`, sending true 16-bit analog left-stick steering (e.g., 8% right) and full throttle (`R2 = 255`) at 60Hz over PS5 Remote Play, with audio/video streaming disabled via `--no-av`.

### Why Not Keyboard Macros / Chiaki GUI

- Keyboard steering sends 100% full lock, which causes wall-riding cars to bounce into the infield grass and spin out; this sends true `int16_t left_x` analog values (default `0.08`).
- Requires no window focus, avoids IME interference, needs no open Chiaki window, and lets you turn off both your TV and physical controller.
- Credentials (`rp_regist_key` / `rp_key`) are read from local `com.chiaki.Chiaki.plist`, piped to the C binary over `stdin`, and immediately zeroed out—never appearing in `ps` arguments or logs.

### Requirements

- macOS (tested on Apple Silicon; Intel should build with the same steps)
- Previously paired once with `chiaki-ng` (to generate `~/Library/Preferences/com.chiaki.Chiaki.plist`)
- Homebrew packages: `cmake ninja protobuf openssl@3 opus miniupnpc libevent json-c nghttp2 libidn2`

### Build

```bash
brew install cmake ninja protobuf openssl@3 opus miniupnpc libevent json-c nghttp2 libidn2
./build.sh
```

`build.sh` fetches `chiaki-ng` v1.10.1, compiles static `libchiaki.a` (no Qt6 required), and builds `vpad/gt7_vpad.c` into `vpad/gt7_vpad`.

### Usage

Navigate to the Daytona Custom Race pre-race screen on PS5 with the cursor on "Start":

```bash
# Single connection test
python3 gt7_vpad.py --host 192.168.x.x --mode once --no-av

# Wake a PS5 in Rest Mode
python3 gt7_vpad.py --host 192.168.x.x --mode wakeup

# Continuous 30-lap AFK loop (includes caffeinate anti-sleep and auto-reconnect)
python3 gt7_vpad.py --host 192.168.x.x --loop --race-sec 2030 --steer 0.08 --start-race --no-av
```

You can also set `export PS5_HOST=192.168.x.x` to omit `--host`.

### Background Service (LaunchAgent)

Use `launchd/com.gt7afk.vpad.plist.example` as a template, fill in your paths and PS5 IP, and place it in `~/Library/LaunchAgents/`:

```bash
launchctl bootstrap gui/$(id -u) ~/Library/LaunchAgents/com.gt7afk.vpad.plist
# Stop
launchctl bootout gui/$(id -u)/com.gt7afk.vpad
```

### In-Game Tuning Notes (Tested)

Core exploit: lock in a high custom-race payout multiplier with a low-PP sheet -> switch to a high-power sheet on the pre-race screen -> race against 19 speed-limited SRT Tomahawk X VGT rivals.

- **Opponent Car: SRT Tomahawk X VGT (×19)**
  - Tires: CH / CH
  - ECU Output Adjustment: 70%
  - Fully Customizable Racing Transmission: Top Speed 500, Gears 1–6 maxed (`7.618..7.613` / 52 km/h), Gear 7 maxed (`2.238` / 183 km/h), Final Gear `5.130`
  - Tested rival fastest lap drops to ~`1'24.7`
- **Player Car: Honda Beat '91 (with K20C1-Civic-'20 engine swap) or Abarth 595**
  - **Do NOT install Widebody.** Widebody increases wall friction and slows lap times from `~0'51` to `~1'04` (irreversible).
  - Sheet 1 (payout lock): minimize PP (CH/CH, low power, ballast) -> load Custom Race and press "Start Race" to lock payout.
  - Sheet 2 (actual race): RS / RS, ECU 100%, Power Restrictor 100%, Downforce 0/0, Top Speed 300 km/h, TCS = 0.
- **Custom Race Settings**: Daytona Tri-Oval, 30 laps, 20 cars, 20th rolling start (50m), Professional, Boost Off, Mechanical Damage / Tire Wear / Fuel Consumption Off.
- **Race Duration (`--race-sec`)**: set to your tested lap time × laps + ~60–90s buffer (e.g., `2030` for widebody Beat at `1'04`/lap × 30; `1620` for non-widebody at `0'51`/lap × 30).

### Post-Race Auto-Retry Logic

`post_race_retry()` sends a tested button sequence matching GT7's post-race state machine:

1. `×` × 4 (intervals `5.0s` / `6.5s` / `6.5s` / `5.0s`): advances through finishing order, payout / Clean Race Bonus animation, credits, and Daily Marathon screens into auto-replay.
2. **Midnight Daily Marathon Detection**: tracks local date (`localtime_r`). When a race finishes after crossing midnight (`today != last_ticket_day`), or when launched with `--need-daily-ticket`, it automatically sends 1 extra `×` (5 total) to dismiss the Roulette Ticket popup.
3. `○` -> `×` (wait `7.5s`): selects "Exit" on the replay bar and waits for results to load.
4. `→` × 1 -> `×`: moves from "Replay" to "Retry" and starts the next race.

### Known Limitations

- **Unexpected one-off popups**: routine daily marathon tickets are handled automatically, but irregular popups (patch notices, birthday gift cars) may still need manual dismissal once.
- **`0x80108b15` (Remote Play on Console crashed)**: indicates the PS5 Remote Play daemon crashed. `gt7_vpad.py` exits cleanly instead of hammering the console; reboot or cycle Rest Mode on the PS5 to recover.
- Remember to change engine oil at GT Auto after ~1,500–2,000 km of continuous farming to avoid power loss.

### License

MIT
