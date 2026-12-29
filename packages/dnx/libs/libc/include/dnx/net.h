/*==============================================================================
@file   net.h

@author Daniel Zorychta

@brief  This file provide network API.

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

// clang-format off
/**
\defgroup dnx-net-h <dnx/net.h>

Network handling library.

@section net_code_example Code examples
@subsection net_code_example_if Network configuration
@code
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <dnx/net.h>
#include <dnx/misc.h>

GLOBAL_VARIABLES_SECTION {
};

static const NET_INET_config_t DHCP_UP = {
        .mode    = NET_INET_MODE__DHCP_START,
        .address = NET_INET_IPv4_ANY,   // ignored
        .mask    = NET_INET_IPv4_ANY,   // ignored
        .gateway = NET_INET_IPv4_ANY    // ignored
};

int_main(init, STACK_SIZE_1K, int argc, char *argv[])
{
        // create a new network interface
        if (ifadd("inet", NET_FAMILY__INET, "/dev/eth") != 0) {
                perror("ifadd");
                return EXIT_FAILURE;
        }

        // start DHCP client
        if (ifup("inet", &DHCP_UP, sizeof(DHCP_UP) != 0) {
                perror("ifup");
                return EXIT_FAILURE;
        }

        // get connection status
        NET_INET_status_t stat;
        NET_family_t family;
        if (ifstatus("inet", &family, &stat, sizeof(stat) != 0) {
                perror("ifstatus");
                return EXIT_FAILURE;
        } else {
                // print connection status
                printf("");
        }


        // shutdown network
        ifdown("inet");

        return EXIT_SUCCESS;
}
@endcode

@subsection net_code_example_server Simple server implementation
@code
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <dnx/net.h>
#include <dnx/misc.h>

GLOBAL_VARIABLES_SECTION {
        char buf[128];
};

static const char HELLO[] = "I'm server!";

static const NET_INET_sockaddr_t ADDR_ANY = {
        .addr = NET_INET_IPv4_ANY,
        .port = 8080
};

int_main(server, STACK_SIZE_1K, int argc, char *argv[])
{
        UNUSED_ARG2(argc, argv);

        SOCKET *socket = socket_open("inet", NET_SOCKET_TYPE__STREAM, 0);
        if (socket) {
                if (socket_bind(socket, &ADDR_ANY, sizeof(ADDR_ANY)) == 0) {
                        if (socket_listen(socket) == 0) {
                                SOCKET *new_socket;
                                while (socket_accept(socket, &new_socket) == 0) {
                                        // receive string from client
                                        int sz = socket_recv(new_socket,
                                                             global->buf,
                                                             sizeof(global->buf),
                                                             NET_FLAGS__NONE);
                                        if (sz < 0)
                                                break;

                                        // print received buffer
                                        printf("%.*s\n", sz, global->buf);

                                        // send response
                                        socket_send(new_socket,
                                                    HELLO,
                                                    strlen(HELLO),
                                                    NET_FLAGS__NOCOPY);

                                        socket_close(new_socket);
                                }
                        }
                }

                socket_close(socket);
        }

        if (errno != 0) {
                perror("Server");
        }

        return EXIT_SUCCESS;
}
@endcode

@subsection net_code_example_client Simple client implementation
@code
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <dnx/net.h>
#include <dnx/misc.h>

GLOBAL_VARIABLES_SECTION {
        char buf[128];
};

static const char HELLO[] = "I'm client!";

static const NET_INET_sockaddr_t SERVER_ADDR = {
        .addr = NET_INET_IPv4(192.168.0.100),
        .port = 8080
};

int_main(client, STACK_SIZE_1K, int argc, char *argv[])
{
        SOCKET *socket = socket_open("inet", NET_SOCKET_TYPE__STREAM, 0);
        if (socket) {
                socket_set_send_timeout(socket, 2000);
                socket_set_recv_timeout(socket, 2000);

                do {
                        if (socket_connect(socket, &SERVER_ADDR, sizeof(SERVER_ADDR) == 0) {

                                // send string to server
                                int sz = socket_write(socket, HELLO, strlen(HELLO));
                                if (sz <= 0)
                                        break;

                                // read string from server
                                sz = socket_read(socket, global->buf, sizeof(global->buf));
                                if (sz <= 0)
                                        break;

                                // print message from server
                                printf("%s.*s\n", sz, global->buf);
                        }
                } while (0);

                socket_close(socket);
        }

        if (errno != 0) {
                perror("Client");
        }

        return EXIT_SUCCESS;
}
@endcode
*/
/**@{*/
// clang-format on

#ifndef _LIBC_NET_H_
#define _LIBC_NET_H_

#ifdef __cplusplus
extern "C" {
#endif

/*==============================================================================
  Include files
==============================================================================*/
#include <stdint.h>
#include <libc/source/syscall.h>
#include <stddef.h>
#include <dnx/misc.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/time.h>

/*==============================================================================
  Exported macros
==============================================================================*/
/*------------------------------------------------------------------------------
  INET NETWORK FAMILY
------------------------------------------------------------------------------*/
/** Macro creates IPv4 address for INET family network. */
#define NET_INET_IPv4(a, b, c, d)                                                                 \
        (((((u32_t)a) & 0xFF) << 24) | ((((u32_t)b) & 0xFF) << 16) | ((((u32_t)c) & 0xFF) << 8) | \
                ((((u32_t)d) & 0xFF)))

/** Macro creates ANY address for INET family network. */
#define NET_INET_IPv4_ANY NET_INET_IPv4(0, 0, 0, 0)

/** Macro creates LOOPBACK address for INET family network. */
#define NET_INET_IPv4_LOOPBACK NET_INET_IPv4(127, 0, 0, 1)

/** Macro creates BROADCAST address for INET family network. */
#define NET_INET_IPv4_BROADCAST NET_INET_IPv4(255, 255, 255, 255)

/** Macro gets part <i>a</i> of INET family network address. */
#define NET_INET_IPv4_a(ip) ((uint8_t)((ip >> 24) & 0xFF))

/** Macro gets part <i>b</i> of INET family network address. */
#define NET_INET_IPv4_b(ip) ((uint8_t)((ip >> 16) & 0xFF))

/** Macro gets part <i>c</i> of INET family network address. */
#define NET_INET_IPv4_c(ip) ((uint8_t)((ip >> 8) & 0xFF))

/** Macro gets part <i>d</i> of INET family network address. */
#define NET_INET_IPv4_d(ip) ((uint8_t)((ip >> 0) & 0xFF))

#define NET_INET_PROTOCOL_HOPOPT          0
#define NET_INET_PROTOCOL_ICMP            1
#define NET_INET_PROTOCOL_IGMP            2
#define NET_INET_PROTOCOL_GGP             3
#define NET_INET_PROTOCOL_IP_IN_IP        4
#define NET_INET_PROTOCOL_ST              5
#define NET_INET_PROTOCOL_TCP             6
#define NET_INET_PROTOCOL_CBT             7
#define NET_INET_PROTOCOL_EGP             8
#define NET_INET_PROTOCOL_IGP             9
#define NET_INET_PROTOCOL_BBN_RCC_MON     10
#define NET_INET_PROTOCOL_NVP_II          11
#define NET_INET_PROTOCOL_PUP             12
#define NET_INET_PROTOCOL_ARGUS           13
#define NET_INET_PROTOCOL_EMCON           14
#define NET_INET_PROTOCOL_XNET            15
#define NET_INET_PROTOCOL_CHAOS           16
#define NET_INET_PROTOCOL_UDP             17
#define NET_INET_PROTOCOL_MUX             18
#define NET_INET_PROTOCOL_DCN_MEAS        19
#define NET_INET_PROTOCOL_HMP             20
#define NET_INET_PROTOCOL_PRM             21
#define NET_INET_PROTOCOL_XNS_IDP         22
#define NET_INET_PROTOCOL_TRUNK_1         23
#define NET_INET_PROTOCOL_TRUNK_2         24
#define NET_INET_PROTOCOL_LEAF_1          25
#define NET_INET_PROTOCOL_LEAF_2          26
#define NET_INET_PROTOCOL_RDP             27
#define NET_INET_PROTOCOL_IRTP            28
#define NET_INET_PROTOCOL_ISO_TP4         29
#define NET_INET_PROTOCOL_NETBLT          30
#define NET_INET_PROTOCOL_MFE_NSP         31
#define NET_INET_PROTOCOL_MERIT_INP       32
#define NET_INET_PROTOCOL_DCCP            33
#define NET_INET_PROTOCOL_3PC             34
#define NET_INET_PROTOCOL_IDPR            35
#define NET_INET_PROTOCOL_XTP             36
#define NET_INET_PROTOCOL_DDP             37
#define NET_INET_PROTOCOL_IDPR_CMTP       38
#define NET_INET_PROTOCOL_TP              39
#define NET_INET_PROTOCOL_IL              40
#define NET_INET_PROTOCOL_IPV6            41
#define NET_INET_PROTOCOL_SDRP            42
#define NET_INET_PROTOCOL_IPV6_ROUTE      43
#define NET_INET_PROTOCOL_IPV6_FRAG       44
#define NET_INET_PROTOCOL_IDRP            45
#define NET_INET_PROTOCOL_RSVP            46
#define NET_INET_PROTOCOL_GRE             47
#define NET_INET_PROTOCOL_DSR             48
#define NET_INET_PROTOCOL_BNA             49
#define NET_INET_PROTOCOL_ESP             50
#define NET_INET_PROTOCOL_AH              51
#define NET_INET_PROTOCOL_I_NLSP          52
#define NET_INET_PROTOCOL_SWIPE           53
#define NET_INET_PROTOCOL_NARP            54
#define NET_INET_PROTOCOL_MOBILE          55
#define NET_INET_PROTOCOL_TLSP            56
#define NET_INET_PROTOCOL_SKIP            57
#define NET_INET_PROTOCOL_IPV6_ICMP       58
#define NET_INET_PROTOCOL_IPV6_NONXT      59
#define NET_INET_PROTOCOL_IPV6_OPTS       60
#define NET_INET_PROTOCOL_ANY             61
#define NET_INET_PROTOCOL_CFTP            62
#define NET_INET_PROTOCOL_SAT_EXPAK       64
#define NET_INET_PROTOCOL_KRYPTOLAN       65
#define NET_INET_PROTOCOL_RVD             66
#define NET_INET_PROTOCOL_IPPC            67
#define NET_INET_PROTOCOL_SAT_MON         69
#define NET_INET_PROTOCOL_VISA            70
#define NET_INET_PROTOCOL_IPCU            71
#define NET_INET_PROTOCOL_CPNX            72
#define NET_INET_PROTOCOL_CPHB            73
#define NET_INET_PROTOCOL_WSN             74
#define NET_INET_PROTOCOL_PVP             75
#define NET_INET_PROTOCOL_BR_SAT_MON      76
#define NET_INET_PROTOCOL_SUN_ND          77
#define NET_INET_PROTOCOL_WB_MON          78
#define NET_INET_PROTOCOL_WB_EXPAK        79
#define NET_INET_PROTOCOL_ISO_IP          80
#define NET_INET_PROTOCOL_VMTP            81
#define NET_INET_PROTOCOL_SECURE_VMTP     82
#define NET_INET_PROTOCOL_VINES           83
#define NET_INET_PROTOCOL_TTP             84
#define NET_INET_PROTOCOL_IPTM            84
#define NET_INET_PROTOCOL_NSFNET_IGP      85
#define NET_INET_PROTOCOL_DGP             86
#define NET_INET_PROTOCOL_TCF             87
#define NET_INET_PROTOCOL_EIGRP           88
#define NET_INET_PROTOCOL_OSPF            89
#define NET_INET_PROTOCOL_SPRITE_RPC      90
#define NET_INET_PROTOCOL_LARP            91
#define NET_INET_PROTOCOL_MTP             92
#define NET_INET_PROTOCOL_AX              93
#define NET_INET_PROTOCOL_OS              94
#define NET_INET_PROTOCOL_MICP            95
#define NET_INET_PROTOCOL_SCC_SP          96
#define NET_INET_PROTOCOL_ETHERIP         97
#define NET_INET_PROTOCOL_ENCAP           98
#define NET_INET_PROTOCOL_GMTP            100
#define NET_INET_PROTOCOL_IFMP            101
#define NET_INET_PROTOCOL_PNNI            102
#define NET_INET_PROTOCOL_PIM             103
#define NET_INET_PROTOCOL_ARIS            104
#define NET_INET_PROTOCOL_SCPS            105
#define NET_INET_PROTOCOL_QNX             106
#define NET_INET_PROTOCOL_A               107
#define NET_INET_PROTOCOL_IPCOMP          108
#define NET_INET_PROTOCOL_SNP             109
#define NET_INET_PROTOCOL_COMPAQ_PEER     110
#define NET_INET_PROTOCOL_IPX_IN_IP       111
#define NET_INET_PROTOCOL_VRRP            112
#define NET_INET_PROTOCOL_PGM             113
#define NET_INET_PROTOCOL_L2TP            115
#define NET_INET_PROTOCOL_DDX             116
#define NET_INET_PROTOCOL_IATP            117
#define NET_INET_PROTOCOL_STP             118
#define NET_INET_PROTOCOL_SRP             119
#define NET_INET_PROTOCOL_UTI             120
#define NET_INET_PROTOCOL_SMP             121
#define NET_INET_PROTOCOL_SM              122
#define NET_INET_PROTOCOL_PTP             123
#define NET_INET_PROTOCOL_IS_IS           124
#define NET_INET_PROTOCOL_FIRE            125
#define NET_INET_PROTOCOL_CRTP            126
#define NET_INET_PROTOCOL_CRUDP           127
#define NET_INET_PROTOCOL_SSCOPMCE        128
#define NET_INET_PROTOCOL_IPLT            129
#define NET_INET_PROTOCOL_SPS             130
#define NET_INET_PROTOCOL_PIPE            131
#define NET_INET_PROTOCOL_SCTP            132
#define NET_INET_PROTOCOL_FC              133
#define NET_INET_PROTOCOL_RSVP_E2E_IGNORE 134
#define NET_INET_PROTOCOL_MOBILITY        135
#define NET_INET_PROTOCOL_UDPLITE         136
#define NET_INET_PROTOCOL_MPLS_IN_IP      137
#define NET_INET_PROTOCOL_MANET           138
#define NET_INET_PROTOCOL_HIP             139
#define NET_INET_PROTOCOL_SHIM6           140
#define NET_INET_PROTOCOL_WESP            141
#define NET_INET_PROTOCOL_ROHC            142
#define NET_INET_PROTOCOL_ETHERNET        143
#define NET_INET_PROTOCOL_AGGFRAG         144
#define NET_INET_PROTOCOL_NSH             145

/*------------------------------------------------------------------------------
  SIPC NETWORK FAMILY
------------------------------------------------------------------------------*/

/*------------------------------------------------------------------------------
  CANNET NETWORK FAMILY
------------------------------------------------------------------------------*/
#define NET_CANNET_MAX_PORT       7
#define NET_CANNET_CAN_ID_MASK    0x10003FFF
#define NET_CANNET_ADDR_BROADCAST 0x3FFF
#define NET_CANNET_ADDR_ANY       0x0000

/*------------------------------------------------------------------------------
  SOCKET OPTIONS (setsockopt(), getsockopt(): the same values as in Linux)
------------------------------------------------------------------------------*/
#define SOL_SOCKET  1  //!< level: socket (all network families)
#define IPPROTO_IP  0  //!< level: IPv4 (INET)
#define IPPROTO_TCP 6  //!< level: TCP (INET)
#define IPPROTO_UDP 17 //!< protocol UDP (INET)

#define SO_TYPE  3 //!< [get] int: type of socket (SOCK_STREAM, SOCK_DGRAM, SOCK_RAW)
#define SO_ERROR 4 //!< [get] int: pending error of connection (cleared by read), INET
#define SO_RCVBUF    8  //!< int: receive buffer [B] (UDP: queued datagrams, TCP: window, read only)
#define SO_KEEPALIVE 9  //!< int: keep alive probes of TCP connection
#define SO_RCVTIMEO  20 //!< struct timeval: receive timeout (0: no limit, < 1 ms: no waiting)
#define SO_SNDTIMEO  21 //!< struct timeval: send timeout (0: no limit, < 1 ms: no waiting)

#define IP_ADD_MEMBERSHIP  35 //!< [set] struct ip_mreq: join multicast group (UDP, max 4 groups of socket)
#define IP_DROP_MEMBERSHIP 36 //!< [set] struct ip_mreq: leave multicast group

#define TCP_NODELAY   1 //!< int: Nagle algorithm disabled (default 1)
#define TCP_KEEPIDLE  4 //!< int: idle time before keep alive probes [s]
#define TCP_KEEPINTVL 5 //!< int: interval of keep alive probes [s] (kernel flag LWIP_TCP_KEEPALIVE)
#define TCP_KEEPCNT   6 //!< int: number of keep alive probes (kernel flag LWIP_TCP_KEEPALIVE)

#define SOCK_STREAM 1 //!< SO_TYPE: stream socket (NET_SOCKET_TYPE__STREAM)
#define SOCK_DGRAM  2 //!< SO_TYPE: datagram socket (NET_SOCKET_TYPE__DATAGRAM)
#define SOCK_RAW    3 //!< SO_TYPE: raw socket (NET_SOCKET_TYPE__RAW)

/*==============================================================================
  Exported object types
==============================================================================*/
typedef struct _libc_socket SOCKET;

/** Size of option value (setsockopt(), getsockopt()). */
typedef unsigned int socklen_t;

/*------------------------------------------------------------------------------
  GENERIC NETWORK
------------------------------------------------------------------------------*/
/** Network family. */
typedef enum {
        NET_FAMILY__INET,                   //!< Internet network.
        NET_FAMILY__SIPC,                   //!< Serial Inter-Processor Communication
        NET_FAMILY__CANNET,                 //!< CAN network Communication
        NET_FAMILY__UNIX,                   //!< Unix Domain Socket Communication
        NET_FAMILY__UDS = NET_FAMILY__UNIX, //!< Unix Domain Socket Communication
        _NET_FAMILY__COUNT
} NET_family_t;

/** Socket type. */
typedef enum {
        NET_SOCKET_TYPE__DATAGRAM, //!< DATAGRAM type socket
        NET_SOCKET_TYPE__STREAM,   //!< STREAM type socket
        NET_SOCKET_TYPE__RAW,      //!< RAW type socket
        NET_SOCKET_TYPE_COUNT,     //!< number of protocols
} NET_socket_type_t;

/** Control flags. */
typedef enum {
        NET_FLAGS__NONE    = 0,        //!< Flags not set.
        NET_FLAGS__NOCOPY  = (1 << 0), //!< Buffer is not internally copy.
        NET_FLAGS__COPY    = (1 << 1), //!< Buffer is internally copy (default).
        NET_FLAGS__MORE    = (1 << 2), //!< More transfers.
        NET_FLAGS__REWIND  = (1 << 3), //!< Read stream index is rewind.
        NET_FLAGS__FREEBUF = (1 << 4), //!< Skip unread bytes after read and free buffer.
} NET_flags_t;

/** Socket shutdown direction. */
typedef enum {
        NET_SHUT__RD   = (1 << 0),                     //!< Shutdown read direction.
        NET_SHUT__WR   = (1 << 1),                     //!< Shutdown write direction.
        NET_SHUT__RDWR = (NET_SHUT__RD | NET_SHUT__WR) //!< Shutdown both directions.
} NET_shut_t;

/** Generic socket address. This type accept all network family addresses. */
typedef void NET_generic_sockaddr_t;

/** Generic interface configuration. This type accept all network family configurations.
 */
typedef void NET_generic_config_t;

/** Generic network status. This type accept all network family statuses. */
typedef void NET_generic_status_t;

/*------------------------------------------------------------------------------
  INET NETWORK FAMILY
------------------------------------------------------------------------------*/
/** INET network address: IPv4. */
typedef uint32_t NET_INET_IPv4_t;

/** INET socket address. This type contains IPv4 address and port. */
typedef struct {
        NET_INET_IPv4_t addr; /*!< IPv4 address.*/
        u16_t           port; /*!< Port.*/
} NET_INET_sockaddr_t;

/**
 * Multicast group request of IP_ADD_MEMBERSHIP and IP_DROP_MEMBERSHIP (as
 * struct ip_mreq of Linux, addresses in format of dnx: NET_INET_IPv4()).
 */
struct ip_mreq {
        NET_INET_IPv4_t imr_multiaddr; /*!< Multicast group, e.g. NET_INET_IPv4(224, 0, 0, 251).*/
        NET_INET_IPv4_t imr_interface; /*!< Address of interface, NET_INET_IPv4_ANY: any.*/
};

/** INET network state. */
typedef enum {
        NET_INET_STATE__NOT_CONFIGURED,   //!< Network not configured.
        NET_INET_STATE__STATIC_IP,        //!< Static IP configuration.
        NET_INET_STATE__DHCP_CONFIGURING, //!< DHCP address is configuring.
        NET_INET_STATE__DHCP_CONFIGURED,  //!< DHCP address configured.
        NET_INET_STATE__LINK_DISCONNECTED //!< Network interface not connected.
} NET_INET_state_t;

/** INET configuration mode. */
typedef enum {
        NET_INET_MODE__STATIC,      //!< Configure static IP.
        NET_INET_MODE__DHCP_START,  //!< Start DHCP client.
        NET_INET_MODE__DHCP_INFORM, //!< Inform DHCP server.
        NET_INET_MODE__DHCP_RENEW,  //!< Renew DHCP connection.
        NET_INET_MODE__WIREGUARD,   //!< Configure WireGuard (NET_INET_wg_config_t).
} NET_INET_mode_t;

/** INET configuration. */
typedef struct {
        NET_INET_mode_t mode;    /*!< Configuration mode.*/
        NET_INET_IPv4_t address; /*!< Address if static mode selected.*/
        NET_INET_IPv4_t mask;    /*!< Network mask if static mode selected.*/
        NET_INET_IPv4_t gateway; /*!< Gateway address if static mode selected.*/
} NET_INET_config_t;

/** WireGuard peer (@ref NET_INET_wg_config_t). */
typedef struct {
        u8_t public_key[32];     /*!< Public key of peer.*/
        u8_t preshared_key[32];  /*!< Preshared key, zeros: not used.*/
        NET_INET_IPv4_t address; /*!< Address (network) of peer in the tunnel.*/
        NET_INET_IPv4_t mask;    /*!< Mask of address, one host: 255.255.255.255.*/
} NET_INET_wg_peer_t;

/**
 * WireGuard configuration: interface added with path "wireguard". Function
 * ifup() can be called again for configured interface, sessions of peers that
 * are not changed are kept.
 */
typedef struct {
        NET_INET_mode_t mode;            /*!< NET_INET_MODE__WIREGUARD.*/
        NET_INET_IPv4_t address;         /*!< Address of this system in the tunnel.*/
        NET_INET_IPv4_t mask;            /*!< Mask of tunnel network.*/
        u16_t listen_port;               /*!< UDP port.*/
        u8_t private_key[32];            /*!< Private key of this system.*/
        size_t peers_count;              /*!< Number of peers.*/
        const NET_INET_wg_peer_t *peers; /*!< Peers.*/
} NET_INET_wg_config_t;

/** INET status. */
typedef struct {
        NET_INET_state_t state;      /*!< Connection state.*/
        NET_INET_IPv4_t  address;    /*!< Connection address.*/
        NET_INET_IPv4_t  mask;       /*!< Connection network mask.*/
        NET_INET_IPv4_t  gateway;    /*!< Connection gateway.*/
        u8_t             hw_addr[6]; /*!< MAC address.*/
        u16_t            MTU;        /*!< Maximal Transfer Unit (IP packet size) [B].*/
        u64_t            tx_bytes;   /*!< Number of transmitted bytes.*/
        u64_t            rx_bytes;   /*!< Number of received bytes.*/
        u64_t            tx_packets; /*!< Number of transmitted packets.*/
        u64_t            rx_packets; /*!< Number of received packets.*/
} NET_INET_status_t;

/** Value of NET_INET_wg_peer_status_t::handshake_age: peer was not connected. */
#define NET_INET_WG_NO_HANDSHAKE 0xFFFFFFFF

/** WireGuard status of peer. */
typedef struct {
        u8_t public_key[32];          /*!< Public key of peer.*/
        NET_INET_IPv4_t address;      /*!< Address (network) of peer in the tunnel.*/
        NET_INET_IPv4_t mask;         /*!< Mask of address.*/
        NET_INET_sockaddr_t endpoint; /*!< Last known address of peer, 0: not known.*/
        u32_t handshake_age;          /*!< Time from the last handshake [s].*/
        u32_t rx_bytes;               /*!< Number of received bytes (encrypted).*/
        u32_t tx_bytes;               /*!< Number of transmitted bytes (encrypted).*/
} NET_INET_wg_peer_status_t;

/**
 * WireGuard status. Read by ifstatus() with size: sizeof(NET_INET_wg_status_t) +
 * n * sizeof(NET_INET_wg_peer_status_t).
 */
typedef struct {
        NET_INET_status_t inet;            /*!< Status of interface.*/
        u8_t public_key[32];               /*!< Public key of this system.*/
        u16_t listen_port;                 /*!< UDP port.*/
        u16_t peers_count;                 /*!< Number of configured peers (can be bigger than n).*/
        NET_INET_wg_peer_status_t peers[]; /*!< Peers.*/
} NET_INET_wg_status_t;

/*------------------------------------------------------------------------------
  SIPC NETWORK FAMILY
------------------------------------------------------------------------------*/
/** SIPC network state. */
typedef enum {
        NET_SIPC_STATE__DOWN, //!< Network not configured.
        NET_SIPC_STATE__UP,   //!< Network configured.
} NET_SIPC_state_t;

/** SIPC configuration. */
typedef struct {
        u16_t MTU; //!< Maximal Transfer Unit
} NET_SIPC_config_t;

/** SIPC status. */
typedef struct {
        NET_SIPC_state_t state;      /*!< Connection state.*/
        u16_t            MTU;        /*!< Transfer size. */
        u64_t            tx_bytes;   /*!< Number of transmitted bytes.*/
        u64_t            rx_bytes;   /*!< Number of received bytes.*/
        u64_t            tx_packets; /*!< Number of transmitted packets.*/
        u64_t            rx_packets; /*!< Number of received packets.*/
} NET_SIPC_status_t;

/** SIPC socket address. */
typedef struct {
        u8_t port; /*!< Port.*/
} NET_SIPC_sockaddr_t;

/*------------------------------------------------------------------------------
  CANNET NETWORK FAMILY
------------------------------------------------------------------------------*/
/** CANNET network state. */
typedef enum {
        NET_CANNET_STATE__DOWN, //!< Network not configured.
        NET_CANNET_STATE__UP,   //!< Network configured.
} NET_CANNET_state_t;

/** CANNET configuration. */
typedef struct {
        u16_t addr; //!< device address.
} NET_CANNET_config_t;

/** CANNET status. */
typedef struct {
        NET_CANNET_state_t state;      /*!< Connection state.*/
        u16_t              addr;       /*!< Address.*/
        u16_t              MTU;        /*!< Transfer size. */
        u64_t              tx_bytes;   /*!< Number of transmitted bytes.*/
        u64_t              rx_bytes;   /*!< Number of received bytes.*/
        u64_t              tx_packets; /*!< Number of transmitted packets.*/
        u64_t              rx_packets; /*!< Number of received packets.*/
} NET_CANNET_status_t;

/** SIPC socket address. */
typedef struct {
        u16_t addr; /*!< Address.*/
        u8_t  port; /*!< Port.*/
} NET_CANNET_sockaddr_t;

/*------------------------------------------------------------------------------
  UDS NETWORK FAMILY
------------------------------------------------------------------------------*/
/** UDS network state. */
typedef enum {
        NET_UDS_STATE__DOWN, //!< Network not configured.
        NET_UDS_STATE__UP,   //!< Network configured.
} NET_UDS_state_t;

/** UDS configuration. */
typedef struct {
        u32_t stub;
} NET_UDS_config_t;

/** UDS status. */
typedef struct {
        NET_UDS_state_t state;      /*!< Connection state.*/
        u16_t           MTU;        /*!< Maximal datagram size [B] (stream sockets are not limited).*/
        u64_t           tx_bytes;   /*!< Number of transmitted bytes.*/
        u64_t           rx_bytes;   /*!< Number of received bytes.*/
        u64_t           tx_packets; /*!< Number of transmitted packets.*/
        u64_t           rx_packets; /*!< Number of received packets.*/
} NET_UDS_status_t;

/**
 * UDS socket address: path of socket file or abstract name.
 *
 * Path of socket file: socket_bind() creates the file (type S_IFSOCK, mode
 * 0777 & ~umask, error EADDRINUSE when file exists, so server removes old file
 * before bind), socket_connect() and socket_sendto() need write permission of
 * the file. The file is not removed when socket is closed (remove() does it,
 * established connections are not affected). Relative path is resolved by
 * current working directory, address of bound socket is absolute path. Socket
 * files can be created only on file systems with special files (ramfs, e.g.
 * /run), kernel without mkfifo() or fstat() supports only abstract
 * names (ENOTSUP).
 *
 * Abstract name: path[0] is '\0', name follows (NUL terminated). File is not
 * created and permissions are not checked, peer can be checked by
 * socket_get_peer_credentials().
 *
 * Unnamed socket (address of not bound socket): path[0] and path[1] are '\0'.
 */
typedef struct {
        char path[64];
} NET_UDS_sockaddr_t;

/** Credentials of process (peer of connected socket). */
typedef struct {
        pid_t pid;
        uid_t uid;
        gid_t gid;
} NET_credentials_t;

/*==============================================================================
  Exported objects
==============================================================================*/

/*==============================================================================
  Exported functions
==============================================================================*/

/*==============================================================================
  Exported inline functions
==============================================================================*/

//==============================================================================
/**
 * @brief  Function add new network interface.
 *
 * @param  netname      network name
 * @param  family       interface family
 * @param  if_path      interface path
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see ifrm(), ifstatus(), iflist()
 */
//==============================================================================
static inline int ifadd(const char *netname, NET_family_t family, const char *if_path)
{
        int err = _libc_syscall(_LIBC_SYS_NETADD, netname, &family, if_path);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function remove network interface.
 *
 * @param  netname      network name
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see ifrm(), ifstatus(), iflist()
 */
//==============================================================================
static inline int ifrm(const char *netname)
{
        int err = _libc_syscall(_LIBC_SYS_NETRM, netname);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function list all networks.
 *
 * @param  netname      network name
 * @param  netname_len  network name buffer length
 *
 * @return On success number of network is returned, otherwise -1 and @ref errno
 *         value is set appropriately.
 *
 * @see ifadd(), ifrm()
 */
//==============================================================================
static inline int iflist(char *netname[], size_t netname_len)
{
        size_t count;
        int    err = _libc_syscall(_LIBC_SYS_NETIFLIST, netname, &netname_len, &count);
        return err ? -1 : (int)count;
}

//==============================================================================
/**
 * @brief  Function set up selected network interface.
 *
 * @param  netname      network name
 * @param  config       configuration for specified interface
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see ifdown(), ifstatus()
 */
//==============================================================================
static inline int ifup(const char *netname, const NET_generic_config_t *config, size_t config_size)
{
        int err = _libc_syscall(_LIBC_SYS_NETIFUP, netname, config, &config_size);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function set down selected network interface.
 *
 * @param  netname      network name
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see ifup(), ifstatus()
 */
//==============================================================================
static inline int ifdown(const char *netname)
{
        int err = _libc_syscall(_LIBC_SYS_NETIFDOWN, netname);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Function get status of selected interface.
 *
 * @param  netname      network name
 * @param  family       interface family
 * @param  status       status of selected interface
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see ifup(), ifdown()
 */
//==============================================================================
static inline int ifstatus(const char *netname, NET_family_t *family, NET_generic_status_t *status,
        size_t status_size)
{
        int err = _libc_syscall(_LIBC_SYS_NETIFSTATUS, netname, family, status, &status_size);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  Create new socket descriptor.
 *
 * @param  netname      network name
 * @param  protocol     protocol
 *
 * @return On success descriptor is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_open()
 */
//==============================================================================
static inline int socket(const char *netname, NET_socket_type_t type, u8_t protocol)
{
        int fd;
        int err = _libc_syscall(_LIBC_SYS_NETSOCKETCREATE, &fd, netname, &type, &protocol);
        return err ? -1 : fd;
}

//==============================================================================
/**
 * @brief Creates an endpoint for communication and returns a socket.
 *
 * @param netname       Network name.
 * @param type          Socket type.
 * @param protocol      The protocol name.
 *
 * @return On error @b NULL is returned and @ref errno value is set appropriately,
 *         otherwise new socket pointer.
 *
 * @see socket_close()
 */
//==============================================================================
extern SOCKET *socket_open(const char *netname, NET_socket_type_t type, u8_t protocol);

//==============================================================================
/**
 * @brief Creates an endpoint for communication and returns a socket according
 *        to given descriptor.
 *
 * @param fd    socket descriptor
 *
 * @return On error @b NULL is returned and @ref errno value is set appropriately,
 *         otherwise new socket pointer.
 *
 * @see socket_close(), socket_open(), socket()
 */
//==============================================================================
extern SOCKET *socket_fdopen(int fd);

//==============================================================================
/**
 * @brief Return socket descriptor from SOCKET object.
 *
 * @param socket        socket object
 *
 * @return On error @b -1 is returned and @ref errno value is set appropriately,
 *         otherwise socket descriptor.
 *
 * @see socket_close(), socket_open(), socket()
 */
//==============================================================================
extern int socket_fileno(SOCKET *socket);

//==============================================================================
/**
 * @brief  The function close socket in both directions.
 *
 * @param  socket       The socket to close.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_shutdown(), socket_open()
 */
//==============================================================================
extern int socket_close(SOCKET *socket);

//==============================================================================
/**
 * @brief Assigns an address to the socket. When a socket is created with
 *        socket_open(), it exists in an address family space but has no address
 *        assigned. socket_bind() requests that the address pointed to by sockAddr be
 *        assigned to the socket. Clients do not normally require that an address
 *        be assigned to a socket. However, servers usually require that the
 *        socket be bound to a well known address.
 *
 * @param socket                The socket
 * @param sockAddr              The pointer to the structure containing
 *                              the address to assign.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 */
//==============================================================================
extern int socket_bind(SOCKET *socket, const NET_generic_sockaddr_t *sockaddr, size_t sockaddr_size);

//==============================================================================
/**
 * @brief The function connect the socket to a specific remote IP address.
 *
 * @param socket        The socket
 * @param sockAddr      The pointer to the structure containing address
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_disconnect()
 */
//==============================================================================
extern int socket_connect(SOCKET *socket, const NET_generic_sockaddr_t *sockaddr, size_t sockaddr_size);

//==============================================================================
/**
 * @brief The function disconnect the socket from current connection.
 *
 * @param socket        The socket
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_connect()
 */
//==============================================================================
extern int socket_disconnect(SOCKET *socket);

//==============================================================================
/**
 * @brief The function set a connection into listen mode.
 *
 * @param socket        The socket
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_accept(), socket_bind()
 */
//==============================================================================
extern int socket_listen(SOCKET *socket);

//==============================================================================
/**
 * @brief The function accept a new connection and create new socket.
 *
 * @param socket        The listen connection
 * @param new_socket    The new connection
 *
 * @return On error -1 is returned end @ref errno value is set appropriately,
 *         otherwise 0 and new socket is set.
 *
 * @see socket_listen(), socket_bind()
 */
//==============================================================================
extern int socket_accept(SOCKET *socket, SOCKET **new_socket);

//==============================================================================
/**
 * @brief  The function is used to receive messages from socket. socket_recv()
 *         may be used only on a connected socket.
 *
 * @param  socket       The socket from which to receive the data.
 * @param  buf          The buffer into which the received data is put.
 * @param  len          The buffer length.
 * @param  flags        Flags parameters that can be OR'ed together.
 *
 * @return Number of bytes actually received from the socket, or -1 on error and
 *         @ref errno value is set appropriately.
 *
 * @see socket_connect(), socket_accept(), socket_recvfrom(), socket_read()
 */
//==============================================================================
extern int socket_recv(SOCKET *socket, void *buf, size_t len, NET_flags_t flags);

//==============================================================================
/**
 * @brief  The function is used to receive messages from socket. socket_read()
 *         may be used only on a connected socket.
 *         The socket_read() is equivalent to socket_recv() with flags
 *         set to @ref NET_FLAGS__NONE.
 *
 * @param  socket       The socket from which to receive the data.
 * @param  buf          The buffer into which the received data is put.
 * @param  len          The buffer length.
 *
 * @return Number of bytes actually received from the socket, or -1 on error and
 *         @ref errno value is set appropriately.
 *
 * @see socket_connect(), socket_accept(), socket_recv(), socket_recvfrom()
 */
//==============================================================================
static inline int socket_read(SOCKET *socket, void *buf, size_t len)
{
        return socket_recv(socket, buf, len, NET_FLAGS__NONE);
}

//==============================================================================
/**
 * @brief  The function is used to receive messages from another socket.
 *         socket_recvfrom() may be used to receive data on a socket whether it is in
 *         a connected state or not but not on a TCP socket.
 *
 * @param  socket           The socket descriptor from which to receive the data.
 * @param  buf              The buffer into which the received data is put.
 * @param  len              The buffer length.
 * @param  flags            Flags parameters that can be OR'ed together.
 * @param  from_sockaddr    The socket address from which to receive the data.
 *
 * @return Number of bytes actually received from the socket, or -1 on error and
 *         @ref errno value is set appropriately.
 *
 * @see socket_connect(), socket_accept(), socket_recv(), socket_read()
 */
//==============================================================================
extern int socket_recvfrom(SOCKET *socket, void *buf, size_t len, NET_flags_t flags,
        const NET_generic_sockaddr_t *from_sockaddr, size_t from_sockaddr_size);

//==============================================================================
/**
 * @brief  The function is used to transmit a message to another transport
 *         end-point. socket_send() may be used only when the socket is in
 *         a connected state.
 *
 * @param  socket       The socket to use to send the data.
 * @param  buf          A pointer to the buffer to send.
 * @param  len          The length of the buffer to send.
 * @param  flags        Flags parameters that can be OR'ed together.
 *
 * @return Number of bytes actually sent on the socket, or -1 on error and
 *         @ref errno value is set appropriately.
 *
 * @see socket_connect(), socket_sendto(), socket_write()
 */
//==============================================================================
extern int socket_send(SOCKET *socket, const void *buf, size_t len, NET_flags_t flags);

//==============================================================================
/**
 * @brief  The function is used to transmit a message to another transport
 *         end-point. socket_write() may be used only when the socket is in a connected
 *         state. The socket_write() is equivalent to socket_send() with flags
 *         set to @ref NET_FLAGS__NONE.
 *
 * @param  socket       The socket to use to send the data.
 * @param  buf          A pointer to the buffer to send.
 * @param  len          The length of the buffer to send.
 *
 * @return Number of bytes actually sent on the socket, or -1 on error and
 *         @ref errno value is set appropriately.
 *
 * @see socket_connect(), socket_send(), socket_write(), socket_sendto()
 */
//==============================================================================
static inline int socket_write(SOCKET *socket, const void *buf, size_t len)
{
        return socket_send(socket, buf, len, NET_FLAGS__COPY);
}

//==============================================================================
/**
 * @brief  The function is used to transmit a message to another transport
 *         end-point. socket_sendto() may be used any time the socket is in the
 *         unconnected state, and never for TCP sockets.
 *
 * @param  socket       The socket to use to send the data.
 * @param  buf          A pointer to the buffer to send.
 * @param  len          The length of the buffer to send.
 * @param  flags        Flags parameters that can be OR'ed together.
 * @param  to_sockaddr  The address to send the data to.
 *
 * @return Number of bytes actually sent on the socket, or -1 on error and
 *         @ref errno value is set appropriately.
 *
 * @see socket_connect(), socket_send(), socket_write()
 */
//==============================================================================
extern int socket_sendto(SOCKET *socket, const void *buf, size_t len, NET_flags_t flags,
        const NET_generic_sockaddr_t *to_sockaddr, size_t to_sockaddr_size);

//==============================================================================
/**
 * @brief  The function shutdown selected communication direction.
 *
 * @param  socket       The socket to shutdown.
 * @param  how          The flags of direction to shutdown.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_close()
 */
//==============================================================================
extern int socket_shutdown(SOCKET *socket, NET_shut_t how);

//==============================================================================
/**
 * @brief  The function gets connection address of socket.
 *
 * @param  socket       The socket.
 * @param  addr         Obtained remote address.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_connect(), socket_bind()
 */
//==============================================================================
extern int socket_get_address(SOCKET *socket, NET_generic_sockaddr_t *addr, size_t addr_size);

//==============================================================================
/**
 * @brief  The function gets credentials of peer of connected socket (UDS):
 *         process that called socket_connect() (client) or socket_listen()
 *         (server).
 *
 * @param  socket       The socket.
 * @param  cred         Obtained credentials.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately (ENOTCONN: socket is not connected, ENOTSUP: other
 *         network family).
 *
 * @see socket_connect(), socket_accept()
 */
//==============================================================================
extern int socket_get_peer_credentials(SOCKET *socket, NET_credentials_t *cred);

//==============================================================================
/**
 * @brief  The function gets host address by its name.
 *
 * @param  netname      Network name.
 * @param  name         Host name.
 * @param  sock_addr    Obtained host address.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 */
//==============================================================================
static inline int get_host_by_name(const char *netname, const char *name, NET_generic_sockaddr_t *sock_addr,
        size_t sock_addr_size)
{
        int err = _libc_syscall(_LIBC_SYS_NETGETHOSTBYNAME, netname, name, sock_addr, &sock_addr_size);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  The function converts host byte order to network.
 *
 * @param  family       Network family.
 * @param  value        Value to convert.
 *
 * @return Converted value.
 *
 * @see hton_u32(), hton_u64()
 */
//==============================================================================
static inline uint16_t hton_u16(NET_family_t family, uint16_t value)
{
        uint16_t out;
        int      err = _libc_syscall(_LIBC_SYS_NETHTON16, &family, &value, &out);
        return err ? value : out;
}

//==============================================================================
/**
 * @brief  The function converts host byte order to network.
 *
 * @param  family       Network family.
 * @param  value        Value to convert.
 *
 * @return Converted value.
 *
 * @see hton_u16(), hton_u64()
 */
//==============================================================================
static inline uint32_t hton_u32(NET_family_t family, uint32_t value)
{
        uint32_t out;
        int      err = _libc_syscall(_LIBC_SYS_NETHTON32, &family, &value, &out);
        return err ? value : out;
}

//==============================================================================
/**
 * @brief  The function converts host byte order to network.
 *
 * @param  family       Network family.
 * @param  value        Value to convert.
 *
 * @return Converted value.
 *
 * @see hton_u16(), hton_u32()
 */
//==============================================================================
static inline uint64_t hton_u64(NET_family_t family, uint64_t value)
{
        uint64_t out;
        int      err = _libc_syscall(_LIBC_SYS_NETHTON64, &family, &value, &out);
        return err ? value : out;
}

//==============================================================================
/**
 * @brief  The function converts network byte order to host.
 *
 * @param  family       Network family.
 * @param  value        Value to convert.
 *
 * @return Converted value.
 *
 * @see ntoh_u32(), ntoh_u64()
 */
//==============================================================================
static inline uint16_t ntoh_u16(NET_family_t family, uint16_t value)
{
        return hton_u16(family, value);
}

//==============================================================================
/**
 * @brief  The function converts network byte order to host.
 *
 * @param  family       Network family.
 * @param  value        Value to convert.
 *
 * @return Converted value.
 *
 * @see ntoh_u16(), ntoh_u64()
 */
//==============================================================================
static inline uint32_t ntoh_u32(NET_family_t family, uint32_t value)
{
        return hton_u32(family, value);
}

//==============================================================================
/**
 * @brief  The function converts network byte order to host.
 *
 * @param  family       Network family.
 * @param  value        Value to convert.
 *
 * @return Converted value.
 *
 * @see ntoh_u16(), ntoh_u32()
 */
//==============================================================================
static inline uint64_t ntoh_u64(NET_family_t family, uint64_t value)
{
        return hton_u64(family, value);
}

//==============================================================================
/**
 * @brief  The function sets option of socket (POSIX).
 *
 * Levels and names of options are the same as in Linux: SOL_SOCKET
 * (SO_RCVTIMEO, SO_SNDTIMEO, SO_RCVBUF, SO_KEEPALIVE), IPPROTO_IP
 * (IP_ADD_MEMBERSHIP, IP_DROP_MEMBERSHIP), IPPROTO_TCP (TCP_NODELAY,
 * TCP_KEEPIDLE, TCP_KEEPINTVL, TCP_KEEPCNT). Timeouts are struct timeval:
 * 0 is no limit (as POSIX), time shorter than 1 ms is no waiting (dnx).
 *
 * @param  fd           socket descriptor (socket(), socket_fileno())
 * @param  level        option level
 * @param  optname      option name
 * @param  optval       option value
 * @param  optlen       size of value
 *
 * @exception | @ref ENOPROTOOPT        option is not supported by network family
 * @exception | @ref EINVAL
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set.
 *
 * @b Example
 * @code
        // mDNS: datagrams of the group 224.0.0.251:5353 and unicast datagrams
        SOCKET *sock = socket_open("inet", NET_SOCKET_TYPE__DATAGRAM, 0);
        NET_INET_sockaddr_t addr = {.addr = NET_INET_IPv4_ANY, .port = 5353};
        socket_bind(sock, &addr, sizeof(addr));

        struct ip_mreq mreq = {.imr_multiaddr = NET_INET_IPv4(224, 0, 0, 251),
                               .imr_interface = NET_INET_IPv4_ANY};
        setsockopt(socket_fileno(sock), IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq));
   @endcode
 */
//==============================================================================
static inline int setsockopt(int fd, int level, int optname, const void *optval, socklen_t optlen)
{
        size_t len = optlen;
        int err = _libc_syscall(_LIBC_SYS_NETSETOPT, &fd, &level, &optname, optval, &len);
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  The function gets option of socket (POSIX).
 *
 * @param  fd           socket descriptor
 * @param  level        option level
 * @param  optname      option name (also SO_TYPE, SO_ERROR)
 * @param  optval       option value (destination)
 * @param  optlen       [in] size of buffer, [out] size of value
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set.
 */
//==============================================================================
static inline int getsockopt(int fd, int level, int optname, void *optval, socklen_t *optlen)
{
        if (!optlen) {
                errno = EINVAL;
                return -1;
        }

        size_t len = *optlen;
        int err = _libc_syscall(_LIBC_SYS_NETGETOPT, &fd, &level, &optname, optval, &len);
        *optlen = len;
        return err ? -1 : 0;
}

//==============================================================================
/**
 * @brief  The function sets option of socket (see setsockopt()).
 *
 * @param  socket       socket
 * @param  level        option level
 * @param  optname      option name
 * @param  optval       option value
 * @param  optlen       size of value
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set.
 */
//==============================================================================
static inline int socket_setopt(SOCKET *socket, int level, int optname, const void *optval, socklen_t optlen)
{
        return setsockopt(socket_fileno(socket), level, optname, optval, optlen);
}

//==============================================================================
/**
 * @brief  The function gets option of socket (see getsockopt()).
 *
 * @param  socket       socket
 * @param  level        option level
 * @param  optname      option name
 * @param  optval       option value (destination)
 * @param  optlen       [in] size of buffer, [out] size of value
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set.
 */
//==============================================================================
static inline int socket_getopt(SOCKET *socket, int level, int optname, void *optval, socklen_t *optlen)
{
        return getsockopt(socket_fileno(socket), level, optname, optval, optlen);
}

//==============================================================================
/**
 * @brief  The function sets receive timeout (option SO_RCVTIMEO).
 *
 * @param  socket       The socket to set timeout.
 * @param  timeout      The timeout in milliseconds, 0: no waiting.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_set_send_timeout()
 */
//==============================================================================
static inline int socket_set_recv_timeout(SOCKET *socket, uint32_t timeout)
{
        struct timeval tv = {.tv_sec = timeout / 1000, .tv_usec = timeout ? (timeout % 1000) * 1000 : 1};
        return socket_setopt(socket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
}

//==============================================================================
/**
 * @brief  The function sets send timeout (option SO_SNDTIMEO).
 *
 * @param  socket       The socket to set timeout.
 * @param  timeout      The timeout in milliseconds, 0: no waiting.
 *
 * @return On success 0 is returned, otherwise -1 and @ref errno value is set
 *         appropriately.
 *
 * @see socket_set_recv_timeout()
 */
//==============================================================================
static inline int socket_set_send_timeout(SOCKET *socket, uint32_t timeout)
{
        struct timeval tv = {.tv_sec = timeout / 1000, .tv_usec = timeout ? (timeout % 1000) * 1000 : 1};
        return socket_setopt(socket, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

#ifdef __cplusplus
}
#endif

#endif /* _DNX_NET_H_ */

/**@}*/
/*==============================================================================
  End of file
==============================================================================*/
