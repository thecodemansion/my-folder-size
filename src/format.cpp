#include "format.h"
#include <windows.h>
#include <cstdio>

static std::wstring Dec1(double v) {
    wchar_t b[64];
    swprintf_s(b, L"%.1f", v);
    for (wchar_t* p = b; *p; ++p)
        if (*p == L'.') *p = L',';
    return b;
}

std::wstring FmtNum(uint64_t n) {
    wchar_t d[32];
    swprintf_s(d, L"%llu", (unsigned long long)n);
    std::wstring s = d, out;
    int len = (int)s.size();
    for (int i = 0; i < len; ++i) {
        out += s[i];
        int rest = len - 1 - i;
        if (rest > 0 && rest % 3 == 0) out += L'.';
    }
    return out;
}

std::wstring FmtSize(uint64_t b) {
    const double KB = 1024.0, MB = KB * 1024, GB = MB * 1024, TB = GB * 1024;
    double v = (double)b;
    if (b == 0) return L"0 bytes";
    if (v >= TB * 0.9995) return Dec1(v / TB) + L" TB";
    if (v >= GB * 0.9995) return Dec1(v / GB) + L" GB";
    if (v >= MB * 0.9995) { double x = v / MB; return (x < 100 ? Dec1(x) : FmtNum((uint64_t)(x + 0.5))) + L" MB"; }
    if (v >= KB) { double x = v / KB; return (x < 100 ? Dec1(x) : FmtNum((uint64_t)(x + 0.5))) + L" KB"; }
    return FmtNum(b) + L" bytes";
}

std::wstring FmtPct(double f) {
    if (f < 0) f = 0;
    return Dec1(f * 100.0) + L" %";
}

std::wstring FmtDate(uint64_t ft) {
    if (!ft) return L"";
    FILETIME f, l;
    f.dwLowDateTime = (DWORD)ft;
    f.dwHighDateTime = (DWORD)(ft >> 32);
    SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(&f, &l) || !FileTimeToSystemTime(&l, &st)) return L"";
    wchar_t b[32];
    swprintf_s(b, L"%02u/%02u/%04u", st.wDay, st.wMonth, st.wYear);
    return b;
}

std::wstring FmtSecs(double s) {
    if (s > 0 && s < 0.095) {
        // por debajo de una décima: en milisegundos
        return std::to_wstring((int)(s * 1000 + 0.5)) + L" ms";
    }
    return Dec1(s) + L" s";
}
