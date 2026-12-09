// Versiones y actualizaciones desde las versiones publicadas en GitHub.
// A GitHub solo se le manda la petición de la última versión, con «MyFolderSize/<versión>» como agente.
#include "update.h"
#include "version.h"
#include <bcrypt.h>
#include <winhttp.h>
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {

const wchar_t* kRegKey = L"Software\\MyFolderSize";
const wchar_t* kAgent = L"MyFolderSize/" MFS_VERSION_W;

// ---------- texto ----------

std::wstring Wide(const std::string& s) {
    if (s.empty()) return L"";
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

void PutUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) out += (char)(0xC0 | (cp >> 6)), out += (char)(0x80 | (cp & 0x3F));
    else if (cp < 0x10000)
        out += (char)(0xE0 | (cp >> 12)), out += (char)(0x80 | ((cp >> 6) & 0x3F)), out += (char)(0x80 | (cp & 0x3F));
    else
        out += (char)(0xF0 | (cp >> 18)), out += (char)(0x80 | ((cp >> 12) & 0x3F)), out += (char)(0x80 | ((cp >> 6) & 0x3F)),
            out += (char)(0x80 | (cp & 0x3F));
}

// ---------- JSON mínimo: lo justo para leer la respuesta de GitHub ----------

struct JVal {
    enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
    std::string s;
    double n = 0;
    bool b = false;
    std::vector<JVal> a;
    std::vector<std::pair<std::string, JVal>> o;
    const JVal* Get(const char* k) const {
        for (const auto& [key, val] : o)
            if (key == k) return &val;
        return nullptr;
    }
    std::wstring Text(const char* k) const {
        const JVal* v = Get(k);
        return v && v->t == JVal::Str ? Wide(v->s) : L"";
    }
    double Number(const char* k) const {
        const JVal* v = Get(k);
        return v && v->t == JVal::Num ? v->n : 0;
    }
};

struct JParser {
    const char* p;
    const char* e;
    int depth = 0;
    bool ok = true;

    void Ws() {
        while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p;
    }
    bool Lit(const char* w) {
        const size_t n = strlen(w);
        if ((size_t)(e - p) < n || memcmp(p, w, n) != 0) return ok = false;
        p += n;
        return true;
    }
    unsigned Hex4() {
        if (e - p < 4) return ok = false, 0;
        unsigned v = 0;
        for (int i = 0; i < 4; ++i, ++p) {
            const char c = *p;
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else if (c >= 'A' && c <= 'F') v |= c - 'A' + 10;
            else return ok = false, 0;
        }
        return v;
    }
    std::string String() {
        std::string out;
        ++p;  // comilla
        while (p < e && *p != '"') {
            if (*p != '\\') {
                out += *p++;
                continue;
            }
            if (++p >= e) break;
            const char c = *p++;
            switch (c) {
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'u': {
                    uint32_t cp = Hex4();
                    if (cp >= 0xD800 && cp <= 0xDBFF && e - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        const uint32_t lo = Hex4();
                        if (lo >= 0xDC00 && lo <= 0xDFFF) cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    PutUtf8(out, cp);
                    break;
                }
                default: out += c;  // \" \\ \/
            }
        }
        if (p >= e) ok = false;
        else ++p;
        return out;
    }
    JVal Value() {
        JVal v;
        Ws();
        if (p >= e || ++depth > 64) {
            ok = false;
            return v;
        }
        const char c = *p;
        if (c == '{') {
            v.t = JVal::Obj;
            ++p;
            Ws();
            if (p < e && *p == '}') ++p;
            else
                while (ok) {
                    Ws();
                    if (p >= e || *p != '"') {
                        ok = false;
                        break;
                    }
                    std::string k = String();
                    Ws();
                    if (p >= e || *p != ':') {
                        ok = false;
                        break;
                    }
                    ++p;
                    v.o.emplace_back(std::move(k), Value());
                    Ws();
                    if (p < e && *p == ',') ++p;
                    else if (p < e && *p == '}') {
                        ++p;
                        break;
                    } else ok = false;
                }
        } else if (c == '[') {
            v.t = JVal::Arr;
            ++p;
            Ws();
            if (p < e && *p == ']') ++p;
            else
                while (ok) {
                    v.a.push_back(Value());
                    Ws();
                    if (p < e && *p == ',') ++p;
                    else if (p < e && *p == ']') {
                        ++p;
                        break;
                    } else ok = false;
                }
        } else if (c == '"') {
            v.t = JVal::Str;
            v.s = String();
        } else if (c == 't') {
            v.t = JVal::Bool, v.b = true, Lit("true");
        } else if (c == 'f') {
            v.t = JVal::Bool, Lit("false");
        } else if (c == 'n') {
            Lit("null");
        } else {
            v.t = JVal::Num;
            char* end = nullptr;
            std::string num(p, std::min<size_t>(e - p, 40));
            v.n = strtod(num.c_str(), &end);
            if (end == num.c_str()) ok = false;
            p += end - num.c_str();
        }
        --depth;
        return v;
    }
};

// ---------- HTTP ----------

struct HInet {
    HINTERNET h = nullptr;
    HInet(HINTERNET x = nullptr) : h(x) {}
    ~HInet() {
        if (h) WinHttpCloseHandle(h);
    }
    HInet(const HInet&) = delete;
    HInet& operator=(const HInet&) = delete;
};

std::wstring ErrText(DWORD code) {
    switch (code) {
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        case ERROR_WINHTTP_CANNOT_CONNECT: return L"no hay conexión con GitHub";
        case ERROR_WINHTTP_TIMEOUT: return L"GitHub no ha contestado a tiempo";
        case ERROR_WINHTTP_SECURE_FAILURE: return L"la conexión segura con GitHub ha fallado";
        case ERROR_OPERATION_ABORTED: return L"cancelado";
    }
    return L"error " + std::to_wstring(code) + L" de la conexión";
}

// GET de una URL https. Con sink, el cuerpo va a trozos; sin él, a body.
template <class Sink>
bool HttpGet(const std::wstring& url, const wchar_t* headers, DWORD& status, std::wstring& err, Sink&& sink) {
    URL_COMPONENTS uc{sizeof(uc)};
    wchar_t host[256]{}, path[2048]{};
    uc.lpszHostName = host, uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path, uc.dwUrlPathLength = 2048;
    wchar_t extra[2048]{};
    uc.lpszExtraInfo = extra, uc.dwExtraInfoLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) {
        err = L"dirección no válida";
        return false;
    }
    HInet s(WinHttpOpen(kAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!s.h) s.h = WinHttpOpen(kAgent, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s.h) {
        err = ErrText(GetLastError());
        return false;
    }
    WinHttpSetTimeouts(s.h, 10000, 10000, 15000, 30000);
    HInet c(WinHttpConnect(s.h, host, uc.nPort, 0));
    const std::wstring obj = std::wstring(path) + extra;
    HInet r(c.h ? WinHttpOpenRequest(c.h, L"GET", obj.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                     WINHTTP_FLAG_SECURE)
                : nullptr);
    if (!r.h || !WinHttpSendRequest(r.h, headers ? headers : WINHTTP_NO_ADDITIONAL_HEADERS, headers ? (DWORD)-1L : 0,
                                    WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(r.h, nullptr)) {
        err = ErrText(GetLastError());
        return false;
    }
    DWORD len = sizeof(status);
    WinHttpQueryHeaders(r.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &len,
                        WINHTTP_NO_HEADER_INDEX);
    std::vector<char> buf(256 * 1024);
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(r.h, buf.data(), (DWORD)buf.size(), &got)) {
            err = ErrText(GetLastError());
            return false;
        }
        if (!got) break;
        if (!sink(buf.data(), got)) {
            err = L"cancelado";
            return false;
        }
    }
    return true;
}

bool HttpGetText(const std::wstring& url, const wchar_t* headers, std::string& body, DWORD& status, std::wstring& err) {
    body.clear();
    return HttpGet(url, headers, status, err, [&](const char* d, DWORD n) {
        if (body.size() + n > (8u << 20)) return false;  // nada de lo que se lee aquí pasa de unos KB
        body.append(d, n);
        return true;
    });
}

// ---------- huella ----------

std::wstring Sha256Hex(const std::wstring& file) {
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return L"";
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::wstring hex;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
        std::vector<unsigned char> buf(1 << 20);
        DWORD got = 0;
        bool ok = true;
        while (ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) && got)
            if (BCryptHashData(hash, buf.data(), got, 0) != 0) ok = false;
        unsigned char out[32];
        if (ok && BCryptFinishHash(hash, out, 32, 0) == 0) {
            static const wchar_t* dig = L"0123456789abcdef";
            for (unsigned char b : out) hex += dig[b >> 4], hex += dig[b & 15];
        }
    }
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(h);
    return hex;
}

std::wstring Lower(std::wstring s) {
    for (wchar_t& c : s) c = (wchar_t)towlower(c);
    return s;
}

// Los 64 caracteres hexadecimales del principio de un texto («<huella>  MyFolderSize.exe»)
std::wstring HexPrefix(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (iswxdigit(c)) out += (wchar_t)towlower(c);
        else if (!out.empty() || !iswspace(c)) break;
        if (out.size() == 64) break;
    }
    return out.size() == 64 ? out : L"";
}

// ---------- registro ----------

DWORD RegDword(const wchar_t* name, DWORD def) {
    DWORD v = def, sz = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, kRegKey, name, RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : def;
}
void RegSet(const wchar_t* name, DWORD type, const void* data, DWORD size) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    RegSetValueExW(k, name, 0, type, (const BYTE*)data, size);
    RegCloseKey(k);
}

}  // namespace

// ---------- API ----------

std::wstring ExePath() {
    std::wstring p(MAX_PATH, L'\0');
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, p.data(), (DWORD)p.size());
        if (n < p.size()) {
            p.resize(n);
            return p;
        }
        p.resize(p.size() * 2);
    }
}

int CompareVersions(const std::wstring& a, const std::wstring& b) {
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        unsigned long x = 0, y = 0;
        while (i < a.size() && iswdigit(a[i])) x = x * 10 + (a[i++] - L'0');
        while (j < b.size() && iswdigit(b[j])) y = y * 10 + (b[j++] - L'0');
        if (x != y) return x < y ? -1 : 1;
        // una etiqueta como «-beta» va por detrás de la versión sin etiqueta
        const bool ta = i < a.size() && a[i] == L'-', tb = j < b.size() && b[j] == L'-';
        if (ta != tb) return ta ? -1 : 1;
        if (ta) return a.compare(i, std::wstring::npos, b, j, std::wstring::npos) < 0 ? -1 : (a.substr(i) == b.substr(j) ? 0 : 1);
        if (i < a.size()) ++i;
        if (j < b.size()) ++j;
    }
    return 0;
}

ReleaseInfo FetchLatestRelease() {
    ReleaseInfo r;
    std::string body;
    DWORD status = 0;
    const std::wstring url = L"https://api.github.com/repos/" MFS_REPO_W L"/releases/latest";
    if (!HttpGetText(url, L"Accept: application/vnd.github+json\r\nX-GitHub-Api-Version: 2022-11-28\r\n", body, status, r.err))
        return r;
    if (status == 404) {
        r.none = true;
        return r;
    }
    if (status == 403 || status == 429) {
        r.err = L"GitHub pide esperar un rato antes de volver a preguntar";
        return r;
    }
    if (status != 200) {
        r.err = L"GitHub ha contestado con el código " + std::to_wstring(status);
        return r;
    }
    JParser jp{body.data(), body.data() + body.size()};
    const JVal root = jp.Value();
    if (!jp.ok || root.t != JVal::Obj) {
        r.err = L"la respuesta de GitHub no se entiende";
        return r;
    }
    std::wstring tag = root.Text("tag_name");
    if (!tag.empty() && (tag[0] == L'v' || tag[0] == L'V')) tag.erase(0, 1);
    r.version = tag;
    r.notes = root.Text("body");
    r.pageUrl = root.Text("html_url");
    const std::wstring pub = root.Text("published_at");  // 2026-12-15T10:20:30Z
    if (pub.size() >= 10) r.date = pub.substr(8, 2) + L"/" + pub.substr(5, 2) + L"/" + pub.substr(0, 4);
    if (const JVal* assets = root.Get("assets"); assets && assets->t == JVal::Arr) {
        for (const JVal& a : assets->a) {
            const std::wstring name = a.Text("name"), lname = Lower(name);
            if (lname.size() > 4 && lname.ends_with(L".exe") && lname.find(L"myfoldersize") != std::wstring::npos &&
                lname.find(L"mfs") != 0) {
                r.exeName = name;
                r.exeUrl = a.Text("browser_download_url");
                r.size = (uint64_t)a.Number("size");
                const std::wstring dg = a.Text("digest");  // «sha256:…», lo da GitHub para cada fichero
                if (dg.rfind(L"sha256:", 0) == 0) r.sha256 = HexPrefix(dg.substr(7));
            }
        }
        for (const JVal& a : assets->a) {
            const std::wstring lname = Lower(a.Text("name"));
            if (!r.exeName.empty() && lname == Lower(r.exeName) + L".sha256") r.shaUrl = a.Text("browser_download_url");
        }
    }
    if (r.version.empty()) {
        r.err = L"la última versión publicada no tiene número";
        return r;
    }
    r.ok = true;
    return r;
}

void DownloadUpdate(const ReleaseInfo& r, DownloadState& st) {
    auto fail = [&](const std::wstring& e) {
        st.err = e;
        st.phase = st.cancel ? 4 : 3;
    };
    if (r.exeUrl.empty()) return fail(L"La versión publicada no trae el programa (MyFolderSize.exe).");
    std::wstring expect = r.sha256;
    if (expect.empty() && !r.shaUrl.empty()) {
        std::string body;
        DWORD status = 0;
        std::wstring err;
        if (HttpGetText(r.shaUrl, nullptr, body, status, err) && status == 200) expect = HexPrefix(Wide(body));
    }
    if (expect.empty())
        return fail(L"La versión publicada no trae su huella SHA-256, así que no se puede comprobar: no se instala. "
                    L"Puedes descargarla a mano desde GitHub.");

    const std::wstring exe = ExePath();
    st.file = exe + L".new";
    DeleteFileW(st.file.c_str());
    HANDLE f = CreateFileW(st.file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return fail(L"No se puede escribir en la carpeta del programa (" + exe.substr(0, exe.find_last_of(L'\\')) +
                    L"). Abre MyFolderSize como administrador o descarga la versión nueva desde GitHub.");
    st.total = r.size;
    st.done = 0;
    DWORD status = 0;
    std::wstring err;
    bool writeOk = true;
    const bool ok = HttpGet(r.exeUrl, nullptr, status, err, [&](const char* d, DWORD n) {
        if (st.cancel) return false;
        DWORD w = 0;
        if (!WriteFile(f, d, n, &w, nullptr) || w != n) return writeOk = false;
        st.done += n;
        return true;
    });
    CloseHandle(f);
    if (st.cancel) {
        DeleteFileW(st.file.c_str());
        return fail(L"Cancelado.");
    }
    if (!writeOk || !ok || status != 200) {
        DeleteFileW(st.file.c_str());
        if (!writeOk) return fail(L"No se ha podido guardar la descarga: ¿queda sitio en el disco?");
        return fail(L"No se ha podido descargar: " + (ok ? L"GitHub ha contestado con el código " + std::to_wstring(status) : err) + L".");
    }
    st.phase = 1;
    const std::wstring got = Sha256Hex(st.file);
    if (got.empty() || got != Lower(expect)) {
        DeleteFileW(st.file.c_str());
        return fail(L"El fichero descargado no es el publicado (su huella SHA-256 no coincide). No se ha instalado nada.");
    }
    // Un programa de Windows empieza por «MZ»: una página de error nunca pasaría de aquí
    HANDLE h = CreateFileW(st.file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    char mz[2]{};
    DWORD n = 0;
    if (h != INVALID_HANDLE_VALUE) ReadFile(h, mz, 2, &n, nullptr), CloseHandle(h);
    if (n != 2 || mz[0] != 'M' || mz[1] != 'Z') {
        DeleteFileW(st.file.c_str());
        return fail(L"El fichero descargado no es un programa de Windows. No se ha instalado nada.");
    }
    st.phase = 2;
}

bool InstallUpdate(const std::wstring& newFile, std::wstring& err) {
    const std::wstring exe = ExePath(), old = exe + L".old";
    if (GetFileAttributesW(old.c_str()) != INVALID_FILE_ATTRIBUTES && !DeleteFileW(old.c_str())) {
        err = L"Todavía está en uso la versión anterior (" + old + L"). Cierra las otras ventanas de MyFolderSize y vuelve a probar.";
        return false;
    }
    // Un programa en marcha no se puede sobrescribir, pero sí cambiarle el nombre
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        err = L"No se ha podido apartar el programa en marcha (error " + std::to_wstring(GetLastError()) + L").";
        return false;
    }
    if (!MoveFileExW(newFile.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        err = L"No se ha podido poner el programa nuevo en su sitio (error " + std::to_wstring(GetLastError()) + L").";
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        return false;
    }
    return true;
}

bool RelaunchUpdated(const std::wstring& args) {
    const std::wstring exe = ExePath();
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void CleanupOldExe() {
    const std::wstring exe = ExePath();
    DeleteFileW((exe + L".new").c_str());
    const std::wstring old = exe + L".old";
    if (GetFileAttributesW(old.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    // La versión anterior puede tardar un momento en cerrarse del todo
    for (int i = 0; i < 40 && !DeleteFileW(old.c_str()); ++i) Sleep(250);
}

std::wstring NotesToText(const std::wstring& md) {
    std::wstring out;
    size_t pos = 0;
    while (pos <= md.size()) {
        size_t nl = md.find(L'\n', pos);
        if (nl == std::wstring::npos) nl = md.size();
        std::wstring line = md.substr(pos, nl - pos);
        pos = nl + 1;
        while (!line.empty() && (line.back() == L'\r' || line.back() == L' ')) line.pop_back();
        size_t lead = line.find_first_not_of(L' ');
        if (lead == std::wstring::npos) {
            if (!out.empty() && !out.ends_with(L"\n\n")) out += L"\n";
            continue;
        }
        line.erase(0, lead);
        if (line.find_first_not_of(L"-*_ ") == std::wstring::npos) continue;  // raya horizontal
        if (line.size() > 2 && (line[0] == L'_' || line[0] == L'*') && line.back() == line[0] && line[1] != line[0])
            line = line.substr(1, line.size() - 2);  // _cursiva_
        bool bullet = false;
        if (line.rfind(L"- ", 0) == 0 || line.rfind(L"* ", 0) == 0) line.erase(0, 2), bullet = true;
        while (!line.empty() && line[0] == L'#') line.erase(0, 1);
        if (line.size() && line[0] == L' ') line.erase(0, 1);
        // **negrita** y `código` se quedan en texto; [texto](enlace) se queda en «texto»
        std::wstring clean;
        for (size_t i = 0; i < line.size(); ++i) {
            if (line.compare(i, 2, L"**") == 0) {
                ++i;
                continue;
            }
            if (line[i] == L'`') continue;
            if (line[i] == L'[') {
                const size_t close = line.find(L"](", i);
                const size_t end = close == std::wstring::npos ? close : line.find(L')', close);
                if (end != std::wstring::npos) {
                    clean += line.substr(i + 1, close - i - 1);
                    i = end;
                    continue;
                }
            }
            clean += line[i];
        }
        out += (bullet ? L"•  " : L"") + clean + L"\n";
    }
    while (!out.empty() && (out.back() == L'\n' || out.back() == L' ')) out.pop_back();
    return out;
}

std::wstring ChangelogFor(const std::wstring& version) {
    HRSRC rs = FindResourceW(nullptr, L"IDR_CHANGELOG", RT_RCDATA);
    HGLOBAL hg = rs ? LoadResource(nullptr, rs) : nullptr;
    const char* data = hg ? (const char*)LockResource(hg) : nullptr;
    if (!data) return L"";
    const std::wstring all = Wide(std::string(data, SizeofResource(nullptr, rs)));
    const size_t at = all.find(L"## [" + version + L"]");
    if (at == std::wstring::npos) return L"";
    const size_t start = all.find(L'\n', at);
    if (start == std::wstring::npos) return L"";
    size_t end = all.find(L"\n## ", start);
    if (end == std::wstring::npos) end = all.size();
    return NotesToText(all.substr(start + 1, end - start - 1));
}

bool SettingAutoCheck() { return RegDword(L"AutoUpdateCheck", 1) != 0; }
void SetSettingAutoCheck(bool on) {
    const DWORD v = on ? 1 : 0;
    RegSet(L"AutoUpdateCheck", REG_DWORD, &v, sizeof(v));
}

uint64_t SettingLastCheck() {
    uint64_t v = 0;
    DWORD sz = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"LastUpdateCheck", RRF_RT_REG_QWORD, nullptr, &v, &sz) == ERROR_SUCCESS ? v : 0;
}
void SetSettingLastCheck(uint64_t ft) { RegSet(L"LastUpdateCheck", REG_QWORD, &ft, sizeof(ft)); }

std::wstring SettingSkipVersion() {
    wchar_t b[64]{};
    DWORD sz = sizeof(b);
    return RegGetValueW(HKEY_CURRENT_USER, kRegKey, L"SkipVersion", RRF_RT_REG_SZ, nullptr, b, &sz) == ERROR_SUCCESS ? b : L"";
}
void SetSettingSkipVersion(const std::wstring& v) {
    RegSet(L"SkipVersion", REG_SZ, v.c_str(), (DWORD)((v.size() + 1) * sizeof(wchar_t)));
}
