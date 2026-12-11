#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "host/ble_hs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BLE_DONGLE_MAX_CONNS 3
#define BLE_PEER_MAX_SVCS    32
#define BLE_PEER_MAX_CHRS    128
#define BLE_PEER_MAX_DSCS    128

typedef struct {
    uint16_t start_handle;
    uint16_t end_handle;
    ble_uuid_any_t uuid;
} dongle_svc_t;

typedef struct {
    uint16_t svc_idx;
    uint16_t def_handle;
    uint16_t val_handle;
    uint16_t end_handle;
    uint8_t properties;
    ble_uuid_any_t uuid;
    uint16_t cccd_handle;
} dongle_chr_t;

typedef struct {
    uint16_t chr_idx;
    uint16_t handle;
    ble_uuid_any_t uuid;
} dongle_dsc_t;

typedef struct dongle_peer dongle_peer_t;

/**
 * @brief GATT 探索完成回呼
 */
typedef void (*ble_peer_disc_cb_t)(dongle_peer_t *peer, int status, void *arg);

struct dongle_peer {
    bool active;
    uint16_t conn_handle;
    ble_addr_t addr;
    uint16_t mtu;
    bool encrypted;
    bool discovering;
    bool discovered;

    dongle_svc_t *svcs;
    size_t svc_count;
    size_t svc_cap;

    dongle_chr_t *chrs;
    size_t chr_count;
    size_t chr_cap;

    dongle_dsc_t *dscs;
    size_t dsc_count;
    size_t dsc_cap;

    /* 探索狀態機索引 */
    size_t disc_svc_idx;
    size_t disc_chr_idx;
    ble_peer_disc_cb_t disc_cb;
    void *disc_arg;
};

/**
 * @brief 初始化 Peer 管理模組
 */
void ble_peer_init(void);

/**
 * @brief 新增連線 Peer 並設為預設連線
 */
dongle_peer_t *ble_peer_add(uint16_t conn_handle, const ble_addr_t *addr);

/**
 * @brief 移除並釋放指定連線的 Peer 資料
 */
void ble_peer_remove(uint16_t conn_handle);

/**
 * @brief 依 conn_handle 查找 Peer
 */
dongle_peer_t *ble_peer_find(uint16_t conn_handle);

/**
 * @brief 依索引（0 ~ BLE_DONGLE_MAX_CONNS-1）取得槽位
 */
dongle_peer_t *ble_peer_at(size_t slot);

/**
 * @brief 取得目前活躍連線數
 */
size_t ble_peer_count(void);

/**
 * @brief 取得預設連線（最近建立或切換的活躍連線）
 * @return conn_handle，無連線時回傳 BLE_HS_CONN_HANDLE_NONE
 */
uint16_t ble_peer_default_conn(void);

/**
 * @brief 設定預設連線
 */
void ble_peer_set_default_conn(uint16_t conn_handle);

/**
 * @brief 啟動完整 GATT Service / Characteristic / Descriptor 探索
 */
int ble_peer_discover_all(uint16_t conn_handle, ble_peer_disc_cb_t cb, void *arg);

/**
 * @brief 依特徵值 handle（val_handle）查找 Characteristic
 */
const dongle_chr_t *ble_peer_find_chr_by_handle(const dongle_peer_t *peer, uint16_t val_handle);

/**
 * @brief 依 UUID 查找 Characteristic
 */
const dongle_chr_t *ble_peer_find_chr_by_uuid(const dongle_peer_t *peer, const ble_uuid_t *uuid);

/**
 * @brief 依 UUID 查找 Descriptor
 */
const dongle_dsc_t *ble_peer_find_dsc_by_uuid(const dongle_peer_t *peer, const ble_uuid_t *uuid);

/**
 * @brief 查找指定 Characteristic 的 CCCD (0x2902) handle，找不到回傳 0
 */
uint16_t ble_peer_find_cccd(const dongle_peer_t *peer, uint16_t chr_val_handle);

#ifdef __cplusplus
}
#endif
