/*****************************************************************************\
|   === iconv.c : 2026 ===                                                    |
|                                                                             |
|    Implementation of iconv functions from libC                   .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#include <profan.h>
#include <iconv.h>
#include <stdio.h>
#include <string.h>

iconv_t iconv_open(const char *tocode, const char *fromcode) {
    return (iconv_t) 1;
}

size_t iconv(iconv_t cd, char **inbuf, size_t *inbytesleft, char **outbuf, size_t *outbytesleft) {
    // pathtrough implementation that just copies the input to the output, ignoring encoding
    if (inbuf && *inbuf && inbytesleft && *inbytesleft && outbuf && *outbuf && outbytesleft && *outbytesleft) {
        size_t to_copy = *inbytesleft < *outbytesleft ? *inbytesleft : *outbytesleft;
        memcpy(*outbuf, *inbuf, to_copy);
        *inbuf += to_copy;
        *outbuf += to_copy;
        *inbytesleft -= to_copy;
        *outbytesleft -= to_copy;
        return to_copy;
    }
    return 0;
}

int iconv_close(iconv_t cd) {
    return 0;
}
