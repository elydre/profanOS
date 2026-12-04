/*****************************************************************************\
|   === mouse.h : 2025 ===                                                    |
|                                                                             |
|    Mouse module driver header (rewrite pending)                  .pi0iq.    |
|                                                                 d"  . `'b   |
|    This file is part of profanOS and is released under          q. /|\  "   |
|    the terms of the GNU General Public License                   `// \\     |
|                                                                  //   \\    |
|   === elydre : https://github.com/elydre/profanOS ===         #######  \\   |
\*****************************************************************************/

#ifndef _PROFAN_MOUSE_H
#define _PROFAN_MOUSE_H

// #define mouse_get_x() 0
// #define mouse_get_y() 0
// 
// #define mouse_get_button(button) 0
// 
// #define mouse_set_x(x)
// #define mouse_set_y(y)
// 
// #define mouse_reset()

int mouse_call(int thing, int val);

#define mouse_get_x() mouse_call(0, 0)
#define mouse_get_y() mouse_call(1, 0)

#define mouse_get_button(button) mouse_call(2, button)

#define mouse_set_x(x) mouse_call(3, x)
#define mouse_set_y(y) mouse_call(4, y)

#define mouse_reset() mouse_call(5, 0)

#undef  _pscall
#define _pscall(module, id, ...) \
    profan_syscall(((module << 24) | id), __VA_ARGS__)

#define mouse_call(a, b)  ((int) _pscall(11, 0, a, b))

#endif
