#include "cli_cmds.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ble_dongle.h"
#include "ble_peer.h"
#include "dongle_transport.h"
#include "esp_log.h"
#include "esp_system.h"

#define CLI_MAX_ARGS    16
#define CLI_MAX_PAYLOAD 512

static int tokenize_line(char *buf, char *argv[], int max_args)
{
    int argc = 0;
    char *p = buf;

    while (*p != '\0' && argc < max_args) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0') {
            break;
        }

        if (*p == '"') {
            p++;
            argv[argc++] = p;
            char *dst = p;
            while (*p != '\0' && *p != '"') {
                if (*p == '\\' && (p[1] == '"' || p[1] == '\\')) {
                    p++;
                }
                *dst++ = *p++;
            }
            if (*p == '"') {
                *p++ = '\0';
            }
            *dst = '\0';
        } else {
            argv[argc++] = p;
            while (*p != '\0' && *p != ' ' && *p != '\t') {
                p++;
            }
            if (*p != '\0') {
                *p++ = '\0';
            }
        }
    }
    return argc;
}

static bool parse_int(const char *s, int *out)
{
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    char *end = NULL;
    long val = strtol(s, &end, 0);
    if (end == NULL || *end != '\0') {
        return false;
    }
    *out = (int)val;
    return true;
}

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static bool parse_payload(const char *arg, uint8_t *out, size_t max_len, size_t *out_len)
{
    if (arg == NULL || out == NULL || out_len == NULL) {
        return false;
    }

    if (strncmp(arg, "str:", 4) == 0) {
        const char *text = arg + 4;
        size_t len = strlen(text);
        if (len == 0 || len > max_len) {
            return false;
        }
        memcpy(out, text, len);
        *out_len = len;
        return true;
    }

    /* 解析十六進位資料，允許中間夾帶 ':'、'-' 或空白 */
    size_t len = 0;
    int hi = -1;
    for (const char *p = arg; *p != '\0'; p++) {
        if (*p == ':' || *p == '-' || *p == ' ') {
            if (hi >= 0) {
                return false;
            }
            continue;
        }
        int nib = hex_nibble(*p);
        if (nib < 0) {
            return false;
        }
        if (hi < 0) {
            hi = nib;
        } else {
            if (len >= max_len) {
                return false;
            }
            out[len++] = (uint8_t)((hi << 4) | nib);
            hi = -1;
        }
    }
    if (hi >= 0 || len == 0) {
        return false;
    }
    *out_len = len;
    return true;
}

static void print_help(void)
{
    static const char HELP_TEXT[] =
        "ESP32-C3 BLE Dongle Commands:\r\n"
        "  help                                          Show this help\r\n"
        "  status | conns                                Show dongle status & active connections\r\n"
        "  scan start [sec] [name=<sub>] [rssi=<min>] [passive]\r\n"
        "                                                Scan BLE devices (sec=0 for continuous)\r\n"
        "  scan stop                                     Stop active scan\r\n"
        "  scan list                                     List cached scan results\r\n"
        "  connect <idx|MAC> [public|random] [timeout_ms]\r\n"
        "                                                Connect to device by index or MAC\r\n"
        "  disconnect [conn_handle|all]                  Disconnect peer(s)\r\n"
        "  discover [conn_handle]                        Discover GATT services/chars/descs\r\n"
        "  services [conn_handle]                        Print discovered GATT table\r\n"
        "  read <handle|uuid> [conn_handle]              Read characteristic or descriptor\r\n"
        "  write <handle|uuid> <hex|str:text> [conn]     Write with response\r\n"
        "  wnr <handle|uuid> <hex|str:text> [conn]       Write without response\r\n"
        "  sub <handle|uuid> [notify|indicate] [conn]    Subscribe to notifications/indications\r\n"
        "  unsub <handle|uuid> [conn_handle]             Unsubscribe CCCD\r\n"
        "  mtu [size] [conn_handle]                      Exchange ATT MTU (23..517)\r\n"
        "  pair [conn_handle]                            Initiate SMP pairing/encryption\r\n"
        "  passkey <6-digit> [conn_handle]               Reply to passkey prompt\r\n"
        "  unbond [MAC|all]                              Delete stored bond(s)\r\n"
        "  rssi [conn_handle]                            Read connection RSSI\r\n"
        "  txpwr [get] | set <dbm> [scope] [conn]        Get/set BLE TX power (-24..+20 dBm)\r\n"
        "  phy [get] [conn] | default <phy> | set <phy>  Get/set BLE PHY (1m/2m/coded/any)\r\n"
        "  dtm tx <ch> [len] [payload] [phy]             Start BLE DTM TX test (ch 0..39)\r\n"
        "  dtm rx <ch> [phy] [std|stable]                Start BLE DTM RX test (ch 0..39)\r\n"
        "  dtm stop                                      Stop BLE DTM test\r\n"
        "  config [auto_discover on|off] [auto_mtu on|off]\r\n"
        "                                                Configure auto actions after connect\r\n"
        "  format <text|json>                            Switch output format\r\n"
        "  echo <on|off>                                 Toggle serial command echo\r\n"
        "  log <none|error|warn|info|debug>              Set ESP-IDF log level\r\n"
        "  reboot                                        Restart ESP32-C3 dongle\r\n";

    dongle_write(HELP_TEXT, sizeof(HELP_TEXT) - 1);
}

static void handle_scan(int argc, char *argv[])
{
    if (argc < 2 || strcmp(argv[1], "list") == 0) {
        ble_dongle_scan_list();
        return;
    }
    if (strcmp(argv[1], "stop") == 0) {
        ble_dongle_scan_stop();
        return;
    }
    if (strcmp(argv[1], "start") == 0) {
        uint32_t sec = 10;
        const char *name_filter = NULL;
        int8_t rssi_min = -128;
        bool passive = false;

        for (int i = 2; i < argc; i++) {
            if (strncmp(argv[i], "name=", 5) == 0) {
                name_filter = argv[i] + 5;
            } else if (strncmp(argv[i], "rssi=", 5) == 0) {
                int r = 0;
                if (parse_int(argv[i] + 5, &r) && r >= -128 && r <= 0) {
                    rssi_min = (int8_t)r;
                } else {
                    dongle_printf("[ERR] invalid rssi filter: %s\r\n", argv[i]);
                    return;
                }
            } else if (strcmp(argv[i], "passive") == 0) {
                passive = true;
            } else {
                int s = 0;
                if (parse_int(argv[i], &s) && s >= 0) {
                    sec = (uint32_t)s;
                } else {
                    dongle_printf("[ERR] unknown scan arg: %s\r\n", argv[i]);
                    return;
                }
            }
        }
        ble_dongle_scan_start(sec, name_filter, rssi_min, passive);
        return;
    }

    dongle_printf("[ERR] usage: scan <start|stop|list>\r\n");
}

static void handle_connect(int argc, char *argv[])
{
    if (argc < 2) {
        dongle_printf("[ERR] usage: connect <idx|MAC> [public|random] [timeout_ms]\r\n");
        return;
    }

    uint32_t timeout_ms = 10000;
    int idx = -1;
    if (strchr(argv[1], ':') == NULL && strchr(argv[1], '-') == NULL && parse_int(argv[1], &idx)) {
        if (argc >= 3) {
            int t = 0;
            if (parse_int(argv[2], &t) && t > 0) {
                timeout_ms = (uint32_t)t;
            }
        }
        ble_dongle_connect_index(idx, timeout_ms);
        return;
    }

    ble_addr_t addr;
    if (!ble_dongle_parse_mac(argv[1], &addr, BLE_ADDR_PUBLIC)) {
        dongle_printf("[ERR] invalid index or MAC: %s\r\n", argv[1]);
        return;
    }

    bool type_specified = false;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "public") == 0) {
            addr.type = BLE_ADDR_PUBLIC;
            type_specified = true;
        } else if (strcmp(argv[i], "random") == 0) {
            addr.type = BLE_ADDR_RANDOM;
            type_specified = true;
        } else {
            int t = 0;
            if (parse_int(argv[i], &t) && t > 0) {
                timeout_ms = (uint32_t)t;
            }
        }
    }

    if (!type_specified) {
        uint8_t mac_be[6];
        for (int i = 0; i < 6; i++) {
            mac_be[i] = addr.val[5 - i];
        }
        ble_addr_t cached;
        if (ble_dongle_lookup_scan_addr(mac_be, &cached)) {
            addr = cached;
        }
    }

    ble_dongle_connect_addr(&addr, timeout_ms);
}

static void handle_write(int argc, char *argv[], bool with_rsp)
{
    if (argc < 3) {
        dongle_printf("[ERR] usage: %s <handle|uuid> <hex|str:text> [conn_handle]\r\n",
                      with_rsp ? "write" : "wnr");
        return;
    }

    uint8_t payload[CLI_MAX_PAYLOAD];
    size_t len = 0;
    if (!parse_payload(argv[2], payload, sizeof(payload), &len)) {
        dongle_printf("[ERR] invalid payload (use hex like 0102ff or str:hello)\r\n");
        return;
    }

    int conn = -1;
    if (argc >= 4 && !parse_int(argv[3], &conn)) {
        dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[3]);
        return;
    }

    ble_dongle_write(conn, argv[1], payload, len, with_rsp);
}

static void handle_sub(int argc, char *argv[])
{
    if (argc < 2) {
        dongle_printf("[ERR] usage: sub <handle|uuid> [notify|indicate] [conn_handle]\r\n");
        return;
    }
    int mode = -1;
    int conn = -1;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "notify") == 0) {
            mode = 1;
        } else if (strcmp(argv[i], "indicate") == 0) {
            mode = 2;
        } else if (!parse_int(argv[i], &conn)) {
            dongle_printf("[ERR] invalid sub arg: %s\r\n", argv[i]);
            return;
        }
    }
    ble_dongle_subscribe(conn, argv[1], mode);
}

static bool parse_phy_mask(const char *s, uint8_t *out_mask, uint16_t *out_opts)
{
    if (s == NULL) {
        return false;
    }
    if (strcmp(s, "1m") == 0) {
        *out_mask = BLE_GAP_LE_PHY_1M_MASK;
        return true;
    }
    if (strcmp(s, "2m") == 0) {
        *out_mask = BLE_GAP_LE_PHY_2M_MASK;
        return true;
    }
    if (strcmp(s, "coded") == 0) {
        *out_mask = BLE_GAP_LE_PHY_CODED_MASK;
        if (out_opts != NULL) {
            *out_opts = BLE_GAP_LE_PHY_CODED_ANY;
        }
        return true;
    }
    if (strcmp(s, "coded_s2") == 0) {
        *out_mask = BLE_GAP_LE_PHY_CODED_MASK;
        if (out_opts != NULL) {
            *out_opts = BLE_GAP_LE_PHY_CODED_S2;
        }
        return true;
    }
    if (strcmp(s, "coded_s8") == 0) {
        *out_mask = BLE_GAP_LE_PHY_CODED_MASK;
        if (out_opts != NULL) {
            *out_opts = BLE_GAP_LE_PHY_CODED_S8;
        }
        return true;
    }
    if (strcmp(s, "any") == 0) {
        *out_mask = (BLE_GAP_LE_PHY_1M_MASK | BLE_GAP_LE_PHY_2M_MASK | BLE_GAP_LE_PHY_CODED_MASK);
        return true;
    }
    return false;
}

static void handle_txpwr(int argc, char *argv[])
{
    if (argc < 2 || strcmp(argv[1], "get") == 0) {
        ble_dongle_txpwr_get();
        return;
    }
    if (strcmp(argv[1], "set") == 0) {
        if (argc < 3) {
            dongle_printf("[ERR] usage: txpwr set <dbm> [default|adv|scan|init|conn|all] [conn_handle]\r\n");
            return;
        }
        int dbm = 0;
        if (!parse_int(argv[2], &dbm)) {
            dongle_printf("[ERR] invalid dbm: %s\r\n", argv[2]);
            return;
        }
        const char *scope = (argc >= 4) ? argv[3] : "default";
        int conn = -1;
        if (argc >= 5 && !parse_int(argv[4], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[4]);
            return;
        }
        ble_dongle_txpwr_set(scope, dbm, conn);
        return;
    }
    dongle_printf("[ERR] usage: txpwr [get] | set <dbm> [scope] [conn_handle]\r\n");
}

static void handle_phy(int argc, char *argv[])
{
    if (argc < 2 || strcmp(argv[1], "get") == 0) {
        int conn = -1;
        if (argc >= 3 && !parse_int(argv[2], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[2]);
            return;
        }
        ble_dongle_phy_get(conn);
        return;
    }
    if (strcmp(argv[1], "default") == 0) {
        if (argc < 3) {
            dongle_printf("[ERR] usage: phy default <1m|2m|coded|any> [rx_phy]\r\n");
            return;
        }
        uint8_t tx_mask = 0;
        uint8_t rx_mask = 0;
        if (!parse_phy_mask(argv[2], &tx_mask, NULL)) {
            dongle_printf("[ERR] invalid phy: %s\r\n", argv[2]);
            return;
        }
        rx_mask = tx_mask;
        if (argc >= 4 && !parse_phy_mask(argv[3], &rx_mask, NULL)) {
            dongle_printf("[ERR] invalid rx_phy: %s\r\n", argv[3]);
            return;
        }
        ble_dongle_phy_set_default(tx_mask, rx_mask);
        return;
    }
    if (strcmp(argv[1], "set") == 0) {
        if (argc < 3) {
            dongle_printf("[ERR] usage: phy set <1m|2m|coded|coded_s2|coded_s8|any> [rx_phy] [conn_handle]\r\n");
            return;
        }
        uint8_t tx_mask = 0;
        uint16_t phy_opts = BLE_GAP_LE_PHY_CODED_ANY;
        if (!parse_phy_mask(argv[2], &tx_mask, &phy_opts)) {
            dongle_printf("[ERR] invalid phy: %s\r\n", argv[2]);
            return;
        }
        uint8_t rx_mask = tx_mask;
        int conn = -1;
        if (argc >= 4) {
            if (parse_phy_mask(argv[3], &rx_mask, &phy_opts)) {
                if (argc >= 5 && !parse_int(argv[4], &conn)) {
                    dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[4]);
                    return;
                }
            } else if (!parse_int(argv[3], &conn)) {
                dongle_printf("[ERR] invalid rx_phy or conn_handle: %s\r\n", argv[3]);
                return;
            }
        }
        ble_dongle_phy_set(conn, tx_mask, rx_mask, phy_opts);
        return;
    }
    dongle_printf("[ERR] usage: phy [get] [conn] | default <phy> [rx_phy] | set <phy> [rx_phy] [conn]\r\n");
}

static void handle_dtm(int argc, char *argv[])
{
    if (argc < 2) {
        dongle_printf("[ERR] usage: dtm <tx|rx|stop> ...\r\n");
        return;
    }
    if (strcmp(argv[1], "stop") == 0) {
        ble_dongle_dtm_stop();
        return;
    }
    if (strcmp(argv[1], "tx") == 0) {
        if (argc < 3) {
            dongle_printf("[ERR] usage: dtm tx <ch:0..39> [len:0..255] [payload:0..7] [1m|2m|coded|coded_s8|coded_s2]\r\n");
            return;
        }
        int ch = 0;
        int len = 37;
        int payload = 0;
        uint8_t phy = 0;
        if (!parse_int(argv[2], &ch) || ch < 0 || ch > 39) {
            dongle_printf("[ERR] invalid channel (0..39): %s\r\n", argv[2]);
            return;
        }
        if (argc >= 4 && (!parse_int(argv[3], &len) || len < 0 || len > 255)) {
            dongle_printf("[ERR] invalid length (0..255): %s\r\n", argv[3]);
            return;
        }
        if (argc >= 5 && (!parse_int(argv[4], &payload) || payload < 0 || payload > 7)) {
            dongle_printf("[ERR] invalid payload (0..7): %s\r\n", argv[4]);
            return;
        }
        if (argc >= 6) {
            if (strcmp(argv[5], "1m") == 0) phy = 1;
            else if (strcmp(argv[5], "2m") == 0) phy = 2;
            else if (strcmp(argv[5], "coded") == 0 || strcmp(argv[5], "coded_s8") == 0) phy = 3;
            else if (strcmp(argv[5], "coded_s2") == 0) phy = 4;
            else {
                dongle_printf("[ERR] invalid dtm tx phy: %s\r\n", argv[5]);
                return;
            }
        }
        ble_dongle_dtm_tx((uint8_t)ch, (uint8_t)len, (uint8_t)payload, phy);
        return;
    }
    if (strcmp(argv[1], "rx") == 0) {
        if (argc < 3) {
            dongle_printf("[ERR] usage: dtm rx <ch:0..39> [1m|2m|coded] [std|stable]\r\n");
            return;
        }
        int ch = 0;
        uint8_t phy = 0;
        uint8_t mod = 0;
        if (!parse_int(argv[2], &ch) || ch < 0 || ch > 39) {
            dongle_printf("[ERR] invalid channel (0..39): %s\r\n", argv[2]);
            return;
        }
        if (argc >= 4) {
            if (strcmp(argv[3], "1m") == 0) phy = 1;
            else if (strcmp(argv[3], "2m") == 0) phy = 2;
            else if (strcmp(argv[3], "coded") == 0) phy = 3;
            else {
                dongle_printf("[ERR] invalid dtm rx phy: %s\r\n", argv[3]);
                return;
            }
        }
        if (argc >= 5) {
            if (strcmp(argv[4], "std") == 0) mod = 0;
            else if (strcmp(argv[4], "stable") == 0) mod = 1;
            else {
                dongle_printf("[ERR] invalid mod index (std|stable): %s\r\n", argv[4]);
                return;
            }
        }
        ble_dongle_dtm_rx((uint8_t)ch, phy, mod);
        return;
    }
    dongle_printf("[ERR] usage: dtm <tx|rx|stop>\r\n");
}

void cli_process_line(const char *line)
{
    if (line == NULL || line[0] == '\0') {
        return;
    }

    char copy[512];
    strlcpy(copy, line, sizeof(copy));

    char *argv[CLI_MAX_ARGS];
    int argc = tokenize_line(copy, argv, CLI_MAX_ARGS);
    if (argc == 0) {
        return;
    }

    const char *cmd = argv[0];

    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) {
        print_help();
    } else if (strcmp(cmd, "status") == 0 || strcmp(cmd, "conns") == 0) {
        ble_dongle_print_status();
    } else if (strcmp(cmd, "scan") == 0) {
        handle_scan(argc, argv);
    } else if (strcmp(cmd, "connect") == 0) {
        handle_connect(argc, argv);
    } else if (strcmp(cmd, "disconnect") == 0) {
        if (argc >= 2 && strcmp(argv[1], "all") == 0) {
            ble_dongle_disconnect(-2);
        } else {
            int conn = -1;
            if (argc >= 2 && !parse_int(argv[1], &conn)) {
                dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[1]);
                return;
            }
            ble_dongle_disconnect(conn);
        }
    } else if (strcmp(cmd, "discover") == 0) {
        int conn = -1;
        if (argc >= 2 && !parse_int(argv[1], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[1]);
            return;
        }
        ble_dongle_discover(conn);
    } else if (strcmp(cmd, "services") == 0) {
        int conn = -1;
        if (argc >= 2 && !parse_int(argv[1], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[1]);
            return;
        }
        ble_dongle_print_services(conn);
    } else if (strcmp(cmd, "read") == 0) {
        if (argc < 2) {
            dongle_printf("[ERR] usage: read <handle|uuid> [conn_handle]\r\n");
            return;
        }
        int conn = -1;
        if (argc >= 3 && !parse_int(argv[2], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[2]);
            return;
        }
        ble_dongle_read(conn, argv[1]);
    } else if (strcmp(cmd, "write") == 0) {
        handle_write(argc, argv, true);
    } else if (strcmp(cmd, "wnr") == 0) {
        handle_write(argc, argv, false);
    } else if (strcmp(cmd, "sub") == 0) {
        handle_sub(argc, argv);
    } else if (strcmp(cmd, "unsub") == 0) {
        if (argc < 2) {
            dongle_printf("[ERR] usage: unsub <handle|uuid> [conn_handle]\r\n");
            return;
        }
        int conn = -1;
        if (argc >= 3 && !parse_int(argv[2], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[2]);
            return;
        }
        ble_dongle_subscribe(conn, argv[1], 0);
    } else if (strcmp(cmd, "mtu") == 0) {
        int size = 0;
        int conn = -1;
        if (argc >= 2 && !parse_int(argv[1], &size)) {
            dongle_printf("[ERR] invalid mtu size: %s\r\n", argv[1]);
            return;
        }
        if (argc >= 3 && !parse_int(argv[2], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[2]);
            return;
        }
        ble_dongle_exchange_mtu(conn, (uint16_t)size);
    } else if (strcmp(cmd, "pair") == 0) {
        int conn = -1;
        if (argc >= 2 && !parse_int(argv[1], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[1]);
            return;
        }
        ble_dongle_pair(conn);
    } else if (strcmp(cmd, "passkey") == 0) {
        if (argc < 2) {
            dongle_printf("[ERR] usage: passkey <6-digit> [conn_handle]\r\n");
            return;
        }
        int pin = 0;
        int conn = -1;
        if (!parse_int(argv[1], &pin) || pin < 0 || pin > 999999) {
            dongle_printf("[ERR] invalid passkey: %s\r\n", argv[1]);
            return;
        }
        if (argc >= 3 && !parse_int(argv[2], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[2]);
            return;
        }
        ble_dongle_passkey(conn, (uint32_t)pin);
    } else if (strcmp(cmd, "unbond") == 0) {
        ble_dongle_unbond((argc >= 2) ? argv[1] : "all");
    } else if (strcmp(cmd, "rssi") == 0) {
        int conn = -1;
        if (argc >= 2 && !parse_int(argv[1], &conn)) {
            dongle_printf("[ERR] invalid conn_handle: %s\r\n", argv[1]);
            return;
        }
        ble_dongle_rssi(conn);
    } else if (strcmp(cmd, "txpwr") == 0) {
        handle_txpwr(argc, argv);
    } else if (strcmp(cmd, "phy") == 0) {
        handle_phy(argc, argv);
    } else if (strcmp(cmd, "dtm") == 0) {
        handle_dtm(argc, argv);
    } else if (strcmp(cmd, "config") == 0) {
        for (int i = 1; i + 1 < argc; i += 2) {
            bool on = (strcmp(argv[i + 1], "on") == 0 || strcmp(argv[i + 1], "1") == 0);
            if (strcmp(argv[i], "auto_discover") == 0) {
                ble_dongle_set_auto_discover(on);
            } else if (strcmp(argv[i], "auto_mtu") == 0) {
                ble_dongle_set_auto_mtu(on);
            } else {
                dongle_printf("[ERR] unknown config key: %s\r\n", argv[i]);
                return;
            }
        }
        dongle_printf("[CFG] auto_mtu=%s  auto_discover=%s\r\n",
                      ble_dongle_get_auto_mtu() ? "on" : "off",
                      ble_dongle_get_auto_discover() ? "on" : "off");
    } else if (strcmp(cmd, "format") == 0) {
        if (argc >= 2 && strcmp(argv[1], "json") == 0) {
            ble_dongle_set_format(DONGLE_FMT_JSON);
            dongle_printf("{\"event\":\"format\",\"format\":\"json\"}\r\n");
        } else if (argc >= 2 && strcmp(argv[1], "text") == 0) {
            ble_dongle_set_format(DONGLE_FMT_TEXT);
            dongle_printf("[CFG] format=text\r\n");
        } else {
            dongle_printf("[ERR] usage: format <text|json>\r\n");
        }
    } else if (strcmp(cmd, "echo") == 0) {
        if (argc >= 2 && (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "1") == 0)) {
            dongle_set_echo(true);
            dongle_printf("[CFG] echo=on\r\n");
        } else if (argc >= 2 && (strcmp(argv[1], "off") == 0 || strcmp(argv[1], "0") == 0)) {
            dongle_set_echo(false);
            dongle_printf("[CFG] echo=off\r\n");
        } else {
            dongle_printf("[CFG] echo=%s\r\n", dongle_get_echo() ? "on" : "off");
        }
    } else if (strcmp(cmd, "log") == 0) {
        if (argc < 2) {
            dongle_printf("[ERR] usage: log <none|error|warn|info|debug>\r\n");
            return;
        }
        esp_log_level_t lvl = ESP_LOG_WARN;
        if (strcmp(argv[1], "none") == 0) lvl = ESP_LOG_NONE;
        else if (strcmp(argv[1], "error") == 0) lvl = ESP_LOG_ERROR;
        else if (strcmp(argv[1], "warn") == 0) lvl = ESP_LOG_WARN;
        else if (strcmp(argv[1], "info") == 0) lvl = ESP_LOG_INFO;
        else if (strcmp(argv[1], "debug") == 0) lvl = ESP_LOG_DEBUG;
        else {
            dongle_printf("[ERR] unknown log level: %s\r\n", argv[1]);
            return;
        }
        esp_log_level_set("*", lvl);
        dongle_printf("[CFG] log=%s\r\n", argv[1]);
    } else if (strcmp(cmd, "reboot") == 0) {
        dongle_printf("[SYS] rebooting...\r\n");
        esp_restart();
    } else {
        dongle_printf("[ERR] unknown command '%s' (type 'help')\r\n", cmd);
    }
}
