// Disco de demostración para las capturas de la Microsoft Store (ver demo.h): un C: de 1 TB inventado,
// el de «Ana», que se genera siempre igual a partir de una semilla fija. Nada de aquí lee el disco de verdad.
#include "demo.h"
#if MFS_DEMO
#include <shlwapi.h>
#include <algorithm>
#include <cmath>
#include <unordered_set>

namespace {

constexpr uint64_t KB = 1024, MB = KB * 1024, GB = MB * 1024;
constexpr uint64_t kVolTotal = 1000202273280ull;  // 931,5 GB: un SSD de 1 TB
constexpr uint64_t kHidden = 1503238553ull;        // lo que no sale en el árbol: «Espacio no contabilizado» (1,4 GB)
constexpr uint64_t kNow = (1796731200ull + 11644473600ull) * 10000000ull;  // «hoy»: 8-12-2026 a las 12:00
const std::wstring kUser = L"C:\\Users\\Ana";

uint64_t G(double gb) { return (uint64_t)(gb * GB); }
uint64_t M(double mb) { return (uint64_t)(mb * MB); }

using List = std::vector<const wchar_t*>;

// Cómo se llaman las carpetas y los ficheros de cada tipo de sitio
struct Style {
    List dirs, stems, exts;
    int hexDir = 0, hexFile = 0;  // nombres hexadecimales de esa longitud (cachés)
};

const Style& Prog() {
    static const Style s{
        {L"bin", L"lib", L"plugins", L"resources", L"locales", L"x64", L"runtimes", L"modules", L"Extensions", L"Templates", L"Tools",
         L"Assets", L"data", L"shaders", L"platforms", L"translations", L"imageformats", L"Licenses", L"Help", L"es-ES", L"en-US", L"de-DE",
         L"fr-FR", L"ja-JP", L"zh-CN", L"Common", L"Presets", L"Fonts", L"Scripts", L"Schemas", L"Samples", L"Redist", L"Include", L"Release"},
        {L"Microsoft.VisualStudio.Shell", L"System.Runtime", L"Newtonsoft.Json", L"Microsoft.CodeAnalysis", L"libcef", L"d3dcompiler_47",
         L"msvcp140", L"vcruntime140", L"icudtl", L"resources", L"snapshot_blob", L"Qt6Core", L"Qt6Gui", L"libGLESv2", L"ffmpeg", L"chrome_elf",
         L"node", L"python3", L"tbb12", L"libssl-3-x64", L"libcrypto-3-x64", L"Core", L"Engine", L"Renderer", L"Audio", L"Network", L"Interop",
         L"Utilities", L"Telemetry", L"Updater", L"Launcher", L"Settings", L"Package", L"Shared", L"Common", L"Runtime", L"Host", L"Plugin",
         L"Media", L"UI"},
        {L"dll", L"dll", L"dll", L"dll", L"exe", L"json", L"xml", L"pdb", L"pak", L"dat", L"manifest", L"config", L"png", L"ico", L"lib", L"h",
         L"targets", L"props", L"ttf", L"txt", L"bin", L"cab"}};
    return s;
}

const Style& Js() {
    static const Style s{
        {L"dist", L"lib", L"src", L"cjs", L"esm", L"build", L"types", L"umd", L"locale", L"bin", L"es", L"modules", L"utils", L"helpers",
         L"internal", L"plugins", L"compiled", L"node", L"browser", L"min"},
        {L"index", L"utils", L"helpers", L"core", L"parser", L"runtime", L"types", L"constants", L"main", L"browser", L"server", L"client",
         L"config", L"compat", L"polyfill", L"plugin", L"loader", L"transform", L"traverse", L"generator", L"scope", L"printer", L"tokenizer",
         L"format", L"locale", L"module", L"shared", L"package"},
        {L"js", L"js", L"js", L"js", L"mjs", L"cjs", L"d.ts", L"map", L"json", L"md"}};
    return s;
}

const Style& Unity() {
    static const Style s{
        {L"Scripts", L"Prefabs", L"Scenes", L"Materials", L"Textures", L"Models", L"Animations", L"Music", L"SFX", L"UI", L"Fonts", L"Shaders",
         L"Sprites", L"Tilemaps", L"Levels", L"Characters", L"Enemies", L"Effects", L"Particles", L"Editor"},
        {L"Player", L"Enemy", L"Coin", L"Platform", L"Background", L"Tile", L"Door", L"Key", L"Boss", L"Spike", L"Cloud", L"Tree", L"Rock",
         L"Water", L"Button", L"Panel", L"Menu", L"Level", L"Jump", L"Hit", L"Explosion", L"Dust", L"Sky", L"Mountain", L"Castle", L"Bridge",
         L"Chest", L"Torch", L"Bat", L"Slime"},
        {L"png", L"png", L"psd", L"fbx", L"wav", L"ogg", L"cs", L"meta", L"meta", L"meta", L"prefab", L"unity", L"mat", L"anim", L"controller",
         L"asset", L"shader", L"tga"}};
    return s;
}

const Style& UnityPkg() {
    static const Style s{
        {L"Runtime", L"Editor", L"Tests", L"Documentation~", L"Shaders", L"ShaderLibrary", L"Textures", L"Samples~", L"Plugins", L"Scripts",
         L"Utilities", L"Data", L"Resources", L"Lighting", L"Materials", L"Passes", L"Overrides"},
        {L"Renderer", L"Volume", L"Camera", L"Light", L"Shadow", L"PostProcess", L"Bloom", L"Tonemapping", L"Input", L"Action", L"Binding",
         L"Device", L"Timeline", L"Track", L"Clip", L"Sprite", L"Bone", L"Skin", L"Burst", L"Collections", L"NativeArray", L"Math", L"Graph",
         L"Node", L"Port", L"Utils", L"Common", L"Core", L"Settings"},
        {L"cs", L"cs", L"cs", L"meta", L"meta", L"meta", L"shader", L"hlsl", L"asmdef", L"md", L"png", L"json", L"dll", L"uss", L"uxml", L"asset"}};
    return s;
}

const Style& Py() {
    static const Style s{
        {L"core", L"_libs", L"lib", L"utils", L"tests", L"io", L"linalg", L"nn", L"modules", L"functional", L"include", L"bin", L"testing",
         L"plotting", L"compat", L"_vendor", L"data", L"__pycache__", L"api", L"backends", L"cuda", L"distributed", L"optim", L"models"},
        {L"__init__", L"core", L"base", L"utils", L"common", L"frame", L"series", L"array", L"tensor", L"module", L"functional", L"api",
         L"config", L"version", L"io", L"parser", L"compat", L"_typing", L"_internal", L"conftest", L"test_basic", L"test_api", L"helpers",
         L"constants"},
        {L"py", L"py", L"py", L"py", L"pyc", L"pyc", L"pyd", L"dll", L"pyi", L"json", L"txt"}};
    return s;
}

const Style& Java() {
    static const Style s{
        {L"intermediates", L"generated", L"outputs", L"tmp", L"kotlin", L"classes", L"dex", L"javac", L"merged_res", L"res", L"debug",
         L"release", L"transforms", L"incremental", L"packaged_res", L"symbol_lists", L"merged_native_libs", L"modules-2", L"files-2.1", L"jars"},
        {L"MainActivity", L"R", L"BuildConfig", L"LoginViewModel", L"ApiClient", L"Repository", L"AppDatabase", L"classes", L"resources",
         L"output-metadata", L"kotlin-stdlib", L"okhttp", L"retrofit", L"room-runtime", L"core-ktx", L"appcompat", L"material", L"compose-ui"},
        {L"class", L"class", L"class", L"dex", L"jar", L"jar", L"arsc", L"json", L"bin", L"so", L"xml", L"png", L"pom"}};
    return s;
}

const Style& Docs() {
    static const Style s{
        {L"2021", L"2022", L"2023", L"2024", L"2025", L"2026", L"Antiguos", L"Borradores", L"Entregados", L"Pendientes", L"Varios", L"Anexos"},
        {L"Informe", L"Presupuesto", L"Acta de reunión", L"Propuesta", L"Contrato", L"Resumen", L"Planificación", L"Memoria", L"Apuntes",
         L"Tema", L"Práctica", L"Examen", L"Trabajo final", L"Notas", L"Inventario", L"Horario", L"Certificado", L"Solicitud", L"Catálogo",
         L"Presentación", L"Calendario"},
        {L"docx", L"docx", L"xlsx", L"pptx", L"pdf", L"pdf", L"pdf", L"txt", L"jpg", L"png", L"odt", L"zip"}};
    return s;
}

const Style& Win() {
    static const Style s{
        {L"en-US", L"es-ES", L"drivers", L"config", L"catroot2", L"LogFiles", L"spool", L"wbem", L"Tasks", L"WDI", L"winevt", L"sru",
         L"downlevel", L"oobe", L"Speech", L"IME", L"Microsoft", L"migration", L"DriverState", L"SMI", L"appraiser", L"CodeIntegrity",
         L"GroupPolicy"},
        {L"kernel32", L"ntdll", L"user32", L"gdi32", L"shell32", L"combase", L"ole32", L"rpcrt4", L"advapi32", L"bcrypt", L"crypt32", L"dxgi",
         L"d3d11", L"d3d12", L"dwmcore", L"ExplorerFrame", L"windows.storage", L"twinapi", L"msvcp_win", L"ucrtbase", L"wininet", L"winhttp",
         L"WinTypes", L"CoreMessaging", L"Windows.UI.Xaml", L"mfplat", L"mfcore", L"AudioSes", L"msmpeg2vdec", L"DirectML", L"onnxruntime",
         L"AppXDeploymentServer", L"wuaueng", L"usocoresvc", L"sppsvc", L"lsasrv", L"msi", L"setupapi", L"cfgmgr32", L"drvstore", L"mshtml",
         L"jscript9", L"edgehtml", L"wbemcomn", L"WMVCORE"},
        {L"dll", L"dll", L"dll", L"dll", L"exe", L"mui", L"mui", L"sys", L"cpl", L"winmd", L"dat", L"tlb", L"ax", L"inf", L"cat", L"manifest",
         L"xml", L"etl", L"evtx"}};
    return s;
}

const Style& Hex() {
    static const Style s{{}, {}, {L""}, 2, 16};
    return s;
}

const Style& Temp() {
    static const Style s{
        {L"chocolatey", L"VSFeedbackIntelliCodeLogs", L"Unity", L"msedge_url_fetcher", L"Docker Desktop", L"nvidia", L"Steam", L"WinGet",
         L"vscode-update", L"Rider", L"Diagnostics", L"Outlook Logging", L"Crashpad", L"OBS"},
        {},
        {L"tmp", L"tmp", L"tmp", L"log", L"zip", L"msi", L"etl", L"json", L"txt", L"cab", L"exe", L"dmp", L"png", L""},
        0, 12};
    return s;
}

const Style& WinUpdate() {
    static const Style s{{}, {}, {L"cab", L"esd", L"psf", L"msu", L"xml", L"dat"}, 32, 40};
    return s;
}

const Style& Media() {
    static const Style s{
        {L"img", L"images", L"icons", L"fonts", L"media", L"assets", L"thumbs", L"shared", L"sessions"},
        {L"logo", L"hero", L"banner", L"producto", L"foto", L"icono", L"avatar", L"fondo", L"captura", L"portada", L"miniatura", L"audio",
         L"video", L"sticker"},
        {L"jpg", L"jpg", L"png", L"webp", L"svg", L"mp4", L"opus", L"woff2"}};
    return s;
}

const Style& Lnk() {
    static const Style s{
        {L"Accessories", L"Administrative Tools", L"Startup", L"Steam", L"Unity", L"Visual Studio 2022", L"Adobe", L"Git", L"Node.js",
         L"Maintenance", L"System Tools"},
        {L"Visual Studio 2022", L"Unity Hub", L"Blender 4.5", L"Docker Desktop", L"Steam", L"Rider 2025.2", L"Adobe Premiere Pro 2025",
         L"Adobe Photoshop 2025", L"OBS Studio", L"VLC media player", L"Google Chrome", L"Firefox", L"Git Bash", L"Node.js",
         L"7-Zip File Manager", L"Epic Games Launcher", L"Microsoft Edge", L"Word", L"Excel", L"PowerPoint", L"Outlook", L"NVIDIA app"},
        {L"lnk"}};
    return s;
}

// Genera el árbol con un generador pseudoaleatorio de semilla fija: siempre sale el mismo disco.
class Gen {
public:
    explicit Gen(Tree& tree) : t(tree) {}
    Tree& t;
    uint64_t sum = 0;  // bytes en disco de todo lo generado
    int ageBase = 0;   // días que se restan a «hoy» además de la edad de cada fichero

    uint64_t Next() {
        s_ ^= s_ >> 12;
        s_ ^= s_ << 25;
        s_ ^= s_ >> 27;
        return s_ * 2685821657736338717ull;
    }
    double U() { return double(Next() >> 11) / 9007199254740992.0; }
    int I(int a, int b) { return a + (int)(Next() % (uint64_t)(b - a + 1)); }
    const wchar_t* Pick(const List& v) { return v[Next() % v.size()]; }
    double Gauss() {
        const double u1 = std::max(1e-12, U()), u2 = U();
        return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
    }
    std::wstring HexName(int n) {
        static const wchar_t* d = L"0123456789abcdef";
        std::wstring s(n, L'0');
        uint64_t x = Next();
        for (int i = 0; i < n; ++i) {
            if (i && i % 16 == 0) x = Next();
            s[i] = d[x & 15];
            x >>= 4;
        }
        return s;
    }
    std::wstring Guid() {
        wchar_t b[64];
        const uint64_t a = Next(), c = Next();
        swprintf_s(b, L"{%08llX-%04llX-%04llX-%04llX-%012llX}", a >> 32, (a >> 16) & 0xffff, a & 0xffff, c >> 48, c & 0xffffffffffffull);
        return b;
    }

    uint32_t D(uint32_t p, std::wstring_view name, uint16_t fl = 0) { return t.Add(p, name, (uint16_t)(NF_DIR | fl)); }
    // Varias carpetas seguidas: «a\b\c»
    uint32_t Path(uint32_t p, std::wstring_view rel, uint16_t fl = 0) {
        size_t a = 0;
        while (a <= rel.size()) {
            size_t b = rel.find(L'\\', a);
            if (b == std::wstring_view::npos) b = rel.size();
            p = D(p, rel.substr(a, b - a), fl);
            a = b + 1;
        }
        return p;
    }
    // Un fichero de size bytes, modificado en los últimos age días
    uint32_t F(uint32_t p, std::wstring_view name, uint64_t size, int age = 700, uint16_t fl = 0) {
        const uint32_t i = t.Add(p, name, fl);
        Node& n = t.nodes[i];
        n.size = size;
        n.alloc = size <= 700 ? 0 : (size + 4095) / 4096 * 4096;  // los muy pequeños caben en la propia MFT
        n.mtime = kNow - (uint64_t)((ageBase + U() * age) * 864000000000.0);
        sum += n.alloc;
        return i;
    }
    // Reparte total bytes entre n ficheros de tamaños desiguales, como los de verdad
    std::vector<uint64_t> Split(uint64_t total, int n, double spread) {
        std::vector<double> w(n);
        double s = 0;
        for (double& x : w) s += (x = std::exp(spread * Gauss()));
        std::vector<uint64_t> out(n);
        for (int i = 0; i < n; ++i) out[i] = std::max<uint64_t>(1, (uint64_t)((double)total * w[i] / s));
        return out;
    }
    // Un nombre que no está ya en la carpeta p
    std::wstring Unique(uint32_t p, std::wstring stem, const wchar_t* ext) {
        for (int k = 1;; ++k) {
            std::wstring nm = stem;
            if (k > 1) nm += (iswdigit(nm.back()) ? L"_" : L"") + std::to_wstring(k);
            if (ext && *ext) (nm += L'.') += ext;
            if (used_.insert(((uint64_t)p << 32) ^ std::hash<std::wstring>{}(nm)).second) return nm;
        }
    }
    // n ficheros en la carpeta p con nombres de fmt (lleva un %d) que suman unos total bytes
    void Many(uint32_t p, int n, uint64_t total, const wchar_t* fmt, const List& exts, double spread = 0.6, int age = 700, int first = -1) {
        const std::vector<uint64_t> sz = Split(total, n, spread);
        const int k = first >= 0 ? first : I(100, 9000);
        wchar_t b[256];
        for (int i = 0; i < n; ++i) {
            swprintf_s(b, fmt, k + i);
            F(p, Unique(p, b, Pick(exts)), sz[i], age);
        }
    }
    // Árbol de carpetas como los de los programas y el código: las de primer nivel (top), nd más colgadas
    // al azar y nf ficheros repartidos entre ellas que suman total bytes
    void Bush(uint32_t root, const List& top, int nd, int nf, uint64_t total, const Style& st, double spread = 1.4, int age = 700) {
        std::vector<uint32_t> ds{root};
        for (const wchar_t* d : top) ds.push_back(D(root, Unique(root, d, nullptr)));
        const size_t first = top.empty() ? 0 : 1;  // con carpetas de primer nivel, todo va dentro de ellas
        for (int i = 0; i < nd; ++i) {
            const uint32_t p = ds[first + Next() % (ds.size() - first)];
            ds.push_back(D(p, Unique(p, st.hexDir ? HexName(st.hexDir) : std::wstring(Pick(st.dirs)), nullptr)));
        }
        Spread(ds, first, nf, total, st, spread, age);
    }
    void Spread(const std::vector<uint32_t>& ds, size_t first, int nf, uint64_t total, const Style& st, double spread, int age) {
        const std::vector<uint64_t> sz = Split(total, nf, spread);
        for (int i = 0; i < nf; ++i) {
            const uint32_t p = ds[first + Next() % (ds.size() - first)];
            F(p, Unique(p, st.hexFile ? HexName(st.hexFile) : std::wstring(Pick(st.stems)), Pick(st.exts)), sz[i], age);
        }
    }

private:
    uint64_t s_ = 0x4D79466F6C646572ull;  // «MyFolder»
    std::unordered_set<uint64_t> used_;
};

constexpr uint16_t HS = NF_HIDDEN | NF_SYSTEM, MHS = NF_META | NF_HIDDEN | NF_SYSTEM;

struct Sized { const wchar_t* name; double mb; int age; };

void BuildRoot(Gen& g, uint32_t R) {
    // Metaficheros de NTFS
    for (const Sized& f : {Sized{L"$MFT", 1229, 0}, {L"$MFTMirr", 0.004, 900}, {L"$LogFile", 64, 0}, {L"$Volume", 0, 900},
                           {L"$AttrDef", 0.0025, 900}, {L"$Bitmap", 28.4, 0}, {L"$Boot", 0.008, 900}, {L"$BadClus", 0, 900},
                           {L"$Secure", 13.7, 0}, {L"$UpCase", 0.125, 900}})
        g.F(R, f.name, M(f.mb), f.age, MHS);
    {
        const uint32_t ext = g.D(R, L"$Extend", MHS);
        g.F(ext, L"$UsnJrnl", M(38.2), 0, MHS);
        for (const wchar_t* n : {L"$ObjId", L"$Quota", L"$Reparse", L"$Deleted"}) g.F(ext, n, 0, 900, MHS);
        const uint32_t rm = g.D(ext, L"$RmMetadata", MHS);
        g.F(rm, L"$Repair", 0, 900, MHS);
        g.D(rm, L"$Txf", MHS);
        g.F(g.D(rm, L"$TxfLog", MHS), L"$Tops", M(1), 900, MHS);
    }
    // Papelera
    {
        const uint32_t sid = g.D(g.D(R, L"$Recycle.Bin", HS), L"S-1-5-21-3482917710-2216490356-1871045523-1001", HS);
        g.F(sid, L"$RX7K2Q1.mp4", M(2150), 20);
        g.F(sid, L"$IX7K2Q1.mp4", 544, 20);
        g.F(sid, L"$R4TPD9A.zip", M(781), 34);
        g.F(sid, L"$I4TPD9A.zip", 548, 34);
        g.Many(g.D(sid, L"$R9C2LMN"), 128, M(330), L"IMG_%04d", {L"JPG"}, 0.3, 900);
        g.F(sid, L"$I9C2LMN", 560, 41);
        g.F(sid, L"desktop.ini", 129, 900, HS);
    }
    g.F(R, L"hiberfil.sys", G(25.5), 1, HS);
    g.F(R, L"pagefile.sys", G(16), 1, HS);
    g.F(R, L"swapfile.sys", M(256), 1, HS);
    g.F(R, L"DumpStack.log.tmp", 8192, 1, HS);
    // Instantáneas de volumen (puntos de restauración)
    {
        const uint32_t svi = g.D(R, L"System Volume Information", HS);
        g.F(svi, L"{5c1e8a27-3f0b-11f0-b82e-a4bb6d0e2f11}{3808876b-c176-4e48-b7ae-04046e6cc752}", G(2.2), 120, HS);
        g.F(svi, L"{9d84b6c3-7a52-11f0-b831-a4bb6d0e2f11}{3808876b-c176-4e48-b7ae-04046e6cc752}", G(4.6), 70, HS);
        g.F(svi, L"{e2f07d19-b1c4-11f0-b83a-a4bb6d0e2f11}{3808876b-c176-4e48-b7ae-04046e6cc752}", G(3.4), 12, HS);
        g.F(svi, L"Syscache.hve", M(48), 2, HS);
        g.F(svi, L"tracking.log", 20480, 30, HS);
        g.F(svi, L"IndexerVolumeGuid", 76, 900, HS);
        g.F(svi, L"WPSettings.dat", 12, 900, HS);
        g.Many(g.D(svi, L"SPP", HS), 12, M(4), L"sppmetadata%d", {L"dat"}, 0.4, 300, 1);
        g.D(svi, L"AadRecoveryPasswordDelete", HS);
        g.D(svi, L"FveDecryptedVolumeFolder", HS);
    }
    g.D(R, L"PerfLogs");
    g.Many(g.Path(R, L"Intel\\Logs"), 6, M(1.2), L"IntelGFX%d", {L"log"}, 0.4, 200, 1);
    g.D(R, L"Recovery", HS);
}

void BuildProgramFiles(Gen& g, uint32_t R) {
    const uint32_t pf = g.D(R, L"Program Files");
    g.Bush(g.Path(pf, L"Microsoft Visual Studio\\2022\\Community"),
           {L"Common7", L"MSBuild", L"VC", L"DIA SDK", L"Licenses", L"Team Tools", L"VSSDK", L"ImportProjects"}, 2600, 52000, G(24.3), Prog(),
           1.5, 300);
    {
        const uint32_t ed = g.Path(pf, L"Unity\\Hub\\Editor");
        for (const Sized& v : {Sized{L"2022.3.45f1", 8.9, 420}, {L"6000.0.32f1", 10.2, 260}, {L"6000.2.6f1", 10.8, 40}}) {
            const uint32_t e = g.D(g.D(ed, v.name), L"Editor");
            g.F(e, L"Unity.exe", M(86.3), v.age);
            g.F(e, L"UnityPlayer.dll", M(31.2), v.age);
            g.Bush(g.D(e, L"Data"),
                   {L"PlaybackEngines", L"Resources", L"MonoBleedingEdge", L"Managed", L"il2cpp", L"Tools", L"NetCoreRuntime",
                    L"UnityReferenceAssemblies", L"PackageManager", L"BuildPipeline"},
                   1500, 14000, G(v.mb) - M(118), Prog(), 1.5, v.age);
        }
    }
    g.Bush(g.D(pf, L"Unity Hub"), {L"locales", L"resources"}, 30, 260, M(410), Prog(), 1.4, 60);
    {
        const uint32_t ad = g.D(pf, L"Adobe");
        g.Bush(g.D(ad, L"Adobe Premiere Pro 2025"), {L"Plug-ins", L"Settings", L"Dictionaries", L"Lumetri", L"MediaIO", L"Presets"}, 700, 7800,
               G(8.2), Prog(), 1.5, 90);
        g.Bush(g.D(ad, L"Adobe After Effects 2025"), {L"Support Files"}, 600, 6400, G(6.1), Prog(), 1.5, 90);
        g.Bush(g.D(ad, L"Adobe Photoshop 2025"), {L"Locales", L"Required", L"Presets", L"Plug-ins"}, 500, 5200, G(4.6), Prog(), 1.5, 60);
        g.Bush(g.D(ad, L"Adobe Creative Cloud"), {L"ACC", L"Utils"}, 200, 2100, G(1.1), Prog(), 1.5, 30);
    }
    {
        const uint32_t wa = g.D(pf, L"WindowsApps", NF_HIDDEN);
        for (const Sized& p : {Sized{L"Microsoft.MinecraftUWP_1.21.12401.0_x64__8wekyb3d8bbwe", 1430, 60},
                               {L"MicrosoftCorporationII.WindowsSubsystemForLinux_2.6.1.0_x64__8wekyb3d8bbwe", 690, 40},
                               {L"Microsoft.Windows.Photos_2025.11090.21008.0_x64__8wekyb3d8bbwe", 612, 30},
                               {L"Clipchamp.Clipchamp_4.4.10520.0_neutral__yxz26nhyzhsrt", 520, 50},
                               {L"5319275A.WhatsAppDesktop_2.2547.3.0_x64__cv1g1gvanyjgm", 488, 12},
                               {L"Microsoft.GamingApp_2511.1001.10.0_x64__8wekyb3d8bbwe", 402, 20},
                               {L"Microsoft.Copilot_1.25112.105.0_x64__8wekyb3d8bbwe", 318, 15},
                               {L"Microsoft.XboxGamingOverlay_7.325.11061.0_x64__8wekyb3d8bbwe", 214, 30},
                               {L"Microsoft.WindowsTerminal_1.23.12811.0_x64__8wekyb3d8bbwe", 121, 25},
                               {L"Microsoft.WindowsStore_22510.1401.12.0_x64__8wekyb3d8bbwe", 96, 10},
                               {L"Microsoft.MicrosoftOfficeHub_19.2511.41011.0_x64__8wekyb3d8bbwe", 88, 20},
                               {L"Microsoft.ZuneMusic_11.2510.6.0_x64__8wekyb3d8bbwe", 71, 40},
                               {L"Microsoft.Paint_11.2510.461.0_x64__8wekyb3d8bbwe", 54, 40},
                               {L"Microsoft.ScreenSketch_11.2510.31.0_x64__8wekyb3d8bbwe", 44, 40},
                               {L"Microsoft.WindowsCalculator_11.2508.4.0_x64__8wekyb3d8bbwe", 31, 80},
                               {L"Microsoft.UI.Xaml.2.8_8.2501.31001.0_x64__8wekyb3d8bbwe", 14, 300},
                               {L"Microsoft.WindowsNotepad_11.2510.14.0_x64__8wekyb3d8bbwe", 12, 30},
                               {L"Microsoft.VCLibs.140.00.UWPDesktop_14.0.33728.0_x64__8wekyb3d8bbwe", 11, 400}})
            g.Bush(g.D(wa, p.name), {L"Assets"}, 6 + (int)(p.mb / 60), 30 + (int)(p.mb / 4), M(p.mb), Prog(), 1.3, p.age);
    }
    g.Bush(g.Path(pf, L"Microsoft Office\\root\\Office16"), {L"ADDINS", L"Bibliography", L"DTD", L"Library", L"PROOF", L"STARTUP"}, 400,
           7600, G(4.3), Prog(), 1.4, 30);
    g.Bush(g.Path(pf, L"Docker\\Docker"), {L"resources", L"frontend"}, 160, 1900, G(3.1), Prog(), 1.6, 25);
    g.Bush(g.D(pf, L"NVIDIA Corporation"), {L"NVIDIA app", L"Installer2", L"PhysX", L"NvContainer", L"FrameViewSDK"}, 220, 2600, G(2.4),
           Prog(), 1.4, 45);
    g.Bush(g.Path(pf, L"JetBrains\\JetBrains Rider 2025.2.4"), {L"bin", L"lib", L"plugins", L"jbr", L"license", L"tools"}, 900, 9000,
           G(3.3), Prog(), 1.5, 18);
    g.Bush(g.Path(pf, L"Blender Foundation\\Blender 4.5"), {L"4.5", L"blender.crt", L"blender.shared"}, 300, 3800, G(1.2), Prog(), 1.4, 120);
    g.Bush(g.Path(pf, L"Google\\Chrome\\Application"), {L"143.0.7499.41"}, 12, 160, M(640), Prog(), 1.6, 6);
    g.Bush(g.D(pf, L"Mozilla Firefox"), {L"browser", L"defaults", L"fonts", L"uninstall"}, 20, 190, M(282), Prog(), 1.6, 15);
    g.Bush(g.D(pf, L"Git"), {L"bin", L"cmd", L"etc", L"mingw64", L"usr"}, 240, 3100, M(395), Prog(), 1.3, 80);
    {
        const uint32_t nd = g.D(pf, L"nodejs");
        g.F(nd, L"node.exe", M(72.4), 60);
        g.Bush(nd, {L"include"}, 30, 400, M(14), Prog(), 1.0, 60);
    }
    g.Bush(g.D(pf, L"dotnet"), {L"host", L"packs", L"sdk", L"shared", L"templates", L"sdk-manifests"}, 900, 5200, G(1.0), Prog(), 1.2, 60);
    g.Bush(g.D(pf, L"Common Files"), {L"Adobe", L"microsoft shared", L"System", L"Services"}, 300, 2400, G(1.1), Prog(), 1.5, 200);
    g.Bush(g.D(pf, L"7-Zip"), {L"Lang"}, 1, 90, M(5.8), Prog(), 1.2, 300);
    g.Bush(g.Path(pf, L"VideoLAN\\VLC"), {L"plugins", L"locale", L"lua", L"skins"}, 90, 620, M(205), Prog(), 1.3, 300);
    g.Bush(g.Path(pf, L"PowerShell\\7"), {L"Modules", L"ref", L"Schemas"}, 60, 900, M(214), Prog(), 1.2, 90);
    g.Bush(g.D(pf, L"obs-studio"), {L"bin", L"data", L"obs-plugins"}, 140, 1600, M(410), Prog(), 1.4, 70);
    g.Bush(g.D(pf, L"CMake"), {L"bin", L"doc", L"man", L"share"}, 300, 2600, M(112), Prog(), 1.1, 150);
    for (const wchar_t* n : {L"Windows Defender", L"Windows Defender Advanced Threat Protection", L"Windows Mail", L"Windows Media Player",
                             L"Windows NT", L"Windows Photo Viewer", L"Windows Sidebar", L"WindowsPowerShell", L"Internet Explorer",
                             L"Microsoft Update Health Tools"})
        g.Bush(g.D(pf, n), {}, 4, 25, M(3 + 10 * g.U()), Prog(), 1.2, 500);
    g.D(pf, L"ModifiableWindowsApps");
    g.D(pf, L"Uninstall Information", NF_HIDDEN);
}

void BuildProgramFilesX86(Gen& g, uint32_t R) {
    const uint32_t px = g.D(R, L"Program Files (x86)");
    const uint32_t steam = g.D(px, L"Steam");
    g.Bush(steam, {L"bin", L"package", L"public", L"resource", L"logs", L"config", L"appcache", L"clientui", L"friends", L"graphics"}, 260,
           3400, G(1.2), Prog(), 1.4, 14);
    const uint32_t sa = g.D(steam, L"steamapps");
    const uint32_t common = g.D(sa, L"common");
    {
        const uint32_t gm = g.D(common, L"Odisea Estelar");
        const uint32_t proj = g.D(gm, L"OdiseaEstelar");
        const uint32_t content = g.D(proj, L"Content");
        const uint32_t paks = g.D(content, L"Paks");
        const double pk[] = {28.6, 21.3, 17.9, 11.2, 6.4};
        for (int i = 0; i < 5; ++i) g.F(paks, L"pakchunk" + std::to_wstring(i) + L"-Windows.pak", G(pk[i]), 160);
        g.Many(g.D(content, L"Movies"), 42, G(6.1), L"Cinematica_%02d", {L"bk2"}, 0.5, 160, 1);
        const uint32_t bin = g.Path(proj, L"Binaries\\Win64");
        g.F(bin, L"OdiseaEstelar-Win64-Shipping.exe", M(142.6), 160);
        g.Bush(bin, {}, 0, 28, M(910), Prog(), 1.2, 160);
        g.Bush(g.D(gm, L"Engine"), {L"Binaries", L"Content", L"Plugins", L"Extras"}, 120, 1400, G(1.6), Prog(), 1.5, 160);
        g.F(gm, L"OdiseaEstelar.exe", 312320, 160);
    }
    {
        const uint32_t gm = g.D(common, L"Rally de Montaña");
        g.Many(g.D(gm, L"data"), 24, G(64), L"rally_%02d", {L"archive"}, 0.35, 220, 0);
        g.Many(g.D(gm, L"audio"), 310, G(5.2), L"sfx_%03d", {L"bnk"}, 0.9, 220, 1);
        const uint32_t b = g.D(gm, L"bin");
        g.F(b, L"RallyDeMontana.exe", M(96.4), 220);
        g.Bush(b, {}, 0, 40, G(1.0), Prog(), 1.3, 220);
    }
    {
        const uint32_t gm = g.D(common, L"Reino de Piedra");
        const uint32_t data = g.D(gm, L"ReinoDePiedra_Data");
        g.Many(g.Path(data, L"StreamingAssets\\aa\\StandaloneWindows64"), 1400, G(38), L"defaultlocalgroup_assets_%04d", {L"bundle"}, 1.1, 300, 1);
        g.F(data, L"sharedassets0.assets", M(1843), 300);
        g.F(data, L"resources.assets", M(2150), 300);
        g.Many(data, 30, M(820), L"sharedassets%d", {L"assets"}, 0.8, 300, 1);
        g.F(data, L"globalgamemanagers", M(4.2), 300);
        g.F(data, L"level0", M(12.6), 300);
        g.Bush(g.D(gm, L"MonoBleedingEdge"), {L"EmbedRuntime", L"etc"}, 12, 80, M(96), Prog(), 1.2, 300);
        g.F(gm, L"ReinoDePiedra.exe", 666112, 300);
        g.F(gm, L"UnityPlayer.dll", M(31.4), 300);
        g.F(gm, L"GameAssembly.dll", M(118), 300);
    }
    {
        const uint32_t gm = g.D(common, L"Pequeños Mundos");
        g.Many(g.D(gm, L"Data"), 12, G(16.5), L"mundo_%02d", {L"pak"}, 0.6, 500, 1);
        g.Many(g.D(gm, L"Videos"), 9, G(1.2), L"intro_%d", {L"bk2"}, 0.4, 500, 1);
        g.F(gm, L"PequenosMundos.exe", M(64), 500);
    }
    {
        const uint32_t gm = g.D(common, L"Carreras Neón");
        const uint32_t proj = g.D(gm, L"CarrerasNeon");
        const uint32_t paks = g.Path(proj, L"Content\\Paks");
        for (const Sized& f : {Sized{L"pakchunk0-Windows.ucas", 32154, 45}, {L"pakchunk0-Windows.utoc", 48, 45}, {L"pakchunk0-Windows.pak", 212, 45},
                               {L"pakchunk1-Windows.ucas", 17613, 45}, {L"pakchunk1-Windows.utoc", 26, 45}, {L"pakchunk1-Windows.pak", 96, 45},
                               {L"global.ucas", 1946, 45}, {L"global.utoc", 3, 45}})
            g.F(paks, f.name, M(f.mb), f.age);
        const uint32_t bin = g.Path(proj, L"Binaries\\Win64");
        g.F(bin, L"CarrerasNeon-Win64-Shipping.exe", M(188), 45);
        g.Bush(bin, {}, 0, 22, M(680), Prog(), 1.3, 45);
        g.Bush(g.D(gm, L"Engine"), {L"Binaries", L"Content", L"Plugins"}, 100, 1100, G(1.1), Prog(), 1.5, 45);
    }
    g.Bush(g.Path(common, L"Steamworks Shared\\_CommonRedist"), {L"vcredist", L"DirectX", L"DotNet"}, 20, 60, M(310), Prog(), 1.2, 600);
    {
        const uint32_t ws = g.Path(sa, L"workshop\\content\\1874230");
        for (int i = 0; i < 36; ++i) g.Bush(g.D(ws, std::to_wstring(3100000000ull + g.Next() % 400000000)), {}, 3, 14, M(86), Prog(), 1.2, 120);
    }
    {
        const uint32_t sc = g.D(sa, L"shadercache");
        for (const wchar_t* id : {L"1874230", L"2104560", L"1593500", L"2240730", L"981270"})
            g.Bush(g.D(sc, id), {L"fozpipelinesv6", L"DXCache", L"nvidiav1"}, 4, 40, M(240), Hex(), 1.0, 30);
    }
    for (const wchar_t* id : {L"1874230", L"2104560", L"1593500", L"2240730", L"981270", L"228980"})
        g.F(sa, std::wstring(L"appmanifest_") + id + L".acf", 1100 + g.Next() % 900, 30);
    g.F(sa, L"libraryfolders.vdf", 1210, 30);
    {
        const uint32_t ms = g.D(px, L"Microsoft");
        g.Bush(g.Path(ms, L"Edge\\Application"), {L"143.0.3650.66"}, 14, 210, M(920), Prog(), 1.6, 8);
        g.Bush(g.Path(ms, L"EdgeWebView\\Application"), {L"143.0.3650.66"}, 12, 190, M(710), Prog(), 1.6, 8);
        g.Bush(g.D(ms, L"EdgeUpdate"), {}, 4, 40, M(18), Prog(), 1.2, 8);
    }
    g.Bush(g.Path(px, L"Windows Kits\\10"),
           {L"Include", L"Lib", L"bin", L"Redist", L"Debuggers", L"References", L"UnionMetadata", L"App Certification Kit"}, 1800, 24000,
           G(3.8), Prog(), 1.5, 260);
    g.Bush(g.D(px, L"Microsoft SDKs"), {L"Windows", L"NuGetPackages", L"UWPNuGetPackages", L"Azure"}, 400, 6000, G(1.2), Prog(), 1.4, 260);
    g.Bush(g.Path(px, L"Epic Games\\Launcher"), {L"Engine", L"Portal"}, 300, 3200, G(1.0), Prog(), 1.4, 20);
    g.Bush(g.Path(px, L"Microsoft Visual Studio\\Installer"), {L"resources", L"setup.exe.config"}, 60, 700, M(310), Prog(), 1.3, 30);
    g.Bush(g.D(px, L"Reference Assemblies"), {L"Microsoft"}, 120, 2400, M(410), Prog(), 1.1, 600);
    g.Bush(g.D(px, L"Common Files"), {L"microsoft shared", L"Steam", L"Oracle"}, 60, 500, M(310), Prog(), 1.4, 300);
    for (const wchar_t* n : {L"Windows Defender", L"Windows Mail", L"Windows Media Player", L"Windows NT", L"Windows Photo Viewer",
                             L"Windows Sidebar", L"WindowsPowerShell", L"Internet Explorer"})
        g.Bush(g.D(px, n), {}, 3, 20, M(2 + 8 * g.U()), Prog(), 1.2, 500);
}

// Informes de errores de Windows: carpetas «AppCrash_programa_…» con el informe y, a veces, el volcado
void Wer(Gen& g, uint32_t p, int n, uint64_t total) {
    static const List apps = {L"Unity.exe", L"OdiseaEstelar-Win64-Sh", L"explorer.exe", L"Code.exe", L"chrome.exe", L"Docker Desktop.e",
                              L"obs64.exe", L"Rider64.exe"};
    const std::vector<uint64_t> sz = g.Split(total, n, 1.2);
    for (int i = 0; i < n; ++i) {
        const uint32_t d = g.D(p, std::wstring(L"AppCrash_") + g.Pick(apps) + L"_" + g.HexName(40) + L"_" + g.HexName(8) + L"_" + g.HexName(8));
        g.F(d, L"Report.wer", 12000 + g.Next() % 40000, 300);
        g.F(d, L"WERInternalMetadata.xml", 7000 + g.Next() % 6000, 300);
        g.F(d, L"memory.hdmp", sz[i], 300);
    }
}

void BuildProgramData(Gen& g, uint32_t R) {
    const uint32_t pd = g.D(R, L"ProgramData", NF_HIDDEN);
    {
        static const Style inst{{},
                                {L"vc_runtimeMinimum_x64", L"vc_runtimeAdditional_x64", L"dotnet-runtime-8.0.22-win-x64",
                                 L"windowsdesktop-runtime-8.0.22-win-x64", L"aspnetcore-runtime-8.0.22-win-x64", L"Windows SDK Desktop Libs x64",
                                 L"Universal CRT Headers Libraries and Sources", L"cab1", L"packages", L"Kits Configuration Installer",
                                 L"vs_installershell", L"WinAppDeploy"},
                                {L"msi", L"cab", L"cab", L"exe"}};
        const uint32_t pc = g.D(pd, L"Package Cache");
        std::vector<uint32_t> ds;
        for (int i = 0; i < 180; ++i) ds.push_back(g.D(pc, g.Guid() + L"v" + std::to_wstring(g.I(8, 17)) + L"." + std::to_wstring(g.I(0, 44))));
        g.Spread(ds, 0, 420, G(3.9), inst, 1.3, 400);
    }
    {
        const uint32_t ms = g.D(pd, L"Microsoft");
        const uint32_t win = g.D(ms, L"Windows");
        const uint32_t wer = g.D(win, L"WER");
        Wer(g, g.D(wer, L"ReportArchive"), 14, M(252));
        Wer(g, g.D(wer, L"ReportQueue"), 6, M(148));
        g.D(wer, L"Temp");
        g.Bush(g.D(win, L"Start Menu"), {L"Programs"}, 30, 120, M(1.6), Lnk(), 0.5, 300);
        g.Bush(g.D(ms, L"Windows Defender"), {L"Definition Updates", L"Scans", L"Platform", L"Support"}, 40, 400, G(1.4), Prog(), 1.6, 5);
        const uint32_t sd = g.Path(ms, L"Search\\Data\\Applications\\Windows");
        g.F(sd, L"Windows.db", G(1.6), 0);
        g.F(sd, L"Windows-gather.db", M(96), 0);
        g.F(sd, L"Windows-usn.db", M(12), 0);
        g.Bush(g.Path(ms, L"VisualStudio\\Packages"), {}, 700, 4200, G(2.9), Prog(), 1.5, 200);
        g.Bush(g.D(ms, L"Network"), {L"Downloader"}, 4, 30, M(24), Hex(), 1.0, 30);
    }
    {
        const uint32_t nv = g.Path(pd, L"NVIDIA Corporation\\Downloader");
        g.F(g.D(nv, L"4a7b2c19e1d84f6a9f3b8f2c5d6e7a10"), L"581.57-desktop-win10-win11-64bit-international-dch-whql.exe", M(861), 40);
        g.F(g.D(nv, L"9c3e1f7a2b6d4e8f0a1b2c3d4e5f6a7b"), L"NVIDIA_app_v11.0.5.420.exe", M(158), 60);
        g.Bush(g.D(nv, L"latest"), {}, 0, 12, M(64), Hex(), 1.0, 40);
    }
    g.Bush(g.D(pd, L"Docker"), {L"DockerDesktop", L"config"}, 20, 160, M(310), Prog(), 1.4, 25);
    g.Bush(g.D(pd, L"chocolatey"), {L"bin", L"lib", L"logs", L"tools"}, 160, 1500, M(510), Prog(), 1.3, 90);
    g.Bush(g.D(pd, L"Unity"), {L"config", L"Hub"}, 12, 80, M(210), Prog(), 1.4, 60);
    g.Bush(g.D(pd, L"Adobe"), {L"ARM", L"Setup", L"CameraRaw"}, 60, 500, M(410), Prog(), 1.4, 90);
    g.Bush(g.Path(pd, L"Epic\\EpicGamesLauncher\\Data"), {L"Manifests"}, 6, 40, M(96), Hex(), 1.2, 20);
    g.Bush(g.D(pd, L"Microsoft OneDrive"), {L"setup"}, 8, 40, M(110), Prog(), 1.2, 30);
    g.Bush(g.Path(pd, L"USOShared\\Logs"), {}, 2, 60, M(48), Hex(), 0.8, 30);
    g.Bush(g.D(pd, L"ssh"), {}, 0, 8, 24000, Hex(), 0.5, 600);
    g.Bush(g.D(pd, L"Packages"), {}, 20, 60, M(6), Hex(), 1.0, 300);
}

void BuildUser(Gen& g, uint32_t users) {
    const uint32_t ana = g.D(users, L"Ana");
    // Vídeos
    {
        const uint32_t v = g.D(ana, L"Videos");
        g.F(v, L"Vacaciones en Asturias 2025.mp4", G(14.2), 120);
        const uint32_t boda = g.D(v, L"Boda de Lucía y Pablo");
        g.F(boda, L"Montaje final.mp4", G(9.6), 60);
        g.F(boda, L"Tráiler.mp4", M(820), 60);
        g.Many(g.D(boda, L"Brutos"), 86, G(23.5), L"C%04d", {L"MP4"}, 0.7, 80, 1);
        const uint32_t obs = g.D(v, L"Grabaciones de OBS");
        const std::vector<uint64_t> sz = g.Split(G(27.1), 38, 0.6);
        for (int i = 0; i < 38; ++i) {
            wchar_t b[64];
            swprintf_s(b, L"2026-%02d-%02d %02d-%02d-%02d.mkv", 1 + i * 11 / 38, g.I(1, 28), g.I(17, 23), g.I(0, 59), g.I(0, 59));
            g.F(obs, g.Unique(obs, b, nullptr), sz[i], 330 - i * 8);
        }
        const uint32_t pr = g.D(v, L"Proyectos de Premiere");
        g.F(pr, L"Boda Lucía y Pablo.prproj", M(38), 60);
        g.F(pr, L"Asturias 2025.prproj", M(21), 120);
        g.F(pr, L"Canal - episodio 12.prproj", M(9), 20);
        g.Many(g.D(pr, L"Media Cache Files"), 420, G(6.8), L"C%04d 48000", {L"cfa", L"pek"}, 1.0, 60, 1);
        g.Many(g.D(pr, L"Renders"), 24, G(4.6), L"Render %02d", {L"mp4"}, 0.7, 60, 1);
        g.Many(g.D(v, L"Clases de guitarra"), 32, G(6.4), L"Lección %02d", {L"mp4"}, 0.3, 600, 1);
        g.Many(g.D(v, L"Captures"), 20, G(2.8), L"Odisea Estelar %d", {L"mp4"}, 0.9, 200, 1);
        g.F(v, L"desktop.ini", 504, 900, HS);
    }
    // Imágenes
    {
        const uint32_t pic = g.D(ana, L"Pictures");
        const uint32_t fotos = g.D(pic, L"Fotos");
        for (int y = 2018; y <= 2026; ++y) {
            const uint32_t yd = g.D(fotos, std::to_wstring(y));
            g.ageBase = (2026 - y) * 365;
            const int n = 900 + (y - 2018) * 120;
            g.Many(yd, n, (uint64_t)n * M(3.6), L"IMG_%04d", {L"JPG"}, 0.35, 330, 1 + (y - 2018) * 1500);
            if (y >= 2023) g.Many(yd, 120, 120 * M(24), L"DSC%05d", {L"dng"}, 0.2, 330, 10000 + (y - 2023) * 400);
        }
        g.ageBase = 0;
        g.Many(g.D(pic, L"Screenshots"), 640, M(920), L"Captura de pantalla 2026-%04d", {L"png"}, 0.6, 500, 1);
        g.Many(g.D(pic, L"Fondos"), 48, M(210), L"fondo-%02d", {L"jpg", L"png"}, 0.5, 900, 1);
        g.Many(g.D(pic, L"Camera Roll"), 14, M(42), L"WIN_2026%04d", {L"jpg"}, 0.4, 300, 1101);
        g.D(pic, L"Saved Pictures");
        g.F(pic, L"desktop.ini", 504, 900, HS);
    }
    // Descargas
    {
        const uint32_t dl = g.D(ana, L"Downloads");
        for (const Sized& f :
             {Sized{L"Win11_25H2_Spanish_x64.iso", 7578, 40}, {L"ubuntu-24.04.3-desktop-amd64.iso", 6142, 95},
              {L"Win10_22H2_Spanish_x64v1.iso", 5836, 700}, {L"fotos-boda.zip", 8602, 75}, {L"dataset-ventas-2025.zip", 3277, 30},
              {L"JetBrains.Rider-2025.2.4.exe", 1331, 18}, {L"Docker Desktop Installer.exe", 604, 25}, {L"blender-4.5.3-windows-x64.msi", 389, 120},
              {L"UnityHubSetup.exe", 143, 300}, {L"OBS-Studio-31.1.2-Windows-x64-Installer.exe", 152, 70}, {L"VSCodeUserSetup-x64-1.105.1.exe", 112, 50},
              {L"node-v22.20.0-x64.msi", 31, 60}, {L"Git-2.51.0-64-bit.exe", 66, 90}, {L"python-3.13.7-amd64.exe", 28, 85},
              {L"WhatsApp Installer.exe", 154, 200}, {L"SteamSetup.exe", 2.3, 400}, {L"ChromeSetup.exe", 10.4, 500}, {L"vs_community.exe", 4.2, 330},
              {L"Factura luz noviembre.pdf", 0.31, 9}, {L"Contrato alquiler 2026.pdf", 2.1, 300}, {L"Billete tren Madrid.pdf", 0.21, 15},
              {L"Presupuesto reforma cocina.pdf", 1.4, 45}, {L"plantilla-cv.docx", 0.09, 160}})
            g.F(dl, f.name, M(f.mb), f.age);
        g.Many(g.D(dl, L"Música para el vídeo"), 22, M(310), L"pista %02d", {L"mp3", L"wav"}, 0.6, 80, 1);
        g.Many(g.D(dl, L"Fuentes"), 140, M(190), L"fuente-%03d", {L"ttf", L"otf"}, 0.7, 400, 1);
        g.Bush(dl, {}, 0, 180, G(1.8), Docs(), 1.6, 600);
        g.F(dl, L"desktop.ini", 282, 900, HS);
    }
    // Música: grupos y discos inventados
    {
        static const List artists = {L"Los Faroles", L"Marta Ribas", L"Niebla Azul", L"Cuarteto Brisa", L"La Orquesta del Faro", L"Duna",
                                     L"Kiko Solar", L"Las Gaviotas", L"Ruido Blanco", L"Tercera Planta", L"Irene Vals", L"Coro de Mar",
                                     L"Sur y Norte", L"Los Desvelados"};
        static const List words = {L"Mareas", L"Faro", L"Norte", L"Luz de agosto", L"Tormenta", L"Vuelta a casa", L"Cielo raso", L"Domingo",
                                   L"Kilómetro cero", L"Sal", L"Las horas", L"Ciudad dormida", L"Brújula", L"Invierno", L"Olas", L"Medianoche",
                                   L"Raíces", L"Viento sur", L"Papel", L"Desvío", L"Andén", L"Verano largo", L"Hilo rojo", L"Lumbre", L"Espejo",
                                   L"Mapas", L"Silencio", L"Azul", L"Primavera"};
        const uint32_t mu = g.D(ana, L"Music");
        for (size_t a = 0; a < artists.size(); ++a) {
            const uint32_t ad = g.D(mu, artists[a]);
            const int albums = g.I(2, 5);
            for (int k = 0; k < albums; ++k) {
                const uint32_t al = g.D(ad, std::wstring(words[(a * 7 + k * 3) % words.size()]) + L" (" + std::to_wstring(2009 + (a * 5 + k * 4) % 17) + L")");
                const bool flac = g.U() < 0.55;
                const int tracks = g.I(9, 14);
                const std::vector<uint64_t> sz = g.Split(flac ? M(g.I(380, 520)) : M(g.I(85, 130)), tracks, 0.25);
                for (int t = 0; t < tracks; ++t) {
                    wchar_t b[16];
                    swprintf_s(b, L"%02d - ", t + 1);
                    g.F(al, g.Unique(al, b + std::wstring(words[(a * 11 + k * 5 + t * 3) % words.size()]), flac ? L"flac" : L"mp3"), sz[t], 1500);
                }
                g.F(al, L"cover.jpg", M(0.3 + g.U()), 1500);
            }
        }
    }
    // Documentos y escritorio
    {
        const uint32_t doc = g.D(ana, L"Documents");
        g.Bush(g.D(doc, L"Trabajo"), {L"Clientes", L"Informes", L"Presupuestos", L"Reuniones", L"Plantillas"}, 60, 640, G(2.1), Docs(), 1.4, 600);
        g.Bush(g.D(doc, L"Universidad"), {L"Primero", L"Segundo", L"Tercero", L"Cuarto", L"TFG"}, 80, 900, G(3.4), Docs(), 1.4, 2000);
        g.Many(g.D(doc, L"Facturas"), 240, M(210), L"Factura %04d", {L"pdf"}, 0.4, 1400, 1);
        g.Many(g.D(doc, L"Escaneos"), 160, M(820), L"Escaneo %03d", {L"pdf"}, 0.7, 1500, 1);
        g.Many(g.D(doc, L"Copias de WhatsApp"), 6, G(1.9), L"backup-%d", {L"zip"}, 0.5, 400, 2021);
        g.Bush(g.D(doc, L"Visual Studio 2022"), {L"Projects", L"Templates", L"Visualizers"}, 50, 700, M(640), Prog(), 1.3, 300);
        g.F(doc, L"desktop.ini", 402, 900, HS);
        g.Bush(g.D(ana, L"Desktop"), {}, 3, 34, G(1.2), Docs(), 1.6, 120);
    }
    // Proyectos de programación
    {
        static const List npm = {L"react", L"react-dom", L"lodash", L"typescript", L"@babel", L"webpack", L"eslint", L"@types", L"rxjs",
                                 L"core-js", L"esbuild", L"vite", L"postcss", L"tailwindcss", L"next", L"prettier", L"jest", L"@jest", L"axios",
                                 L"date-fns", L"sass", L"terser", L"rollup", L"@esbuild", L"caniuse-lite", L"@img", L"sharp", L"three",
                                 L"chart.js", L"@swc", L"@next", L"zod"};
        static const List git = {L"objects", L"refs", L"hooks", L"logs", L"info"};
        const uint32_t pj = g.D(ana, L"Proyectos");
        {
            const uint32_t u = g.D(pj, L"JuegoPlataformas");
            g.Bush(g.D(u, L"Assets"), {L"Scripts", L"Prefabs", L"Scenes", L"Art", L"Audio", L"Animations", L"Materials", L"UI", L"Plugins", L"Resources"},
                   420, 9200, G(6.8), Unity(), 1.6, 120);
            const uint32_t lib = g.D(u, L"Library");
            const uint32_t art = g.D(lib, L"Artifacts");
            for (int i = 0; i < 256; ++i) {
                wchar_t h[4];
                swprintf_s(h, L"%02x", i);
                g.Bush(g.D(art, h), {}, 0, 170, G(11.3) / 256, Hex(), 1.8, 30);
            }
            g.Bush(g.D(lib, L"PackageCache"),
                   {L"com.unity.render-pipelines.universal@17.0.3", L"com.unity.render-pipelines.core@17.0.3", L"com.unity.inputsystem@1.11.2",
                    L"com.unity.cinemachine@3.1.2", L"com.unity.2d.animation@10.1.4", L"com.unity.ugui@2.0.0", L"com.unity.burst@1.8.18",
                    L"com.unity.collections@2.5.1", L"com.unity.mathematics@1.3.2", L"com.unity.timeline@1.8.7", L"com.unity.shadergraph@17.0.3",
                    L"com.unity.test-framework@1.4.5", L"com.unity.ai.navigation@2.0.5"},
                   900, 11000, G(1.6), UnityPkg(), 1.3, 40);
            g.Bush(g.D(lib, L"Bee"), {L"artifacts", L"tundra"}, 60, 900, M(780), Hex(), 1.5, 5);
            g.Bush(g.D(lib, L"ScriptAssemblies"), {}, 0, 34, M(96), Prog(), 1.2, 5);
            g.Bush(g.D(lib, L"ShaderCache"), {}, 20, 1200, M(410), Hex(), 1.0, 20);
            const uint32_t pk = g.D(u, L"Packages");
            g.F(pk, L"manifest.json", 2100, 40);
            g.F(pk, L"packages-lock.json", 18400, 40);
            const uint32_t ps = g.D(u, L"ProjectSettings");
            for (const wchar_t* n : {L"ProjectSettings.asset", L"TagManager.asset", L"InputManager.asset", L"QualitySettings.asset",
                                     L"GraphicsSettings.asset", L"EditorBuildSettings.asset", L"Physics2DSettings.asset", L"AudioManager.asset",
                                     L"TimeManager.asset", L"ProjectVersion.txt", L"PackageManagerSettings.asset", L"URPProjectSettings.asset"})
                g.F(ps, n, 4000 + g.Next() % 60000, 60);
            g.Many(g.D(u, L"Logs"), 18, M(31), L"AssetImportWorker%d", {L"log"}, 0.8, 30, 0);
            g.Bush(g.D(u, L"UserSettings"), {}, 1, 6, 80000, Hex(), 1.0, 30);
            g.Bush(g.D(u, L"Builds"), {L"JuegoPlataformas_Data"}, 30, 260, G(1.8), Prog(), 1.6, 20);
            g.Bush(g.D(u, L".git", NF_HIDDEN), git, 260, 1400, G(2.4), Hex(), 2.2, 10);
            g.F(u, L"JuegoPlataformas.sln", 2800, 10);
            g.F(u, L"Assembly-CSharp.csproj", 64000, 10);
        }
        {
            const uint32_t w = g.D(pj, L"tienda-web");
            g.Bush(g.D(w, L"node_modules"), npm, 5200, 42000, G(1.4), Js(), 1.6, 90);
            g.Bush(g.D(w, L"src"), {L"components", L"pages", L"lib", L"styles", L"hooks"}, 40, 380, M(4.1), Js(), 1.0, 30);
            g.Bush(g.D(w, L"public"), {L"img", L"fonts"}, 6, 140, M(61), Media(), 1.2, 60);
            g.Bush(g.D(w, L".next"), {L"cache", L"server", L"static"}, 120, 2600, M(420), Js(), 1.6, 3);
            g.Bush(g.D(w, L".git", NF_HIDDEN), git, 260, 900, M(180), Hex(), 2.2, 3);
            for (const wchar_t* n : {L"package.json", L"next.config.js", L"tsconfig.json", L"README.md"}) g.F(w, n, 600 + g.Next() % 4000, 30);
            g.F(w, L"package-lock.json", 491000, 10);
        }
        {
            const uint32_t w = g.D(pj, L"panel-admin");
            g.Bush(g.D(w, L"node_modules"), npm, 3400, 28000, G(0.9), Js(), 1.6, 200);
            g.Bush(g.D(w, L"src"), {L"components", L"views", L"api", L"store"}, 30, 260, M(2.6), Js(), 1.0, 120);
            g.Bush(g.D(w, L"dist"), {L"assets"}, 2, 40, M(21), Js(), 1.0, 120);
            g.Bush(g.D(w, L".git", NF_HIDDEN), git, 120, 500, M(60), Hex(), 2.2, 120);
            g.F(w, L"package.json", 1900, 120);
            g.F(w, L"vite.config.ts", 640, 200);
        }
        {
            const uint32_t m = g.D(pj, L"app-movil");
            const uint32_t app = g.D(m, L"app");
            g.Bush(g.D(app, L"build"), {L"intermediates", L"generated", L"outputs", L"tmp", L"kotlin"}, 2200, 12000, G(2.3), Java(), 1.5, 12);
            g.Bush(g.D(app, L"src"), {L"main", L"test", L"androidTest"}, 120, 900, M(48), Java(), 1.2, 40);
            g.F(app, L"build.gradle.kts", 3400, 20);
            g.Bush(g.D(m, L".gradle"), {L"8.13", L"buildOutputCleanup", L"vcs-1"}, 40, 300, M(410), Hex(), 1.6, 12);
            g.Bush(g.D(m, L".git", NF_HIDDEN), git, 150, 600, M(96), Hex(), 2.2, 12);
            for (const wchar_t* n : {L"build.gradle.kts", L"settings.gradle.kts", L"gradlew", L"gradlew.bat", L"gradle.properties"})
                g.F(m, n, 500 + g.Next() % 8000, 60);
        }
        {
            static const List py = {L"numpy", L"pandas", L"torch", L"scipy", L"sklearn", L"matplotlib", L"pyarrow", L"transformers",
                                    L"tokenizers", L"PIL", L"jupyterlab", L"IPython", L"pip", L"setuptools", L"certifi", L"requests",
                                    L"urllib3", L"sympy", L"networkx", L"tqdm", L"numpy.libs", L"torch-2.8.0.dist-info"};
            const uint32_t a = g.D(pj, L"analisis-datos");
            g.Bush(g.Path(a, L".venv\\Lib\\site-packages"), py, 2600, 24000, G(2.8), Py(), 1.8, 120);
            g.Many(g.D(a, L"data"), 64, G(7.2), L"ventas_%02d", {L"csv", L"parquet"}, 1.0, 200, 1);
            g.Many(g.D(a, L"notebooks"), 23, M(84), L"análisis-%02d", {L"ipynb"}, 0.8, 200, 1);
            g.Many(g.D(a, L"modelos"), 8, G(1.6), L"modelo-v%d", {L"pt"}, 0.4, 150, 1);
            g.F(a, L"requirements.txt", 820, 200);
        }
        g.Bush(g.D(pj, L"web-personal"), {L"src", L"public", L"assets"}, 40, 600, M(210), Media(), 1.4, 400);
    }
    // AppData
    {
        const uint32_t ad = g.D(ana, L"AppData", NF_HIDDEN);
        const uint32_t loc = g.D(ad, L"Local");
        {
            const uint32_t dk = g.D(loc, L"Docker");
            g.F(g.Path(dk, L"wsl\\disk"), L"docker_data.vhdx", G(38), 0);
            g.Many(g.D(dk, L"log"), 30, M(64), L"com.docker.backend-%02d", {L"log"}, 0.8, 30, 1);
        }
        {
            const uint32_t pk = g.D(loc, L"Packages");
            g.F(g.Path(pk, L"CanonicalGroupLimited.Ubuntu24.04LTS_79rhkp1fndgsc\\LocalState"), L"ext4.vhdx", G(22), 0);
            g.Bush(g.Path(pk, L"5319275A.WhatsAppDesktop_cv1g1gvanyjgm\\LocalState"), {L"shared", L"sessions"}, 40, 5800, G(2.6), Media(), 1.6, 300);
            g.Bush(g.Path(pk, L"Microsoft.Windows.Photos_8wekyb3d8bbwe\\LocalState"), {}, 10, 400, M(310), Hex(), 1.4, 60);
            g.Bush(g.Path(pk, L"Microsoft.MinecraftUWP_8wekyb3d8bbwe\\LocalState"), {L"games"}, 60, 900, M(920), Hex(), 1.6, 90);
            g.Bush(g.D(pk, L"MicrosoftWindows.Client.CBS_cw5n1h2txyewy"), {L"LocalState", L"TempState"}, 10, 120, M(96), Hex(), 1.2, 30);
            g.Bush(g.D(pk, L"Microsoft.WindowsTerminal_8wekyb3d8bbwe"), {L"LocalState"}, 2, 8, M(1.2), Hex(), 1.0, 30);
        }
        g.Bush(g.D(loc, L"Temp"), {}, 140, 3200, G(4.3), Temp(), 2.0, 120);
        {
            const uint32_t ud = g.Path(loc, L"Google\\Chrome\\User Data");
            for (const Sized& p : {Sized{L"Default", 1.4, 0}, {L"Profile 1", 0.5, 0}}) {
                const uint32_t pr = g.D(ud, p.name);
                const double gb = p.mb;  // aquí, GB
                g.Many(g.Path(pr, L"Cache\\Cache_Data"), (int)(gb * 9000), G(gb), L"f_%06x", {L""}, 1.6, 30);
                g.Many(g.Path(pr, L"Code Cache\\js"), (int)(gb * 2200), G(gb * 0.28), L"%08x_0", {L""}, 1.4, 30);
                g.Many(g.D(pr, L"GPUCache"), 5, G(gb * 0.014), L"data_%d", {L""}, 0.5, 5, 0);
                g.Bush(pr, {L"IndexedDB", L"Service Worker", L"Local Storage", L"Session Storage", L"Extensions"}, 60, 900, G(gb * 0.7), Hex(), 1.6, 60);
                g.F(pr, L"History", M(60 * gb), 0);
                g.F(pr, L"Preferences", 180000, 0);
            }
            g.Many(g.D(ud, L"ShaderCache"), 6, M(31), L"data_%d", {L""}, 0.5, 20, 0);
            g.Many(g.D(ud, L"GrShaderCache"), 6, M(20), L"data_%d", {L""}, 0.5, 20, 0);
        }
        {
            const uint32_t msl = g.D(loc, L"Microsoft");
            const uint32_t ud = g.Path(msl, L"Edge\\User Data");
            const uint32_t pr = g.D(ud, L"Default");
            g.Many(g.Path(pr, L"Cache\\Cache_Data"), 6800, M(920), L"f_%06x", {L""}, 1.6, 30);
            g.Many(g.Path(pr, L"Code Cache\\js"), 1900, M(256), L"%08x_0", {L""}, 1.4, 30);
            g.Many(g.D(pr, L"GPUCache"), 5, M(10), L"data_%d", {L""}, 0.5, 5, 0);
            g.Bush(pr, {L"IndexedDB", L"Service Worker", L"Local Storage"}, 30, 500, M(510), Hex(), 1.6, 60);
            g.Many(g.D(ud, L"ShaderCache"), 6, M(20), L"data_%d", {L""}, 0.5, 20, 0);
            const uint32_t win = g.D(msl, L"Windows");
            const uint32_t ex = g.D(win, L"Explorer");
            for (const Sized& f : {Sized{L"thumbcache_16.db", 4, 1}, {L"thumbcache_32.db", 21, 1}, {L"thumbcache_48.db", 32, 1}, {L"thumbcache_96.db", 128, 1},
                                   {L"thumbcache_256.db", 331, 1}, {L"thumbcache_768.db", 40, 3}, {L"thumbcache_1280.db", 92, 2}, {L"thumbcache_1920.db", 12, 9},
                                   {L"thumbcache_2560.db", 52, 4}, {L"thumbcache_custom.db", 1, 30}, {L"thumbcache_exif.db", 0.3, 30}, {L"thumbcache_idx.db", 1, 1},
                                   {L"thumbcache_sr.db", 1, 30}, {L"thumbcache_wide.db", 0.1, 30}, {L"iconcache_16.db", 1, 2}, {L"iconcache_32.db", 2, 2},
                                   {L"iconcache_48.db", 2, 2}, {L"iconcache_256.db", 8, 2}, {L"iconcache_idx.db", 0.5, 1}})
                g.F(ex, f.name, M(f.mb), f.age);
            const uint32_t wer = g.D(win, L"WER");
            Wer(g, g.D(wer, L"ReportArchive"), 5, M(31));
            Wer(g, g.D(wer, L"ReportQueue"), 2, M(19));
            g.Bush(g.D(win, L"INetCache"), {L"IE", L"Content.Outlook"}, 12, 900, M(150), Hex(), 1.6, 60);
            g.Bush(g.D(msl, L"OneDrive"), {L"25.214.1109.0001", L"logs"}, 30, 300, M(310), Prog(), 1.4, 20);
        }
        {
            const uint32_t cd = g.D(loc, L"CrashDumps");
            g.F(cd, L"Unity.exe.24816.dmp", M(214), 40);
            g.F(cd, L"OdiseaEstelar-Win64-Shipping.exe.10232.dmp", M(92), 25);
            g.F(cd, L"explorer.exe.6620.dmp", M(31), 70);
            g.F(cd, L"Code.exe.15400.dmp", M(21), 12);
        }
        {
            const uint32_t npm = g.D(loc, L"npm-cache");
            const uint32_t sha = g.Path(npm, L"_cacache\\content-v2\\sha512");
            for (int i = 0; i < 256; ++i) {
                wchar_t h[4];
                swprintf_s(h, L"%02x", i);
                g.Bush(g.D(sha, h), {}, 18, 110, G(3.3) / 256, Hex(), 1.8, 400);
            }
            g.Bush(g.Path(npm, L"_cacache\\index-v5"), {}, 256, 3000, M(300), Hex(), 1.2, 400);
        }
        g.Bush(g.Path(loc, L"Unity\\cache"), {L"packages", L"npm", L"bee", L"upm"}, 300, 2600, G(2.9), UnityPkg(), 1.5, 120);
        g.Bush(g.Path(loc, L"NuGet\\v3-cache"), {}, 120, 1800, M(512), Hex(), 1.4, 90);
        {
            const uint32_t nv = g.D(loc, L"NVIDIA");
            g.Many(g.D(nv, L"DXCache"), 2400, M(1600), L"%08x", {L"nvph", L"toc"}, 1.2, 60);
            g.Bush(g.D(nv, L"GLCache"), {}, 12, 200, M(62), Hex(), 1.2, 60);
        }
        g.Bush(g.D(loc, L"D3DSCache"), {}, 40, 220, M(410), Hex(), 1.3, 60);
        g.Bush(g.Path(loc, L"JetBrains\\Rider2025.2"), {L"caches", L"index", L"log", L"tmp", L"resharper-host"}, 400, 7000, G(2.1), Hex(), 1.8, 30);
        g.Bush(g.Path(loc, L"Spotify\\Data"), {}, 200, 2400, G(2.9), Hex(), 0.8, 120);
        {
            const uint32_t pg = g.D(loc, L"Programs");
            g.Bush(g.D(pg, L"Microsoft VS Code"), {L"resources", L"locales", L"bin"}, 500, 4200, M(430), Js(), 1.6, 20);
            g.Bush(g.Path(pg, L"Python\\Python313"), {L"Lib", L"DLLs", L"Scripts", L"include", L"libs", L"tcl"}, 300, 4600, M(112), Py(), 1.2, 85);
        }
        g.Bush(g.D(loc, L"Discord"), {L"app-1.0.9213", L"packages"}, 60, 700, M(520), Prog(), 1.5, 10);
        g.Bush(g.Path(loc, L"pip\\cache"), {L"http-v2", L"wheels"}, 256, 1600, M(700), Hex(), 1.6, 120);
        g.Bush(g.D(loc, L"Adobe"), {}, 40, 600, M(610), Hex(), 1.4, 60);
        g.F(loc, L"IconCache.db", M(2.1), 2, NF_HIDDEN);
        g.Bush(g.D(ad, L"LocalLow"), {L"Sun", L"Unity", L"Microsoft"}, 20, 160, M(52), Hex(), 1.4, 200);
        const uint32_t rm = g.D(ad, L"Roaming");
        g.Bush(g.D(rm, L"Code"), {L"User", L"CachedData", L"Cache", L"logs", L"CachedExtensionVSIXs"}, 300, 3400, G(1.1), Hex(), 1.7, 20);
        g.Bush(g.D(rm, L"Adobe"), {L"Adobe Premiere Pro", L"After Effects", L"Adobe Photoshop 2025"}, 80, 900, M(810), Hex(), 1.6, 60);
        g.Bush(g.D(rm, L"discord"), {L"Cache", L"Code Cache", L"Local Storage"}, 20, 600, M(300), Hex(), 1.5, 10);
        g.Bush(g.D(rm, L"Microsoft"), {L"Windows", L"Teams", L"Excel", L"Word"}, 60, 500, M(62), Hex(), 1.4, 60);
        g.Bush(g.D(rm, L"JetBrains"), {L"Rider2025.2"}, 40, 400, M(210), Hex(), 1.4, 20);
        g.Bush(g.D(rm, L"obs-studio"), {L"basic", L"logs", L"plugin_config"}, 10, 120, M(31), Hex(), 1.2, 30);
    }
    // Emuladores de Android, cachés de programación y el resto del perfil
    {
        const uint32_t an = g.D(ana, L".android");
        const uint32_t avd = g.D(an, L"avd");
        const uint32_t p8 = g.D(avd, L"Pixel_8_API_35.avd");
        g.F(p8, L"userdata-qemu.img", G(6.2), 20);
        g.F(p8, L"cache.img", M(66), 20);
        g.F(p8, L"sdcard.img", M(512), 20);
        g.F(p8, L"encryptionkey.img", M(18), 20);
        g.F(g.Path(p8, L"snapshots\\default_boot"), L"ram.bin", G(2.1), 20);
        g.F(p8, L"config.ini", 2100, 300);
        g.F(p8, L"hardware-qemu.ini", 3300, 20);
        const uint32_t pt = g.D(avd, L"Pixel_Tablet_API_34.avd");
        g.F(pt, L"userdata-qemu.img", G(2.4), 90);
        g.F(pt, L"cache.img", M(66), 90);
        g.F(pt, L"sdcard.img", M(300), 90);
        g.F(pt, L"config.ini", 2000, 400);
        g.F(avd, L"Pixel_8_API_35.ini", 120, 300);
        g.F(avd, L"Pixel_Tablet_API_34.ini", 124, 400);
        g.F(an, L"adbkey", 1704, 500);
        g.F(an, L"adbkey.pub", 717, 500);
        g.Bush(g.D(an, L"cache"), {}, 2, 30, M(4), Hex(), 1.0, 60);
    }
    g.Bush(g.Path(ana, L".nuget\\packages"),
           {L"newtonsoft.json", L"microsoft.extensions.logging", L"microsoft.entityframeworkcore", L"system.text.json", L"serilog", L"xunit",
            L"moq", L"automapper", L"dapper", L"npgsql", L"mysqlconnector", L"microsoft.aspnetcore.app.ref", L"microsoft.netcore.app.ref",
            L"microsoft.windowsdesktop.app.ref", L"microsoft.codeanalysis.csharp", L"fluentassertions", L"polly", L"mediatr",
            L"swashbuckle.aspnetcore", L"grpc.tools"},
           3200, 15000, G(4.1), Prog(), 1.7, 300);
    {
        const uint32_t gr = g.D(ana, L".gradle");
        g.Bush(g.D(gr, L"caches"), {L"modules-2", L"transforms-4", L"8.13", L"jars-9", L"build-cache-1"}, 2400, 16000, G(1.8), Java(), 1.7, 200);
        g.Bush(g.Path(gr, L"wrapper\\dists"), {L"gradle-8.13-bin", L"gradle-8.9-bin"}, 80, 900, M(620), Java(), 1.3, 300);
        g.Bush(g.D(gr, L"daemon"), {}, 4, 60, M(110), Temp(), 1.2, 30);
    }
    g.Bush(g.Path(ana, L".vscode\\extensions"),
           {L"ms-dotnettools.csharp-2.93.22-win32-x64", L"ms-python.python-2025.18.0-win32-x64", L"esbenp.prettier-vscode-11.0.0",
            L"dbaeumer.vscode-eslint-3.0.16", L"github.copilot-1.388.0", L"ms-vscode.cpptools-1.28.3-win32-x64",
            L"bradlc.vscode-tailwindcss-0.14.28", L"ms-azuretools.vscode-docker-2.0.0", L"eamodio.gitlens-17.6.2",
            L"visualstudiotoolsforunity.vstuc-1.1.3"},
           2200, 22000, G(0.9), Js(), 1.6, 120);
    g.Bush(g.D(ana, L"Saved Games"), {L"Odisea Estelar", L"Reino de Piedra", L"Pequeños Mundos"}, 6, 60, M(210), Hex(), 1.4, 60);
    for (const wchar_t* n : {L"Contacts", L"Favorites", L"Links", L"Searches", L"3D Objects", L"OneDrive"}) g.D(ana, n);
    g.F(ana, L"NTUSER.DAT", M(7.5), 0, NF_HIDDEN);
    g.F(ana, L"ntuser.dat.LOG1", M(2.1), 0, HS);
    g.F(ana, L"ntuser.dat.LOG2", M(1.5), 0, HS);
    g.F(ana, L"ntuser.ini", 20, 900, HS);
}

void BuildWindows(Gen& g, uint32_t R) {
    const uint32_t W = g.D(R, L"Windows");
    // WinSxS: miles de componentes «amd64_microsoft-windows-…_31bf3856ad364e35_10.0.26100.…»
    {
        const uint32_t sxs = g.D(W, L"WinSxS");
        static const List arch = {L"amd64", L"amd64", L"amd64", L"wow64", L"x86", L"msil"};
        std::vector<uint32_t> comps;
        for (int i = 0; i < 7000; ++i) {
            std::wstring comp = g.Pick(Win().stems);
            for (wchar_t& c : comp) c = (wchar_t)towlower(c);
            wchar_t b[200];
            swprintf_s(b, L"%s_microsoft-windows-%s_31bf3856ad364e35_10.0.26100.%d_none_%s", g.Pick(arch), comp.c_str(), g.I(1, 7462),
                       g.HexName(16).c_str());
            comps.push_back(g.D(sxs, b));
        }
        g.Spread(comps, 0, 42000, G(9.0), Win(), 1.6, 400);
        g.Many(g.D(sxs, L"Manifests"), 12000, M(310), L"amd64_microsoft-windows-%05d", {L"manifest"}, 0.8, 400, 1);
        g.Bush(g.D(sxs, L"Backup"), {}, 0, 20, M(2), Win(), 1.0, 400);
        g.D(sxs, L"Temp");
    }
    {
        const uint32_t s32 = g.D(W, L"System32");
        g.Bush(s32, {}, 0, 4200, G(3.1), Win(), 1.6, 300);
        static const List infs = {L"nvdmui", L"nvltsi", L"iastorvd", L"netrtwlane", L"hdaudio", L"usbxhci", L"bthpan", L"intcaudiobus",
                                  L"rt640x64", L"e1d68x64", L"ibtusb", L"nvhda", L"rtkvhd64", L"igdlh64", L"msdmo", L"wvmic"};
        std::vector<uint32_t> fr;
        const uint32_t frd = g.Path(s32, L"DriverStore\\FileRepository");
        for (int i = 0; i < 900; ++i) fr.push_back(g.D(frd, std::wstring(g.Pick(infs)) + L".inf_amd64_" + g.HexName(16)));
        g.Spread(fr, 0, 9000, G(2.6), Win(), 1.8, 400);
        g.Bush(s32, {}, 700, 9000, G(1.4), Win(), 1.5, 300);
    }
    g.Bush(g.D(W, L"SysWOW64"), {L"downlevel", L"en-US", L"es-ES", L"wbem", L"WindowsPowerShell", L"Speech"}, 160, 3600, G(1.6), Win(), 1.5, 300);
    {
        const uint32_t ins = g.D(W, L"Installer", NF_HIDDEN);
        g.Many(ins, 150, G(5.6), L"%x", {L"msi", L"msp"}, 1.0, 900, 0x1a2b3c);
        g.Bush(g.D(ins, L"$PatchCache$", NF_HIDDEN), {L"Managed"}, 40, 300, M(610), WinUpdate(), 1.4, 900);
        for (int i = 0; i < 60; ++i) g.Bush(g.D(ins, g.Guid()), {}, 0, 2, 90000, Win(), 0.5, 900);
    }
    {
        const uint32_t sd = g.D(W, L"SoftwareDistribution");
        g.Bush(g.D(sd, L"Download"), {}, 36, 400, G(3.1), WinUpdate(), 1.8, 60);
        g.F(g.D(sd, L"DataStore"), L"DataStore.edb", M(210), 0);
        g.Bush(g.D(sd, L"PostRebootEventCache.V2"), {}, 0, 4, 9000, Hex(), 0.5, 60);
    }
    g.Bush(g.Path(W, L"ServiceProfiles\\NetworkService\\AppData\\Local\\Microsoft\\Windows\\DeliveryOptimization\\Cache"), {}, 30, 120, M(512),
           WinUpdate(), 1.6, 30);
    g.Bush(g.D(W, L"Temp"), {L"MpCmdRun", L"WinGet", L"Diagnostics", L"Crashpad"}, 60, 900, G(1.2), Temp(), 1.9, 90);
    {
        const uint32_t lkr = g.D(W, L"LiveKernelReports");
        const uint32_t wd = g.D(lkr, L"WATCHDOG");
        g.F(wd, L"WATCHDOG-20261103-2214.dmp", M(612), 36);
        g.F(wd, L"WATCHDOG-20260917-0931.dmp", M(498), 83);
        g.F(lkr, L"USBXHCI-20260722-1802.dmp", M(402), 140);
        g.F(lkr, L"PoW32kWatchdog-20260611-2340.dmp", M(434), 180);
    }
    g.Many(g.D(W, L"Minidump"), 3, M(4.6), L"1103%02d-12546-01", {L"dmp"}, 0.3, 60, 26);
    g.Many(g.D(W, L"Fonts"), 420, M(610), L"font%03d", {L"ttf", L"ttf", L"ttc", L"fon"}, 1.0, 900, 1);
    g.Many(g.D(W, L"Prefetch"), 256, M(61), L"PROGRAMA-%08X", {L"pf"}, 0.6, 30, 0x2F1A0000);
    struct WD { const wchar_t* n; double mb; int nd, nf; };
    for (const WD& d : {WD{L"assembly", 410, 900, 2600}, {L"Microsoft.NET", 1120, 700, 5200}, {L"servicing", 520, 400, 6000},
                        {L"SystemApps", 610, 300, 3000}, {L"SystemResources", 590, 200, 1400}, {L"Logs", 310, 40, 300}, {L"INF", 120, 60, 1700},
                        {L"Panther", 22, 4, 40}, {L"Boot", 48, 30, 260}, {L"Globalization", 31, 20, 160}, {L"IME", 96, 60, 500},
                        {L"ImmersiveControlPanel", 28, 30, 260}, {L"Media", 21, 4, 120}, {L"Resources", 84, 40, 300}, {L"ShellExperiences", 9, 6, 60},
                        {L"UUS", 78, 20, 200}, {L"PolicyDefinitions", 41, 8, 900}, {L"diagnostics", 12, 30, 200}, {L"Help", 3, 4, 20},
                        {L"Speech", 46, 20, 160}, {L"Web", 34, 10, 60}, {L"apppatch", 8, 4, 30}, {L"Containers", 160, 20, 140}})
        g.Bush(g.D(W, d.n), {}, d.nd, d.nf, M(d.mb), Win(), 1.4, 300);
    for (const Sized& f : {Sized{L"explorer.exe", 5.4, 30}, {L"HelpPane.exe", 1.1, 300}, {L"bfsvc.exe", 0.08, 300}, {L"splwow64.exe", 0.16, 300},
                           {L"regedit.exe", 0.36, 300}, {L"win.ini", 0.0001, 900}, {L"system.ini", 0.0002, 900}, {L"WindowsUpdate.log", 0.0003, 30},
                           {L"WMSysPr9.prx", 0.31, 900}})
        g.F(W, f.name, M(f.mb), f.age);
}

// El disco entero, ya sumado y ordenado. Se genera una vez (unos cientos de milisegundos) y no cambia.
const Tree& Full() {
    static const Tree full = [] {
        Tree t;
        Gen g(t);
        const uint32_t R = t.Add(NONE, L"C:\\", NF_DIR);
        BuildRoot(g, R);
        BuildProgramFiles(g, R);
        BuildProgramFilesX86(g, R);
        BuildProgramData(g, R);
        {
            const uint32_t users = g.D(R, L"Users");
            BuildUser(g, users);
            g.Bush(g.D(users, L"Public"), {L"Documents", L"Desktop", L"Downloads", L"Music", L"Pictures", L"Videos", L"Libraries"}, 10, 30, M(96),
                   Lnk(), 1.2, 400);
            g.Bush(g.D(users, L"Default", NF_HIDDEN), {L"AppData", L"Desktop", L"Documents", L"Downloads"}, 30, 80, M(9), Prog(), 1.2, 900);
            g.F(users, L"desktop.ini", 174, 900, HS);
        }
        BuildWindows(g, R);
        t.rootPath = L"C:\\";
        t.method = L"MFT";
        t.isVolume = true;
        t.volTotal = kVolTotal;
        t.volUsed = std::min(g.sum + kHidden, kVolTotal - G(20));
        t.Finalize();
        t.seconds = 2.6;
        t.timing.clear();
        return t;
    }();
    return full;
}

// Nodo de una ruta («C:\Users\Ana\Downloads») en el disco inventado
uint32_t Find(const Tree& t, std::wstring_view path) {
    if (path.size() < 3 || _wcsnicmp(path.data(), L"C:\\", 3) != 0) return NONE;
    uint32_t n = 0;
    std::wstring_view rest = path.substr(3);
    while (!rest.empty()) {
        const size_t s = rest.find(L'\\');
        const std::wstring_view part = rest.substr(0, s);
        uint32_t next = NONE;
        for (uint32_t c : t.Children(n)) {
            const std::wstring_view nm = t.Name(c);
            if (nm.size() == part.size() && _wcsnicmp(nm.data(), part.data(), part.size()) == 0) {
                next = c;
                break;
            }
        }
        if (next == NONE) return NONE;
        n = next;
        if (s == std::wstring_view::npos) break;
        rest = rest.substr(s + 1);
    }
    return n;
}

bool Match(std::wstring_view name, const wchar_t* spec) { return PathMatchSpecW(std::wstring(name).c_str(), spec) != FALSE; }

}  // namespace

std::unique_ptr<Tree> DemoWalk(const std::wstring& path, ScanProgress& prog, std::wstring& err) {
    const Tree& f = Full();
    const uint32_t src = Find(f, path);
    if (src == NONE || !f.nodes[src].isDir()) {
        err = L"En la demostración no existe " + path + L".";
        return nullptr;
    }
    auto t = std::make_unique<Tree>();
    t->rootPath = path;
    t->method = L"Modo normal";
    t->Add(NONE, path, NF_DIR);
    std::vector<std::pair<uint32_t, uint32_t>> st{{src, 0}};
    while (!st.empty()) {
        const auto [s, d] = st.back();
        st.pop_back();
        for (uint32_t c : f.Children(s)) {
            const Node& n = f.nodes[c];
            if (n.flags & NF_UNACC) continue;
            const uint32_t i = t->Add(d, f.Name(c), (uint16_t)(n.flags & ~NF_OPEN));
            if (n.isDir()) {
                st.push_back({c, i});
            } else {
                Node& m = t->nodes[i];
                m.size = n.size, m.alloc = n.alloc, m.mtime = n.mtime;
            }
        }
    }
    prog.items = t->nodes.size();
    return t;
}

std::unique_ptr<Tree> DemoScan(const std::wstring& target0, ScanProgress& prog, std::wstring& err) {
    const std::wstring target = NormalizeTarget(target0);
    if (!IsDriveRoot(target)) {
        auto t = DemoWalk(target, prog, err);
        if (!t) return nullptr;
        prog.phase = 1;
        t->Finalize();
        t->seconds = 0.4;
        return t;
    }
    if (_wcsicmp(target.c_str(), L"C:\\") != 0) {
        err = L"En la demostración solo está el disco C:.";
        return nullptr;
    }
    // Como la lectura de la MFT, para que se vea el progreso
    const Tree& f = Full();
    prog.mft = true;
    prog.total = M(1229);
    for (int i = 1; i <= 25; ++i) {
        if (prog.cancel) {
            err = L"Cancelado";
            return nullptr;
        }
        Sleep(40);
        prog.done = prog.total * i / 25;
        prog.items = f.Items() * i / 25;
    }
    prog.phase = 1;
    return std::make_unique<Tree>(f);
}

VolInfo DemoVolInfo(const std::wstring& root) {
    VolInfo v;
    v.root = root;
    const wchar_t d = root.empty() ? 0 : (wchar_t)towupper(root[0]);
    if (d == L'C') {
        v.root = L"C:\\", v.fs = L"NTFS", v.type = DRIVE_FIXED, v.ok = true;
        v.total = kVolTotal;
        v.free = kVolTotal - Full().volUsed;
    } else if (d == L'D') {
        v.root = L"D:\\", v.label = L"Datos", v.fs = L"NTFS", v.type = DRIVE_FIXED, v.ok = true;
        v.total = 2000396746752ull;
        v.free = 1187029114880ull;
    }
    return v;
}

std::vector<VolInfo> DemoDrives() { return {DemoVolInfo(L"C:\\"), DemoVolInfo(L"D:\\")}; }

void DemoCatalog(std::vector<CleanItem>& v) {
    const std::wstring loc = kUser + L"\\AppData\\Local";
    auto src = [](CleanItem& it, const std::wstring& label, const std::vector<std::wstring>& dirs, const wchar_t* pattern = L"*") {
        CleanSource s;
        s.label = label.empty() ? dirs[0] : label;
        for (const std::wstring& d : dirs) s.dirs.push_back({d, pattern, true, false});
        it.src.push_back(std::move(s));
    };
    for (CleanItem& it : v) {
        it.inUse.clear();
        if (it.kind != CleanKind::Files) continue;  // papelera, hibernación, instantáneas y WinSxS ya no llevan rutas del perfil
        it.src.clear();
        const std::wstring& id = it.id;
        if (id == L"utemp") {
            src(it, L"%TEMP%  (" + loc + L"\\Temp)", {loc + L"\\Temp"});
        } else if (id == L"wtemp") {
            src(it, L"", {L"C:\\Windows\\Temp"});
        } else if (id == L"wu") {
            src(it, L"", {L"C:\\Windows\\SoftwareDistribution\\Download"});
            src(it, L"Caché de Optimización de distribución",
                {L"C:\\Windows\\ServiceProfiles\\NetworkService\\AppData\\Local\\Microsoft\\Windows\\DeliveryOptimization\\Cache"});
        } else if (id == L"dumps") {
            src(it, L"", {loc + L"\\CrashDumps"});
            src(it, L"Informes de errores de Windows (los tuyos)",
                {loc + L"\\Microsoft\\Windows\\WER\\ReportArchive", loc + L"\\Microsoft\\Windows\\WER\\ReportQueue"});
        } else if (id == L"wer") {
            src(it, L"", {L"C:\\Windows\\LiveKernelReports"});
            src(it, L"", {L"C:\\Windows\\Minidump"});
            src(it, L"Informes de errores de Windows (del sistema)",
                {L"C:\\ProgramData\\Microsoft\\Windows\\WER\\ReportArchive", L"C:\\ProgramData\\Microsoft\\Windows\\WER\\ReportQueue"});
        } else if (id == L"web") {
            const std::wstring ch = loc + L"\\Google\\Chrome\\User Data", ed = loc + L"\\Microsoft\\Edge\\User Data";
            std::vector<std::wstring> c, e;
            for (const wchar_t* p : {L"\\Default\\", L"\\Profile 1\\"})
                for (const wchar_t* d : {L"Cache", L"Code Cache", L"GPUCache"}) c.push_back(ch + p + d);
            c.push_back(ch + L"\\ShaderCache");
            c.push_back(ch + L"\\GrShaderCache");
            for (const wchar_t* d : {L"Cache", L"Code Cache", L"GPUCache"}) e.push_back(ed + L"\\Default\\" + d);
            e.push_back(ed + L"\\ShaderCache");
            src(it, L"Chrome: Cache, Code Cache y GPUCache de 2 perfiles", c);
            src(it, L"Edge: Cache, Code Cache y GPUCache de 1 perfil", e);
            it.desc = L"Chrome y Edge. No toca historial, contraseñas ni sesiones.";
            it.rule = L"Solo las carpetas de caché de cada perfil.";
        } else if (id == L"shader") {
            src(it, L"NVIDIA", {loc + L"\\NVIDIA\\DXCache", loc + L"\\NVIDIA\\GLCache"});
            src(it, L"DirectX", {loc + L"\\D3DSCache"});
            src(it, L"Steam", {L"C:\\Program Files (x86)\\Steam\\steamapps\\shadercache"});
            it.desc = L"NVIDIA, DirectX y Steam. Los juegos la vuelven a crear al arrancar.";
        } else if (id == L"thumbs") {
            src(it, loc + L"\\Microsoft\\Windows\\Explorer\\thumbcache_*.db", {loc + L"\\Microsoft\\Windows\\Explorer"}, L"thumbcache_*.db");
        } else if (id == L"dev") {
            for (const auto& [name, path] : {std::pair<const wchar_t*, std::wstring>{L"npm", loc + L"\\npm-cache"},
                                             {L"Gradle", kUser + L"\\.gradle\\caches"},
                                             {L"Unity", loc + L"\\Unity\\cache"},
                                             {L"NuGet", kUser + L"\\.nuget\\packages"},
                                             {L"NuGet", loc + L"\\NuGet\\v3-cache"},
                                             {L"pip", loc + L"\\pip\\cache"}})
                src(it, std::wstring(name) + L": " + path, {path});
            it.desc = L"npm, Gradle, Unity, NuGet y pip. Se vuelven a descargar cuando hagan falta.";
        }
    }
}

void DemoMeasure(CleanItem& it) {
    const Tree& f = Full();
    Sleep(150 + (DWORD)(std::hash<std::wstring>{}(it.id) % 700));  // que no salgan todas a la vez
    it.bytes = it.files = it.keep = 0;
    it.denied = false;
    switch (it.kind) {
        case CleanKind::Files:
            for (CleanSource& s : it.src) {
                s.bytes = s.files = s.keep = 0;
                s.denied = false;
                for (const CleanDir& d : s.dirs) {
                    const uint32_t n = Find(f, d.path);
                    if (n == NONE) continue;
                    if (d.pattern == L"*") {
                        s.bytes += f.nodes[n].alloc;
                        s.files += f.nodes[n].isDir() ? f.nodes[n].files : 1;
                    } else {
                        for (uint32_t c : f.Children(n))
                            if (!f.nodes[c].isDir() && Match(f.Name(c), d.pattern.c_str())) s.bytes += f.nodes[c].alloc, ++s.files;
                    }
                }
                if (it.minAgeHours > 0) {  // lo de las últimas horas se queda
                    s.keep = s.bytes / 25;
                    s.bytes -= s.keep;
                    s.files -= s.files / 30;
                }
                it.bytes += s.bytes, it.files += s.files, it.keep += s.keep;
            }
            break;
        case CleanKind::RecycleBin:
            if (const uint32_t b = Find(f, L"C:\\$Recycle.Bin"); b != NONE)
                for (uint32_t sid : f.Children(b))
                    if (f.nodes[sid].isDir())
                        for (uint32_t c : f.Children(sid))
                            if (f.Name(c).starts_with(L"$R")) it.bytes += f.nodes[c].size, ++it.files;
            break;
        case CleanKind::Hibernation:
            if (const uint32_t h = Find(f, L"C:\\hiberfil.sys"); h != NONE) it.bytes = f.nodes[h].size, it.files = 1;
            break;
        case CleanKind::RestorePoints: {
            uint64_t used = 0, n = 0;
            if (const uint32_t s = Find(f, L"C:\\System Volume Information"); s != NONE)
                for (uint32_t c : f.Children(s))
                    if (f.Name(c).find(L"}{3808876b") != std::wstring_view::npos) used += f.nodes[c].alloc, ++n;
            it.keep = n ? used / n : used;
            it.bytes = n >= 2 ? used - it.keep : 0;
            break;
        }
        case CleanKind::ComponentStore: break;
    }
    if (it.kind != CleanKind::Files && !it.src.empty()) {
        it.src[0].bytes = it.bytes, it.src[0].files = it.kind == CleanKind::RestorePoints ? 0 : it.files;
        it.src[0].keep = it.keep, it.src[0].denied = it.denied;
    }
    it.measured = true;
}

std::vector<CleanInfo> DemoInfos() {
    const Tree& f = Full();
    std::vector<CleanInfo> out;
    const std::wstring loc = kUser + L"\\AppData\\Local";
    auto add = [&](const std::wstring& name, const std::wstring& desc, const std::wstring& path) {
        if (const uint32_t n = Find(f, path); n != NONE) {
            const Node& nd = f.nodes[n];
            out.push_back({name, desc, path, nd.alloc, nd.isDir() ? nd.files : 1, nd.isDir()});
        }
    };
    add(L"Disco de Docker", L"No encoge solo al borrar imágenes: límpialo y compáctalo desde Docker.", loc + L"\\Docker\\wsl\\disk\\docker_data.vhdx");
    add(L"Disco de WSL (Ubuntu24.04LTS)", L"Linux dentro de Windows: el disco no encoge solo al borrar dentro.",
        loc + L"\\Packages\\CanonicalGroupLimited.Ubuntu24.04LTS_79rhkp1fndgsc\\LocalState\\ext4.vhdx");
    add(L"Emuladores de Android", L"Bórralos desde Android Studio si ya no los usas.", kUser + L"\\.android\\avd");
    const std::wstring down = kUser + L"\\Downloads";
    if (const uint32_t d = Find(f, down); d != NONE) {
        CleanInfo ci{L"Instaladores e ISO en Descargas", L"Si ya instalaste el programa, el instalador sobra.", down, 0, 0, true};
        for (uint32_t c : f.Children(d))
            if (!f.nodes[c].isDir() && (Match(f.Name(c), L"*.iso") || Match(f.Name(c), L"*.exe") || Match(f.Name(c), L"*.msi")))
                ci.bytes += f.nodes[c].alloc, ++ci.files;
        if (ci.files) out.push_back(ci);
    }
    Sleep(500);
    return out;
}

void DemoRun(CleanItem& it, CleanProgress& p) {
    it.freed = it.skipped = it.skippedBytes = 0;
    it.error.clear();
    const bool dism = it.kind == CleanKind::ComponentStore;
    const uint64_t total = dism ? G(1.9) : it.bytes;
    const int steps = dism ? 40 : 15;
    for (int i = 1; i <= steps; ++i) {
        Sleep(70);
        p.bytes = total * i / steps;
        p.files = it.files * i / steps;
    }
    it.freed = total;
}

#endif
