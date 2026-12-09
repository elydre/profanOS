/*****************************************************************************\
|   === connect.c : 2026 ===                                                  |
|                                                                             |
|    Unix socket implementation as kernel module                   .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <modules/eth.h>
#include <minilib.h>
#include <errno.h>
#include <kernel/process.h>

#include "tcp.h"

int socket_tcp_connect(socket_t *sock, const struct sockaddr *addr, socklen_t addrlen) {
    if (addrlen != sizeof(struct sockaddr_in))
        return -EINVAL;

    const struct sockaddr_in *addr2 = (void *) addr;

    if (addr2->sin_family != AF_INET)
        return -EINVAL;

    if (addr2->sin_port == 0)
        return -EINVAL;

    tcp_t *data = sock->data;
    if (TCP_GET_INFO(data, TCP_CONNECT_MASK))
        return -EISCONN;

    eth_info_t info;
    eth_get_info(0, &info);

    uint16_t local_port = 0;
    if (TCP_GET_INFO(data, TCP_BIND_MASK) && data->local_ip == 0) {
        local_port = data->local_port;
        TCP_CLEAR_INFO(data, TCP_BIND_MASK);
    }

    if (!TCP_GET_INFO(data, TCP_BIND_MASK)) {
        struct sockaddr_in addr;
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = info.ip;
        addr.sin_port = local_port;

        int err = socket_tcp_bind(sock, (void *)&addr, sizeof(addr));
        if (err)
            return err;
    }

    TCP_SET_INFO(data, TCP_CONNECT_MASK);
    data->remote_port = addr2->sin_port;
    data->remote_ip = addr2->sin_addr.s_addr;
    data->state = TCP_STATE_SYN_SENT;
    data->retries = 0;

    TCP_SET_INFO(data, TCP_WAIT_ACK_MASK);
    tcp_send_syn(data);

    while (data->state == TCP_STATE_SYN_SENT)
        process_sleep(process_get_pid(), 10);

    if (data->state != TCP_STATE_OPEN)
        return -ECONNREFUSED;

    return 0;
}
