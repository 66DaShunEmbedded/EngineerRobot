#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

#include "WString.h"

class __FlashStringHelper;

#define DEC 10
#define HEX 16
#define OCT 8
#define BIN 2

// Minimal Arduino Print: text and integer output on top of write(uint8_t)
class Print
{
   public:
    virtual size_t write(uint8_t c) = 0;
    virtual size_t write(const uint8_t *buffer, size_t size)
    {
        size_t n = 0;
        while (size-- > 0U)
            n += write(*buffer++);
        return n;
    }
    size_t write(const char *str)
    {
        return (str == nullptr) ? 0U : write(reinterpret_cast<const uint8_t *>(str), strlen(str));
    }

    size_t print(const char *str) { return write(str); }
    size_t print(const __FlashStringHelper *str) { return write(reinterpret_cast<const char *>(str)); }
    size_t print(const String &str) { return write(str.c_str()); }
    size_t print(char c) { return write(static_cast<uint8_t>(c)); }
    size_t print(long n, int base = DEC)
    {
        if (base == DEC && n < 0)
            return write(static_cast<uint8_t>('-')) + PrintNumber(static_cast<unsigned long>(-n), DEC);
        return PrintNumber(static_cast<unsigned long>(n), base);
    }
    size_t print(int n, int base = DEC) { return print(static_cast<long>(n), base); }
    size_t print(unsigned long n, int base = DEC) { return PrintNumber(n, base); }
    size_t print(unsigned int n, int base = DEC) { return PrintNumber(n, base); }

    size_t println() { return write(static_cast<uint8_t>('\n')); }
    template <typename T>
    size_t println(const T &value)
    {
        return print(value) + println();
    }

   protected:
    ~Print() = default;  // non-virtual: never deleted through Print, keeps operator delete / free out

   private:
    size_t PrintNumber(unsigned long n, int base)
    {
        if (base < 2)
            base = DEC;
        char buf[8 * sizeof(long) + 1];
        char *p = &buf[sizeof(buf) - 1];
        *p      = '\0';
        do
        {
            const unsigned long digit = n % static_cast<unsigned long>(base);
            n /= static_cast<unsigned long>(base);
            *--p = static_cast<char>(digit < 10U ? '0' + digit : 'A' + digit - 10U);
        } while (n != 0U);
        return write(p);
    }
};
