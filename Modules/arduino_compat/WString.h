#pragma once

#include <cstring>

// Minimal Arduino String: non-owning wrapper around a C string, no heap
class String
{
   public:
    String(const char *str = "") : s(str != nullptr ? str : "") {}
    unsigned int length() const { return static_cast<unsigned int>(strlen(s)); }
    const char *c_str() const { return s; }

   private:
    const char *s;
};
