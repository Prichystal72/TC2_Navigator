/**
 * TC2 Navigator (version: see version.h) - project tree navigation for TwinCAT 2 PLC Control
 *
 * Principle:
 *  - The project tree (ListBox id 11) is owner-drawn; the ItemData of each item is a pointer
 *    to an internal TwinCAT node. A node holds an array of pointers to ALL its children, even
 *    when the folder is collapsed -> the whole tree is read from memory (ReadProcessMemory) in a few ms.
 *  - No cache, no indexes: an item is located in the ListBox by its node pointer.
 *  - Only the path to the target is expanded (click on the +/- box; this does not open the POU).
 *
 * Runs without a window as a tray icon (right-click: auto mode, settings, open log, quit).
 *
 * Default keys, changeable in Settings (work only while TwinCAT is in the foreground, quit everywhere):
 *   Ctrl+Shift+A  - select the currently open unit in the tree and turn the auto mode on
 *   Ctrl+Shift+D  - turn the auto mode off (auto mode = select the unit whenever the active editor changes;
 *                   it is on after the start)
 *   Ctrl+Shift+F  - global search in the whole project (skips the object selection)
 *   Ctrl+Shift+Q  - quit the navigator
 *   Ctrl+Shift+W  - SFC: from the selected step/transition into its code, and back to the box in the chart
 *   Ctrl+Shift+S  - find in the project tree by name (Enter = select, Ctrl+Enter = open)
 * Mouse:
 *   double-click on a line in the Messages window -> TwinCAT opens the unit -> it is selected in the tree
 *
 * Build: build32.bat / build64.bat, installer: make_release.bat
 */

#include <windows.h>
#include <shellapi.h>
#include <commctrl.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdbool.h>
#include "version.h"

// ---------------------------------------------------------------- constants
#define TREE_LB_ID        11      // ListBox with the project tree
#define MSG_LB_ID         12      // ListBox of the Messages window
#define CMD_GLOBAL_SEARCH 45113   // Project -> Global Search...
#define CMD_FIND          45057   // Edit -> Find... (marks the step/transition name in an SFC chart)
#define CMD_SFC_ZOOM      47653   // Extras -> Zoom Action/Transition

// indexes of the DWORD fields in a tree node
#define N_VT      0   // vtable
#define N_LEVEL   1   // indentation level
#define N_FLAGS   2
#define N_EXP     3   // 1 = expanded
#define N_TEXT    5   // pointer to the text
#define N_OBJID   8   // 0xFFFFFFFF = folder (not an object)
#define N_DOC     9   // != 0 only for project roots (libraries have 0)
#define N_ARRVT  10   // vtable of the children array
#define N_NKIDS  11   // number of children
#define N_KIDS   13   // pointer to the array of child pointers
#define N_PARENT 14   // parent (0 = root)
#define N_SIZE   16

#define MAX_ROOTS 8
#define MAX_KIDS  5000

enum { EV_SYNC = WM_APP + 1, EV_AUTOOFF, EV_SEARCH, EV_MSGDBL, EV_QUIT, EV_FIND, EV_SFC };

#define AUTO_POLL_MS 200   // how often the auto mode checks the active editor

// ---------------------------------------------------------------- global state
static DWORD  g_workerTid;
static HHOOK  g_kbHook, g_msHook;
static FILE  *g_log;

static HWND   g_frame, g_tree, g_msgs, g_mdi;
static DWORD  g_pid;
static HANDLE g_proc;
static DWORD  g_vt, g_avt;                  // node vtable and children array vtable
static DWORD  g_roots[MAX_ROOTS];
static int    g_rootCount;
static char   g_rootsTitle[512];            // window title for which g_roots is valid
static struct { DWORD root; int x; } g_tabs[MAX_ROOTS];   // learned tab positions (x from the tree's left edge)
static int    g_tabCount;

static bool   g_auto = true;                // auto mode: select the unit whenever the active editor changes
static bool   g_quiet;                      // auto mode: errors only go to the log, no message box
static HWND   g_wnd;                        // hidden window owning the tray icon
static UINT   g_wmTaskbar;                  // "TaskbarCreated" broadcast (explorer restarted)
static char   g_logPath[MAX_PATH];
static HWND   g_lastEd;                     // editor window and title handled last
static char   g_lastTitle[512];

// ---------------------------------------------------------------- shortcuts
// a shortcut is stored as the hotkey control gives it: low byte = virtual key, high byte = HOTKEYF_*; 0 = none
#define HK_COUNT 6
#define HK(mods, vk) MAKEWORD(vk, mods)
#define HK_CS (HOTKEYF_CONTROL | HOTKEYF_SHIFT)
static const struct { int ev; WORD def; const char *ini, *label; } g_hk[HK_COUNT] = {
    { EV_SYNC,    HK(HK_CS, 'A'), "Select",  "Select open unit, auto mode ON" },
    { EV_AUTOOFF, HK(HK_CS, 'D'), "AutoOff", "Auto mode OFF" },
    { EV_SEARCH,  HK(HK_CS, 'F'), "Search",  "Global search" },
    { EV_QUIT,    HK(HK_CS, 'Q'), "Quit",    "Quit the navigator" },
    { EV_FIND,    HK(HK_CS, 'S'), "FindInTree", "Find in the project tree" },
    { EV_SFC,     HK(HK_CS, 'W'), "SfcJump",  "SFC: into action / back to chart" },
};
static volatile WORD g_keys[HK_COUNT];      // read by the hook thread
static volatile HWND g_settings;            // settings window while open (shortcuts are inactive then)
static char g_iniPath[MAX_PATH];

static void KeyName(WORD key, char *out, int max) {
    BYTE vk = LOBYTE(key), mods = HIBYTE(key);
    if (!vk) { snprintf(out, max, "(none)"); return; }
    char k[32] = "";
    LONG sc = (LONG)(MapVirtualKeyA(vk, 0) << 16);
    if (mods & HOTKEYF_EXT) sc |= 1 << 24;
    if (!GetKeyNameTextA(sc, k, sizeof k)) snprintf(k, sizeof k, "key %u", vk);
    snprintf(out, max, "%s%s%s%s", (mods & HOTKEYF_CONTROL) ? "Ctrl+" : "", (mods & HOTKEYF_SHIFT) ? "Shift+" : "",
             (mods & HOTKEYF_ALT) ? "Alt+" : "", k);
}

static void LoadKeys(void) {
    for (int i = 0; i < HK_COUNT; i++)
        g_keys[i] = (WORD)GetPrivateProfileIntA("Shortcuts", g_hk[i].ini, g_hk[i].def, g_iniPath);
}

static bool SaveKeys(void) {
    for (int i = 0; i < HK_COUNT; i++) {
        char v[16];
        snprintf(v, sizeof v, "%u", g_keys[i]);
        if (!WritePrivateProfileStringA("Shortcuts", g_hk[i].ini, v, g_iniPath)) return false;
    }
    return true;
}

// ---------------------------------------------------------------- output
static void Out(WORD color, const char *prefix, const char *fmt, va_list ap) {
    char msg[1024];
    vsnprintf(msg, sizeof msg, fmt, ap);
    SYSTEMTIME t; GetLocalTime(&t);
    HANDLE con = GetStdHandle(STD_OUTPUT_HANDLE);
    if (color) SetConsoleTextAttribute(con, color);
    printf("%02d:%02d:%02d.%03d %s%s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, prefix, msg);
    if (color) SetConsoleTextAttribute(con, FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);
    if (g_log) {
        fprintf(g_log, "%04d-%02d-%02d %02d:%02d:%02d.%03d %s%s\n", t.wYear, t.wMonth, t.wDay,
                t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, prefix, msg);
        fflush(g_log);
    }
}
static void Info(const char *f, ...) { va_list a; va_start(a, f); Out(0, "", f, a); va_end(a); }
static void Ok(const char *f, ...)   { va_list a; va_start(a, f); Out(FOREGROUND_GREEN | FOREGROUND_INTENSITY, "[OK] ", f, a); va_end(a); }
static void Warn(const char *f, ...) { va_list a; va_start(a, f); Out(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY, "[WARNING] ", f, a); va_end(a); }
static void Err(const char *f, ...) {
    char msg[1024]; va_list a;
    va_start(a, f); Out(FOREGROUND_RED | FOREGROUND_INTENSITY, "[ERROR] ", f, a); va_end(a);
    va_start(a, f); vsnprintf(msg, sizeof msg, f, a); va_end(a);
    if (!g_quiet) MessageBoxA(NULL, msg, "TC2 Navigator - error", MB_OK | MB_ICONERROR | MB_TOPMOST);
}

static double Ms(LARGE_INTEGER t0) {
    LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
    return (double)(t.QuadPart - t0.QuadPart) * 1000.0 / (double)f.QuadPart;
}

// ---------------------------------------------------------------- TwinCAT windows
static BOOL CALLBACK FindFrameCb(HWND h, LPARAM p) {
    char c[64];
    GetClassNameA(h, c, sizeof c);
    if (strcmp(c, "CoDeSys_Frame") == 0 && IsWindowVisible(h)) { *(HWND *)p = h; return FALSE; }
    return TRUE;
}

static bool IsTcWindow(HWND h) {
    if (!h) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HWND f = NULL;
    EnumWindows(FindFrameCb, (LPARAM)&f);
    if (!f) return false;
    DWORD fpid = 0;
    GetWindowThreadProcessId(f, &fpid);
    return pid == fpid;
}

// Finds the TwinCAT window and its ListBoxes, opens the process for reading
static bool Attach(void) {
    HWND f = NULL;
    HWND fg = GetForegroundWindow();
    char c[64] = "";
    if (fg) GetClassNameA(GetAncestor(fg, GA_ROOTOWNER), c, sizeof c);
    if (strcmp(c, "CoDeSys_Frame") == 0) f = GetAncestor(fg, GA_ROOTOWNER);
    else EnumWindows(FindFrameCb, (LPARAM)&f);
    if (!f) { Err("TwinCAT PLC Control (CoDeSys_Frame window) not found."); return false; }

    if (f != g_frame) {
        g_frame = f;
        g_rootCount = 0;
        g_vt = g_avt = 0;
        if (g_proc) CloseHandle(g_proc);
        g_proc = NULL;
    }
    g_tree = GetDlgItem(f, TREE_LB_ID);
    g_msgs = GetDlgItem(f, MSG_LB_ID);
    g_mdi  = FindWindowExA(f, NULL, "MDIClient", NULL);
    if (!g_tree) { Err("Project tree (ListBox id %d) not found.", TREE_LB_ID); return false; }

    if (!g_proc) {
        GetWindowThreadProcessId(f, &g_pid);
        g_proc = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, g_pid);
        if (!g_proc) { Err("Cannot open the TwinCAT process for reading (error %lu).", GetLastError()); return false; }
    }
    return true;
}

// ---------------------------------------------------------------- memory reading
static bool Rd(DWORD addr, void *buf, DWORD n) {
    SIZE_T r = 0;
    if (addr < 0x10000) return false;
    return ReadProcessMemory(g_proc, (LPCVOID)(ULONG_PTR)addr, buf, n, &r) && r == n;
}

static bool ReadNode(DWORD node, DWORD s[N_SIZE]) {
    if (!Rd(node, s, N_SIZE * 4)) return false;
    if (g_vt && (s[N_VT] != g_vt || s[N_ARRVT] != g_avt)) return false;
    return true;
}

// Node text: byte 0 = type; 0 -> string from +1, 4 -> DWORD length at +1 and string from +5
static void NodeText(const DWORD s[N_SIZE], char *out, int max) {
    unsigned char b[264] = {0};
    out[0] = 0;
    if (!Rd(s[N_TEXT], b, 8)) return;
    Rd(s[N_TEXT], b, 260);   // may fail at the end of a page, we already have the first 8 bytes
    int len = 0;
    const unsigned char *p;
    if (b[0] == 4) { len = (int)*(DWORD *)(b + 1); p = b + 5; if (len > 250) len = 250; }
    else if (b[0] == 0) { p = b + 1; while (len < 250 && p[len]) len++; }
    else return;
    if (len > max - 1) len = max - 1;
    memcpy(out, p, len);
    out[len] = 0;
}

static int TreeCount(void) { return (int)SendMessage(g_tree, LB_GETCOUNT, 0, 0); }
static DWORD TreeData(int i) { return (DWORD)SendMessage(g_tree, LB_GETITEMDATA, i, 0); }

static int IndexOfNode(DWORD node) {
    int n = TreeCount();
    for (int i = 0; i < n; i++) if (TreeData(i) == node) return i;
    return -1;
}

// the vtables are learned from the first tree item
static bool LearnVtables(void) {
    if (g_vt) return true;
    DWORD s[N_SIZE];
    DWORD d = TreeData(0);
    if (TreeCount() <= 0 || d == (DWORD)LB_ERR || !Rd(d, s, sizeof s)) {
        Err("Cannot read the first item of the project tree.");
        return false;
    }
    g_vt = s[N_VT];
    g_avt = s[N_ARRVT];
    return true;
}

// Root of the currently shown tab
static DWORD ShownRoot(void) {
    DWORD d = TreeData(0), s[N_SIZE];
    if (d == (DWORD)LB_ERR || !ReadNode(d, s)) return 0;
    while (s[N_PARENT]) { d = s[N_PARENT]; if (!ReadNode(d, s)) return 0; }
    return d;
}

// Finds the roots of the project tabs (POUs, Data types, Visualizations, Resources) by scanning memory.
// Libraries have their own roots with the same names; those have N_DOC == 0 and N_FLAGS == 0.
static bool ScanRoots(void) {
    LARGE_INTEGER t0; QueryPerformanceCounter(&t0);
    static unsigned char buf[1 << 20];
    MEMORY_BASIC_INFORMATION mi;
    // the 64-bit navigator also sees WOW64 process memory above 4 GB -> compute in 64 bits, accept only < 4 GB
    ULONGLONG addr = 0x10000;
    g_rootCount = 0;
    g_tabCount = 0;
    DWORD shown = ShownRoot();
    if (shown) g_roots[g_rootCount++] = shown;

    while (addr < 0xFFFF0000ULL && VirtualQueryEx(g_proc, (LPCVOID)(ULONG_PTR)addr, &mi, sizeof mi)) {
        ULONGLONG base64 = (ULONGLONG)(ULONG_PTR)mi.BaseAddress, next = base64 + (ULONGLONG)mi.RegionSize;
        if (mi.RegionSize == 0 || next <= addr) break;
        DWORD base = (DWORD)base64, size = (DWORD)mi.RegionSize;
        if (next <= 0x100000000ULL && mi.State == MEM_COMMIT && mi.Type == MEM_PRIVATE && (mi.Protect & PAGE_READWRITE) && !(mi.Protect & PAGE_GUARD)) {
            for (DWORD off = 0; off < size; ) {
                DWORD chunk = size - off > sizeof buf ? (DWORD)sizeof buf : size - off;
                SIZE_T r = 0;
                if (!ReadProcessMemory(g_proc, (LPCVOID)(ULONG_PTR)(base + off), buf, chunk, &r) || r < N_SIZE * 4) break;
                for (DWORD i = 0; i + N_SIZE * 4 <= r; i += 4) {
                    DWORD *p = (DWORD *)(buf + i);
                    if (p[N_VT] != g_vt || p[N_ARRVT] != g_avt || p[N_LEVEL] != 0 || p[N_PARENT] != 0) continue;
                    if (p[N_DOC] == 0 && p[N_FLAGS] == 0) continue;     // library root
                    DWORD node = base + off + i;
                    bool dup = false;
                    for (int k = 0; k < g_rootCount; k++) if (g_roots[k] == node) dup = true;
                    if (!dup && g_rootCount < MAX_ROOTS) g_roots[g_rootCount++] = node;
                }
                if (chunk < sizeof buf) break;
                off += chunk - N_SIZE * 4;   // overlap so that a node on the boundary is not lost
            }
        }
        addr = next;
    }
    GetWindowTextA(g_frame, g_rootsTitle, sizeof g_rootsTitle);
    char names[512] = "";
    for (int k = 0; k < g_rootCount; k++) {
        DWORD s[N_SIZE]; char t[64];
        if (ReadNode(g_roots[k], s)) { NodeText(s, t, sizeof t); strcat(names, t); strcat(names, "; "); }
    }
    Info("Project roots (%d) found in %.0f ms: %s", g_rootCount, Ms(t0), names);
    return g_rootCount > 0;
}

static bool RootsValid(void) {
    char title[512];
    GetWindowTextA(g_frame, title, sizeof title);
    // the project is identified by the part of the title before " - [" (name of the .pro file)
    char *a = strstr(title, " - ["), *b = strstr(g_rootsTitle, " - [");
    size_t la = a ? (size_t)(a - title) : strlen(title), lb = b ? (size_t)(b - g_rootsTitle) : strlen(g_rootsTitle);
    if (g_rootCount == 0 || la != lb || strncmp(title, g_rootsTitle, la) != 0) return false;
    for (int k = 0; k < g_rootCount; k++) {
        DWORD s[N_SIZE];
        if (!ReadNode(g_roots[k], s) || s[N_PARENT] != 0 || s[N_LEVEL] != 0) return false;
    }
    return true;
}

// ---------------------------------------------------------------- tree search
static int g_visited;

// DFS: looks for a node named 'name'; if 'parent' is given, it must be a direct child of a node with that name
static DWORD FindIn(DWORD node, const char *name, const char *parent, const char *nodeName, int depth) {
    DWORD s[N_SIZE];
    if (depth > 30 || !ReadNode(node, s)) return 0;
    g_visited++;
    char t[260];
    NodeText(s, t, sizeof t);
    if (!parent && _stricmp(t, name) == 0) return node;
    if (parent && nodeName && _stricmp(nodeName, parent) == 0 && _stricmp(t, name) == 0) return node;

    int n = (int)s[N_NKIDS];
    if (n <= 0 || n > MAX_KIDS) return 0;
    DWORD *kids = (DWORD *)malloc(n * 4);
    DWORD found = 0;
    if (kids && Rd(s[N_KIDS], kids, n * 4))
        for (int i = 0; i < n && !found; i++) found = FindIn(kids[i], name, parent, t, depth + 1);
    free(kids);
    return found;
}

static DWORD FindNode(const char *name, const char *parent) {
    for (int k = 0; k < g_rootCount; k++) {
        DWORD f = FindIn(g_roots[k], name, parent, NULL, 0);
        if (f) return f;
    }
    return 0;
}

// Extracts the unit name (and the parent for actions/steps) from the editor window title:
//   "FB_Door (FUN-ST)"                 -> name=FB_Door
//   "actOpen (ST) - FB_Gripper (FB-ST)" -> name=actOpen, parent=FB_Gripper
//   "Overview"                               -> name=Overview (visualization)
static void StripType(char *s) {
    size_t l = strlen(s);
    while (l && s[l - 1] == ' ') s[--l] = 0;
    if (l && s[l - 1] == ')') {
        char *o = strrchr(s, '(');
        if (o) { *o = 0; l = strlen(s); while (l && s[l - 1] == ' ') s[--l] = 0; }
    }
}

static bool ParseTitle(const char *title, char *name, char *parent) {
    char buf[512];
    strncpy(buf, title, sizeof buf - 1); buf[sizeof buf - 1] = 0;
    name[0] = parent[0] = 0;
    StripType(buf);
    char *dash = NULL, *p = buf;
    while ((p = strstr(p, " - ")) != NULL) { dash = p; p += 3; }
    if (dash) {
        *dash = 0;
        strcpy(parent, dash + 3);
        StripType(parent);
    }
    StripType(buf);
    strcpy(name, buf);
    return name[0] != 0;
}

// SFC titles:  "Aktion Step4 (ST)", "Aktion Init - Exit (ST)", "Transition Trans3 (ST)",
//              after a jump from the search results followed by " - SEQ_Demo (PRG-AS)"
static bool IsSfcChart(const char *title) {
    size_t l = strlen(title);
    return (l > 4 && !strcmp(title + l - 4, "-AS)")) || (l > 5 && !strcmp(title + l - 5, "-SFC)"));
}

static bool ParseSfcPart(const char *title, char *step, char *chart, bool *transition) {
    static const char *prefix[] = { "Aktion ", "Action ", "Transition " };
    step[0] = chart[0] = 0;
    for (int i = 0; i < 3; i++) {
        size_t n = strlen(prefix[i]);
        if (strncmp(title, prefix[i], n)) continue;
        if (transition) *transition = (i == 2);
        const char *p = title + n;
        size_t len = strcspn(p, " ");
        if (!len || len > 255) return false;
        memcpy(step, p, len);
        step[len] = 0;
        if (IsSfcChart(title)) {
            const char *dash = NULL, *q = title;
            while ((q = strstr(q, " - ")) != NULL) { dash = q; q += 3; }
            if (dash) { strncpy(chart, dash + 3, 255); chart[255] = 0; StripType(chart); }
        }
        return true;
    }
    return false;
}

// ---------------------------------------------------------------- tree actions
static void EnsureVisible(int ix) {
    RECT rc; GetClientRect(g_tree, &rc);
    int ih = (int)SendMessage(g_tree, LB_GETITEMHEIGHT, 0, 0);
    if (ih <= 0) ih = 18;
    int vis = (rc.bottom - rc.top) / ih;
    int top = (int)SendMessage(g_tree, LB_GETTOPINDEX, 0, 0);
    if (ix < top || ix >= top + vis) {
        int nt = ix - vis / 3;
        SendMessage(g_tree, LB_SETTOPINDEX, nt < 0 ? 0 : nt, 0);
    }
}

static void PostClick(HWND h, int x, int y, bool dbl) {
    LPARAM p = MAKELPARAM(x, y);
    PostMessage(h, WM_LBUTTONDOWN, MK_LBUTTON, p);
    PostMessage(h, WM_LBUTTONUP, 0, p);
    if (dbl) {
        PostMessage(h, WM_LBUTTONDBLCLK, MK_LBUTTON, p);
        PostMessage(h, WM_LBUTTONUP, 0, p);
    }
}

static bool WaitExpanded(DWORD node, int timeoutMs) {
    for (int w = 0; w <= timeoutMs; w += 5) {
        DWORD s[N_SIZE];
        if (ReadNode(node, s) && s[N_EXP]) return true;
        Sleep(5);
    }
    return false;
}

// Expands a node: click on the +/- box (does not open the POU); for folders a double-click is the fallback
static bool Expand(DWORD node) {
    DWORD s[N_SIZE];
    if (!ReadNode(node, s)) return false;
    if (s[N_EXP]) return true;
    int ix = IndexOfNode(node);
    if (ix < 0) return false;
    EnsureVisible(ix);
    RECT r;
    SendMessage(g_tree, LB_GETITEMRECT, ix, (LPARAM)&r);
    int ih = r.bottom - r.top, y = (r.top + r.bottom) / 2, lvl = (int)s[N_LEVEL];
    if (ih <= 0) ih = 18;
    if (lvl >= 1) {
        PostClick(g_tree, (lvl - 1) * ih + ih * 14 / 18, y, false);
        if (WaitExpanded(node, 400)) return true;
    }
    if (s[N_OBJID] == 0xFFFFFFFF) {                    // folder -> double-click is safe
        PostClick(g_tree, lvl * ih + ih * 40 / 18, y, true);
        if (WaitExpanded(node, 600)) return true;
    }
    return false;
}

static void RememberTab(DWORD root, int x) {
    for (int k = 0; k < g_tabCount; k++) if (g_tabs[k].root == root) { g_tabs[k].x = x; return; }
    if (g_tabCount < MAX_ROOTS) { g_tabs[g_tabCount].root = root; g_tabs[g_tabCount].x = x; g_tabCount++; }
}

// Switches the tree tab so that the root 'root' is shown
static bool ShowRoot(DWORD root) {
    if (ShownRoot() == root) return true;
    DWORD s[N_SIZE]; char name[64] = "";
    if (ReadNode(root, s)) NodeText(s, name, sizeof name);
    // guess of the tab position (distance from the left edge of the tree), then a sweep of the whole tab strip
    int guess = 30;
    if (!_stricmp(name, "Data types")) guess = 98;
    else if (!_stricmp(name, "Visualizations")) guess = 179;
    else if (!_stricmp(name, "Resources")) guess = 262;
    RECT r; GetWindowRect(g_tree, &r);
    int xs[40], nx = 0;
    for (int k = 0; k < g_tabCount; k++) if (g_tabs[k].root == root) xs[nx++] = g_tabs[k].x;   // learned position first
    xs[nx++] = guess;
    for (int x = 15; x <= 345 && nx < 40; x += 22) xs[nx++] = x;
    DWORD shown = ShownRoot();
    for (int i = 0; i < nx; i++) {
        POINT p = { r.left + xs[i], r.bottom + 15 };
        ScreenToClient(g_frame, &p);
        PostClick(g_frame, p.x, p.y, false);
        DWORD now = shown;
        for (int w = 0; w < 300; w += 10) { now = ShownRoot(); if (now != shown) break; Sleep(10); }
        if (now && now != shown) {
            RememberTab(now, xs[i]);        // whichever tab this click opened, remember where it is
            shown = now;
            if (now == root) return true;
        }
    }
    return false;
}

// Expands the path to a node and selects it
static bool Reveal(DWORD target) {
    DWORD chain[64]; int c = 0;
    DWORD x = target, s[N_SIZE];
    while (x && c < 64) { chain[c++] = x; if (!ReadNode(x, s)) return false; x = s[N_PARENT]; }
    DWORD root = chain[c - 1];
    if (!ShowRoot(root)) { Warn("Failed to switch the tree tab."); return false; }
    for (int i = c - 1; i >= 1; i--) {
        if (!Expand(chain[i])) {
            char t[260] = ""; if (ReadNode(chain[i], s)) NodeText(s, t, sizeof t);
            Warn("Failed to expand '%s'.", t);
            return false;
        }
    }
    int ix = IndexOfNode(target);
    if (ix < 0) { Warn("The target is not visible in the tree after expanding."); return false; }
    EnsureVisible(ix);
    SendMessage(g_tree, LB_SETCURSEL, ix, 0);
    // single click on the text -> TwinCAT really selects the item (does not open it)
    RECT r; SendMessage(g_tree, LB_GETITEMRECT, ix, (LPARAM)&r);
    ReadNode(target, s);
    int ih = r.bottom - r.top; if (ih <= 0) ih = 18;
    PostClick(g_tree, (int)s[N_LEVEL] * ih + ih * 40 / 18, (r.top + r.bottom) / 2, false);
    return true;
}

// ---------------------------------------------------------------- actions
static HWND ActiveEditor(void) { return g_mdi ? GetWindow(g_mdi, GW_CHILD) : NULL; }

static bool Prepare(void) {
    if (!Attach() || !LearnVtables()) return false;
    if (!RootsValid() && !ScanRoots()) { Err("Project tree roots not found."); return false; }
    return true;
}

// the chart an action was opened from = the next SFC editor below it
static bool ChartBehind(HWND ed, char *chart) {
    for (HWND w = GetWindow(ed, GW_HWNDNEXT); w; w = GetWindow(w, GW_HWNDNEXT)) {
        char t[512] = "", step[256], c[256];
        GetWindowTextA(w, t, sizeof t);
        if (!IsSfcChart(t) || ParseSfcPart(t, step, c, NULL)) continue;
        StripType(t);
        strncpy(chart, t, 255); chart[255] = 0;
        return true;
    }
    return false;
}

static void SyncActive(void) {
    LARGE_INTEGER t0; QueryPerformanceCounter(&t0);
    if (!Prepare()) return;
    HWND ed = ActiveEditor();
    char title[512] = "", name[256], parent[256];
    if (ed) GetWindowTextA(ed, title, sizeof title);
    g_lastEd = ed;
    strcpy(g_lastTitle, title);
    if (!ed || !ParseTitle(title, name, parent)) { Warn("No editor window is open."); return; }
    char step[256], chart[256];
    if (ParseSfcPart(title, step, chart, NULL)) {
        if (!chart[0] && !ChartBehind(ed, chart)) return;
        strcpy(name, chart);
        parent[0] = 0;
    }

    g_visited = 0;
    DWORD node = 0;
    if (parent[0]) {
        node = FindNode(name, parent);                       // action / transition under a POU
        if (!node) node = FindNode(parent, NULL);            // SFC step etc. -> the POU itself
    }
    if (!node) node = FindNode(name, NULL);
    if (!node) { Warn("'%s' not found in the project tree (title '%s', %d nodes searched).", name, title, g_visited); return; }
    double tFind = Ms(t0);
    // the click into the tree takes the focus: remember it and give it back, so a found text stays marked
    DWORD tid = GetWindowThreadProcessId(g_frame, NULL);
    GUITHREADINFO gi = { sizeof gi };
    HWND focus = GetGUIThreadInfo(tid, &gi) ? gi.hwndFocus : NULL;
    bool shown = Reveal(node);
    if (focus && focus != g_tree && IsChild(ed, focus)) {
        Sleep(120);                          // let TwinCAT process the posted click first
        AttachThreadInput(GetCurrentThreadId(), tid, TRUE);
        SetFocus(focus);
        AttachThreadInput(GetCurrentThreadId(), tid, FALSE);
    }
    if (shown) Ok("'%s' selected in the tree (search %.1f ms, total %.0f ms).", parent[0] ? title : name, tFind, Ms(t0));
}

static BOOL CALLBACK FindSearchDlgCb(HWND h, LPARAM p) {
    char c[64];
    GetClassNameA(h, c, sizeof c);
    if (strcmp(c, "#32770") == 0 && GetWindow(h, GW_OWNER) == g_frame && IsWindowVisible(h)) {
        HWND lb = GetDlgItem(h, 201);
        char lc[64] = "";
        if (lb) GetClassNameA(lb, lc, sizeof lc);
        if (_stricmp(lc, "ListBox") == 0 && GetDlgItem(h, IDOK)) { *(HWND *)p = h; return FALSE; }
    }
    return TRUE;
}

// Global Search: the object selection (default = whole project) is confirmed automatically
static void GlobalSearch(void) {
    if (!Attach()) return;
    PostMessage(g_frame, WM_COMMAND, CMD_GLOBAL_SEARCH, 0);
    for (int w = 0; w < 3000; w += 20) {
        HWND dlg = NULL;
        EnumWindows(FindSearchDlgCb, (LPARAM)&dlg);
        if (dlg) {
            PostMessage(dlg, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), (LPARAM)GetDlgItem(dlg, IDOK));
            Ok("Global search in the whole project opened.");
            return;
        }
        Sleep(20);
    }
    Warn("The 'Global Search' dialog did not appear.");
}

// After a double-click in Messages waits until TwinCAT opens/activates the unit, then selects it
static void AfterMessageDblClick(HWND before) {
    if (!Attach()) return;
    char t0[512] = "", t[512];
    if (before) GetWindowTextA(before, t0, sizeof t0);
    for (int w = 0; w < 1500; w += 15) {
        HWND ed = ActiveEditor();
        if (ed) {
            GetWindowTextA(ed, t, sizeof t);
            if (ed != before || strcmp(t, t0) != 0) break;
        }
        Sleep(15);
    }
    Sleep(30);   // let TwinCAT finish repainting
    SyncActive();
}

// ---------------------------------------------------------------- find in the tree
#define IDC_FIND_EDIT 1200
static HWND Child(HWND par, const char *cls, const char *text, DWORD style, int x, int y, int cx, int cy, int id);
#define IDC_FIND_LIST 1201

typedef struct { DWORD node; char name[64]; char label[200]; } Item;
static Item *g_items;
static int   g_itemCount, g_itemCap;
static HWND  g_find;                        // search window while open

static void Collect(DWORD node, const char *path, int depth) {
    DWORD s[N_SIZE];
    if (depth > 30 || !ReadNode(node, s)) return;
    char t[260], sub[200] = "";
    NodeText(s, t, sizeof t);
    if (depth > 0) {
        if (g_itemCount == g_itemCap) {
            Item *p = (Item *)realloc(g_items, (g_itemCap + 512) * sizeof *p);
            if (!p) return;
            g_items = p;
            g_itemCap += 512;
        }
        Item *it = &g_items[g_itemCount++];
        it->node = node;
        snprintf(it->name, sizeof it->name, "%s", t);
        snprintf(it->label, sizeof it->label, path[0] ? "%s   -   %s" : "%s", t, path);
        snprintf(sub, sizeof sub, path[0] ? "%s / %s" : "%s%s", path, t);
    } else {
        snprintf(sub, sizeof sub, "%s", "");
    }
    int n = (int)s[N_NKIDS];
    if (n <= 0 || n > MAX_KIDS) return;
    DWORD *kids = (DWORD *)malloc(n * 4);
    if (kids && Rd(s[N_KIDS], kids, n * 4))
        for (int i = 0; i < n; i++) Collect(kids[i], sub, depth + 1);
    free(kids);
}

static bool Contains(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    if (!n) return true;
    for (; *hay; hay++) if (_strnicmp(hay, needle, n) == 0) return true;
    return false;
}

static void FindFilter(void) {
    char q[64] = "";
    GetDlgItemTextA(g_find, IDC_FIND_EDIT, q, sizeof q);
    HWND lb = GetDlgItem(g_find, IDC_FIND_LIST);
    SendMessageA(lb, WM_SETREDRAW, FALSE, 0);
    SendMessageA(lb, LB_RESETCONTENT, 0, 0);
    // names starting with the text first, then names containing it
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < g_itemCount; i++) {
            bool start = _strnicmp(g_items[i].name, q, strlen(q)) == 0;
            if (pass == 0 ? !start : (start || !Contains(g_items[i].name, q))) continue;
            int ix = (int)SendMessageA(lb, LB_ADDSTRING, 0, (LPARAM)g_items[i].label);
            if (ix >= 0) SendMessageA(lb, LB_SETITEMDATA, ix, i);
        }
    SendMessageA(lb, LB_SETCURSEL, 0, 0);
    SendMessageA(lb, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(lb, NULL, TRUE);
}

static void FindAccept(bool open) {
    HWND lb = GetDlgItem(g_find, IDC_FIND_LIST);
    int sel = (int)SendMessageA(lb, LB_GETCURSEL, 0, 0);
    if (sel < 0) return;
    Item it = g_items[SendMessageA(lb, LB_GETITEMDATA, sel, 0)];
    SetForegroundWindow(g_frame);
    DestroyWindow(g_find);
    if (!Reveal(it.node)) return;
    Ok("'%s' found and selected in the tree.", it.name);
    int ix = IndexOfNode(it.node);
    if (!open || ix < 0) return;
    Sleep(GetDoubleClickTime() + 50);       // so the click from Reveal does not merge with the double-click
    DWORD s[N_SIZE];
    RECT r;
    if (!ReadNode(it.node, s)) return;
    SendMessage(g_tree, LB_GETITEMRECT, ix, (LPARAM)&r);
    int ih = r.bottom - r.top; if (ih <= 0) ih = 18;
    PostClick(g_tree, (int)s[N_LEVEL] * ih + ih * 40 / 18, (r.top + r.bottom) / 2, true);
}

// keys of the search window, called from the message loop
static bool FindKey(const MSG *m) {
    if (!g_find || m->message != WM_KEYDOWN || (m->hwnd != g_find && !IsChild(g_find, m->hwnd))) return false;
    HWND lb = GetDlgItem(g_find, IDC_FIND_LIST);
    if (m->wParam == VK_ESCAPE) { SetForegroundWindow(g_frame); DestroyWindow(g_find); return true; }
    if (m->wParam == VK_RETURN) { FindAccept((GetKeyState(VK_CONTROL) & 0x8000) != 0); return true; }
    if (m->wParam == VK_UP || m->wParam == VK_DOWN || m->wParam == VK_PRIOR || m->wParam == VK_NEXT) {
        SendMessage(lb, WM_KEYDOWN, m->wParam, m->lParam);
        return true;
    }
    return false;
}

static LRESULT CALLBACK FindProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND) {
        if (LOWORD(w) == IDC_FIND_EDIT && HIWORD(w) == EN_CHANGE && g_find) FindFilter();
        if (LOWORD(w) == IDC_FIND_LIST && HIWORD(w) == LBN_DBLCLK) FindAccept(false);
        return 0;
    }
    if (m == WM_ACTIVATE && LOWORD(w) == WA_INACTIVE) { PostMessage(h, WM_CLOSE, 0, 0); return 0; }
    if (m == WM_DESTROY) { g_find = NULL; return 0; }
    return DefWindowProcA(h, m, w, l);
}

static void ShowFind(void) {
    if (g_find) { SetForegroundWindow(g_find); return; }
    if (!Prepare()) return;
    g_itemCount = 0;
    for (int k = 0; k < g_rootCount; k++) {
        DWORD s[N_SIZE]; char t[64] = "";
        if (ReadNode(g_roots[k], s)) NodeText(s, t, sizeof t);
        Collect(g_roots[k], "", 0);
    }
    static bool registered;
    if (!registered) {
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = FindProc;
        wc.hInstance = GetModuleHandleA(NULL);
        wc.lpszClassName = "TC2NavigatorFind";
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        RegisterClassA(&wc);
        registered = true;
    }
    RECT tr; GetWindowRect(g_tree, &tr);
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    RECT r = { 0, 0, 460, 356 };
    AdjustWindowRect(&r, style, FALSE);
    HWND h = CreateWindowExA(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, "TC2NavigatorFind",
                             "Find in tree  (Enter = select, Ctrl+Enter = open)", style,
                             tr.left + 20, tr.top + 20, r.right - r.left, r.bottom - r.top,
                             NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!h) return;
    Child(h, "EDIT", "", WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL, 8, 8, 444, 23, IDC_FIND_EDIT);
    Child(h, "LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT, 8, 38, 444, 310, IDC_FIND_LIST);
    g_find = h;
    FindFilter();
    ShowWindow(h, SW_SHOW);
    // the key was pressed in TwinCAT: attach to its input queue, otherwise Windows may refuse the focus change
    DWORD other = GetWindowThreadProcessId(GetForegroundWindow(), NULL), me = GetCurrentThreadId();
    AttachThreadInput(me, other, TRUE);
    SetForegroundWindow(h);
    SetFocus(GetDlgItem(h, IDC_FIND_EDIT));
    AttachThreadInput(me, other, FALSE);
}

// ---------------------------------------------------------------- hooks (own thread)
static bool Down(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

// ---------------------------------------------------------------- SFC: into the code of a box and back
static BOOL CALLBACK OwnedDlgCb(HWND h, LPARAM p) {
    char c[64];
    GetClassNameA(h, c, sizeof c);
    if (strcmp(c, "#32770") == 0 && GetWindow(h, GW_OWNER) == g_frame && IsWindowVisible(h)) { *(HWND *)p = h; return FALSE; }
    return TRUE;
}

static HWND WaitDialog(int timeoutMs) {
    for (int w = 0; w < timeoutMs; w += 20) {
        HWND d = NULL;
        EnumWindows(OwnedDlgCb, (LPARAM)&d);
        if (d) return d;
        Sleep(20);
    }
    return NULL;
}

static void CloseDialog(HWND d) {
    PostMessage(d, WM_COMMAND, IDCANCEL, 0);
    for (int w = 0; w < 1000 && IsWindow(d) && IsWindowVisible(d); w += 20) Sleep(20);
}

static void Blink(HWND h, RECT r) {
    InflateRect(&r, 8, 6);
    HDC dc = GetDC(h);
    for (int i = 0; i < 6; i++) {           // even count -> the picture is restored
        PatBlt(dc, r.left, r.top, r.right - r.left, r.bottom - r.top, DSTINVERT);
        GdiFlush();
        Sleep(130);
    }
    ReleaseDC(h, dc);
}

// one Edit -> Find in the chart; returns the in-place Edit TwinCAT leaves over the found name
static HWND FindOnce(HWND sfc, const char *step) {
    PostMessage(g_frame, WM_COMMAND, CMD_FIND, 0);
    HWND d = WaitDialog(1500);
    HWND combo = d ? GetDlgItem(d, 45762) : NULL;
    HWND edit = combo ? GetDlgItem(combo, 1001) : NULL;
    if (!edit) { Warn("The 'Find' dialog did not appear."); if (d) CloseDialog(d); return NULL; }
    CheckDlgButton(d, 1040, BST_UNCHECKED);         // "whole words" does not find step names
    SendMessageA(edit, WM_SETTEXT, 0, (LPARAM)"");
    for (const char *p = step; *p; p++) PostMessageA(edit, WM_CHAR, (unsigned char)*p, 1);
    Sleep(150);
    // Find continues from the last hit: at the end of the chart it reports "not found", the next press wraps around
    for (int press = 0; press < 2; press++) {
        PostMessage(GetDlgItem(d, IDOK), BM_CLICK, 0, 0);
        HWND msg = NULL;
        for (int w = 0; w < 400 && !msg; w += 20) {
            Sleep(20);
            HWND x = NULL;
            EnumWindows(OwnedDlgCb, (LPARAM)&x);
            if (x && x != d) msg = x;
        }
        if (!msg) break;
        CloseDialog(msg);
        Sleep(100);
    }
    CloseDialog(d);
    // the in-place Edit over the found name appears when the dialog is gone
    HWND e = NULL;
    for (int w = 0; w < 500 && !e; w += 20) {
        e = FindWindowExA(sfc, NULL, "Edit", NULL);
        if (!e) Sleep(20);
    }
    return e;
}

// marks the box 'step' in the active chart: Edit -> Find, then a click turns the text mark into a box selection
static bool SelectBox(HWND chartWnd, const char *step, bool transition) {
    HWND sfc = FindWindowExA(chartWnd, NULL, "CoDeSys_SFCWindow", NULL);
    if (!sfc) { Warn("SFC chart window not found."); return false; }
    // the chart (not the declarations) must have the keyboard focus, otherwise Find does not mark the box
    DWORD tid = GetWindowThreadProcessId(g_frame, NULL), me = GetCurrentThreadId();
    AttachThreadInput(me, tid, TRUE);
    SetFocus(sfc);
    AttachThreadInput(me, tid, FALSE);
    PostClick(sfc, 30, 40, false);                  // the chart (not the declarations) must have the focus
    Sleep(200);
    RECT r;
    bool found = false;
    for (int i = 0; i < 10 && !found; i++) {        // Step4 must not stop at Step40
        HWND e = FindOnce(sfc, step);
        if (!e) break;
        char t[256] = "";
        SendMessageA(e, WM_GETTEXT, sizeof t, (LPARAM)t);
        GetWindowRect(e, &r);
        MapWindowPoints(NULL, sfc, (POINT *)&r, 2);
        found = !_stricmp(t, step);
    }
    if (!found) { Warn("Box '%s' not found in the chart.", step); return false; }
    // click next to the name: closes the edit and selects the whole box
    if (transition) PostClick(sfc, r.left - 20, (r.top + r.bottom) / 2, false);
    else            PostClick(sfc, (r.left + r.right) / 2, r.bottom + 20, false);
    Sleep(200);
    Blink(sfc, r);
    return true;
}

static void SfcJump(void) {
    if (!Attach()) return;
    for (int w = 0; w < 1500 && (Down(VK_CONTROL) || Down(VK_SHIFT) || Down(VK_MENU)); w += 10) Sleep(10);
    HWND ed = ActiveEditor();
    char title[512] = "", step[256], chart[256];
    bool transition = false;
    if (ed) GetWindowTextA(ed, title, sizeof title);

    if (ParseSfcPart(title, step, chart, &transition)) {            // back to the chart
        if (!chart[0] && !ChartBehind(ed, chart)) { Warn("No SFC chart found for '%s'.", title); MessageBeep(MB_ICONWARNING); return; }
        HWND target = NULL;
        for (HWND w = GetWindow(g_mdi, GW_CHILD); w && !target; w = GetWindow(w, GW_HWNDNEXT)) {
            char t[512] = "";
            GetWindowTextA(w, t, sizeof t);
            if (!IsSfcChart(t) || !strncmp(t, "Aktion ", 7) || !strncmp(t, "Action ", 7) || !strncmp(t, "Transition ", 11)) continue;
            StripType(t);
            if (!_stricmp(t, chart)) target = w;
        }
        if (!target) { Warn("The chart '%s' is not open.", chart); MessageBeep(MB_ICONWARNING); return; }
        SendMessage(g_mdi, WM_MDIACTIVATE, (WPARAM)target, 0);
        Sleep(100);
        if (SelectBox(target, step, transition)) Ok("SFC: back to '%s' in '%s'.", step, chart);
        else MessageBeep(MB_ICONWARNING);
    } else if (IsSfcChart(title)) {                                  // into the selected box
        PostMessage(g_frame, WM_COMMAND, CMD_SFC_ZOOM, 0);
        HWND d = WaitDialog(700);
        if (d) {                                                     // "New action" = the box has no code
            CloseDialog(d);
            Warn("SFC: the selected box has no action.");
            MessageBeep(MB_ICONWARNING);
        } else Ok("SFC: zoom into the selected box.");
    } else {
        Warn("SFC jump: the active window is not an SFC chart or a step action ('%s').", title);
        MessageBeep(MB_ICONWARNING);
    }
}

static LRESULT CALLBACK KbProc(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN)) {
        KBDLLHOOKSTRUCT *k = (KBDLLHOOKSTRUCT *)lp;
        BYTE mods = (Down(VK_SHIFT) ? HOTKEYF_SHIFT : 0) | (Down(VK_CONTROL) ? HOTKEYF_CONTROL : 0) |
                    (Down(VK_MENU) ? HOTKEYF_ALT : 0);
        for (int i = 0; i < HK_COUNT && !g_settings; i++) {
            WORD key = g_keys[i];
            if (!key || LOBYTE(key) != k->vkCode || (HIBYTE(key) & ~HOTKEYF_EXT) != mods) continue;
            if (g_hk[i].ev == EV_QUIT || IsTcWindow(GetForegroundWindow())) {
                PostThreadMessage(g_workerTid, g_hk[i].ev, 0, 0);
                return 1;
            }
        }
    }
    return CallNextHookEx(g_kbHook, code, wp, lp);
}

static LRESULT CALLBACK MsProc(int code, WPARAM wp, LPARAM lp) {
    static DWORD lastTime; static POINT lastPt; static HWND lastWnd;
    if (code == HC_ACTION && wp == WM_LBUTTONDOWN) {
        MSLLHOOKSTRUCT *m = (MSLLHOOKSTRUCT *)lp;
        HWND h = WindowFromPoint(m->pt);
        if (h && GetDlgCtrlID(h) == MSG_LB_ID) {
            char c[64], pc[64] = "";
            GetClassNameA(h, c, sizeof c);
            HWND par = GetParent(h);
            if (par) GetClassNameA(par, pc, sizeof pc);
            if (_stricmp(c, "ListBox") == 0 && strcmp(pc, "CoDeSys_Frame") == 0) {
                if (h == lastWnd && m->time - lastTime <= GetDoubleClickTime() &&
                    abs(m->pt.x - lastPt.x) <= GetSystemMetrics(SM_CXDOUBLECLK) &&
                    abs(m->pt.y - lastPt.y) <= GetSystemMetrics(SM_CYDOUBLECLK)) {
                    HWND mdi = FindWindowExA(par, NULL, "MDIClient", NULL);
                    HWND ed = mdi ? GetWindow(mdi, GW_CHILD) : NULL;   // state BEFORE the double-click is processed
                    PostThreadMessage(g_workerTid, EV_MSGDBL, (WPARAM)ed, 0);
                    lastWnd = NULL;
                } else {
                    lastWnd = h; lastTime = m->time; lastPt = m->pt;
                }
                return CallNextHookEx(g_msHook, code, wp, lp);
            }
        }
        lastWnd = NULL;
    }
    return CallNextHookEx(g_msHook, code, wp, lp);
}

static DWORD WINAPI HookThread(LPVOID arg) {
    (void)arg;
    g_kbHook = SetWindowsHookExA(WH_KEYBOARD_LL, KbProc, GetModuleHandleA(NULL), 0);
    g_msHook = SetWindowsHookExA(WH_MOUSE_LL, MsProc, GetModuleHandleA(NULL), 0);
    if (!g_kbHook || !g_msHook) {
        Err("Cannot install the keyboard/mouse hook (error %lu).", GetLastError());
        PostThreadMessage(g_workerTid, EV_QUIT, 0, 0);
        return 1;
    }
    MSG msg;
    while (GetMessage(&msg, NULL, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessage(&msg); }
    UnhookWindowsHookEx(g_kbHook);
    UnhookWindowsHookEx(g_msHook);
    return 0;
}

// Auto mode: called from a timer; selects the unit when the active editor of the foreground TwinCAT changed
static void AutoTick(void) {
    HWND fg = GetForegroundWindow();
    if (!g_auto || !IsTcWindow(fg)) return;
    HWND frame = GetAncestor(fg, GA_ROOTOWNER);
    HWND mdi = frame ? FindWindowExA(frame, NULL, "MDIClient", NULL) : NULL;
    HWND ed = mdi ? GetWindow(mdi, GW_CHILD) : NULL;
    if (!ed) return;
    char title[512] = "";
    GetWindowTextA(ed, title, sizeof title);
    if (ed == g_lastEd && strcmp(title, g_lastTitle) == 0) return;
    // remember it first so a failing attempt is not repeated until the editor changes
    g_lastEd = ed;
    strcpy(g_lastTitle, title);
    g_quiet = true;
    SyncActive();
    g_quiet = false;
}

// ---------------------------------------------------------------- tray icon
#define WM_TRAY    (WM_APP + 100)
#define IDM_AUTO   1001
#define IDM_LOG    1002
#define IDM_QUIT   1003
#define IDM_SETUP  1004
#define IDB_DEFAULTS 1005
#define IDM_ABOUT  1006
#define IDC_HK     1100    // 1100.. = hotkey controls

static void TrayIcon(DWORD op) {
    NOTIFYICONDATAA nd;
    memset(&nd, 0, sizeof nd);
    nd.cbSize = offsetof(NOTIFYICONDATAA, guidItem);     // V2 size - also accepted by Windows XP
    nd.hWnd = g_wnd;
    nd.uID = 1;
    nd.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nd.uCallbackMessage = WM_TRAY;
    static HICON icon;
    if (!icon) icon = (HICON)LoadImageA(GetModuleHandleA(NULL), MAKEINTRESOURCEA(101), IMAGE_ICON,
                                        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR);
    if (!icon) icon = LoadIconA(NULL, IDI_APPLICATION);
    nd.hIcon = icon;
    snprintf(nd.szTip, sizeof nd.szTip, "TC2 Navigator %s - auto mode %s", TCN_FULL_STR, g_auto ? "ON" : "OFF");
    Shell_NotifyIconA(op, &nd);
}

// ---------------------------------------------------------------- settings window
static void SettingsSet(HWND h, bool defaults) {
    for (int i = 0; i < HK_COUNT; i++)
        SendDlgItemMessageA(h, IDC_HK + i, HKM_SETHOTKEY, defaults ? g_hk[i].def : g_keys[i], 0);
}

static bool SettingsApply(HWND h) {
    WORD k[HK_COUNT];
    for (int i = 0; i < HK_COUNT; i++) {
        k[i] = (WORD)SendDlgItemMessageA(h, IDC_HK + i, HKM_GETHOTKEY, 0, 0);
        BYTE vk = LOBYTE(k[i]);
        if (!vk) { k[i] = 0; continue; }
        const char *bad = NULL;
        if (!(HIBYTE(k[i]) & (HOTKEYF_CONTROL | HOTKEYF_ALT)) && !(vk >= VK_F1 && vk <= VK_F24))
            bad = "needs Ctrl or Alt (only F keys work alone).";
        for (int j = 0; j < i; j++) if (k[j] == k[i]) bad = "is the same as another shortcut.";
        if (bad) {
            char msg[256];
            snprintf(msg, sizeof msg, "The shortcut for \"%s\" %s", g_hk[i].label, bad);
            MessageBoxA(h, msg, "TC2 Navigator - warning", MB_OK | MB_ICONWARNING);
            return false;
        }
    }
    for (int i = 0; i < HK_COUNT; i++) g_keys[i] = k[i];
    if (!SaveKeys()) { Err("Cannot save the settings to %s (error %lu).", g_iniPath, GetLastError()); return false; }
    for (int i = 0; i < HK_COUNT; i++) {
        char n[64];
        KeyName(g_keys[i], n, sizeof n);
        Info("Settings: %s = %s", g_hk[i].label, n);
    }
    return true;
}

static LRESULT CALLBACK SettingsProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND) {
        switch (LOWORD(w)) {
            case IDOK:         if (SettingsApply(h)) DestroyWindow(h); break;
            case IDCANCEL:     DestroyWindow(h); break;
            case IDB_DEFAULTS: SettingsSet(h, true); break;
        }
        return 0;
    }
    if (m == WM_DESTROY) { g_settings = NULL; return 0; }
    return DefWindowProcA(h, m, w, l);
}

static HWND Child(HWND par, const char *cls, const char *text, DWORD style, int x, int y, int cx, int cy, int id) {
    HWND h = CreateWindowExA(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, cx, cy, par,
                             (HMENU)(INT_PTR)id, GetModuleHandleA(NULL), NULL);
    SendMessageA(h, WM_SETFONT, (WPARAM)GetStockObject(DEFAULT_GUI_FONT), FALSE);
    return h;
}

static void ShowSettings(void) {
    if (g_settings) { SetForegroundWindow(g_settings); return; }
    static bool registered;
    if (!registered) {
        INITCOMMONCONTROLSEX ic = { sizeof ic, ICC_HOTKEY_CLASS };
        InitCommonControlsEx(&ic);
        WNDCLASSA wc;
        memset(&wc, 0, sizeof wc);
        wc.lpfnWndProc = SettingsProc;
        wc.hInstance = GetModuleHandleA(NULL);
        wc.lpszClassName = "TC2NavigatorSettings";
        wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
        wc.hIcon = LoadIconA(wc.hInstance, MAKEINTRESOURCEA(101));
        RegisterClassA(&wc);
        registered = true;
    }
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT r = { 0, 0, 400, 56 + HK_COUNT * 32 + 30 };
    AdjustWindowRect(&r, style, FALSE);
    int cx = r.right - r.left, cy = r.bottom - r.top;
    HWND h = CreateWindowExA(WS_EX_TOPMOST, "TC2NavigatorSettings", "TC2 Navigator " TCN_FULL_STR " - Settings", style,
                             (GetSystemMetrics(SM_CXSCREEN) - cx) / 2, (GetSystemMetrics(SM_CYSCREEN) - cy) / 2,
                             cx, cy, NULL, NULL, GetModuleHandleA(NULL), NULL);
    if (!h) return;
    Child(h, "STATIC", "Click a field and press the new shortcut (Backspace = none).", 0, 12, 12, 376, 18, 0);
    for (int i = 0; i < HK_COUNT; i++) {
        Child(h, "STATIC", g_hk[i].label, 0, 12, 44 + i * 32, 200, 18, 0);
        Child(h, HOTKEY_CLASSA, "", WS_TABSTOP | WS_BORDER, 220, 40 + i * 32, 168, 23, IDC_HK + i);
    }
    int y = 48 + HK_COUNT * 32;
    Child(h, "BUTTON", "Defaults", WS_TABSTOP, 12, y, 85, 26, IDB_DEFAULTS);
    Child(h, "BUTTON", "OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 210, y, 85, 26, IDOK);
    Child(h, "BUTTON", "Cancel", WS_TABSTOP, 303, y, 85, 26, IDCANCEL);
    SettingsSet(h, false);
    g_settings = h;
    ShowWindow(h, SW_SHOW);
    SetForegroundWindow(h);
    SetFocus(GetDlgItem(h, IDC_HK));
}

static void ShowAbout(void) {
    static bool open;
    if (open) return;
    open = true;
    char msg[512];
    snprintf(msg, sizeof msg,
             "TC2 Navigator\nVersion: %s\nBuild: %d\nCompiled: %s %s (%d-bit)",
             TCN_VER_STR, TCN_BUILD, __DATE__, __TIME__, (int)sizeof(void *) * 8);
    MessageBoxA(NULL, msg, "TC2 Navigator - About", MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
    open = false;
}

static void ShowTrayMenu(void) {
    HMENU m = CreatePopupMenu();
    AppendMenuA(m, MF_STRING | (g_auto ? MF_CHECKED : 0), IDM_AUTO, "Auto mode (follow the active editor)");
    AppendMenuA(m, MF_STRING, IDM_SETUP, "Settings...");
    AppendMenuA(m, MF_STRING, IDM_LOG, "Open log");
    AppendMenuA(m, MF_STRING, IDM_ABOUT, "About...");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, IDM_QUIT, "Quit");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_wnd);                  // required so the menu closes when clicking elsewhere
    TrackPopupMenu(m, TPM_RIGHTBUTTON, pt.x, pt.y, 0, g_wnd, NULL);
    PostMessage(g_wnd, WM_NULL, 0, 0);
    DestroyMenu(m);
}

static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TRAY && (LOWORD(l) == WM_RBUTTONUP || LOWORD(l) == WM_LBUTTONUP)) { ShowTrayMenu(); return 0; }
    if (m == g_wmTaskbar && g_wmTaskbar) { TrayIcon(NIM_ADD); return 0; }
    if (m == WM_COMMAND) {
        switch (LOWORD(w)) {
            case IDM_AUTO:
                g_auto = !g_auto;
                g_lastEd = NULL;                 // the next tick selects the current unit
                Info("Tray: auto mode %s", g_auto ? "ON" : "OFF");
                TrayIcon(NIM_MODIFY);
                break;
            case IDM_SETUP: ShowSettings(); break;
            case IDM_LOG: ShellExecuteA(NULL, "open", g_logPath, NULL, NULL, SW_SHOWNORMAL); break;
            case IDM_ABOUT: ShowAbout(); break;
            case IDM_QUIT: PostThreadMessage(g_workerTid, EV_QUIT, 0, 0); break;
        }
        return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

// ---------------------------------------------------------------- main
int main(int argc, char **argv) {
    char path[MAX_PATH];
    GetModuleFileNameA(NULL, path, MAX_PATH);
    char *slash = strrchr(path, '\\');
    if (slash) strcpy(slash + 1, "TC2_navigator.log"); else strcpy(path, "TC2_navigator.log");
    g_log = fopen(path, "a");
    strcpy(g_logPath, path);
    strcpy(g_iniPath, path);
    char *ext = strrchr(g_iniPath, '.');
    if (ext) strcpy(ext, ".ini");
    LoadKeys();

    // GUI application (no console window); when started from a console, print there (test modes)
    if (AttachConsole(ATTACH_PARENT_PROCESS)) { freopen("CONOUT$", "w", stdout); }
    SetConsoleTitleA("TC2 Navigator");
    printf("========================================\n");
    printf("  TC2 Navigator %s (%s %s)\n", TCN_FULL_STR, __DATE__, __TIME__);
    printf("========================================\n");
    for (int k = 0; k < HK_COUNT; k++) {
        char n[64];
        KeyName(g_keys[k], n, sizeof n);
        printf("  %-20s - %s\n", n, g_hk[k].label);
    }
    printf("  double-click in Messages - select the found unit in the tree\n");
    printf("  Log: %s\n", path);
    printf("========================================\n");
    Info("Start, version %s, compiled %s %s.", TCN_FULL_STR, __DATE__, __TIME__);

    // test mode without hooks: "sync" or "reveal NAME"
    if (argc >= 2 && !_stricmp(argv[1], "sync")) { SyncActive(); return 0; }
    if (argc >= 3 && !_stricmp(argv[1], "reveal")) {
        LARGE_INTEGER t0; QueryPerformanceCounter(&t0);
        if (!Prepare()) return 1;
        DWORD node = FindNode(argv[2], argc >= 4 ? argv[3] : NULL);
        if (!node) { Warn("'%s' not found.", argv[2]); return 2; }
        if (Reveal(node)) Ok("'%s' selected in %.0f ms.", argv[2], Ms(t0));
        return 0;
    }

    // only one instance (autostart + manual start must not double-handle the keys)
    HANDLE inst = CreateMutexA(NULL, FALSE, "Local\\TC2NavigatorSingleInstance");
    if (inst && GetLastError() == ERROR_ALREADY_EXISTS) { Info("Already running - exiting."); return 0; }

    g_workerTid = GetCurrentThreadId();
    WNDCLASSA wc;
    memset(&wc, 0, sizeof wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "TC2NavigatorTray";
    RegisterClassA(&wc);
    g_wnd = CreateWindowExA(0, wc.lpszClassName, "TC2 Navigator", WS_POPUP, 0, 0, 0, 0, NULL, NULL, wc.hInstance, NULL);
    g_wmTaskbar = RegisterWindowMessageA("TaskbarCreated");
    // running as administrator: Windows (UIPI) would block "TaskbarCreated" from explorer -> allow it (Vista+, not on XP)
    typedef BOOL (WINAPI *ChangeFilterFn)(UINT, DWORD);
    ChangeFilterFn changeFilter = (ChangeFilterFn)(void *)GetProcAddress(GetModuleHandleA("user32.dll"), "ChangeWindowMessageFilter");
    if (changeFilter) changeFilter(g_wmTaskbar, 1 /* MSGFLT_ADD */);
    TrayIcon(NIM_ADD);
    MSG msg;
    PeekMessage(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE);   // creates the message queue
    DWORD hookTid = 0;
    HANDLE ht = CreateThread(NULL, 0, HookThread, NULL, 0, &hookTid);
    if (!ht) { Err("Cannot start the hook thread."); return 1; }

    SetTimer(NULL, 1, AUTO_POLL_MS, NULL);
    while (GetMessage(&msg, NULL, 0, 0) > 0) {
        if (msg.message == EV_QUIT) break;
        if (FindKey(&msg)) continue;
        if (g_settings && IsDialogMessageA(g_settings, &msg)) continue;
        if (msg.hwnd) { TranslateMessage(&msg); DispatchMessage(&msg); continue; }   // tray window messages
        // on repeated key presses process only the last event of the given type
        MSG next;
        while (PeekMessage(&next, NULL, msg.message, msg.message, PM_REMOVE)) msg = next;
        switch (msg.message) {
            case WM_TIMER:   AutoTick(); break;
            case EV_SYNC:    Info("Shortcut: select, auto mode ON"); g_auto = true; SyncActive(); TrayIcon(NIM_MODIFY); break;
            case EV_AUTOOFF: Info("Shortcut: auto mode OFF"); g_auto = false; TrayIcon(NIM_MODIFY); break;
            case EV_FIND:    Info("Shortcut: find in tree"); ShowFind(); break;
            case EV_SFC:     Info("Shortcut: SFC jump"); SfcJump(); break;
            case EV_SEARCH: Info("Shortcut: global search"); GlobalSearch(); break;
            case EV_MSGDBL: Info("Double-click in Messages"); AfterMessageDblClick((HWND)msg.wParam); break;
        }
    }

    Info("Quit.");
    TrayIcon(NIM_DELETE);
    PostThreadMessage(hookTid, WM_QUIT, 0, 0);
    WaitForSingleObject(ht, 1000);
    if (g_log) fclose(g_log);
    return 0;
}
