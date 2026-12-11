# ESP32-C3 BLE Dongle 韌體

讓 ESP32-C3 成為通用的 USB BLE Central Dongle，透過 USB 序列埠對任何週邊 BLE 裝置進行掃描、連線、完整 GATT 服務探索、特徵值讀寫、Notify/Indicate 訂閱以及 SMP 配對加密。

## 功能特色

- **雙通道 USB 序列埠相容**：同時支援 ESP32-C3 **原生 USB Serial/JTAG**（GPIO18/19）與**外部 USB-UART 橋接**（UART0，115200 bps），插上即可使用。
- **BLE 掃描與過濾**：支援主動/被動掃描、掃描秒數或持續掃描、裝置名稱關鍵字過濾、最低 RSSI 門檻與快取列表。
- **多連線支援**：最多同時連線 3 台 BLE 裝置（`BLE_DONGLE_MAX_CONNS = 3`），自動辨識 Public / Random 位址型態。
- **完整 GATT 探索與操作**：連線後自動（或手動）進行 ATT MTU 交換（最高 517 bytes）並探索所有 Service、Characteristic、Descriptor 與 CCCD（`0x2902`）。
- **靈活讀寫與訂閱**：支援以 Handle（`0x0012`）或 UUID（如 `2a00` 或完整 128-bit UUID）進行 Read、Write with Response、Write Without Response 與 Notify/Indicate 訂閱。
- **配對與安全**：支援 Just Works 配對、Numeric Comparison 與 Passkey PIN 輸入，並將 Bond 儲存在 NVS 中。
- **Text / JSON 雙輸出模式**：預設為人類可讀文字格式，也可切換為標準 NDJSON 格式供電腦端腳本整合。
- **BLE RF 射頻控制**：支援 TX 發射功率（`-24..+20 dBm`，可分 default / adv / scan / init / conn 範圍）、PHY 切換（1M / 2M / Coded S=2 / S=8）以及 BLE DTM（Direct Test Mode）收發測試。
- **視覺化 Web GUI**：內建本機 Web 工作台，提供 GATT 階層樹／拓樸圖雙視圖、節點檢視器與 RF 控制面板。

## Web GUI 畫面預覽

### GATT 階層樹視圖

以實線樹枝呈現 `Device → Service → Characteristic → Descriptor` 階層，自動將 BLE SIG 標準 UUID 轉為可讀名稱（如 `0x2A19` → Battery Level），並在節點列上直接顯示屬性標籤（R / W / WNR / N / I）、最新數值預覽與「讀／訂閱」快捷按鈕。右側節點檢視器（Inspector）會將數值同步解碼為 HEX、UTF-8 與整數（uint8 / uint16 LE / uint32 LE）。

![GATT 階層樹視圖](docs/screenshots/gui-gatt-tree.png)

### GATT 視覺拓樸圖

一鍵切換為橫向拓樸圖，以卡片與連接線呈現服務結構；點選任一節點即可在右側讀取、寫入（HEX / UTF-8，支援 Enter 送出）或訂閱。

![GATT 視覺拓樸圖](docs/screenshots/gui-gatt-diagram.png)

### RF 射頻控制

即時讀取並設定 TX 功率、預設／目前連線 PHY，以及 BLE DTM 發射與接收測試（頻道 0..39 對應 2402..2480 MHz）。

![RF 射頻控制](docs/screenshots/gui-rf-control.png)

> [!TIP]
> 尚未連線任何 BLE 裝置時，可點擊 GATT 分頁中的「預覽範例 GATT 樹」，直接體驗樹狀結構與檢視器操作（預覽模式不會送出任何序列埠指令）。

## 編譯與燒錄

本專案以 ESP-IDF v5.5.2 開發，目標晶片為 `esp32c3`。

```bash
# 1. 載入 ESP-IDF 環境（若系統預設 Python 版本過新，可先指定 IDF_PYTHON_ENV_PATH 至 IDF 建立的 venv）
. $IDF_PATH/export.sh

# 2. 編譯韌體
cd esp32c3_dongle
idf.py set-target esp32c3
idf.py build

# 3. 燒錄至 ESP32-C3（請替換為實際序列埠）
idf.py -p /dev/cu.usbmodemXXXX flash
```

## 連接與使用方式

### 方式一：圖形介面（Web GUI，推薦）

隨附零額外相依（僅使用 Python 標準庫與 `pyserial`）的本機 Web GUI 工作台，支援序列埠自動偵測、BLE 掃描排序與即時篩選、一鍵連線、視覺化 GATT 樹讀寫／訂閱，以及 TX 功率／PHY／DTM 射頻控制：

```bash
cd esp32c3_dongle
./gui/run.sh
```

啟動後會自動開啟瀏覽器 `http://127.0.0.1:8765/`；若需指定 HTTP 埠可使用 `--port 8800`，不自動開啟瀏覽器可加上 `--no-browser`。`run.sh` 會優先使用 ESP-IDF 內含 `pyserial` 的 Python 環境，找不到時改用系統 `python3`（需先 `pip install pyserial`）。

操作流程：

1. 於頂部選擇 USB 序列埠（ESP32-C3 會標示「★ 推薦」）並點擊「連線 Dongle」。
2. 在左欄點擊「開始掃描」，從清單點選目標裝置的「連線」。
3. 連線後自動探索 GATT，於右側樹狀結構點選節點即可讀取、寫入或訂閱。

### 方式二：使用隨附 Python CLI 工具

```bash
pip install pyserial
python3 tools/ble_dongle_cli.py            # 自動偵測序列埠
python3 tools/ble_dongle_cli.py -p /dev/cu.usbmodemXXXX
```

### 方式三：使用 `screen` 或任意序列埠終端機

```bash
screen /dev/cu.usbmodemXXXX 115200
```

## 快速操作範例

```text
> scan start 8
[SCAN] started (active, duration=8s)
[SCAN] #00  E8:06:90:12:34:56 (public   )  RSSI= -52  CONN  name="MyBLEDevice"  uuids=0x180f

> connect 0
[CONN] connecting to E8:06:90:12:34:56 (public, timeout=10000ms)...
[CONN] connected conn=0  addr=E8:06:90:12:34:56 (public)  itvl=30.00ms
[MTU] conn=0  mtu=256
[GATT] conn=0  services=3  chars=5  descs=2
  SVC  [0x0010..0x001f]  uuid=0x180f
    CHR  val=0x0012 (def=0x0011)  props=[R|N       ]  cccd=0x0013  uuid=0x2a19

> read 0x0012
[READ] conn=0  handle=0x0012  len=1  hex=64  ascii="d"

> sub 0x0012
[SUB] conn=0  cccd=0x0013  mode=notify  status=0
[NOTIFY] conn=0  handle=0x0012  len=1  hex=63  ascii="c"

> write 0x0025 "str:hello world"
> wnr 0x0025 0102ff
> disconnect
```

## 完整指令速查表

| 指令 | 說明 |
| :--- | :--- |
| `help` | 顯示所有可用指令 |
| `status` / `conns` | 顯示 Dongle 狀態、本機 MAC 與活躍連線列表 |
| `scan start [sec] [name=<sub>] [rssi=<min>] [passive]` | 開始掃描 BLE 裝置（`sec=0` 為持續掃描） |
| `scan stop` | 停止掃描 |
| `scan list` | 列出快取的掃描結果 |
| `connect <idx\|MAC> [public\|random] [timeout_ms]` | 依索引或 MAC 位址建立連線 |
| `disconnect [conn_handle\|all]` | 中斷指定或全部連線 |
| `discover [conn_handle]` | 手動重新探索 GATT 服務與特徵值 |
| `services [conn_handle]` | 顯示已探索的 GATT 表格 |
| `read <handle\|uuid> [conn_handle]` | 讀取特徵值或描述符（可用 `h:` 或 `u:` 明確指定） |
| `write <handle\|uuid> <hex\|str:text> [conn_handle]` | 寫入資料（With Response） |
| `wnr <handle\|uuid> <hex\|str:text> [conn_handle]` | 寫入資料（Without Response） |
| `sub <handle\|uuid> [notify\|indicate] [conn_handle]` | 訂閱通知或指示（預設自動選擇） |
| `unsub <handle\|uuid> [conn_handle]` | 取消訂閱 |
| `mtu [size] [conn_handle]` | 設定並交換 ATT MTU（23..517） |
| `pair [conn_handle]` | 發起 SMP 配對加密 |
| `passkey <6-digit> [conn_handle]` | 回覆配對 PIN 碼 |
| `unbond [MAC\|all]` | 清除儲存的配對資料 |
| `rssi [conn_handle]` | 讀取目前連線 RSSI |
| `txpwr [get]` / `txpwr set <dbm> [scope] [conn]` | 查詢／設定 BLE TX 功率（`-24..+20` dBm，`scope`: `default`/`adv`/`scan`/`init`/`conn`/`all`） |
| `phy [get] [conn]` / `phy default <phy>` / `phy set <phy>` | 查詢／設定 BLE PHY（`1m`、`2m`、`coded`、`coded_s2`、`coded_s8`、`any`） |
| `dtm tx <ch> [len] [payload] [phy]` | 啟動 BLE DTM 發射測試（頻道 `0..39`） |
| `dtm rx <ch> [phy] [std\|stable]` | 啟動 BLE DTM 接收測試（頻道 `0..39`） |
| `dtm stop` | 停止 BLE DTM 射頻測試 |
| `config [auto_discover on\|off] [auto_mtu on\|off]` | 設定連線後自動交換 MTU 與探索 GATT |
| `format <text\|json>` | 切換文字或 NDJSON 輸出格式 |
| `echo <on\|off>` | 切換序列埠字元回顯 |
| `log <none\|error\|warn\|info\|debug>` | 調整 ESP-IDF 系統日誌等級 |
| `reboot` | 重新啟動 Dongle |

## 專案目錄結構

```text
esp32c3_dongle/
├── main/                  # 韌體原始碼
│   ├── app_main.c         # 進入點與初始化
│   ├── dongle_transport.* # USB Serial/JTAG 與 UART0 雙通道傳輸
│   ├── ble_dongle.*       # NimBLE Central：掃描、連線、GATT、SMP、RF 控制
│   ├── ble_peer.*         # 連線對象與 GATT 資料表管理
│   └── cli_cmds.*         # 序列埠指令解析與 Text / JSON 輸出
├── gui/                   # 本機 Web GUI（server.py + index.html / style.css / app.js）
├── tools/                 # Python CLI 工具 ble_dongle_cli.py
├── docs/screenshots/      # README 截圖
└── sdkconfig.defaults     # ESP32-C3、NimBLE、BLE 5.0 PHY、DTM 等預設設定
```

## JSON 輸出模式（NDJSON）

執行 `format json` 後，所有事件都會以單行 JSON 輸出，方便自動化腳本解析：

```json
{"event":"ready","mac":"AA:BB:CC:DD:EE:FF"}
{"event":"scan","idx":0,"addr":"E8:06:90:12:34:56","addr_type":"public","rssi":-52,"connectable":true,"name":"MyBLEDevice","uuids":"0x180f","mfg":""}
{"event":"connect","conn":0,"addr":"E8:06:90:12:34:56","addr_type":"public","itvl":24,"latency":0,"timeout":400}
{"event":"notify","conn":0,"handle":"0x0012","len":4,"hex":"01020304","ascii":"...."}
```
