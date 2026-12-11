#include "ble_peer.h"

#include <stdlib.h>
#include <string.h>

static dongle_peer_t s_peers[BLE_DONGLE_MAX_CONNS];
static uint16_t s_default_conn = BLE_HS_CONN_HANDLE_NONE;

static void peer_clear_gatt(dongle_peer_t *peer)
{
    free(peer->svcs);
    free(peer->chrs);
    free(peer->dscs);
    peer->svcs = NULL;
    peer->chrs = NULL;
    peer->dscs = NULL;
    peer->svc_count = 0;
    peer->svc_cap = 0;
    peer->chr_count = 0;
    peer->chr_cap = 0;
    peer->dsc_count = 0;
    peer->dsc_cap = 0;
    peer->discovered = false;
    peer->discovering = false;
    peer->disc_svc_idx = 0;
    peer->disc_chr_idx = 0;
}

static bool ensure_cap(void **ptr, size_t *cap, size_t count, size_t elem_size, size_t max_items, size_t init_cap)
{
    if (count < *cap) {
        return true;
    }
    if (*cap >= max_items) {
        return false;
    }
    size_t new_cap = (*cap == 0) ? init_cap : (*cap * 2);
    if (new_cap > max_items) {
        new_cap = max_items;
    }
    void *tmp = realloc(*ptr, new_cap * elem_size);
    if (tmp == NULL) {
        return false;
    }
    *ptr = tmp;
    *cap = new_cap;
    return true;
}

static void disc_finish(dongle_peer_t *peer, int status)
{
    peer->discovering = false;
    peer->discovered = (status == 0);
    ble_peer_disc_cb_t cb = peer->disc_cb;
    void *arg = peer->disc_arg;
    peer->disc_cb = NULL;
    peer->disc_arg = NULL;
    if (cb != NULL) {
        cb(peer, status, arg);
    }
}

static void disc_next_dsc(dongle_peer_t *peer);
static void disc_next_chr(dongle_peer_t *peer);

static int on_dsc_disc(uint16_t conn_handle, const struct ble_gatt_error *error,
                       uint16_t chr_val_handle, const struct ble_gatt_dsc *dsc, void *arg)
{
    (void)chr_val_handle;
    dongle_peer_t *peer = (dongle_peer_t *)arg;
    if (peer == NULL || !peer->active || peer->conn_handle != conn_handle) {
        return BLE_HS_EDONE;
    }

    if (error->status == 0 && dsc != NULL) {
        if (peer->disc_chr_idx < peer->chr_count) {
            dongle_chr_t *chr = &peer->chrs[peer->disc_chr_idx];
            if (dsc->handle > chr->val_handle && dsc->handle <= chr->end_handle) {
                if (ensure_cap((void **)&peer->dscs, &peer->dsc_cap, peer->dsc_count,
                               sizeof(dongle_dsc_t), BLE_PEER_MAX_DSCS, 16)) {
                    dongle_dsc_t *item = &peer->dscs[peer->dsc_count++];
                    item->chr_idx = (uint16_t)peer->disc_chr_idx;
                    item->handle = dsc->handle;
                    ble_uuid_copy(&item->uuid, &dsc->uuid.u);
                }
                if (ble_uuid_u16(&dsc->uuid.u) == 0x2902) {
                    chr->cccd_handle = dsc->handle;
                }
            }
        }
        return 0;
    }

    if (error->status == BLE_HS_EDONE) {
        peer->disc_chr_idx++;
        disc_next_dsc(peer);
        return 0;
    }

    /* 部分裝置對特定區間回傳屬性未找到或其他非致命錯誤時，繼續下一個特徵值 */
    if (error->status == BLE_HS_ATT_ERR(BLE_ATT_ERR_ATTR_NOT_FOUND)) {
        peer->disc_chr_idx++;
        disc_next_dsc(peer);
        return 0;
    }

    disc_finish(peer, error->status);
    return 0;
}

static void disc_next_dsc(dongle_peer_t *peer)
{
    while (peer->disc_chr_idx < peer->chr_count) {
        const dongle_chr_t *chr = &peer->chrs[peer->disc_chr_idx];
        if (chr->val_handle < chr->end_handle) {
            int rc = ble_gattc_disc_all_dscs(peer->conn_handle,
                                             chr->val_handle,
                                             chr->end_handle,
                                             on_dsc_disc,
                                             peer);
            if (rc != 0) {
                disc_finish(peer, rc);
            }
            return;
        }
        peer->disc_chr_idx++;
    }

    disc_finish(peer, 0);
}

static int on_chr_disc(uint16_t conn_handle, const struct ble_gatt_error *error,
                       const struct ble_gatt_chr *chr, void *arg)
{
    dongle_peer_t *peer = (dongle_peer_t *)arg;
    if (peer == NULL || !peer->active || peer->conn_handle != conn_handle) {
        return BLE_HS_EDONE;
    }

    if (error->status == 0 && chr != NULL) {
        if (ensure_cap((void **)&peer->chrs, &peer->chr_cap, peer->chr_count,
                       sizeof(dongle_chr_t), BLE_PEER_MAX_CHRS, 16)) {
            uint16_t svc_idx = (uint16_t)peer->disc_svc_idx;
            if (peer->chr_count > 0) {
                dongle_chr_t *prev = &peer->chrs[peer->chr_count - 1];
                if (prev->svc_idx == svc_idx && chr->def_handle > 0) {
                    prev->end_handle = chr->def_handle - 1;
                }
            }
            dongle_chr_t *item = &peer->chrs[peer->chr_count++];
            memset(item, 0, sizeof(*item));
            item->svc_idx = svc_idx;
            item->def_handle = chr->def_handle;
            item->val_handle = chr->val_handle;
            item->end_handle = peer->svcs[svc_idx].end_handle;
            item->properties = chr->properties;
            ble_uuid_copy(&item->uuid, &chr->uuid.u);
        }
        return 0;
    }

    if (error->status == BLE_HS_EDONE ||
        error->status == BLE_HS_ATT_ERR(BLE_ATT_ERR_ATTR_NOT_FOUND)) {
        peer->disc_svc_idx++;
        disc_next_chr(peer);
        return 0;
    }

    disc_finish(peer, error->status);
    return 0;
}

static void disc_next_chr(dongle_peer_t *peer)
{
    while (peer->disc_svc_idx < peer->svc_count) {
        const dongle_svc_t *svc = &peer->svcs[peer->disc_svc_idx];
        if (svc->start_handle < svc->end_handle) {
            int rc = ble_gattc_disc_all_chrs(peer->conn_handle,
                                             svc->start_handle,
                                             svc->end_handle,
                                             on_chr_disc,
                                             peer);
            if (rc != 0) {
                disc_finish(peer, rc);
            }
            return;
        }
        peer->disc_svc_idx++;
    }

    /* 所有 Service 的 Characteristics 皆已探索完畢，開始探索 Descriptors */
    peer->disc_chr_idx = 0;
    disc_next_dsc(peer);
}

static int on_svc_disc(uint16_t conn_handle, const struct ble_gatt_error *error,
                       const struct ble_gatt_svc *service, void *arg)
{
    dongle_peer_t *peer = (dongle_peer_t *)arg;
    if (peer == NULL || !peer->active || peer->conn_handle != conn_handle) {
        return BLE_HS_EDONE;
    }

    if (error->status == 0 && service != NULL) {
        if (ensure_cap((void **)&peer->svcs, &peer->svc_cap, peer->svc_count,
                       sizeof(dongle_svc_t), BLE_PEER_MAX_SVCS, 8)) {
            dongle_svc_t *item = &peer->svcs[peer->svc_count++];
            item->start_handle = service->start_handle;
            item->end_handle = service->end_handle;
            ble_uuid_copy(&item->uuid, &service->uuid.u);
        }
        return 0;
    }

    if (error->status == BLE_HS_EDONE) {
        peer->disc_svc_idx = 0;
        disc_next_chr(peer);
        return 0;
    }

    disc_finish(peer, error->status);
    return 0;
}

void ble_peer_init(void)
{
    memset(s_peers, 0, sizeof(s_peers));
    s_default_conn = BLE_HS_CONN_HANDLE_NONE;
}

dongle_peer_t *ble_peer_add(uint16_t conn_handle, const ble_addr_t *addr)
{
    dongle_peer_t *existing = ble_peer_find(conn_handle);
    if (existing != NULL) {
        if (addr != NULL) {
            existing->addr = *addr;
        }
        s_default_conn = conn_handle;
        return existing;
    }

    for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
        if (!s_peers[i].active) {
            memset(&s_peers[i], 0, sizeof(s_peers[i]));
            s_peers[i].active = true;
            s_peers[i].conn_handle = conn_handle;
            if (addr != NULL) {
                s_peers[i].addr = *addr;
            }
            s_peers[i].mtu = 23;
            s_default_conn = conn_handle;
            return &s_peers[i];
        }
    }
    return NULL;
}

void ble_peer_remove(uint16_t conn_handle)
{
    for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
        if (s_peers[i].active && s_peers[i].conn_handle == conn_handle) {
            peer_clear_gatt(&s_peers[i]);
            memset(&s_peers[i], 0, sizeof(s_peers[i]));
            break;
        }
    }

    if (s_default_conn == conn_handle) {
        s_default_conn = BLE_HS_CONN_HANDLE_NONE;
        for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
            if (s_peers[i].active) {
                s_default_conn = s_peers[i].conn_handle;
                break;
            }
        }
    }
}

dongle_peer_t *ble_peer_find(uint16_t conn_handle)
{
    for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
        if (s_peers[i].active && s_peers[i].conn_handle == conn_handle) {
            return &s_peers[i];
        }
    }
    return NULL;
}

dongle_peer_t *ble_peer_at(size_t slot)
{
    if (slot >= BLE_DONGLE_MAX_CONNS) {
        return NULL;
    }
    return &s_peers[slot];
}

size_t ble_peer_count(void)
{
    size_t n = 0;
    for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
        if (s_peers[i].active) {
            n++;
        }
    }
    return n;
}

uint16_t ble_peer_default_conn(void)
{
    if (s_default_conn != BLE_HS_CONN_HANDLE_NONE && ble_peer_find(s_default_conn) != NULL) {
        return s_default_conn;
    }
    for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
        if (s_peers[i].active) {
            s_default_conn = s_peers[i].conn_handle;
            return s_default_conn;
        }
    }
    return BLE_HS_CONN_HANDLE_NONE;
}

void ble_peer_set_default_conn(uint16_t conn_handle)
{
    if (ble_peer_find(conn_handle) != NULL) {
        s_default_conn = conn_handle;
    }
}

int ble_peer_discover_all(uint16_t conn_handle, ble_peer_disc_cb_t cb, void *arg)
{
    dongle_peer_t *peer = ble_peer_find(conn_handle);
    if (peer == NULL) {
        return BLE_HS_ENOTCONN;
    }
    if (peer->discovering) {
        return BLE_HS_EBUSY;
    }

    peer_clear_gatt(peer);
    peer->discovering = true;
    peer->disc_cb = cb;
    peer->disc_arg = arg;

    int rc = ble_gattc_disc_all_svcs(conn_handle, on_svc_disc, peer);
    if (rc != 0) {
        peer->discovering = false;
        peer->disc_cb = NULL;
        peer->disc_arg = NULL;
    }
    return rc;
}

const dongle_chr_t *ble_peer_find_chr_by_handle(const dongle_peer_t *peer, uint16_t val_handle)
{
    if (peer == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < peer->chr_count; i++) {
        if (peer->chrs[i].val_handle == val_handle) {
            return &peer->chrs[i];
        }
    }
    return NULL;
}

const dongle_chr_t *ble_peer_find_chr_by_uuid(const dongle_peer_t *peer, const ble_uuid_t *uuid)
{
    if (peer == NULL || uuid == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < peer->chr_count; i++) {
        if (ble_uuid_cmp(&peer->chrs[i].uuid.u, uuid) == 0) {
            return &peer->chrs[i];
        }
    }
    return NULL;
}

const dongle_dsc_t *ble_peer_find_dsc_by_uuid(const dongle_peer_t *peer, const ble_uuid_t *uuid)
{
    if (peer == NULL || uuid == NULL) {
        return NULL;
    }
    for (size_t i = 0; i < peer->dsc_count; i++) {
        if (ble_uuid_cmp(&peer->dscs[i].uuid.u, uuid) == 0) {
            return &peer->dscs[i];
        }
    }
    return NULL;
}

uint16_t ble_peer_find_cccd(const dongle_peer_t *peer, uint16_t chr_val_handle)
{
    if (peer == NULL) {
        return 0;
    }
    const dongle_chr_t *chr = ble_peer_find_chr_by_handle(peer, chr_val_handle);
    if (chr != NULL) {
        return chr->cccd_handle;
    }
    return 0;
}
