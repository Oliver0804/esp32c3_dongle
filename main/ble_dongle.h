#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#include "host/ble_hs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_SCAN_MAX_DEVICES 64

typedef enum {
    DONGLE_FMT_TEXT = 0,
    DONGLE_FMT_JSON = 1,
} dongle_format_t;

typedef struct {
    ble_addr_t addr;
    int8_t rssi;
    bool connectable;
    char name[33];
    char svc_uuids[64];
    uint16_t mfg_company;
    uint8_t mfg_data[24];
    uint8_t mfg_len;
    int64_t last_seen_ms;
    bool announced;
} dongle_scan_dev_t;

/**
 * @brief 初始化 NimBLE Central Dongle 與背景 Host Task
 */
esp_err_t ble_dongle_init(void);

/**
 * @brief 開始 BLE 掃描
 *
 * @param duration_sec 掃描秒數（0 代表持續掃描直到手動停止）
 * @param name_filter  名稱子字串過濾（不分大小寫，可為 NULL）
 * @param rssi_min     最低 RSSI 門檻（例如 -90；傳入 -128 表示不過濾）
 * @param passive      true 為被動掃描，false 為預設主動掃描
 */
int ble_dongle_scan_start(uint32_t duration_sec, const char *name_filter, int8_t rssi_min, bool passive);

/**
 * @brief 停止目前進行中的掃描
 */
int ble_dongle_scan_stop(void);

/**
 * @brief 列出目前掃描快取中的所有裝置
 */
void ble_dongle_scan_list(void);

/**
 * @brief 依掃描索引連線裝置
 */
int ble_dongle_connect_index(int index, uint32_t timeout_ms);

/**
 * @brief 依位址連線裝置
 */
int ble_dongle_connect_addr(const ble_addr_t *addr, uint32_t timeout_ms);

/**
 * @brief 從掃描快取中查詢指定 MAC 的位址型態（找到回傳 true）
 */
bool ble_dongle_lookup_scan_addr(const uint8_t mac_be[6], ble_addr_t *out_addr);

/**
 * @brief 斷開連線（conn_handle = -1 代表預設連線，-2 代表全部連線）
 */
int ble_dongle_disconnect(int conn_handle);

/**
 * @brief 手動啟動完整 GATT 服務/特徵值/描述符探索（conn_handle = -1 代表預設連線）
 */
int ble_dongle_discover(int conn_handle);

/**
 * @brief 印出已探索的 GATT 服務結構（conn_handle = -1 代表預設連線）
 */
int ble_dongle_print_services(int conn_handle);

/**
 * @brief 讀取特徵值或描述符
 */
int ble_dongle_read(int conn_handle, const char *target);

/**
 * @brief 寫入特徵值或描述符
 */
int ble_dongle_write(int conn_handle, const char *target, const uint8_t *data, size_t len, bool with_rsp);

/**
 * @brief 訂閱或取消訂閱 Notification / Indication
 *
 * @param mode 0=取消訂閱, 1=Notify, 2=Indicate, -1=自動選擇（Notify 優先）
 */
int ble_dongle_subscribe(int conn_handle, const char *target, int mode);

/**
 * @brief 發起 ATT MTU 交換（0 代表使用目前偏好值）
 */
int ble_dongle_exchange_mtu(int conn_handle, uint16_t mtu);

/**
 * @brief 發起配對與加密
 */
int ble_dongle_pair(int conn_handle);

/**
 * @brief 回覆配對 PIN 碼
 */
int ble_dongle_passkey(int conn_handle, uint32_t passkey);

/**
 * @brief 清除配對資料（mac_or_all 為 "all" 或 NULL 時清除全部）
 */
int ble_dongle_unbond(const char *mac_or_all);

/**
 * @brief 讀取即時連線 RSSI
 */
int ble_dongle_rssi(int conn_handle);

/**
 * @brief 設定 BLE TX 發射功率（scope: default/adv/scan/init/conn/all，dbm: -24..+20）
 */
int ble_dongle_txpwr_set(const char *scope, int dbm, int conn_handle);

/**
 * @brief 查詢並輸出目前各範圍的 BLE TX 發射功率
 */
void ble_dongle_txpwr_get(void);

/**
 * @brief 讀取連線目前的 TX/RX PHY（conn_handle = -1 代表預設連線）
 */
int ble_dongle_phy_get(int conn_handle);

/**
 * @brief 設定新連線的預設偏好 PHY（tx_mask / rx_mask 使用 BLE_GAP_LE_PHY_*_MASK）
 */
int ble_dongle_phy_set_default(uint8_t tx_mask, uint8_t rx_mask);

/**
 * @brief 切換指定連線的 PHY（conn_handle = -1 代表預設連線）
 */
int ble_dongle_phy_set(int conn_handle, uint8_t tx_mask, uint8_t rx_mask, uint16_t phy_opts);

/**
 * @brief 啟動 BLE DTM 發射測試（phy: 0=legacy 1M, 1=1M, 2=2M, 3=Coded S8, 4=Coded S2）
 */
int ble_dongle_dtm_tx(uint8_t ch, uint8_t len, uint8_t payload, uint8_t phy);

/**
 * @brief 啟動 BLE DTM 接收測試（phy: 0=legacy 1M, 1=1M, 2=2M, 3=Coded；mod_index: 0=std, 1=stable）
 */
int ble_dongle_dtm_rx(uint8_t ch, uint8_t phy, uint8_t mod_index);

/**
 * @brief 停止 BLE DTM 測試
 */
int ble_dongle_dtm_stop(void);

/**
 * @brief 輸出 Dongle 目前整體狀態與連線列表
 */
void ble_dongle_print_status(void);

/**
 * @brief 設定／查詢輸出格式（Text / JSON）
 */
void ble_dongle_set_format(dongle_format_t fmt);
dongle_format_t ble_dongle_get_format(void);

/**
 * @brief 設定／查詢連線後自動行為
 */
void ble_dongle_set_auto_discover(bool enabled);
bool ble_dongle_get_auto_discover(void);
void ble_dongle_set_auto_mtu(bool enabled);
bool ble_dongle_get_auto_mtu(void);

/**
 * @brief 工具函式：解析 MAC 字串（AA:BB:CC:DD:EE:FF）存入 little-endian ble_addr_t
 */
bool ble_dongle_parse_mac(const char *str, ble_addr_t *out_addr, uint8_t default_type);

/**
 * @brief 工具函式：將 ble_addr_t 格式化為 AA:BB:CC:DD:EE:FF
 */
void ble_dongle_format_mac(const ble_addr_t *addr, char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
