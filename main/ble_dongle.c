#include "ble_dongle.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ble_peer.h"
#include "dongle_transport.h"
#include "esp_bt.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "host/ble_hs.h"
#include "host/ble_sm.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"

static const char *TAG = "ble_dongle";

void ble_store_config_init(void);

typedef struct {
    uint16_t handle;
    bool is_cccd;
    int sub_mode;
} gatt_op_ctx_t;

static dongle_scan_dev_t s_scan_devs[BLE_SCAN_MAX_DEVICES];
static size_t s_scan_count = 0;
static SemaphoreHandle_t s_scan_mutex = NULL;

static bool s_host_ready = false;
static uint8_t s_own_addr_type = BLE_OWN_ADDR_PUBLIC;
static uint8_t s_own_addr[6] = {0};

static dongle_format_t s_format = DONGLE_FMT_TEXT;
static bool s_auto_discover = true;
static bool s_auto_mtu = true;

static char s_name_filter[33] = {0};
static int8_t s_rssi_min = -128;

static int ble_dongle_gap_event(struct ble_gap_event *event, void *arg);

static const char *addr_type_str(uint8_t type)
{
    switch (type) {
    case BLE_ADDR_PUBLIC:
        return "public";
    case BLE_ADDR_RANDOM:
        return "random";
    case BLE_ADDR_PUBLIC_ID:
        return "public_id";
    case BLE_ADDR_RANDOM_ID:
        return "random_id";
    default:
        return "unknown";
    }
}

void ble_dongle_format_mac(const ble_addr_t *addr, char *out, size_t out_size)
{
    if (addr == NULL || out == NULL || out_size < 18) {
        if (out != NULL && out_size > 0) {
            out[0] = '\0';
        }
        return;
    }
    snprintf(out, out_size, "%02X:%02X:%02X:%02X:%02X:%02X",
             addr->val[5], addr->val[4], addr->val[3],
             addr->val[2], addr->val[1], addr->val[0]);
}

bool ble_dongle_parse_mac(const char *str, ble_addr_t *out_addr, uint8_t default_type)
{
    if (str == NULL || out_addr == NULL) {
        return false;
    }

    unsigned int b[6];
    char extra = '\0';
    int matched = sscanf(str, "%2x:%2x:%2x:%2x:%2x:%2x%c",
                         &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &extra);
    if (matched != 6) {
        matched = sscanf(str, "%2x-%2x-%2x-%2x-%2x-%2x%c",
                         &b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &extra);
    }
    if (matched != 6) {
        return false;
    }

    out_addr->type = default_type;
    for (int i = 0; i < 6; i++) {
        if (b[i] > 0xFF) {
            return false;
        }
        out_addr->val[5 - i] = (uint8_t)b[i];
    }
    return true;
}

static bool str_icontains(const char *haystack, const char *needle)
{
    if (needle == NULL || needle[0] == '\0') {
        return true;
    }
    if (haystack == NULL || haystack[0] == '\0') {
        return false;
    }
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p != '\0'; p++) {
        size_t i = 0;
        while (i < nlen && p[i] != '\0' &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) {
            return true;
        }
    }
    return false;
}

static void format_props(uint8_t props, char *buf, size_t size)
{
    buf[0] = '\0';
    struct {
        uint8_t mask;
        const char *label;
    } items[] = {
        { BLE_GATT_CHR_PROP_READ, "R" },
        { BLE_GATT_CHR_PROP_WRITE_NO_RSP, "WNR" },
        { BLE_GATT_CHR_PROP_WRITE, "W" },
        { BLE_GATT_CHR_PROP_NOTIFY, "N" },
        { BLE_GATT_CHR_PROP_INDICATE, "I" },
        { BLE_GATT_CHR_PROP_AUTH_SIGN_WRITE, "SW" },
        { BLE_GATT_CHR_PROP_BROADCAST, "BC" },
        { BLE_GATT_CHR_PROP_EXTENDED, "EXT" },
    };

    bool first = true;
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
        if (props & items[i].mask) {
            if (!first) {
                strlcat(buf, "|", size);
            }
            strlcat(buf, items[i].label, size);
            first = false;
        }
    }
    if (first) {
        strlcpy(buf, "-", size);
    }
}

static int resolve_conn_handle(int conn_handle)
{
    if (conn_handle >= 0) {
        return (ble_peer_find((uint16_t)conn_handle) != NULL) ? conn_handle : -1;
    }
    uint16_t def = ble_peer_default_conn();
    return (def == BLE_HS_CONN_HANDLE_NONE) ? -1 : (int)def;
}

static bool is_hex_str(const char *s, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (!isxdigit((unsigned char)s[i])) {
            return false;
        }
    }
    return len > 0;
}

static bool parse_handle_str(const char *s, uint16_t *out_handle)
{
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    char *end = NULL;
    unsigned long val = 0;
    if (strncmp(s, "0x", 2) == 0 || strncmp(s, "0X", 2) == 0) {
        val = strtoul(s + 2, &end, 16);
    } else {
        for (const char *p = s; *p != '\0'; p++) {
            if (!isdigit((unsigned char)*p)) {
                return false;
            }
        }
        val = strtoul(s, &end, 10);
    }
    if (end == NULL || *end != '\0' || val == 0 || val > 0xFFFF) {
        return false;
    }
    *out_handle = (uint16_t)val;
    return true;
}

static bool parse_uuid_str(const char *s, ble_uuid_any_t *out_uuid)
{
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    const char *p = s;
    if (strncmp(p, "0x", 2) == 0 || strncmp(p, "0X", 2) == 0) {
        p += 2;
    }
    size_t len = strlen(p);
    if (len == 4 && is_hex_str(p, 4)) {
        uint16_t u16 = (uint16_t)strtoul(p, NULL, 16);
        out_uuid->u16 = (ble_uuid16_t)BLE_UUID16_INIT(u16);
        return true;
    }
    if (len == 8 && is_hex_str(p, 8)) {
        uint32_t u32 = (uint32_t)strtoul(p, NULL, 16);
        out_uuid->u32 = (ble_uuid32_t)BLE_UUID32_INIT(u32);
        return true;
    }
    return ble_uuid_from_str(out_uuid, s) == 0;
}

/**
 * @brief 解析目標特徵值或描述符（支援 h:handle、u:uuid、0xXXXX handle、4字元hex/128-bit UUID）
 */
static bool resolve_target_handle(const dongle_peer_t *peer, const char *target,
                                  uint16_t *out_handle, const dongle_chr_t **out_chr)
{
    if (peer == NULL || target == NULL || target[0] == '\0') {
        return false;
    }
    if (out_chr != NULL) {
        *out_chr = NULL;
    }

    if (strncmp(target, "h:", 2) == 0 || strncmp(target, "H:", 2) == 0) {
        uint16_t h = 0;
        if (!parse_handle_str(target + 2, &h)) {
            return false;
        }
        *out_handle = h;
        if (out_chr != NULL) {
            *out_chr = ble_peer_find_chr_by_handle(peer, h);
        }
        return true;
    }

    if (strncmp(target, "u:", 2) == 0 || strncmp(target, "U:", 2) == 0) {
        ble_uuid_any_t uuid;
        if (!parse_uuid_str(target + 2, &uuid)) {
            return false;
        }
        const dongle_chr_t *chr = ble_peer_find_chr_by_uuid(peer, &uuid.u);
        if (chr != NULL) {
            *out_handle = chr->val_handle;
            if (out_chr != NULL) {
                *out_chr = chr;
            }
            return true;
        }
        const dongle_dsc_t *dsc = ble_peer_find_dsc_by_uuid(peer, &uuid.u);
        if (dsc != NULL) {
            *out_handle = dsc->handle;
            return true;
        }
        return false;
    }

    size_t len = strlen(target);
    bool has_hex_alpha = false;
    for (size_t i = 0; i < len; i++) {
        char c = (char)tolower((unsigned char)target[i]);
        if (c >= 'a' && c <= 'f') {
            has_hex_alpha = true;
            break;
        }
    }

    /* 含 '-' 的 128-bit UUID、32 字元 hex、或含 a-f 的 4/8 字元短 UUID 優先當成 UUID */
    bool looks_like_uuid = (strchr(target, '-') != NULL) ||
                           (len == 32 && is_hex_str(target, 32)) ||
                           ((len == 4 || len == 8) && is_hex_str(target, len) && has_hex_alpha);

    if (looks_like_uuid) {
        ble_uuid_any_t uuid;
        if (parse_uuid_str(target, &uuid)) {
            const dongle_chr_t *chr = ble_peer_find_chr_by_uuid(peer, &uuid.u);
            if (chr != NULL) {
                *out_handle = chr->val_handle;
                if (out_chr != NULL) {
                    *out_chr = chr;
                }
                return true;
            }
            const dongle_dsc_t *dsc = ble_peer_find_dsc_by_uuid(peer, &uuid.u);
            if (dsc != NULL) {
                *out_handle = dsc->handle;
                return true;
            }
        }
        return false;
    }

    uint16_t h = 0;
    if (parse_handle_str(target, &h)) {
        *out_handle = h;
        if (out_chr != NULL) {
            *out_chr = ble_peer_find_chr_by_handle(peer, h);
        }
        return true;
    }

    /* 最後再嘗試一次當 UUID 查詢（例如純數字 4 碼 16-bit UUID 但未加 u:） */
    ble_uuid_any_t uuid;
    if (parse_uuid_str(target, &uuid)) {
        const dongle_chr_t *chr = ble_peer_find_chr_by_uuid(peer, &uuid.u);
        if (chr != NULL) {
            *out_handle = chr->val_handle;
            if (out_chr != NULL) {
                *out_chr = chr;
            }
            return true;
        }
    }
    return false;
}

static void emit_error(const char *op, int rc)
{
    if (s_format == DONGLE_FMT_JSON) {
        char op_esc[64];
        dongle_json_escape(op, strlen(op), op_esc, sizeof(op_esc));
        dongle_printf("{\"event\":\"error\",\"op\":\"%s\",\"code\":%d}\r\n", op_esc, rc);
    } else {
        dongle_printf("[ERR] %s failed (rc=%d)\r\n", op, rc);
    }
}

static void emit_scan_device(size_t index, const dongle_scan_dev_t *dev)
{
    char mac[18];
    ble_dongle_format_mac(&dev->addr, mac, sizeof(mac));

    if (s_format == DONGLE_FMT_JSON) {
        char name_esc[80];
        char uuids_esc[128];
        char mfg_hex[52] = {0};
        dongle_json_escape(dev->name, strlen(dev->name), name_esc, sizeof(name_esc));
        dongle_json_escape(dev->svc_uuids, strlen(dev->svc_uuids), uuids_esc, sizeof(uuids_esc));
        if (dev->mfg_len > 0) {
            dongle_bytes_to_hex(dev->mfg_data, dev->mfg_len, mfg_hex, sizeof(mfg_hex));
        }
        dongle_printf("{\"event\":\"scan\",\"idx\":%u,\"addr\":\"%s\",\"addr_type\":\"%s\","
                      "\"rssi\":%d,\"connectable\":%s,\"name\":\"%s\",\"uuids\":\"%s\",\"mfg\":\"%s\"}\r\n",
                      (unsigned)index, mac, addr_type_str(dev->addr.type), dev->rssi,
                      dev->connectable ? "true" : "false", name_esc, uuids_esc, mfg_hex);
    } else {
        dongle_printf("[SCAN] #%02u  %s (%-9s)  RSSI=%4d  %s  name=\"%s\"%s%s\r\n",
                      (unsigned)index, mac, addr_type_str(dev->addr.type), dev->rssi,
                      dev->connectable ? "CONN" : "ADV ",
                      dev->name[0] ? dev->name : "(unknown)",
                      dev->svc_uuids[0] ? "  uuids=" : "",
                      dev->svc_uuids[0] ? dev->svc_uuids : "");
    }
}

static void print_peer_gatt(const dongle_peer_t *peer)
{
    if (peer == NULL) {
        return;
    }

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"discover\",\"conn\":%u,\"svcs\":%u,\"chrs\":%u,\"dscs\":%u}\r\n",
                      peer->conn_handle, (unsigned)peer->svc_count,
                      (unsigned)peer->chr_count, (unsigned)peer->dsc_count);
        for (size_t s = 0; s < peer->svc_count; s++) {
            const dongle_svc_t *svc = &peer->svcs[s];
            char svc_uuid[BLE_UUID_STR_LEN];
            ble_uuid_to_str(&svc->uuid.u, svc_uuid);
            dongle_printf("{\"event\":\"gatt_svc\",\"conn\":%u,\"start\":\"0x%04x\",\"end\":\"0x%04x\",\"uuid\":\"%s\"}\r\n",
                          peer->conn_handle, svc->start_handle, svc->end_handle, svc_uuid);

            for (size_t c = 0; c < peer->chr_count; c++) {
                const dongle_chr_t *chr = &peer->chrs[c];
                if (chr->svc_idx != s) {
                    continue;
                }
                char chr_uuid[BLE_UUID_STR_LEN];
                char props[32];
                ble_uuid_to_str(&chr->uuid.u, chr_uuid);
                format_props(chr->properties, props, sizeof(props));
                dongle_printf("{\"event\":\"gatt_chr\",\"conn\":%u,\"def\":\"0x%04x\",\"handle\":\"0x%04x\","
                              "\"cccd\":\"0x%04x\",\"props\":\"%s\",\"uuid\":\"%s\"}\r\n",
                              peer->conn_handle, chr->def_handle, chr->val_handle,
                              chr->cccd_handle, props, chr_uuid);

                for (size_t d = 0; d < peer->dsc_count; d++) {
                    const dongle_dsc_t *dsc = &peer->dscs[d];
                    if (dsc->chr_idx != c) {
                        continue;
                    }
                    char dsc_uuid[BLE_UUID_STR_LEN];
                    ble_uuid_to_str(&dsc->uuid.u, dsc_uuid);
                    dongle_printf("{\"event\":\"gatt_dsc\",\"conn\":%u,\"chr\":\"0x%04x\",\"handle\":\"0x%04x\",\"uuid\":\"%s\"}\r\n",
                                  peer->conn_handle, chr->val_handle, dsc->handle, dsc_uuid);
                }
            }
        }
        return;
    }

    dongle_printf("[GATT] conn=%u  services=%u  chars=%u  descs=%u\r\n",
                  peer->conn_handle, (unsigned)peer->svc_count,
                  (unsigned)peer->chr_count, (unsigned)peer->dsc_count);

    for (size_t s = 0; s < peer->svc_count; s++) {
        const dongle_svc_t *svc = &peer->svcs[s];
        char svc_uuid[BLE_UUID_STR_LEN];
        ble_uuid_to_str(&svc->uuid.u, svc_uuid);
        dongle_printf("  SVC  [0x%04x..0x%04x]  uuid=%s\r\n",
                      svc->start_handle, svc->end_handle, svc_uuid);

        for (size_t c = 0; c < peer->chr_count; c++) {
            const dongle_chr_t *chr = &peer->chrs[c];
            if (chr->svc_idx != s) {
                continue;
            }
            char chr_uuid[BLE_UUID_STR_LEN];
            char props[32];
            ble_uuid_to_str(&chr->uuid.u, chr_uuid);
            format_props(chr->properties, props, sizeof(props));
            if (chr->cccd_handle != 0) {
                dongle_printf("    CHR  val=0x%04x (def=0x%04x)  props=[%-10s]  cccd=0x%04x  uuid=%s\r\n",
                              chr->val_handle, chr->def_handle, props, chr->cccd_handle, chr_uuid);
            } else {
                dongle_printf("    CHR  val=0x%04x (def=0x%04x)  props=[%-10s]  uuid=%s\r\n",
                              chr->val_handle, chr->def_handle, props, chr_uuid);
            }

            for (size_t d = 0; d < peer->dsc_count; d++) {
                const dongle_dsc_t *dsc = &peer->dscs[d];
                if (dsc->chr_idx != c) {
                    continue;
                }
                char dsc_uuid[BLE_UUID_STR_LEN];
                ble_uuid_to_str(&dsc->uuid.u, dsc_uuid);
                dongle_printf("      DSC  handle=0x%04x  uuid=%s\r\n", dsc->handle, dsc_uuid);
            }
        }
    }
}

static void on_peer_disc_complete(dongle_peer_t *peer, int status, void *arg)
{
    (void)arg;
    if (status != 0) {
        emit_error("discover", status);
        return;
    }
    print_peer_gatt(peer);
}

static int on_mtu_exchange(uint16_t conn_handle, const struct ble_gatt_error *error,
                           uint16_t mtu, void *arg)
{
    bool trigger_disc = (arg != NULL);
    dongle_peer_t *peer = ble_peer_find(conn_handle);

    if (error->status == 0) {
        if (peer != NULL) {
            peer->mtu = mtu;
        }
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"mtu\",\"conn\":%u,\"mtu\":%u}\r\n", conn_handle, mtu);
        } else {
            dongle_printf("[MTU] conn=%u  mtu=%u\r\n", conn_handle, mtu);
        }
    } else {
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"mtu\",\"conn\":%u,\"status\":%u}\r\n", conn_handle, error->status);
        } else {
            dongle_printf("[MTU] conn=%u  exchange status=%u\r\n", conn_handle, error->status);
        }
    }

    if (trigger_disc && peer != NULL && !peer->discovering && !peer->discovered) {
        int rc = ble_peer_discover_all(conn_handle, on_peer_disc_complete, NULL);
        if (rc != 0) {
            emit_error("discover", rc);
        }
    }
    return 0;
}

static int on_gatt_read(uint16_t conn_handle, const struct ble_gatt_error *error,
                        struct ble_gatt_attr *attr, void *arg)
{
    gatt_op_ctx_t *ctx = (gatt_op_ctx_t *)arg;
    uint16_t handle = (ctx != NULL) ? ctx->handle : (attr ? attr->handle : 0);
    free(ctx);

    if (error->status != 0) {
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"read\",\"conn\":%u,\"handle\":\"0x%04x\",\"status\":%u}\r\n",
                          conn_handle, handle, error->status);
        } else {
            dongle_printf("[READ] conn=%u  handle=0x%04x  failed status=0x%04x\r\n",
                          conn_handle, handle, error->status);
        }
        return 0;
    }

    uint16_t len = (attr && attr->om) ? OS_MBUF_PKTLEN(attr->om) : 0;
    uint8_t *buf = (len > 0) ? malloc(len) : NULL;
    if (len > 0 && buf != NULL) {
        os_mbuf_copydata(attr->om, 0, len, buf);
    } else if (len > 0) {
        len = 0;
    }

    char *hex = malloc(len * 2 + 1);
    char *ascii = malloc(len + 1);
    if (hex != NULL && ascii != NULL) {
        dongle_bytes_to_hex(buf, len, hex, len * 2 + 1);
        dongle_bytes_to_ascii(buf, len, ascii, len + 1);

        if (s_format == DONGLE_FMT_JSON) {
            char *ascii_esc = malloc(len * 2 + 4);
            if (ascii_esc != NULL) {
                dongle_json_escape(ascii, len, ascii_esc, len * 2 + 4);
                dongle_printf("{\"event\":\"read\",\"conn\":%u,\"handle\":\"0x%04x\",\"len\":%u,\"hex\":\"%s\",\"ascii\":\"%s\"}\r\n",
                              conn_handle, attr->handle, len, hex, ascii_esc);
                free(ascii_esc);
            }
        } else {
            dongle_printf("[READ] conn=%u  handle=0x%04x  len=%u  hex=%s  ascii=\"%s\"\r\n",
                          conn_handle, attr->handle, len, hex, ascii);
        }
    }

    free(ascii);
    free(hex);
    free(buf);
    return 0;
}

static int on_gatt_write(uint16_t conn_handle, const struct ble_gatt_error *error,
                         struct ble_gatt_attr *attr, void *arg)
{
    gatt_op_ctx_t *ctx = (gatt_op_ctx_t *)arg;
    uint16_t handle = (ctx != NULL) ? ctx->handle : (attr ? attr->handle : 0);
    bool is_cccd = (ctx != NULL) && ctx->is_cccd;
    int sub_mode = (ctx != NULL) ? ctx->sub_mode : 0;
    free(ctx);

    if (is_cccd) {
        const char *mode_str = (sub_mode == 0) ? "unsub" : (sub_mode == 2 ? "indicate" : "notify");
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"sub\",\"conn\":%u,\"cccd\":\"0x%04x\",\"mode\":\"%s\",\"status\":%u}\r\n",
                          conn_handle, handle, mode_str, error->status);
        } else {
            dongle_printf("[SUB] conn=%u  cccd=0x%04x  mode=%s  status=%u\r\n",
                          conn_handle, handle, mode_str, error->status);
        }
        return 0;
    }

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"write\",\"conn\":%u,\"handle\":\"0x%04x\",\"status\":%u}\r\n",
                      conn_handle, handle, error->status);
    } else {
        dongle_printf("[WRITE] conn=%u  handle=0x%04x  status=%u\r\n",
                      conn_handle, handle, error->status);
    }
    return 0;
}

static void handle_adv_report(const struct ble_gap_disc_desc *disc)
{
    if (disc->rssi < s_rssi_min) {
        return;
    }

    struct ble_hs_adv_fields fields;
    int rc = ble_hs_adv_parse_fields(&fields, disc->data, disc->length_data);

    char name_buf[33] = {0};
    char uuids_buf[64] = {0};
    uint16_t mfg_company = 0;
    uint8_t mfg_buf[24] = {0};
    uint8_t mfg_len = 0;

    if (rc == 0) {
        if (fields.name != NULL && fields.name_len > 0) {
            size_t n = fields.name_len;
            if (n >= sizeof(name_buf)) {
                n = sizeof(name_buf) - 1;
            }
            memcpy(name_buf, fields.name, n);
            name_buf[n] = '\0';
        }

        for (uint8_t i = 0; i < fields.num_uuids16; i++) {
            char tmp[8];
            snprintf(tmp, sizeof(tmp), "%s0x%04x", (i > 0) ? "," : "", fields.uuids16[i].value);
            strlcat(uuids_buf, tmp, sizeof(uuids_buf));
        }

        if (fields.num_uuids128 > 0) {
            char u128[BLE_UUID_STR_LEN];
            ble_uuid_to_str(&fields.uuids128[0].u, u128);
            if (uuids_buf[0] != '\0') {
                strlcat(uuids_buf, ",", sizeof(uuids_buf));
            }
            strlcat(uuids_buf, u128, sizeof(uuids_buf));
        }

        if (fields.mfg_data != NULL && fields.mfg_data_len > 0) {
            mfg_len = fields.mfg_data_len;
            if (mfg_len > sizeof(mfg_buf)) {
                mfg_len = sizeof(mfg_buf);
            }
            memcpy(mfg_buf, fields.mfg_data, mfg_len);
            if (mfg_len >= 2) {
                mfg_company = (uint16_t)mfg_buf[0] | ((uint16_t)mfg_buf[1] << 8);
            }
        }
    }

    bool connectable = (disc->event_type == BLE_HCI_ADV_RPT_EVTYPE_ADV_IND ||
                        disc->event_type == BLE_HCI_ADV_RPT_EVTYPE_DIR_IND);

    if (s_scan_mutex != NULL) {
        xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
    }

    int found = -1;
    for (size_t i = 0; i < s_scan_count; i++) {
        if (memcmp(s_scan_devs[i].addr.val, disc->addr.val, 6) == 0 &&
            s_scan_devs[i].addr.type == disc->addr.type) {
            found = (int)i;
            break;
        }
    }

    dongle_scan_dev_t snapshot = {0};
    bool should_announce = false;
    size_t announce_idx = 0;

    if (found < 0 && s_scan_count < BLE_SCAN_MAX_DEVICES) {
        found = (int)s_scan_count++;
        memset(&s_scan_devs[found], 0, sizeof(s_scan_devs[found]));
        s_scan_devs[found].addr = disc->addr;
    }

    if (found >= 0) {
        dongle_scan_dev_t *dev = &s_scan_devs[found];
        dev->rssi = disc->rssi;
        if (connectable) {
            dev->connectable = true;
        }
        bool name_newly_got = false;
        if (name_buf[0] != '\0') {
            if (dev->name[0] == '\0' || strcmp(dev->name, name_buf) != 0) {
                if (dev->name[0] == '\0') {
                    name_newly_got = true;
                }
                strlcpy(dev->name, name_buf, sizeof(dev->name));
            }
        }
        if (uuids_buf[0] != '\0' && dev->svc_uuids[0] == '\0') {
            strlcpy(dev->svc_uuids, uuids_buf, sizeof(dev->svc_uuids));
        }
        if (mfg_len > 0 && dev->mfg_len == 0) {
            dev->mfg_company = mfg_company;
            dev->mfg_len = mfg_len;
            memcpy(dev->mfg_data, mfg_buf, mfg_len);
        }
        dev->last_seen_ms = esp_timer_get_time() / 1000;

        bool match_name = str_icontains(dev->name, s_name_filter);
        if (match_name && (!dev->announced || name_newly_got)) {
            dev->announced = true;
            snapshot = *dev;
            announce_idx = (size_t)found;
            should_announce = true;
        }
    }

    if (s_scan_mutex != NULL) {
        xSemaphoreGive(s_scan_mutex);
    }

    if (should_announce) {
        emit_scan_device(announce_idx, &snapshot);
    }
}

static int ble_dongle_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    struct ble_gap_conn_desc desc;
    int rc;

    switch (event->type) {
    case BLE_GAP_EVENT_DISC:
        handle_adv_report(&event->disc);
        return 0;

    case BLE_GAP_EVENT_DISC_COMPLETE:
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"scan_complete\",\"reason\":%d,\"count\":%u}\r\n",
                          event->disc_complete.reason, (unsigned)s_scan_count);
        } else {
            dongle_printf("[SCAN] complete (reason=%d, devices=%u)\r\n",
                          event->disc_complete.reason, (unsigned)s_scan_count);
        }
        return 0;

    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status != 0) {
            emit_error("connect", event->connect.status);
            return 0;
        }

        rc = ble_gap_conn_find(event->connect.conn_handle, &desc);
        if (rc != 0) {
            emit_error("conn_find", rc);
            return 0;
        }

        dongle_peer_t *peer = ble_peer_add(event->connect.conn_handle, &desc.peer_ota_addr);
        if (peer == NULL) {
            emit_error("peer_add", BLE_HS_ENOMEM);
            ble_gap_terminate(event->connect.conn_handle, BLE_ERR_REM_USER_CONN_TERM);
            return 0;
        }

        {
            char mac[18];
            ble_dongle_format_mac(&desc.peer_ota_addr, mac, sizeof(mac));
            if (s_format == DONGLE_FMT_JSON) {
                dongle_printf("{\"event\":\"connect\",\"conn\":%u,\"addr\":\"%s\",\"addr_type\":\"%s\","
                              "\"itvl\":%u,\"latency\":%u,\"timeout\":%u}\r\n",
                              event->connect.conn_handle, mac, addr_type_str(desc.peer_ota_addr.type),
                              desc.conn_itvl, desc.conn_latency, desc.supervision_timeout);
            } else {
                dongle_printf("[CONN] connected conn=%u  addr=%s (%s)  itvl=%.2fms\r\n",
                              event->connect.conn_handle, mac, addr_type_str(desc.peer_ota_addr.type),
                              desc.conn_itvl * 1.25f);
            }
        }

        if (s_auto_mtu) {
            void *disc_flag = s_auto_discover ? (void *)1 : NULL;
            rc = ble_gattc_exchange_mtu(event->connect.conn_handle, on_mtu_exchange, disc_flag);
            if (rc != 0 && s_auto_discover) {
                ble_peer_discover_all(event->connect.conn_handle, on_peer_disc_complete, NULL);
            }
        } else if (s_auto_discover) {
            rc = ble_peer_discover_all(event->connect.conn_handle, on_peer_disc_complete, NULL);
            if (rc != 0) {
                emit_error("discover", rc);
            }
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        {
            char mac[18];
            ble_dongle_format_mac(&event->disconnect.conn.peer_ota_addr, mac, sizeof(mac));
            if (s_format == DONGLE_FMT_JSON) {
                dongle_printf("{\"event\":\"disconnect\",\"conn\":%u,\"addr\":\"%s\",\"reason\":%d}\r\n",
                              event->disconnect.conn.conn_handle, mac, event->disconnect.reason);
            } else {
                dongle_printf("[CONN] disconnected conn=%u  addr=%s  reason=0x%02x\r\n",
                              event->disconnect.conn.conn_handle, mac, event->disconnect.reason);
            }
            ble_peer_remove(event->disconnect.conn.conn_handle);
        }
        return 0;

    case BLE_GAP_EVENT_CONN_UPDATE:
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"conn_update\",\"conn\":%u,\"status\":%d}\r\n",
                          event->conn_update.conn_handle, event->conn_update.status);
        } else {
            dongle_printf("[CONN] updated conn=%u  status=%d\r\n",
                          event->conn_update.conn_handle, event->conn_update.status);
        }
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        {
            dongle_peer_t *p = ble_peer_find(event->enc_change.conn_handle);
            if (p != NULL && event->enc_change.status == 0) {
                p->encrypted = true;
            }
            if (s_format == DONGLE_FMT_JSON) {
                dongle_printf("{\"event\":\"enc_change\",\"conn\":%u,\"status\":%d}\r\n",
                              event->enc_change.conn_handle, event->enc_change.status);
            } else {
                dongle_printf("[SEC] enc_change conn=%u  status=%d\r\n",
                              event->enc_change.conn_handle, event->enc_change.status);
            }
        }
        return 0;

    case BLE_GAP_EVENT_PASSKEY_ACTION:
        if (event->passkey.params.action == BLE_SM_IOACT_INPUT) {
            if (s_format == DONGLE_FMT_JSON) {
                dongle_printf("{\"event\":\"passkey_req\",\"conn\":%u}\r\n", event->passkey.conn_handle);
            } else {
                dongle_printf("[SEC] passkey required for conn=%u; enter: passkey <6-digit>\r\n",
                              event->passkey.conn_handle);
            }
        } else if (event->passkey.params.action == BLE_SM_IOACT_NUMCMP) {
            if (s_format == DONGLE_FMT_JSON) {
                dongle_printf("{\"event\":\"numcmp\",\"conn\":%u,\"pin\":\"%06lu\"}\r\n",
                              event->passkey.conn_handle, (unsigned long)event->passkey.params.numcmp);
            } else {
                dongle_printf("[SEC] numeric comparison conn=%u  pin=%06lu (auto-accept)\r\n",
                              event->passkey.conn_handle, (unsigned long)event->passkey.params.numcmp);
            }
            struct ble_sm_io pkey = {
                .action = BLE_SM_IOACT_NUMCMP,
                .numcmp_accept = 1,
            };
            ble_sm_inject_io(event->passkey.conn_handle, &pkey);
        }
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING:
        rc = ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc);
        if (rc == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        return BLE_GAP_REPEAT_PAIRING_RETRY;

    case BLE_GAP_EVENT_NOTIFY_RX:
        {
            uint16_t len = (event->notify_rx.om != NULL) ? OS_MBUF_PKTLEN(event->notify_rx.om) : 0;
            uint8_t *buf = (len > 0) ? malloc(len) : NULL;
            if (len > 0 && buf != NULL) {
                os_mbuf_copydata(event->notify_rx.om, 0, len, buf);
            } else if (len > 0) {
                len = 0;
            }

            char *hex = malloc(len * 2 + 1);
            char *ascii = malloc(len + 1);
            if (hex != NULL && ascii != NULL) {
                dongle_bytes_to_hex(buf, len, hex, len * 2 + 1);
                dongle_bytes_to_ascii(buf, len, ascii, len + 1);

                const char *kind = event->notify_rx.indication ? "indicate" : "notify";
                if (s_format == DONGLE_FMT_JSON) {
                    char *ascii_esc = malloc(len * 2 + 4);
                    if (ascii_esc != NULL) {
                        dongle_json_escape(ascii, len, ascii_esc, len * 2 + 4);
                        dongle_printf("{\"event\":\"%s\",\"conn\":%u,\"handle\":\"0x%04x\",\"len\":%u,\"hex\":\"%s\",\"ascii\":\"%s\"}\r\n",
                                      kind, event->notify_rx.conn_handle, event->notify_rx.attr_handle,
                                      len, hex, ascii_esc);
                        free(ascii_esc);
                    }
                } else {
                    dongle_printf("[%s] conn=%u  handle=0x%04x  len=%u  hex=%s  ascii=\"%s\"\r\n",
                                  event->notify_rx.indication ? "INDICATE" : "NOTIFY",
                                  event->notify_rx.conn_handle, event->notify_rx.attr_handle,
                                  len, hex, ascii);
                }
            }
            free(ascii);
            free(hex);
            free(buf);
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        {
            dongle_peer_t *p = ble_peer_find(event->mtu.conn_handle);
            if (p != NULL) {
                p->mtu = event->mtu.value;
            }
            if (s_format == DONGLE_FMT_JSON) {
                dongle_printf("{\"event\":\"mtu\",\"conn\":%u,\"mtu\":%u}\r\n",
                              event->mtu.conn_handle, event->mtu.value);
            } else {
                dongle_printf("[MTU] conn=%u  mtu=%u\r\n",
                              event->mtu.conn_handle, event->mtu.value);
            }
        }
        return 0;

    case BLE_GAP_EVENT_PHY_UPDATE_COMPLETE:
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"phy_update\",\"conn\":%u,\"status\":%d,\"tx_phy\":%u,\"rx_phy\":%u}\r\n",
                          event->phy_updated.conn_handle, event->phy_updated.status,
                          event->phy_updated.tx_phy, event->phy_updated.rx_phy);
        } else {
            const char *tx_s = (event->phy_updated.tx_phy == BLE_GAP_LE_PHY_2M) ? "2M" :
                               (event->phy_updated.tx_phy == BLE_GAP_LE_PHY_CODED) ? "Coded" : "1M";
            const char *rx_s = (event->phy_updated.rx_phy == BLE_GAP_LE_PHY_2M) ? "2M" :
                               (event->phy_updated.rx_phy == BLE_GAP_LE_PHY_CODED) ? "Coded" : "1M";
            dongle_printf("[PHY] updated conn=%u  status=%d  tx=%s  rx=%s\r\n",
                          event->phy_updated.conn_handle, event->phy_updated.status, tx_s, rx_s);
        }
        return 0;

    default:
        return 0;
    }
}

static void on_host_reset(int reason)
{
    s_host_ready = false;
    ESP_LOGW(TAG, "NimBLE host reset reason=%d", reason);
}

static void on_host_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    if (rc != 0) {
        emit_error("ensure_addr", rc);
        return;
    }

    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    if (rc != 0) {
        emit_error("infer_addr", rc);
        return;
    }

    rc = ble_hs_id_copy_addr(s_own_addr_type, s_own_addr, NULL);
    if (rc != 0) {
        emit_error("copy_addr", rc);
        return;
    }

    s_host_ready = true;
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"ready\",\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\"}\r\n",
                      s_own_addr[5], s_own_addr[4], s_own_addr[3],
                      s_own_addr[2], s_own_addr[1], s_own_addr[0]);
    } else {
        dongle_printf("[READY] BLE host synced  mac=%02X:%02X:%02X:%02X:%02X:%02X\r\n",
                      s_own_addr[5], s_own_addr[4], s_own_addr[3],
                      s_own_addr[2], s_own_addr[1], s_own_addr[0]);
    }
}

static void ble_dongle_host_task(void *param)
{
    (void)param;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

esp_err_t ble_dongle_init(void)
{
    if (s_scan_mutex == NULL) {
        s_scan_mutex = xSemaphoreCreateMutex();
        if (s_scan_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    ble_peer_init();

    esp_err_t ret = nimble_port_init();
    if (ret != ESP_OK) {
        return ret;
    }

    ble_hs_cfg.reset_cb = on_host_reset;
    ble_hs_cfg.sync_cb = on_host_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    /* 預設為 NoInputNoOutput（Just Works），遇到需要輸入 PIN 的裝置時仍透過 PASSKEY_ACTION 提示 */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

#if CONFIG_BT_NIMBLE_GAP_SERVICE
    ble_svc_gap_device_name_set("esp32c3-dongle");
#endif

    ble_store_config_init();
    ble_att_set_preferred_mtu(517);

    nimble_port_freertos_init(ble_dongle_host_task);
    return ESP_OK;
}

int ble_dongle_scan_start(uint32_t duration_sec, const char *name_filter, int8_t rssi_min, bool passive)
{
    if (!s_host_ready) {
        return BLE_HS_EAGAIN;
    }

    if (ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }

    if (s_scan_mutex != NULL) {
        xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
    }
    memset(s_scan_devs, 0, sizeof(s_scan_devs));
    s_scan_count = 0;
    if (name_filter != NULL) {
        strlcpy(s_name_filter, name_filter, sizeof(s_name_filter));
    } else {
        s_name_filter[0] = '\0';
    }
    s_rssi_min = rssi_min;
    if (s_scan_mutex != NULL) {
        xSemaphoreGive(s_scan_mutex);
    }

    struct ble_gap_disc_params params = {
        .filter_duplicates = 0,
        .passive = passive ? 1 : 0,
        .itvl = BLE_GAP_SCAN_FAST_INTERVAL_MIN,
        .window = BLE_GAP_SCAN_FAST_WINDOW,
        .filter_policy = BLE_HCI_SCAN_FILT_NO_WL,
        .limited = 0,
    };

    int32_t duration_ms = (duration_sec == 0) ? BLE_HS_FOREVER : (int32_t)(duration_sec * 1000);
    int rc = ble_gap_disc(s_own_addr_type, duration_ms, &params, ble_dongle_gap_event, NULL);
    if (rc != 0) {
        emit_error("scan_start", rc);
        return rc;
    }

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"scan_start\",\"duration_sec\":%u,\"passive\":%s}\r\n",
                      (unsigned)duration_sec, passive ? "true" : "false");
    } else {
        dongle_printf("[SCAN] started (%s, duration=%us)\r\n",
                      passive ? "passive" : "active", (unsigned)duration_sec);
    }
    return 0;
}

int ble_dongle_scan_stop(void)
{
    if (!ble_gap_disc_active()) {
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"scan_stop\",\"active\":false}\r\n");
        } else {
            dongle_printf("[SCAN] not active\r\n");
        }
        return 0;
    }
    int rc = ble_gap_disc_cancel();
    if (rc != 0) {
        emit_error("scan_stop", rc);
        return rc;
    }
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"scan_stop\",\"active\":true,\"count\":%u}\r\n", (unsigned)s_scan_count);
    } else {
        dongle_printf("[SCAN] stopped (devices=%u)\r\n", (unsigned)s_scan_count);
    }
    return 0;
}

void ble_dongle_scan_list(void)
{
    if (s_scan_mutex != NULL) {
        xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
    }
    size_t count = s_scan_count;
    dongle_scan_dev_t *copy = (count > 0) ? malloc(count * sizeof(dongle_scan_dev_t)) : NULL;
    if (copy != NULL) {
        memcpy(copy, s_scan_devs, count * sizeof(dongle_scan_dev_t));
    }
    if (s_scan_mutex != NULL) {
        xSemaphoreGive(s_scan_mutex);
    }

    if (count == 0 || copy == NULL) {
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"scan_list\",\"count\":0}\r\n");
        } else {
            dongle_printf("[SCAN] cache empty\r\n");
        }
        free(copy);
        return;
    }

    if (s_format == DONGLE_FMT_TEXT) {
        dongle_printf("[SCAN] cached devices (%u):\r\n", (unsigned)count);
    }
    for (size_t i = 0; i < count; i++) {
        emit_scan_device(i, &copy[i]);
    }
    free(copy);
}

bool ble_dongle_lookup_scan_addr(const uint8_t mac_be[6], ble_addr_t *out_addr)
{
    if (mac_be == NULL || out_addr == NULL) {
        return false;
    }
    uint8_t val_le[6];
    for (int i = 0; i < 6; i++) {
        val_le[5 - i] = mac_be[i];
    }

    bool found = false;
    if (s_scan_mutex != NULL) {
        xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
    }
    for (size_t i = 0; i < s_scan_count; i++) {
        if (memcmp(s_scan_devs[i].addr.val, val_le, 6) == 0) {
            *out_addr = s_scan_devs[i].addr;
            found = true;
            break;
        }
    }
    if (s_scan_mutex != NULL) {
        xSemaphoreGive(s_scan_mutex);
    }
    return found;
}

int ble_dongle_connect_index(int index, uint32_t timeout_ms)
{
    ble_addr_t target;
    bool ok = false;

    if (s_scan_mutex != NULL) {
        xSemaphoreTake(s_scan_mutex, portMAX_DELAY);
    }
    if (index >= 0 && (size_t)index < s_scan_count) {
        target = s_scan_devs[index].addr;
        ok = true;
    }
    if (s_scan_mutex != NULL) {
        xSemaphoreGive(s_scan_mutex);
    }

    if (!ok) {
        emit_error("connect_idx", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }
    return ble_dongle_connect_addr(&target, timeout_ms);
}

int ble_dongle_connect_addr(const ble_addr_t *addr, uint32_t timeout_ms)
{
    if (!s_host_ready || addr == NULL) {
        return BLE_HS_EINVAL;
    }
    if (ble_peer_count() >= BLE_DONGLE_MAX_CONNS) {
        emit_error("connect_limit", BLE_HS_ENOMEM);
        return BLE_HS_ENOMEM;
    }
    if (ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }

    if (timeout_ms == 0) {
        timeout_ms = 10000;
    }

    char mac[18];
    ble_dongle_format_mac(addr, mac, sizeof(mac));
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"connecting\",\"addr\":\"%s\",\"addr_type\":\"%s\",\"timeout_ms\":%u}\r\n",
                      mac, addr_type_str(addr->type), (unsigned)timeout_ms);
    } else {
        dongle_printf("[CONN] connecting to %s (%s, timeout=%ums)...\r\n",
                      mac, addr_type_str(addr->type), (unsigned)timeout_ms);
    }

    int rc = ble_gap_connect(s_own_addr_type, addr, (int32_t)timeout_ms, NULL,
                             ble_dongle_gap_event, NULL);
    if (rc != 0) {
        emit_error("connect", rc);
    }
    return rc;
}

int ble_dongle_disconnect(int conn_handle)
{
    if (conn_handle == -2) {
        int last_rc = 0;
        for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
            dongle_peer_t *p = ble_peer_at(i);
            if (p != NULL && p->active) {
                int rc = ble_gap_terminate(p->conn_handle, BLE_ERR_REM_USER_CONN_TERM);
                if (rc != 0) {
                    last_rc = rc;
                }
            }
        }
        return last_rc;
    }

    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("disconnect", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    int rc = ble_gap_terminate((uint16_t)h, BLE_ERR_REM_USER_CONN_TERM);
    if (rc != 0) {
        emit_error("disconnect", rc);
    }
    return rc;
}

int ble_dongle_discover(int conn_handle)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("discover", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    int rc = ble_peer_discover_all((uint16_t)h, on_peer_disc_complete, NULL);
    if (rc != 0) {
        emit_error("discover", rc);
    }
    return rc;
}

int ble_dongle_print_services(int conn_handle)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("services", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    dongle_peer_t *peer = ble_peer_find((uint16_t)h);
    if (peer == NULL) {
        emit_error("services", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    if (!peer->discovered) {
        dongle_printf("[GATT] conn=%u has not been discovered yet; run 'discover'\r\n", (unsigned)h);
        return BLE_HS_EAGAIN;
    }
    print_peer_gatt(peer);
    return 0;
}

int ble_dongle_read(int conn_handle, const char *target)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("read", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    dongle_peer_t *peer = ble_peer_find((uint16_t)h);
    uint16_t attr_handle = 0;
    if (!resolve_target_handle(peer, target, &attr_handle, NULL)) {
        emit_error("read_target", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }

    gatt_op_ctx_t *ctx = calloc(1, sizeof(gatt_op_ctx_t));
    if (ctx == NULL) {
        return BLE_HS_ENOMEM;
    }
    ctx->handle = attr_handle;

    int rc = ble_gattc_read((uint16_t)h, attr_handle, on_gatt_read, ctx);
    if (rc != 0) {
        free(ctx);
        emit_error("read", rc);
    }
    return rc;
}

int ble_dongle_write(int conn_handle, const char *target, const uint8_t *data, size_t len, bool with_rsp)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("write", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    dongle_peer_t *peer = ble_peer_find((uint16_t)h);
    uint16_t attr_handle = 0;
    if (!resolve_target_handle(peer, target, &attr_handle, NULL) || data == NULL || len == 0 || len > 512) {
        emit_error("write_target", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }

    if (!with_rsp) {
        int rc = ble_gattc_write_no_rsp_flat((uint16_t)h, attr_handle, data, (uint16_t)len);
        if (rc != 0) {
            emit_error("wnr", rc);
            return rc;
        }
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"wnr\",\"conn\":%u,\"handle\":\"0x%04x\",\"len\":%u}\r\n",
                          (unsigned)h, attr_handle, (unsigned)len);
        } else {
            dongle_printf("[WNR] conn=%u  handle=0x%04x  len=%u sent\r\n",
                          (unsigned)h, attr_handle, (unsigned)len);
        }
        return 0;
    }

    gatt_op_ctx_t *ctx = calloc(1, sizeof(gatt_op_ctx_t));
    if (ctx == NULL) {
        return BLE_HS_ENOMEM;
    }
    ctx->handle = attr_handle;

    int rc = ble_gattc_write_flat((uint16_t)h, attr_handle, data, (uint16_t)len, on_gatt_write, ctx);
    if (rc != 0) {
        free(ctx);
        emit_error("write", rc);
    }
    return rc;
}

int ble_dongle_subscribe(int conn_handle, const char *target, int mode)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("subscribe", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    dongle_peer_t *peer = ble_peer_find((uint16_t)h);
    uint16_t val_handle = 0;
    const dongle_chr_t *chr = NULL;
    if (!resolve_target_handle(peer, target, &val_handle, &chr)) {
        emit_error("sub_target", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }

    uint16_t cccd = ble_peer_find_cccd(peer, val_handle);
    if (cccd == 0) {
        emit_error("cccd_not_found", BLE_HS_ENOENT);
        return BLE_HS_ENOENT;
    }

    int actual_mode = mode;
    if (actual_mode < 0) {
        if (chr != NULL && (chr->properties & BLE_GATT_CHR_PROP_NOTIFY)) {
            actual_mode = 1;
        } else if (chr != NULL && (chr->properties & BLE_GATT_CHR_PROP_INDICATE)) {
            actual_mode = 2;
        } else {
            actual_mode = 1;
        }
    }

    uint8_t val[2] = { 0x00, 0x00 };
    if (actual_mode == 1) {
        val[0] = 0x01;
    } else if (actual_mode == 2) {
        val[0] = 0x02;
    }

    gatt_op_ctx_t *ctx = calloc(1, sizeof(gatt_op_ctx_t));
    if (ctx == NULL) {
        return BLE_HS_ENOMEM;
    }
    ctx->handle = cccd;
    ctx->is_cccd = true;
    ctx->sub_mode = actual_mode;

    int rc = ble_gattc_write_flat((uint16_t)h, cccd, val, sizeof(val), on_gatt_write, ctx);
    if (rc != 0) {
        free(ctx);
        emit_error("subscribe", rc);
    }
    return rc;
}

int ble_dongle_exchange_mtu(int conn_handle, uint16_t mtu)
{
    if (mtu != 0) {
        if (mtu < 23 || mtu > 517) {
            emit_error("mtu_range", BLE_HS_EINVAL);
            return BLE_HS_EINVAL;
        }
        ble_att_set_preferred_mtu(mtu);
    }

    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        if (mtu != 0) {
            dongle_printf("[MTU] preferred_mtu=%u\r\n", mtu);
            return 0;
        }
        emit_error("mtu", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }

    int rc = ble_gattc_exchange_mtu((uint16_t)h, on_mtu_exchange, NULL);
    if (rc != 0) {
        emit_error("mtu", rc);
    }
    return rc;
}

int ble_dongle_pair(int conn_handle)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("pair", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    int rc = ble_gap_security_initiate((uint16_t)h);
    if (rc != 0) {
        emit_error("pair", rc);
    }
    return rc;
}

int ble_dongle_passkey(int conn_handle, uint32_t passkey)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("passkey", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    struct ble_sm_io pkey = {
        .action = BLE_SM_IOACT_INPUT,
        .passkey = passkey,
    };
    int rc = ble_sm_inject_io((uint16_t)h, &pkey);
    if (rc != 0) {
        emit_error("passkey", rc);
    }
    return rc;
}

int ble_dongle_unbond(const char *mac_or_all)
{
    if (mac_or_all == NULL || strcmp(mac_or_all, "all") == 0) {
        int rc = ble_store_clear();
        if (rc != 0) {
            emit_error("unbond_all", rc);
            return rc;
        }
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"unbond\",\"target\":\"all\"}\r\n");
        } else {
            dongle_printf("[SEC] all bonds cleared\r\n");
        }
        return 0;
    }

    ble_addr_t addr;
    if (!ble_dongle_parse_mac(mac_or_all, &addr, BLE_ADDR_PUBLIC)) {
        emit_error("unbond_mac", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }
    int rc = ble_store_util_delete_peer(&addr);
    if (rc != 0) {
        addr.type = BLE_ADDR_RANDOM;
        rc = ble_store_util_delete_peer(&addr);
    }
    if (rc != 0) {
        emit_error("unbond", rc);
        return rc;
    }
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"unbond\",\"target\":\"%s\"}\r\n", mac_or_all);
    } else {
        dongle_printf("[SEC] unbonded %s\r\n", mac_or_all);
    }
    return 0;
}

int ble_dongle_rssi(int conn_handle)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("rssi", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }
    int8_t rssi = 0;
    int rc = ble_gap_conn_rssi((uint16_t)h, &rssi);
    if (rc != 0) {
        emit_error("rssi", rc);
        return rc;
    }
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"rssi\",\"conn\":%u,\"rssi\":%d}\r\n", (unsigned)h, rssi);
    } else {
        dongle_printf("[RSSI] conn=%u  rssi=%d dBm\r\n", (unsigned)h, rssi);
    }
    return 0;
}

static bool dbm_to_pwr_level(int dbm, esp_power_level_t *out_lvl)
{
    static const struct {
        int dbm;
        esp_power_level_t lvl;
    } tbl[] = {
        { -24, ESP_PWR_LVL_N24 },
        { -21, ESP_PWR_LVL_N21 },
        { -18, ESP_PWR_LVL_N18 },
        { -15, ESP_PWR_LVL_N15 },
        { -12, ESP_PWR_LVL_N12 },
        {  -9, ESP_PWR_LVL_N9  },
        {  -6, ESP_PWR_LVL_N6  },
        {  -3, ESP_PWR_LVL_N3  },
        {   0, ESP_PWR_LVL_N0  },
        {   3, ESP_PWR_LVL_P3  },
        {   6, ESP_PWR_LVL_P6  },
        {   9, ESP_PWR_LVL_P9  },
        {  12, ESP_PWR_LVL_P12 },
        {  15, ESP_PWR_LVL_P15 },
        {  18, ESP_PWR_LVL_P18 },
        {  20, ESP_PWR_LVL_P20 },
    };
    for (size_t i = 0; i < sizeof(tbl) / sizeof(tbl[0]); i++) {
        if (tbl[i].dbm == dbm) {
            *out_lvl = tbl[i].lvl;
            return true;
        }
    }
    return false;
}

static int pwr_level_to_dbm(esp_power_level_t lvl)
{
    static const int dbm_tbl[] = {
        -24, -21, -18, -15, -12, -9, -6, -3,
          0,   3,   6,   9,  12, 15, 18, 20
    };
    if ((int)lvl >= 0 && (size_t)lvl < sizeof(dbm_tbl) / sizeof(dbm_tbl[0])) {
        return dbm_tbl[(int)lvl];
    }
    return -127;
}

static const char *phy_val_str(uint8_t phy)
{
    switch (phy) {
    case BLE_GAP_LE_PHY_1M:
        return "1M";
    case BLE_GAP_LE_PHY_2M:
        return "2M";
    case BLE_GAP_LE_PHY_CODED:
        return "Coded";
    default:
        return "unknown";
    }
}

int ble_dongle_txpwr_set(const char *scope, int dbm, int conn_handle)
{
    esp_power_level_t lvl;
    if (!dbm_to_pwr_level(dbm, &lvl)) {
        if (s_format == DONGLE_FMT_TEXT) {
            dongle_printf("[ERR] invalid txpwr %d dBm; supported: -24,-21,-18,-15,-12,-9,-6,-3,0,3,6,9,12,15,18,20\r\n",
                          dbm);
        } else {
            emit_error("txpwr_range", BLE_HS_EINVAL);
        }
        return BLE_HS_EINVAL;
    }

    const char *sc = (scope != NULL && scope[0] != '\0') ? scope : "default";
    esp_err_t err = ESP_OK;

    if (strcmp(sc, "default") == 0) {
        err = esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_DEFAULT, 0, lvl);
    } else if (strcmp(sc, "adv") == 0) {
        err = esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_ADV, 0, lvl);
    } else if (strcmp(sc, "scan") == 0) {
        err = esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_SCAN, 0, lvl);
    } else if (strcmp(sc, "init") == 0) {
        err = esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_INIT, 0, lvl);
    } else if (strcmp(sc, "conn") == 0) {
        int h = resolve_conn_handle(conn_handle);
        if (h < 0) {
            emit_error("txpwr_conn", BLE_HS_ENOTCONN);
            return BLE_HS_ENOTCONN;
        }
        err = esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_CONN, (uint16_t)h, lvl);
    } else if (strcmp(sc, "all") == 0) {
        esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_DEFAULT, 0, lvl);
        esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_ADV, 0, lvl);
        esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_SCAN, 0, lvl);
        err = esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_INIT, 0, lvl);
        for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
            const dongle_peer_t *p = ble_peer_at(i);
            if (p != NULL && p->active) {
                esp_ble_tx_power_set_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_CONN, p->conn_handle, lvl);
            }
        }
    } else {
        emit_error("txpwr_scope", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }

    if (err != ESP_OK) {
        emit_error("txpwr_set", (int)err);
        return (int)err;
    }

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"txpwr\",\"scope\":\"%s\",\"dbm\":%d}\r\n", sc, dbm);
    } else {
        dongle_printf("[RF] txpwr set scope=%s  dbm=%+d dBm\r\n", sc, dbm);
    }
    return 0;
}

void ble_dongle_txpwr_get(void)
{
    int def_dbm = pwr_level_to_dbm(esp_ble_tx_power_get_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_DEFAULT, 0));
    int adv_dbm = pwr_level_to_dbm(esp_ble_tx_power_get_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_ADV, 0));
    int scn_dbm = pwr_level_to_dbm(esp_ble_tx_power_get_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_SCAN, 0));
    int ini_dbm = pwr_level_to_dbm(esp_ble_tx_power_get_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_INIT, 0));

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"txpwr\",\"default\":%d,\"adv\":%d,\"scan\":%d,\"init\":%d}\r\n",
                      def_dbm, adv_dbm, scn_dbm, ini_dbm);
    } else {
        dongle_printf("[RF] txpwr default=%+d dBm  adv=%+d dBm  scan=%+d dBm  init=%+d dBm\r\n",
                      def_dbm, adv_dbm, scn_dbm, ini_dbm);
    }

    for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
        const dongle_peer_t *p = ble_peer_at(i);
        if (p == NULL || !p->active) {
            continue;
        }
        int c_dbm = pwr_level_to_dbm(esp_ble_tx_power_get_enhanced(ESP_BLE_ENHANCED_PWR_TYPE_CONN, p->conn_handle));
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"txpwr_conn\",\"conn\":%u,\"dbm\":%d}\r\n",
                          p->conn_handle, c_dbm);
        } else {
            dongle_printf("     conn=%u  txpwr=%+d dBm\r\n", p->conn_handle, c_dbm);
        }
    }
}

int ble_dongle_phy_get(int conn_handle)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("phy_get", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }

    uint8_t tx_phy = 0;
    uint8_t rx_phy = 0;
    int rc = ble_gap_read_le_phy((uint16_t)h, &tx_phy, &rx_phy);
    if (rc != 0) {
        emit_error("phy_get", rc);
        return rc;
    }

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"phy\",\"conn\":%u,\"tx_phy\":\"%s\",\"rx_phy\":\"%s\"}\r\n",
                      (unsigned)h, phy_val_str(tx_phy), phy_val_str(rx_phy));
    } else {
        dongle_printf("[PHY] conn=%u  tx=%s  rx=%s\r\n",
                      (unsigned)h, phy_val_str(tx_phy), phy_val_str(rx_phy));
    }
    return 0;
}

int ble_dongle_phy_set_default(uint8_t tx_mask, uint8_t rx_mask)
{
    int rc = ble_gap_set_prefered_default_le_phy(tx_mask, rx_mask);
    if (rc != 0) {
        emit_error("phy_default", rc);
        return rc;
    }

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"phy_default\",\"tx_mask\":%u,\"rx_mask\":%u}\r\n",
                      tx_mask, rx_mask);
    } else {
        dongle_printf("[PHY] default preferred tx_mask=0x%02x  rx_mask=0x%02x\r\n",
                      tx_mask, rx_mask);
    }
    return 0;
}

int ble_dongle_phy_set(int conn_handle, uint8_t tx_mask, uint8_t rx_mask, uint16_t phy_opts)
{
    int h = resolve_conn_handle(conn_handle);
    if (h < 0) {
        emit_error("phy_set", BLE_HS_ENOTCONN);
        return BLE_HS_ENOTCONN;
    }

    int rc = ble_gap_set_prefered_le_phy((uint16_t)h, tx_mask, rx_mask, phy_opts);
    if (rc != 0) {
        emit_error("phy_set", rc);
        return rc;
    }

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"phy_set\",\"conn\":%u,\"tx_mask\":%u,\"rx_mask\":%u,\"opts\":%u}\r\n",
                      (unsigned)h, tx_mask, rx_mask, phy_opts);
    } else {
        dongle_printf("[PHY] requested conn=%u  tx_mask=0x%02x  rx_mask=0x%02x  opts=%u\r\n",
                      (unsigned)h, tx_mask, rx_mask, phy_opts);
    }
    return 0;
}

int ble_dongle_dtm_tx(uint8_t ch, uint8_t len, uint8_t payload, uint8_t phy)
{
    if (!s_host_ready) {
        return BLE_HS_EAGAIN;
    }
    if (ch > 39 || payload > 7) {
        emit_error("dtm_tx_args", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }
    if (ble_peer_count() > 0) {
        if (s_format == DONGLE_FMT_TEXT) {
            dongle_printf("[ERR] disconnect all active BLE connections before starting DTM\r\n");
        } else {
            emit_error("dtm_busy_conn", BLE_HS_EBUSY);
        }
        return BLE_HS_EBUSY;
    }
    if (ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }

    int rc = (phy == 0)
                 ? ble_gap_dtm_tx_start(ch, len, payload)
                 : ble_gap_dtm_enh_tx_start(ch, len, payload, phy);
    if (rc != 0) {
        emit_error("dtm_tx", rc);
        return rc;
    }

    uint32_t freq_mhz = 2402U + (uint32_t)ch * 2U;
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"dtm_tx\",\"ch\":%u,\"freq_mhz\":%lu,\"len\":%u,\"payload\":%u,\"phy\":%u}\r\n",
                      ch, (unsigned long)freq_mhz, len, payload, phy);
    } else {
        dongle_printf("[DTM] TX started  ch=%u (%lu MHz)  len=%u  payload=%u  phy=%u\r\n",
                      ch, (unsigned long)freq_mhz, len, payload, phy);
    }
    return 0;
}

int ble_dongle_dtm_rx(uint8_t ch, uint8_t phy, uint8_t mod_index)
{
    if (!s_host_ready) {
        return BLE_HS_EAGAIN;
    }
    if (ch > 39 || mod_index > 1) {
        emit_error("dtm_rx_args", BLE_HS_EINVAL);
        return BLE_HS_EINVAL;
    }
    if (ble_peer_count() > 0) {
        if (s_format == DONGLE_FMT_TEXT) {
            dongle_printf("[ERR] disconnect all active BLE connections before starting DTM\r\n");
        } else {
            emit_error("dtm_busy_conn", BLE_HS_EBUSY);
        }
        return BLE_HS_EBUSY;
    }
    if (ble_gap_disc_active()) {
        ble_gap_disc_cancel();
    }

    int rc = (phy == 0)
                 ? ble_gap_dtm_rx_start(ch)
                 : ble_gap_dtm_enh_rx_start(ch, mod_index, phy);
    if (rc != 0) {
        emit_error("dtm_rx", rc);
        return rc;
    }

    uint32_t freq_mhz = 2402U + (uint32_t)ch * 2U;
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"dtm_rx\",\"ch\":%u,\"freq_mhz\":%lu,\"phy\":%u,\"mod\":%u}\r\n",
                      ch, (unsigned long)freq_mhz, phy, mod_index);
    } else {
        dongle_printf("[DTM] RX started  ch=%u (%lu MHz)  phy=%u  mod=%s\r\n",
                      ch, (unsigned long)freq_mhz, phy, mod_index ? "stable" : "std");
    }
    return 0;
}

int ble_dongle_dtm_stop(void)
{
    int rc = ble_gap_dtm_stop();
    if (rc != 0) {
        emit_error("dtm_stop", rc);
        return rc;
    }
    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"dtm_stop\"}\r\n");
    } else {
        dongle_printf("[DTM] stopped\r\n");
    }
    return 0;
}

void ble_dongle_print_status(void)
{
    uint16_t def_conn = ble_peer_default_conn();
    size_t nconns = ble_peer_count();
    bool scanning = (ble_gap_disc_active() != 0);

    if (s_format == DONGLE_FMT_JSON) {
        dongle_printf("{\"event\":\"status\",\"ready\":%s,\"mac\":\"%02X:%02X:%02X:%02X:%02X:%02X\","
                      "\"scanning\":%s,\"scan_cache\":%u,\"conns\":%u,\"default_conn\":%d,"
                      "\"auto_discover\":%s,\"auto_mtu\":%s,\"format\":\"json\"}\r\n",
                      s_host_ready ? "true" : "false",
                      s_own_addr[5], s_own_addr[4], s_own_addr[3],
                      s_own_addr[2], s_own_addr[1], s_own_addr[0],
                      scanning ? "true" : "false", (unsigned)s_scan_count, (unsigned)nconns,
                      (def_conn == BLE_HS_CONN_HANDLE_NONE) ? -1 : (int)def_conn,
                      s_auto_discover ? "true" : "false", s_auto_mtu ? "true" : "false");
    } else {
        dongle_printf("[STATUS] ready=%s  mac=%02X:%02X:%02X:%02X:%02X:%02X  scanning=%s (%u cached)\r\n"
                      "         conns=%u/%u  auto_mtu=%s  auto_discover=%s  format=text\r\n",
                      s_host_ready ? "yes" : "no",
                      s_own_addr[5], s_own_addr[4], s_own_addr[3],
                      s_own_addr[2], s_own_addr[1], s_own_addr[0],
                      scanning ? "yes" : "no", (unsigned)s_scan_count,
                      (unsigned)nconns, BLE_DONGLE_MAX_CONNS,
                      s_auto_mtu ? "on" : "off", s_auto_discover ? "on" : "off");
    }

    for (size_t i = 0; i < BLE_DONGLE_MAX_CONNS; i++) {
        const dongle_peer_t *p = ble_peer_at(i);
        if (p == NULL || !p->active) {
            continue;
        }
        char mac[18];
        ble_dongle_format_mac(&p->addr, mac, sizeof(mac));
        if (s_format == DONGLE_FMT_JSON) {
            dongle_printf("{\"event\":\"conn_item\",\"conn\":%u,\"addr\":\"%s\",\"addr_type\":\"%s\","
                          "\"mtu\":%u,\"encrypted\":%s,\"discovered\":%s,\"default\":%s}\r\n",
                          p->conn_handle, mac, addr_type_str(p->addr.type), p->mtu,
                          p->encrypted ? "true" : "false", p->discovered ? "true" : "false",
                          (p->conn_handle == def_conn) ? "true" : "false");
        } else {
            dongle_printf("  conn=%u%s  addr=%s (%s)  mtu=%u  enc=%s  gatt=%s\r\n",
                          p->conn_handle, (p->conn_handle == def_conn) ? "*" : " ",
                          mac, addr_type_str(p->addr.type), p->mtu,
                          p->encrypted ? "yes" : "no", p->discovered ? "ready" : "pending");
        }
    }
}

void ble_dongle_set_format(dongle_format_t fmt)
{
    s_format = fmt;
}

dongle_format_t ble_dongle_get_format(void)
{
    return s_format;
}

void ble_dongle_set_auto_discover(bool enabled)
{
    s_auto_discover = enabled;
}

bool ble_dongle_get_auto_discover(void)
{
    return s_auto_discover;
}

void ble_dongle_set_auto_mtu(bool enabled)
{
    s_auto_mtu = enabled;
}

bool ble_dongle_get_auto_mtu(void)
{
    return s_auto_mtu;
}
