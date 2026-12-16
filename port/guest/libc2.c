// More of the guest's C library: what only the game's code calls (Wi-Fi string parsing, square roots).
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

#include "string.h"
#include "stdlib.h"

float sqrtf(float x) { return __builtin_sqrtf(x); }
double sqrt(double x) { return __builtin_sqrt(x); }

char *strstr(const char *h, const char *n) {
    size_t ln = strlen(n);
    if (!ln) return (char *) h;
    for (; *h; h++) {
        if (*h == *n && !strncmp(h, n, ln)) return (char *) h;
    }
    return NULL;
}

double atof(const char *s) {
    while (*s == ' ') s++;
    bool neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    double v = 0, scale = 1;
    while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0');
    if (*s == '.') {
        s++;
        while (*s >= '0' && *s <= '9') {
            scale /= 10;
            v += (*s++ - '0') * scale;
        }
    }
    return neg ? -v : v;
}

// %d %i %u %x %s %c with widths, enough for the Wi-Fi code's protocol parsing.
int sscanf(const char *str, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int count = 0;
    while (*fmt) {
        if (*fmt == ' ') {
            while (*str == ' ' || *str == '\t' || *str == '\n') str++;
            fmt++;
            continue;
        }
        if (*fmt != '%') {
            if (*str != *fmt) break;
            str++, fmt++;
            continue;
        }
        fmt++;
        int width = 0;
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l' || *fmt == 'h') fmt++;
        char conv = *fmt++;
        if (conv != 'c') {
            while (*str == ' ') str++;
        }
        if (!*str) break;
        if (conv == 'x' || conv == 'X') {
            // QR2 uses adjacent %08X%04X fields for the public IP and port.
            const char *start = str;
            if ((!width || width > 2) && str[0] == '0' && (str[1] == 'x' || str[1] == 'X')) str += 2;
            const char *digits = str;
            unsigned value = 0;
            while (!width || str - start < width) {
                char c = *str;
                unsigned d;
                if (c >= '0' && c <= '9') d = c - '0';
                else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
                else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
                else break;
                value = value * 16 + d;
                str++;
            }
            if (str == digits) break;
            *va_arg(ap, unsigned *) = value;
            count++;
        } else if (conv == 'd' || conv == 'i' || conv == 'u') {
            char *end;
            long v = strtol(str, &end, conv == 'i' ? 0 : 10);
            if (end == str) break;
            str = end;
            *va_arg(ap, int *) = (int) v;
            count++;
        } else if (conv == 's') {
            char *out = va_arg(ap, char *);
            int n = 0;
            while (*str && *str != ' ' && (!width || n < width)) out[n++] = *str++;
            out[n] = 0;
            count++;
        } else if (conv == 'c') {
            *va_arg(ap, char *) = *str++;
            count++;
        } else {
            break;
        }
    }
    va_end(ap);
    return count;
}
