/*****************************************************************************\
|   === sendto.c : 2026 ===                                                   |
|                                                                             |
|    Unix socket implementation as kernel module                   .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <modules/socket.h>
#include <errno.h>

ssize_t socket_sendto(sendto_arg_t *args) {
    socket_t *sock = socket_find_fd(args->sockfd);
    if (!sock)
        return -ENOTSOCK;

    protocol_t *prot = socket_find_protocol(sock->type);
    if (!prot || !prot->sendto)
        return -EINVAL;

     return prot->sendto(sock, args->buf, args->len,
                args->flags, args->dest_addr, args->addrlen);
}
