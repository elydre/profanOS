/*****************************************************************************\
|   === in.h : 2026 ===                                                       |
|                                                                             |
|    Implementation of the netinet/in.h header file from libC      .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#ifndef _NETINET_IN_H
#define _NETINET_IN_H

#include <sys/socket.h>

struct in_addr {
    in_addr_t s_addr;
};

struct sockaddr_in {
    sa_family_t sin_family;
    in_port_t sin_port;
    struct in_addr sin_addr;
};

#endif
