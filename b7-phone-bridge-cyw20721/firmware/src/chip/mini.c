/* The few C library functions that the ROM of the chip does not give. Small and without memory allocation. */
#include <stdarg.h>
#include <stddef.h>

static int s_errno;
int *__errno(void) { return &s_errno; }

char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }

int strncmp(const char *a, const char *b, size_t n)
{
    for (; n; a++, b++, n--) if (*a != *b || !*a) return (unsigned char)*a - (unsigned char)*b;
    return 0;
}

int atoi(const char *p)
{
    int v = 0, neg = *p == '-';
    for (p += neg; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0';
    return neg ? -v : v;
}

/* knows only %d, %s, %.Ns, %c and %% */
int snprintf(char *b, size_t size, const char *f, ...)
{
    va_list v;
    size_t n = 0;
#define PUT(c) do { if (n + 1 < size) b[n] = (c); n++; } while (0)
    va_start(v, f);
    for (; *f; f++)
    {
        int max = 0x7FFF;
        if (*f != '%') { PUT(*f); continue; }
        f++;
        if (*f == '.') for (max = 0, f++; *f >= '0' && *f <= '9'; f++) max = max * 10 + *f - '0';
        if (*f == 'd')
        {
            char t[12];
            int k = 0, x = va_arg(v, int);
            unsigned u = x < 0 ? 0u - (unsigned)x : (unsigned)x;
            if (x < 0) PUT('-');
            do t[k++] = '0' + u % 10; while (u /= 10);
            while (k) PUT(t[--k]);
        }
        else if (*f == 's') { const char *s = va_arg(v, const char *); for (; *s && max--; s++) PUT(*s); }
        else if (*f == 'c') PUT((char)va_arg(v, int));
        else PUT('%');
    }
    va_end(v);
    if (size) b[n < size ? n : size - 1] = 0;
    return (int)n;
}
