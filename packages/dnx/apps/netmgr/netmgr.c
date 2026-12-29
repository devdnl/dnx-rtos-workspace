/*==============================================================================
File    netmgr.h

Author  Daniel Zorychta

Brief   Network Manager.

        MIT License

        Copyright (C) 2025 Daniel Zorychta <daniel.zorychta@gmail.com>

        Permission is hereby granted, free of charge, to any person obtaining
        a copy of this software and associated documentation files (the
        "Software"), to deal in the Software without restriction, including
        without limitation the rights to use, copy, modify, merge, publish,
        distribute, sublicense, and/or sell copies of the Software, and to
        permit persons to whom the Software is furnished to do so, subject to
        the following conditions:

        The above copyright notice and this permission notice shall be included
        in all copies or substantial portions of the Software.

        THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
        OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
        FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
        THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR
        OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
        ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
        OTHER DEALINGS IN THE SOFTWARE.

==============================================================================*/

/*==============================================================================
  Include files
==============================================================================*/
#include <dnx/net.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <conf_parser.h>
#include <sys/shm.h>
#include <sys/stat.h>
#include <dnx/os.h>
#include <dnx/thread.h>
#include <time.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include "shared.h"

/*==============================================================================
  Local symbolic constants/macros
==============================================================================*/
#define debug(...) printf("NM: "__VA_ARGS__);

#define MAX_NETWORKS 4
#define NAME_LEN     16
#define MAIN_NETWORK "inet"

#define WG_INTERFACE       "wireguard"
#define WG_KEY_LEN         32
#define WG_HOST_MASK       NET_INET_IPv4(255, 255, 255, 255)
#define WG_PEER_SECTION    "peer:"
#define WG_PEER_PUBLIC_KEY "public_key"
#define WG_PEER_PSK_FILE   "psk_file"
#define WG_PEER_ADDRESS    "address"
#define WG_PEER_NETMASK    "netmask"

/*==============================================================================
  Local types, enums definitions
==============================================================================*/
/**
 * Network of configuration: sections [interface] and [IP] configure network
 * "inet", sections [interface:<name>] and [IP:<name>] other networks. Peers of
 * WireGuard network (type = wireguard) are sections [peer:<name>:<peer>].
 */
typedef struct {
        char name[NAME_LEN];
        NET_INET_state_t last_state;
        u32_t conf_hash; /* configuration, network with unchanged configuration is not interrupted */
        bool wireguard;  /* type of added interface */
        bool failed;     /* interface not configured (message printed once) */
} network_t;

/*==============================================================================
  Local function prototypes
==============================================================================*/
static void handle_interfaces(const char *config_file);
static int configure_interface(network_t *net);
static int configure_ethernet(network_t *net);
static bool parse_ip(const char *str, u32_t *addr);
static void ifup_by_config(network_t *net);

/*==============================================================================
  Local object definitions
==============================================================================*/
GLOBAL_VARIABLES_SECTION {
        conf_parser_t *conf;
        netmgr_shared_t *shared;
        network_t net[MAX_NETWORKS];
        size_t nets;
};

/*==============================================================================
  Exported object definitions
==============================================================================*/
PROGRAM_PARAMS(netmgr, STACK_SIZE_1K);

/*==============================================================================
  Function definitions
==============================================================================*/

//==============================================================================
/**
 * @brief Program main function
 */
//==============================================================================
int main(int argc, char *argv[])
{
        if (argc < 2) {
                printf("Usage: %s <option> <config-file>\n", argv[0]);
                puts("  --daemon        daemon mode");
                puts("  --conf-reload   reload configuration");
                return EXIT_FAILURE;
        }

        char *option = argv[1];
        char *conf_file = argv[2];

        if (isstreq(option, "--daemon")) {

                if (not conf_file) {
                        debug("no config file path given!\n", option);
                        return EXIT_FAILURE;
                }

                void *mem;
                size_t mem_size;
                if (shmat(NETMGR_SHM, &mem, &mem_size) == 0) {
                        debug("daemon is already running!\n");
                        shmdt(NETMGR_SHM);
                        return EXIT_FAILURE;
                }

                if (shmget(NETMGR_SHM, sizeof(netmgr_shared_t)) != 0) {
                        perror(argv[0]);
                        return EXIT_FAILURE;
                }

                if (shmat(NETMGR_SHM, cast(void **, &global->shared), &mem_size) != 0) {
                        perror(argv[0]);
                        shmrm(NETMGR_SHM);
                        return EXIT_FAILURE;
                }

                global->shared->reload_conf = true;
                global->shared->conf_path = conf_file;
                global->shared->ready = true;

                handle_interfaces(conf_file);

                shmdt(NETMGR_SHM);
                shmrm(NETMGR_SHM);

        } else if (isstreq(option, "--conf-reload")) {

                size_t mem_size;
                if (shmat(NETMGR_SHM, cast(void **, &global->shared), &mem_size) != 0) {
                        perror(argv[0]);
                        debug("deamon is not running.\n");
                        return EXIT_FAILURE;
                }

                global->shared->reload_conf = true;

                shmdt(NETMGR_SHM);

        } else {
                debug("Unkown option: '%s'\n", option);
                return EXIT_FAILURE;
        }

        return EXIT_SUCCESS;
}

//==============================================================================
/**
 * @brief  Get configuration value of network.
 *
 * @param  net          network
 * @param  key          key of NETMGR_CONF_KEY__* ("<section>.<key>")
 *
 * @return Value (empty string if not exists).
 */
//==============================================================================
static const char *get(const network_t *net, const char *key)
{
        char k[64];
        const char *dot = strchr(key, '.');

        if (isstreq(net->name, MAIN_NETWORK) or not dot) {
                snprintf(k, sizeof(k), "%s", key);
        } else {
                snprintf(k, sizeof(k), "%.*s:%s%s", (int)(dot - key), key, net->name, dot);
        }

        const char *value = conf_parser__get_value(global->conf, k);
        return value ? value : "";
}

//==============================================================================
/**
 * @brief  Check if network is WireGuard interface.
 *
 * @param  net          network
 *
 * @return True if WireGuard, otherwise Ethernet.
 */
//==============================================================================
static bool is_wireguard(const network_t *net)
{
        return isstreq(get(net, NETMGR_CONF_KEY__INTERFACE_TYPE), NETMGR_CONF_KEY__INTERFACE_TYPE_WIREGUARD);
}

//==============================================================================
/**
 * @brief  Calculate hash (FNV-1a) of configuration of network (sections interface
 *         and IP).
 *
 * @param  net          network
 *
 * @return Hash.
 */
//==============================================================================
static u32_t get_conf_hash(const network_t *net)
{
        static const char *const SECTION[] = {"interface", "IP"};

        u32_t hash = 2166136261UL;
        const char *key;
        const char *val;

        for (size_t i = 0; conf_parser__get_pair(global->conf, i, &key, &val) == 0; i++) {
                bool match = false;

                for (size_t j = 0; j < ARRAY_SIZE(SECTION); j++) {
                        char prefix[32];
                        if (isstreq(net->name, MAIN_NETWORK)) {
                                snprintf(prefix, sizeof(prefix), "%s.", SECTION[j]);
                        } else {
                                snprintf(prefix, sizeof(prefix), "%s:%s.", SECTION[j], net->name);
                        }
                        match |= isstreqn(key, prefix, strlen(prefix));
                }

                if (match) {
                        const char *str[] = {key, val};
                        for (size_t j = 0; j < ARRAY_SIZE(str); j++) {
                                for (const char *c = str[j]; c and *c; c++) {
                                        hash = (hash ^ cast(u8_t, *c)) * 16777619UL;
                                }
                                hash = (hash ^ '\n') * 16777619UL;
                        }
                }
        }

        return hash;
}

//==============================================================================
/**
 * @brief  Find networks of configuration: "inet" ([interface] section) and
 *         networks of sections [interface:<name>].
 */
//==============================================================================
static void find_networks(void)
{
        network_t found[MAX_NETWORKS];
        size_t n = 0;

        memset(found, 0, sizeof(found));

        const char *key;
        const char *val;
        bool main_found = false;

        for (size_t i = 0; conf_parser__get_pair(global->conf, i, &key, &val) == 0; i++) {
                const char *name = NULL;
                size_t len = 0;

                if (isstreqn(key, "interface.", 10)) {
                        if (main_found) {
                                continue;
                        }
                        main_found = true;
                        name = MAIN_NETWORK;
                        len = strlen(MAIN_NETWORK);

                } else if (isstreqn(key, "interface:", 10)) {
                        name = key + 10;
                        const char *dot = strchr(name, '.');
                        len = dot ? cast(size_t, dot - name) : 0;
                }

                if (!name || (len == 0) || (len >= NAME_LEN)) {
                        continue;
                }

                bool exists = false;
                for (size_t j = 0; j < n; j++) {
                        if ((strlen(found[j].name) == len) && isstreqn(found[j].name, name, len)) {
                                exists = true;
                        }
                }

                if (!exists) {
                        if (n < MAX_NETWORKS) {
                                memcpy(found[n].name, name, len);
                                found[n].last_state = NET_INET_STATE__LINK_DISCONNECTED;
                                n++;
                        } else {
                                debug("too many networks, '%.*s' ignored\n", (int)len, name);
                        }
                }
        }

        /* networks removed from configuration */
        for (size_t i = 0; i < global->nets; i++) {
                bool exists = false;
                for (size_t j = 0; j < n; j++) {
                        exists |= isstreq(global->net[i].name, found[j].name);
                }

                if (!exists) {
                        ifdown(global->net[i].name);
                        ifrm(global->net[i].name);
                }
        }

        for (size_t j = 0; j < n; j++) {
                for (size_t i = 0; i < global->nets; i++) {
                        if (isstreq(global->net[i].name, found[j].name)) {
                                found[j] = global->net[i];
                        }
                }
        }

        memcpy(global->net, found, sizeof(found));
        global->nets = n;
}

//==============================================================================
/**
 * @brief  Create default configuration (network "inet", DHCP).
 *
 * @param  config_file  configuration file
 *
 * @return true on success.
 */
//==============================================================================
static bool create_default_config(const char *config_file)
{
        global->conf = conf_parser__new(NULL);
        if (!global->conf) {
                debug("unable to create configuration file!");
                return false;
        }

        srand(get_uptime_ms());
        char hwaddr[32] = "50:67:21";
        u8_t n = strlen(hwaddr);
        for (size_t i = 0; i < 3; i++) {
                n += snprintf(hwaddr + n, sizeof(hwaddr) - n, ":%02X", rand() & 0xFF);
        }

        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__INTERFACE_PATH, "/dev/eth");
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__INTERFACE_HWADDR, hwaddr);
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__INTERFACE_AUTONEGOTIATION,
                NETMGR_CONF_KEY__INTERFACE_AUTONEGOTIATION_ENABLE);
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__INTERFACE_SPEED,
                NETMGR_CONF_KEY__INTERFACE_SPEED_100M);
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__INTERFACE_DUPLEX,
                NETMGR_CONF_KEY__INTERFACE_DUPLEX_FULL);
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__IP_MODE, NETMGR_CONF_KEY__IP_MODE_DHCP);
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__IP_ADDRESS, "0.0.0.0");
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__IP_NETMASK, "0.0.0.0");
        conf_parser__set_value(global->conf, NETMGR_CONF_KEY__IP_GATEWAY, "0.0.0.0");

        conf_parser__set_file_path(global->conf, config_file);
        conf_parser__save(global->conf);

        return true;
}

//==============================================================================
/**
 * @brief  Handle state of network.
 *
 * @param  net          network
 */
//==============================================================================
static void handle_network(network_t *net)
{
        NET_INET_status_t status;
        NET_family_t family;

        if (ifstatus(net->name, &family, &status, sizeof(status)) == 0) {

                switch (status.state) {
                case NET_INET_STATE__NOT_CONFIGURED:
                        ifup_by_config(net);
                        break;

                case NET_INET_STATE__LINK_DISCONNECTED:
                        if (net->last_state != status.state) {
                                debug("%s: link disconnected\n", net->name);
                        }
                        ifdown(net->name);
                        break;

                case NET_INET_STATE__DHCP_CONFIGURING:
                        break;

                case NET_INET_STATE__STATIC_IP:
                case NET_INET_STATE__DHCP_CONFIGURED:
                        if (net->last_state != status.state) {
                                debug("%s: estabilished IP connection.\n", net->name);
                                debug("Address: %u.%u.%u.%u\n", NET_INET_IPv4_a(status.address),
                                        NET_INET_IPv4_b(status.address), NET_INET_IPv4_c(status.address),
                                        NET_INET_IPv4_d(status.address));
                                debug("Mask   : %u.%u.%u.%u\n", NET_INET_IPv4_a(status.mask),
                                        NET_INET_IPv4_b(status.mask), NET_INET_IPv4_c(status.mask),
                                        NET_INET_IPv4_d(status.mask));
                                debug("Gateway: %u.%u.%u.%u\n", NET_INET_IPv4_a(status.gateway),
                                        NET_INET_IPv4_b(status.gateway), NET_INET_IPv4_c(status.gateway),
                                        NET_INET_IPv4_d(status.gateway));
                        }
                        break;

                default:
                        ifdown(net->name);
                        break;
                }

                net->last_state = status.state;
        } else {
                ifdown(net->name);
                if (configure_interface(net) == 0) {
                        ifup_by_config(net);
                }
        }
}

//==============================================================================
/**
 * @brief  Apply loaded configuration to network. Network with unchanged
 *         configuration is not interrupted.
 *
 * @param  net          network
 */
//==============================================================================
static void reconfigure_network(network_t *net)
{
        NET_family_t family;
        NET_INET_status_t status;
        u32_t hash = get_conf_hash(net);
        bool wireguard = is_wireguard(net);
        bool exists = (ifstatus(net->name, &family, &status, sizeof(status)) == 0);

        net->failed = false;

        if (exists and (net->conf_hash == hash)) {
                // peers and files with keys are always read again, connections of unchanged peers are kept
                if (wireguard) {
                        ifup_by_config(net);
                }
                return;
        }

        if (exists) {
                ifdown(net->name);
                if (net->wireguard != wireguard) {
                        ifrm(net->name);
                }
                net->last_state = NET_INET_STATE__LINK_DISCONNECTED;
        }

        net->wireguard = wireguard;
        if (configure_interface(net) == 0) {
                net->conf_hash = hash;
        }
}

//==============================================================================
/**
 * @brief  Handle network interfaces.
 *
 * @param  config_file  configuration file
 */
//==============================================================================
static void handle_interfaces(const char *config_file)
{
        global->conf = conf_parser__new(config_file);
        if (!global->conf && !create_default_config(config_file)) {
                return;
        }

        // loop is finished on request of service manager, shared memory is released
        while (!process_is_terminate_requested()) {

                if (global->shared->reload_conf) {
                        if (conf_parser__reload(global->conf) > 0) {
                                global->shared->reload_conf = false;
                                find_networks();
                                for (size_t i = 0; i < global->nets; i++) {
                                        reconfigure_network(&global->net[i]);
                                }
                        } else {
                                sleep(5);
                                continue;
                        }
                }

                for (size_t i = 0; i < global->nets; i++) {
                        handle_network(&global->net[i]);
                }

                sleep(2);
        }
}

//==============================================================================
/**
 * @brief  Configure interface of network and add network.
 *
 * @param  net          network
 *
 * @return 0 on success.
 */
//==============================================================================
static int configure_interface(network_t *net)
{
        if (not is_wireguard(net)) {
                return configure_ethernet(net);
        }

        if ((ifadd(net->name, NET_FAMILY__INET, WG_INTERFACE) != 0) and (errno != EADDRINUSE)) {
                if (not net->failed) {
                        debug("%s: WireGuard: %s\n", net->name, strerror(errno));
                }
                net->failed = true;
                return -1;
        }

        return 0;
}

//==============================================================================
/**
 * @brief  Configure Ethernet interface of network and add network.
 *
 * @param  net          network
 *
 * @return 0 on success.
 */
//==============================================================================
static int configure_ethernet(network_t *net)
{
        const char *conf_mac = get(net, NETMGR_CONF_KEY__INTERFACE_HWADDR);
        const char *conf_autoneg = get(net, NETMGR_CONF_KEY__INTERFACE_AUTONEGOTIATION);
        const char *conf_speed = get(net, NETMGR_CONF_KEY__INTERFACE_SPEED);
        const char *conf_duplex = get(net, NETMGR_CONF_KEY__INTERFACE_DUPLEX);
        const char *conf_if_path = get(net, NETMGR_CONF_KEY__INTERFACE_PATH);

        ETHIF_config_t conf = {0};

        if (sscanf(conf_mac, "%hhx:%hhx:%hhx:%hhx:%hhx:%hhx", &conf.MAC[0], &conf.MAC[1], &conf.MAC[2],
                    &conf.MAC[3], &conf.MAC[4], &conf.MAC[5]) != ARRAY_SIZE(conf.MAC)) {

                if (!net->failed) {
                        debug("%s: invalid MAC address: '%s'\n", net->name, conf_mac);
                }
                net->failed = true;
                return -1;
        }

        conf.auto_negotiation = conf_parser__is_value_true(conf_autoneg);
        conf.speed = isstreq(conf_speed, NETMGR_CONF_KEY__INTERFACE_SPEED_100M) ? ETHIF_SPEED__100Mbps
                                                                                : ETHIF_SPEED__10Mbps;
        conf.duplex = isstreq(conf_duplex, NETMGR_CONF_KEY__INTERFACE_DUPLEX_FULL) ? ETHIF_DUPLEX__FULL
                                                                                   : ETHIF_DUPLEX__HALF;

        int fd = open(conf_if_path, O_RDWR);
        if (fd >= 0) {
                ioctl(fd, IOCTL_ETHIF__STOP);

                int err = ioctl(fd, IOCTL_ETHIF__CONFIGURE, &conf);

                if (not err) {
                        err = ioctl(fd, IOCTL_ETHIF__START);
                }

                if (err) {
                        debug("%s: %s: start of interface: %s\n", net->name, conf_if_path, strerror(errno));
                }

                if (not err) {
                        errno = 0;
                        err = ifadd(net->name, NET_FAMILY__INET, conf_if_path);
                        debug("%s: ifadd %s: %s\n", net->name, conf_if_path, strerror(errno));
                }

                close(fd);
        } else {
                if (!net->failed) {
                        debug("%s: %s: %s\n", net->name, conf_if_path, strerror(errno));
                }
                net->failed = true;
                return -2;
        }

        net->failed = false;
        return 0;
}

//==============================================================================
/**
 * @brief  Function parses IPv4 address.
 *
 * @param  str          address string
 * @param  addr         address
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_ip(const char *str, u32_t *addr)
{
        u8_t a[4];
        if (sscanf(str, "%hhu.%hhu.%hhu.%hhu", &a[0], &a[1], &a[2], &a[3]) != 4) {
                return false;
        }

        *addr = NET_INET_IPv4(a[0], a[1], a[2], a[3]);
        return true;
}

//==============================================================================
/**
 * @brief  Function clears memory that contained keys.
 *
 * @param  mem          memory
 * @param  size         size
 */
//==============================================================================
static void wipe(void *mem, size_t size)
{
        for (volatile u8_t *p = mem; size; size--) {
                *p++ = 0;
        }
}

//==============================================================================
/**
 * @brief  Function decodes key (base64, 32 bytes).
 *
 * @param  str          string (white characters at the end are ignored)
 * @param  key          key
 *
 * @return true on success.
 */
//==============================================================================
static bool parse_key(const char *str, u8_t key[WG_KEY_LEN])
{
        u32_t acc = 0;
        size_t bits = 0;
        size_t n = 0;
        size_t i = 0;

        for (; i < 43; i++) {
                char c = str[i];
                u32_t v;

                if ((c >= 'A') and (c <= 'Z')) {
                        v = c - 'A';
                } else if ((c >= 'a') and (c <= 'z')) {
                        v = c - 'a' + 26;
                } else if ((c >= '0') and (c <= '9')) {
                        v = c - '0' + 52;
                } else if (c == '+') {
                        v = 62;
                } else if (c == '/') {
                        v = 63;
                } else {
                        return false;
                }

                acc = (acc << 6) | v;
                bits += 6;
                if (bits >= 8) {
                        bits -= 8;
                        key[n++] = (acc >> bits) & 0xFF;
                }
        }

        if ((str[i++] != '=') or (acc & 3)) {
                return false;
        }

        while (isspace(cast(unsigned char, str[i]))) {
                i++;
        }

        return str[i] == '\0';
}

//==============================================================================
/**
 * @brief  Function reads key from file.
 *
 * @param  net          network
 * @param  path         file path
 * @param  key          key
 *
 * @return true on success.
 */
//==============================================================================
static bool read_key_file(const network_t *net, const char *path, u8_t key[WG_KEY_LEN])
{
        char buf[64];
        const char *error = NULL;

        memset(buf, 0, sizeof(buf));

        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
                struct stat st;
                if (not net->failed and (fstat(fd, &st) == 0) and (st.st_mode & 077)) {
                        debug("%s: warning: %s is accessible by other users\n", net->name, path);
                }

                if (read(fd, buf, sizeof(buf) - 1) < 0) {
                        error = strerror(errno);
                } else if (not parse_key(buf, key)) {
                        error = "invalid key";
                }
                close(fd);
        } else {
                error = strerror(errno);
        }

        if (error and not net->failed) {
                debug("%s: key file '%s': %s\n", net->name, path, error);
        }

        wipe(buf, sizeof(buf));

        return error == NULL;
}

//==============================================================================
/**
 * @brief  Function reads peer of WireGuard network.
 *
 * @param  net          network
 * @param  section      section name (not terminated)
 * @param  len          length of section name
 * @param  public_key   public key
 * @param  peer         peer
 *
 * @return NULL on success, otherwise name of incorrect value.
 */
//==============================================================================
static const char *read_peer(const network_t *net, const char *section, int len, const char *public_key,
        NET_INET_wg_peer_t *peer)
{
        char key[96];

        snprintf(key, sizeof(key), "%.*s." WG_PEER_ADDRESS, len, section);
        const char *address = conf_parser__get_value(global->conf, key);

        snprintf(key, sizeof(key), "%.*s." WG_PEER_NETMASK, len, section);
        const char *mask = conf_parser__get_value(global->conf, key);

        snprintf(key, sizeof(key), "%.*s." WG_PEER_PSK_FILE, len, section);
        const char *psk_file = conf_parser__get_value(global->conf, key);

        peer->mask = WG_HOST_MASK;

        if (not public_key or not parse_key(public_key, peer->public_key)) {
                return WG_PEER_PUBLIC_KEY;
        }

        if (not address or not parse_ip(address, &peer->address)) {
                return WG_PEER_ADDRESS;
        }

        if (mask and not parse_ip(mask, &peer->mask)) {
                return WG_PEER_NETMASK;
        }

        if (psk_file and not read_key_file(net, psk_file, peer->preshared_key)) {
                return WG_PEER_PSK_FILE;
        }

        return NULL;
}

//==============================================================================
/**
 * @brief  Function reads peers of WireGuard network: sections
 *         [peer:<network>:<peer>] with public key.
 *
 * @param  net          network
 * @param  peers        peers (NULL: only count)
 * @param  max          size of array
 *
 * @return Number of peers, -1 on error.
 */
//==============================================================================
static int read_peers(const network_t *net, NET_INET_wg_peer_t *peers, size_t max)
{
        char prefix[sizeof(WG_PEER_SECTION) + NAME_LEN + 1];
        size_t prefix_len = snprintf(prefix, sizeof(prefix), WG_PEER_SECTION "%s:", net->name);
        size_t n = 0;

        const char *key;
        const char *val;

        for (size_t i = 0; conf_parser__get_pair(global->conf, i, &key, &val) == 0; i++) {
                const char *dot = strrchr(key, '.');
                if (not dot or not isstreqn(key, prefix, prefix_len) or
                        not isstreq(dot + 1, WG_PEER_PUBLIC_KEY)) {
                        continue;
                }

                if (peers) {
                        if (n >= max) {
                                break;
                        }

                        int len = dot - key;
                        const char *error = read_peer(net, key, len, val, &peers[n]);
                        if (error) {
                                if (not net->failed) {
                                        debug("%s: [%.*s]: invalid %s\n", net->name, len, key, error);
                                }
                                return -1;
                        }
                }

                n++;
        }

        return n;
}

//==============================================================================
/**
 * @brief  Function configures WireGuard network. Errors are printed once,
 *         configuration is repeated periodically (e.g. file system with keys can
 *         be mounted later).
 *
 * @param  net          network
 */
//==============================================================================
static void wireguard_up(network_t *net)
{
        int port = atoi(get(net, NETMGR_CONF_KEY__INTERFACE_LISTEN_PORT));
        int count = read_peers(net, NULL, 0);
        size_t peers_size = max(count, 1) * sizeof(NET_INET_wg_peer_t);
        const char *error = NULL;
        bool ok = false;

        NET_INET_wg_config_t *cfg = calloc(1, sizeof(*cfg));
        NET_INET_wg_peer_t *peers = calloc(1, peers_size);

        if (not cfg or not peers) {
                error = strerror(ENOMEM);

        } else if ((port <= 0) or (port > 65535)) {
                error = "invalid listen_port";

        } else if (not parse_ip(get(net, NETMGR_CONF_KEY__IP_ADDRESS), &cfg->address) or
                not parse_ip(get(net, NETMGR_CONF_KEY__IP_NETMASK), &cfg->mask)) {
                error = "invalid IP address";

        } else if (read_key_file(net, get(net, NETMGR_CONF_KEY__INTERFACE_PRIVATE_KEY_FILE),
                           cfg->private_key) and
                (read_peers(net, peers, count) == count)) {

                cfg->mode = NET_INET_MODE__WIREGUARD;
                cfg->listen_port = port;
                cfg->peers = peers;
                cfg->peers_count = count;

                if (ifup(net->name, cfg, sizeof(*cfg)) == 0) {
                        debug("%s: WireGuard port %d, peers: %d\n", net->name, port, count);
                        ok = true;
                } else {
                        error = strerror(errno);
                }
        }

        if (error and not net->failed) {
                debug("%s: WireGuard: %s\n", net->name, error);
        }

        if (cfg) {
                wipe(cfg, sizeof(*cfg));
                free(cfg);
        }

        if (peers) {
                wipe(peers, peers_size);
                free(peers);
        }

        net->failed = not ok;
}

//==============================================================================
/**
 * @brief  Function configures network according to current configuration.
 *
 * @param  net          network
 */
//==============================================================================
static void ifup_by_config(network_t *net)
{
        if (is_wireguard(net)) {
                wireguard_up(net);
                return;
        }

        const char *conf_ip_mode = get(net, NETMGR_CONF_KEY__IP_MODE);

        NET_INET_config_t netcfg;
        netcfg.mode = NET_INET_MODE__DHCP_START;
        netcfg.address = NET_INET_IPv4_ANY;
        netcfg.mask = NET_INET_IPv4_ANY;
        netcfg.gateway = NET_INET_IPv4_ANY;

        if (isstreq(conf_ip_mode, NETMGR_CONF_KEY__IP_MODE_STATIC)) {
                if (parse_ip(get(net, NETMGR_CONF_KEY__IP_ADDRESS), &netcfg.address) &&
                        parse_ip(get(net, NETMGR_CONF_KEY__IP_NETMASK), &netcfg.mask) &&
                        parse_ip(get(net, NETMGR_CONF_KEY__IP_GATEWAY), &netcfg.gateway)) {
                        netcfg.mode = NET_INET_MODE__STATIC;
                } else {
                        debug("%s: invalid IP address, used DHCP\n", net->name);
                }
        } else if (!isstreq(conf_ip_mode, NETMGR_CONF_KEY__IP_MODE_DHCP)) {
                debug("%s: unknown mode value: '%s', used DHCP\n", net->name, conf_ip_mode);
        }

        debug("%s: applying %s configuration...\n", net->name,
                (netcfg.mode == NET_INET_MODE__STATIC) ? "static" : "DHCP");

        if (ifup(net->name, &netcfg, sizeof(netcfg)) != 0) {
                ifdown(net->name);
        }
}

/*==============================================================================
  End of file
==============================================================================*/
