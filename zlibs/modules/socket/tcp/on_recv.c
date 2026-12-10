/*****************************************************************************\
|   === on_recv.c : 2026 ===                                                  |
|                                                                             |
|    Unix socket implementation as kernel module                   .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/


#include <minilib.h>

#include "tcp.h"
#include "utils.h"


void socket_on_recv_tcp(uint32_t src_ip, uint32_t dest_ip, uint8_t *data, int data_len) {
    tcp_packet_t packet;

    if (data_len < 20)
        return;

    int header_len = (data[12] >> 4) * 4;
    if (header_len < 20 || header_len > data_len)
        return;

    if (tcp_checksum(data, data_len, src_ip, dest_ip) != 0)
        return;

    packet.ip_src = src_ip;
    packet.ip_dest = dest_ip;

    packet.port_src  = data[0] << 8;
    packet.port_src |= data[1];
    packet.port_src = htons(packet.port_src);

    packet.port_dest  = data[2] << 8;
    packet.port_dest |= data[3];
    packet.port_dest = htons(packet.port_dest);

    packet.seq  = (uint32_t)data[4] << 24;
    packet.seq |= (uint32_t)data[5] << 16;
    packet.seq |= (uint32_t)data[6] << 8;
    packet.seq |= (uint32_t)data[7];

    packet.ack  = (uint32_t)data[8] << 24;
    packet.ack |= (uint32_t)data[9] << 16;
    packet.ack |= (uint32_t)data[10] << 8;
    packet.ack |= (uint32_t)data[11];

    packet.data_offset = data[12] >> 4;

    packet.flags = data[13];

    packet.window  = data[14] << 8;
    packet.window |= data[15];

    packet.checksum  = data[16] << 8;
    packet.checksum |= data[17];

    packet.urgent_ptr  = data[18] << 8;
    packet.urgent_ptr |= data[19];

    packet.option = header_len > 20 ? &data[20] : NULL;
    packet.data_len = data_len - header_len;
    packet.data = packet.data_len > 0 ? &data[header_len] : NULL;

    tcp_t *server_sock = NULL;
    tcp_t *client_sock = NULL;

    for (int i = 0; i < sockets_len; i++) {
        if (sockets[i].type != SOCKET_TCP)
            continue;
        tcp_t *sock = sockets[i].data;

        if (sock->local_port != packet.port_dest)
            continue;

        if (sock->local_ip != 0 && sock->local_ip != packet.ip_dest)
            continue;

        if (sock->remote_ip != 0 && sock->remote_ip != packet.ip_src)
            continue;

        if (sock->remote_port == 0)
            server_sock = sock; // server

        if (sock->remote_port == packet.port_src)
            client_sock = sock; // client

    }

    if (client_sock)
        tcp_on_packet_recv(client_sock, &packet);
    else if (server_sock)
        tcp_on_packet_recv(server_sock, &packet);
    else {
        tcp_t tmp;
        tmp.local_ip = packet.ip_dest;
        tmp.remote_ip = packet.ip_src;
        tmp.local_port = packet.port_dest;
        tmp.remote_port = packet.port_src;
        tmp.current_seq = packet.ack;
        tmp.current_ack = packet.seq + packet.data_len;
        tmp.recv_len = 0;
        tmp.recv_max = 0;
        tmp.recv = NULL;
        tcp_send_reset(&tmp);
    }
}
