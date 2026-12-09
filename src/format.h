// Formato de tamaños, números y fechas al estilo español (412,3 GB; 1.204.331; 09/12/2026).
#pragma once
#include <cstdint>
#include <string>

std::wstring FmtSize(uint64_t bytes);
std::wstring FmtNum(uint64_t n);
std::wstring FmtPct(double fraction);      // 0.423 -> "42,3 %"
std::wstring FmtDate(uint64_t filetime);   // "" si es 0
std::wstring FmtSecs(double s);            // "2,8 s"
