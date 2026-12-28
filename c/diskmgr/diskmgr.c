/*
 * diskmgr.c - safety-first storage manager (Arch/Linux focus; Windows/macOS for the basics)
 *
 *   diskmgr scan                    disk usage + how much each cleanable location holds
 *   diskmgr clean                   DRY RUN: shows what would be deleted, deletes nothing
 *   diskmgr clean --apply           deletes the locations you select (asks YES first)
 *   diskmgr sizes <folder>          size of every item directly inside a folder (like du -d1)
 *   diskmgr big <folder> [N]        the N largest files under a folder
 *   diskmgr dev [root] [--apply]    find node_modules / Rust target / Python venv folders
 *   diskmgr dupes [folder] [MB] [--apply] find and optionally delete duplicate copies
 *   diskmgr apps [--apply]          list installed packages and optionally remove one
 *   diskmgr tips                    Arch maintenance tips (nothing is changed)
 *
 * Build:  gcc -O2 -Wall -o diskmgr diskmgr.c
 *
 * ---------------------------------------------------------------------------
 * PROTECTION RULES:
 *   1. 'clean --apply' only cleans a fixed whitelist. App removal and duplicate
 *      removal require their own explicit selections and confirmation.
 *   2. Duplicate removal retains one copy and verifies byte-for-byte before unlinking.
 *   3. While recursive deletion is active, any file or folder with an auth/session/profile name
 *      (Cookies, Login Data, Local Storage, Sessions, cookies.sqlite, logins.json,
 *      key4.db, ...) is skipped and counted as "protected".
 *   4. General cleanup never targets ~/.config, ~/.mozilla, ~/.ssh, ~/.gnupg etc.
 *      App-data cleanup only offers exact package-name matches in known user-data roots.
 *   5. Symlinks are never followed. Dry run is the default.
 * ---------------------------------------------------------------------------
 */

#ifndef _WIN32
  #define _POSIX_C_SOURCE 200809L
  #define _DEFAULT_SOURCE
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <errno.h>
#include <limits.h>

#ifdef _WIN32
  #define WIN32_LEAN_AND_MEAN
  #include <windows.h>
  #define SEP_STR "\\"
  #define STRCI _stricmp
#else
  #include <dirent.h>
  #include <strings.h>
  #include <sys/stat.h>
  #include <sys/statvfs.h>
  #include <sys/wait.h>
  #include <unistd.h>
  #define SEP_STR "/"
  #define STRCI strcasecmp
#endif

#define PATH_LEN    2048
#define MAX_TARGETS 160
#define MAX_BIG     100

typedef unsigned long long u64;
typedef void (*FileCb)(const char *path, u64 size, void *ctx);

typedef struct {
    char label[112];
    char path[PATH_LEN];
    u64  size;
    int  selected;
    int  report_only;           /* shown for information, can never be deleted */
} Target;
typedef struct { char path[PATH_LEN]; u64 size; } BigFile;
typedef struct { BigFile f[MAX_BIG]; int n; int cap; } BigList;
typedef struct { const char *label; const char *cmd; const char *req; } Cmd; /* req = binary needed */

static Target T[MAX_TARGETS];
static int nT = 0;

/* ------------------------------------------------------------ protection */

/* Names that hold logins, cookies, sessions, profiles or keys. Never deleted. */
static const char *PROTECTED[] = {
    "Cookies", "Cookies-journal", "Login Data", "Login Data For Account", "Web Data",
    "Local Storage", "Session Storage", "Sessions", "Current Session", "Current Tabs",
    "Last Session", "Last Tabs", "IndexedDB", "Network", "Preferences", "Secure Preferences",
    "Bookmarks", "History", "Extensions", "Local Extension Settings", "Service Worker",
    "cookies.sqlite", "cookies.sqlite-wal", "key3.db", "key4.db", "logins.json",
    "places.sqlite", "sessionstore.js", "sessionstore-backups", "permissions.sqlite",
    "webappsstore.sqlite", "prefs.js", "user.js", "storage", "keyrings", "credentials",
    "auth.json", "tokens.json", ".ssh", ".gnupg", "id_rsa", "id_ed25519", "id_ecdsa",
    NULL
};

/* Any deletable target whose real path contains one of these is refused. */
static const char *FORBIDDEN[] = {
    "/.config", "/.mozilla", "/.ssh", "/.gnupg", "/.thunderbird", "/.password-store",
    "/.local/share/keyrings", "/.local/share/kwalletd", "/.aws", "/.kube",
    "\\.config", "\\.ssh", "\\.gnupg", "\\AppData\\Roaming",
    NULL
};

static int is_protected_name(const char *name) {
    for (int i = 0; PROTECTED[i]; i++)
        if (!STRCI(name, PROTECTED[i])) return 1;
    return 0;
}

static int path_forbidden(const char *p) {
    for (int i = 0; FORBIDDEN[i]; i++)
        if (strstr(p, FORBIDDEN[i])) return 1;
    return 0;
}

/* ------------------------------------------------------------ helpers */

static void human(u64 bytes, char *out, size_t n) {
    const char *units[] = {"B", "KB", "MB", "GB", "TB"};
    double v = (double)bytes;
    int i = 0;
    while (v >= 1024.0 && i < 4) { v /= 1024.0; i++; }
    snprintf(out, n, "%.1f %s", v, units[i]);
}

static int ask(const char *prompt, char *buf, size_t n) {
    printf("%s", prompt);
    fflush(stdout);
    if (!fgets(buf, (int)n, stdin)) return 0;
    buf[strcspn(buf, "\r\n")] = 0;
    return 1;
}

static int is_dir(const char *p) {
#ifdef _WIN32
    DWORD a = GetFileAttributesA(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

/* "1 3 5" -> sel[0],sel[2],sel[4] = 1 ; "all" selects everything if allowed */
static void parse_selection(const char *in, char *sel, int n, int allow_all) {
    if (allow_all && !strncmp(in, "all", 3)) { memset(sel, 1, (size_t)n); return; }
    const char *p = in;
    char *end;
    while (*p) {
        long v = strtol(p, &end, 10);
        if (end == p) { p++; continue; }
        if (v >= 1 && v <= n) sel[v - 1] = 1;
        p = end;
    }
}

/* ------------------------------------------------------ directory walking */

/* Calls cb for every regular file under dir (recursive, never follows links). */
static void walk(const char *dir, FileCb cb, void *ctx) {
    char p[PATH_LEN];
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    snprintf(p, sizeof p, "%s\\*", dir);
    HANDLE h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        snprintf(p, sizeof p, "%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            walk(p, cb, ctx);
        else
            cb(p, ((u64)fd.nFileSizeHigh << 32) | fd.nFileSizeLow, ctx);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode))      walk(p, cb, ctx);
        else if (S_ISREG(st.st_mode)) cb(p, (u64)st.st_size, ctx);
    }
    closedir(d);
#endif
}

static void add_size_cb(const char *p, u64 s, void *ctx) { (void)p; *(u64 *)ctx += s; }

static u64 dir_size(const char *dir) {
    u64 total = 0;
    walk(dir, add_size_cb, &total);
    return total;
}

/*
 * Deletes everything INSIDE dir (not dir itself). In dry mode only counts.
 * guard=1 skips anything with a protected (login/session/profile) name.
 */
static void purge(const char *dir, int dry, int guard, u64 *freed, int *fails, int *kept) {
    char p[PATH_LEN];
#ifdef _WIN32
    WIN32_FIND_DATAA fd;
    snprintf(p, sizeof p, "%s\\*", dir);
    HANDLE h = FindFirstFileA(p, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!strcmp(fd.cFileName, ".") || !strcmp(fd.cFileName, "..")) continue;
        if (guard && is_protected_name(fd.cFileName)) { (*kept)++; continue; }
        snprintf(p, sizeof p, "%s\\%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            purge(p, dry, guard, freed, fails, kept);
            if (!dry && !RemoveDirectoryA(p)) (*fails)++;
        } else {
            u64 s = ((u64)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (dry) *freed += s;
            else {
                SetFileAttributesA(p, FILE_ATTRIBUTE_NORMAL);
                if (DeleteFileA(p)) *freed += s; else (*fails)++;
            }
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(dir);
    if (!d) { (*fails)++; return; }
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (guard && is_protected_name(e->d_name)) { (*kept)++; continue; }
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            purge(p, dry, guard, freed, fails, kept);
            if (!dry && rmdir(p) != 0 && errno != ENOTEMPTY) (*fails)++;  /* ENOTEMPTY = a protected item was kept: expected */
        } else {
            u64 s = S_ISREG(st.st_mode) ? (u64)st.st_size : 0;
            if (dry) *freed += s;
            else if (unlink(p) == 0) *freed += s;
            else (*fails)++;
        }
    }
    closedir(d);
#endif
}

/* ------------------------------------------------------------ targets */

static void add_target(const char *label, const char *base, const char *rel, int report_only) {
    if (!base || !*base || nT >= MAX_TARGETS) return;
    Target *t = &T[nT];
    snprintf(t->path, sizeof t->path, "%s%s%s", base, (rel && *rel) ? SEP_STR : "", rel ? rel : "");
    if (!is_dir(t->path)) return;
    if (!report_only) {
#ifndef _WIN32
        char *rp = realpath(t->path, NULL);          /* resolve symlinks BEFORE checking */
        if (!rp) return;
        snprintf(t->path, sizeof t->path, "%s", rp);
        free(rp);
#else
        if (GetFileAttributesA(t->path) & FILE_ATTRIBUTE_REPARSE_POINT) return;
#endif
        if (strlen(t->path) < 8 || path_forbidden(t->path)) return;
    }
    snprintf(t->label, sizeof t->label, "%s", label);
    t->size = 0;
    t->selected = 0;
    t->report_only = report_only;
    nT++;
}

#if !defined(_WIN32) && !defined(__APPLE__)
static void add_flatpak_caches(const char *home) {
    char base[PATH_LEN];
    snprintf(base, sizeof base, "%s/.var/app", home);
    DIR *d = opendir(base);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char lab[112], rel[PATH_LEN];
        snprintf(lab, sizeof lab, "Flatpak app cache: %.80s", e->d_name);
        snprintf(rel, sizeof rel, ".var/app/%s/cache", e->d_name);
        add_target(lab, home, rel, 0);
    }
    closedir(d);
}
#endif

static void build_targets(void) {
#ifdef _WIN32
    const char *tmp = getenv("TEMP"), *lad = getenv("LOCALAPPDATA"), *win = getenv("SystemRoot");
    add_target("User temp files", tmp, "", 0);
    add_target("Windows temp (needs Admin)", win, "Temp", 0);
    add_target("Windows Update download cache (needs Admin)", win, "SoftwareDistribution\\Download", 0);
    add_target("Crash dumps", lad, "CrashDumps", 0);
    add_target("Internet cache", lad, "Microsoft\\Windows\\INetCache", 0);
    add_target("Thumbnail/icon cache", lad, "Microsoft\\Windows\\Explorer", 0);
    add_target("Chrome cache", lad, "Google\\Chrome\\User Data\\Default\\Cache", 0);
    add_target("Chrome code cache", lad, "Google\\Chrome\\User Data\\Default\\Code Cache", 0);
    add_target("Edge cache", lad, "Microsoft\\Edge\\User Data\\Default\\Cache", 0);
    add_target("Edge code cache", lad, "Microsoft\\Edge\\User Data\\Default\\Code Cache", 0);
    add_target("pip cache", lad, "pip\\Cache", 0);
    add_target("npm cache", lad, "npm-cache", 0);
#elif defined(__APPLE__)
    const char *h = getenv("HOME");
    add_target("User caches", h, "Library/Caches", 0);
    add_target("User logs", h, "Library/Logs", 0);
    add_target("Trash", h, ".Trash", 0);
    add_target("npm cache", h, ".npm/_cacache", 0);
#else
    const char *h = getenv("HOME");
    if (!h) return;
    /* --- safe to delete: everything here is regenerated or re-downloaded on demand --- */
    add_target("Trash (files)",                      h, ".local/share/Trash/files", 0);
    add_target("Trash (metadata)",                   h, ".local/share/Trash/info", 0);
    add_target("Thumbnails",                         h, ".cache/thumbnails", 0);
    add_target("GPU shader cache (Mesa)",            h, ".cache/mesa_shader_cache", 0);
    add_target("GPU shader cache (NVIDIA)",          h, ".cache/nvidia", 0);
    add_target("Firefox disk cache (not cookies/logins)",  h, ".cache/mozilla", 0);
    add_target("Chromium disk cache (not cookies/logins)", h, ".cache/chromium", 0);
    add_target("Chrome disk cache (not cookies/logins)",   h, ".cache/google-chrome", 0);
    add_target("Brave disk cache (not cookies/logins)",    h, ".cache/BraveSoftware", 0);
    add_target("Edge disk cache (not cookies/logins)",     h, ".cache/microsoft-edge", 0);
    add_target("yay build cache",                    h, ".cache/yay", 0);
    add_target("paru build cache",                   h, ".cache/paru", 0);
    add_target("pip cache",                          h, ".cache/pip", 0);
    add_target("Yarn cache",                         h, ".cache/yarn", 0);
    add_target("npm cache",                          h, ".npm/_cacache", 0);
    add_target("Go build cache",                     h, ".cache/go-build", 0);
    add_target("Cargo downloaded crates",            h, ".cargo/registry/cache", 0);
    add_target("Cargo crate sources",                h, ".cargo/registry/src", 0);
    add_target("Cargo git checkouts",                h, ".cargo/git/checkouts", 0);
    add_target("Gradle caches",                      h, ".gradle/caches", 0);
    add_target("Conda package cache",                h, ".conda/pkgs", 0);
    add_target("Hugging Face cache (models re-download)", h, ".cache/huggingface", 0);
    add_target("JetBrains IDE caches",               h, ".cache/JetBrains", 0);
    add_target("PyTorch cache",                      h, ".cache/torch", 0);
    add_target("uv package cache",                   h, ".cache/uv", 0);
    add_target("pre-commit cache",                   h, ".cache/pre-commit", 0);
    add_target("Steam shader cache",                 h, ".local/share/Steam/steamapps/shadercache", 0);
    add_flatpak_caches(h);

    /* --- report only: shown so you can decide manually, the tool will NOT delete these --- */
    add_target("pacman package cache (prune with paccache)", "/var/cache/pacman/pkg", "", 1);
    add_target("systemd coredumps (needs sudo)",     "/var/lib/systemd/coredump", "", 1);
    add_target("Downloads folder",                   h, "Downloads", 1);
    add_target("Ollama models",                      h, ".ollama/models", 1);
    add_target("Maven repository (may hold local installs)", h, ".m2/repository", 1);
    add_target("Rust toolchains",                    h, ".rustup/toolchains", 1);
    add_target("Steam installed games",              h, ".local/share/Steam/steamapps/common", 1);
    add_target("Steam game prefixes (contain saves!)", h, ".local/share/Steam/steamapps/compatdata", 1);
    add_target("Flatpak apps (system)",              "/var/lib/flatpak", "", 1);
#endif
}

#ifdef _WIN32
static Cmd EXTRA[] = {
    {"Empty Recycle Bin",
     "powershell -NoProfile -Command \"Clear-RecycleBin -Force -ErrorAction SilentlyContinue\"", NULL},
    {"Windows component store cleanup (Admin, slow)",
     "Dism.exe /Online /Cleanup-Image /StartComponentCleanup", NULL},
};
#elif defined(__APPLE__)
static Cmd EXTRA[] = {
    {"Homebrew cleanup", "brew cleanup --prune=all", "brew"},
};
#else
static Cmd EXTRA[] = {
    {"Trim systemd journal to 200 MB (sudo)", "sudo journalctl --vacuum-size=200M", "journalctl"},
    {"Delete systemd coredumps (sudo)",
     "sudo find /var/lib/systemd/coredump -type f -delete", "coredumpctl"},
    /* Arch Linux */
    {"Prune pacman cache, keep newest 1 version (sudo, needs pacman-contrib)",
     "sudo paccache -rk1", "paccache"},
    {"Remove cached packages that are no longer installed (sudo pacman -Sc)",
     "sudo pacman -Sc", "pacman"},
    {"Remove orphaned packages (pacman shows the list and asks first)",
     "orphans=$(pacman -Qdtq); if [ -n \"$orphans\" ]; then sudo pacman -Rns $orphans; "
     "else echo No orphaned packages.; fi", "pacman"},
    /* Debian/Ubuntu and Fedora, only offered if present */
    {"Clear apt package cache (sudo)", "sudo apt-get clean", "apt-get"},
    {"Clear dnf package cache (sudo)", "sudo dnf clean all", "dnf"},
    /* Containers, language tooling, SSD */
    {"Flatpak: remove unused runtimes", "flatpak uninstall --unused", "flatpak"},
    {"Docker: remove stopped containers and unused images (volumes kept; docker asks first)",
     "docker system prune -a", "docker"},
    {"Podman: remove stopped containers and unused images (volumes kept)",
     "podman system prune -a", "podman"},
    {"Go: clear module cache", "go clean -modcache", "go"},
    {"TRIM the SSD (frees no space, keeps it fast; sudo)", "sudo fstrim -av", "fstrim"},
};
#endif
#define N_EXTRA ((int)(sizeof EXTRA / sizeof EXTRA[0]))

/* Returns 1 if the required binary exists (always 1 when there is no requirement). */
static int have(const char *bin) {
    if (!bin) return 1;
#ifdef _WIN32
    return 1;
#else
    char c[128];
    snprintf(c, sizeof c, "command -v %s >/dev/null 2>&1", bin);
    return system(c) == 0;
#endif
}

/* ------------------------------------------------------------ disk + targets UI */

static void disk_info(void) {
    u64 total = 0, freeb = 0;
#ifdef _WIN32
    ULARGE_INTEGER a, t, f;
    if (GetDiskFreeSpaceExA(NULL, &a, &t, &f)) { total = t.QuadPart; freeb = f.QuadPart; }
#else
    struct statvfs sv;
    if (statvfs("/", &sv) == 0) {
        total = (u64)sv.f_blocks * sv.f_frsize;
        freeb = (u64)sv.f_bavail * sv.f_frsize;
    }
#endif
    if (!total) { printf("Could not read disk info.\n"); return; }
    char a[32], b[32], c[32];
    human(total, a, sizeof a);
    human(total - freeb, b, sizeof b);
    human(freeb, c, sizeof c);
    printf("Disk: %s total | %s used (%.0f%%) | %s free\n\n", a, b,
           100.0 * (double)(total - freeb) / (double)total, c);
}

static u64 scan_targets(void) {
    u64 reclaimable = 0;
    for (int i = 0; i < nT; i++) {
        printf("  scanning %-60.60s\r", T[i].label);
        fflush(stdout);
        T[i].size = dir_size(T[i].path);
        if (!T[i].report_only) reclaimable += T[i].size;
    }
    printf("%80s\r", "");
    return reclaimable;
}

static void drop_empty(void) {      /* hide targets that are empty or unreadable */
    int k = 0;
    for (int i = 0; i < nT; i++)
        if (T[i].size > 0) T[k++] = T[i];
    nT = k;
}

static void print_targets(void) {
    for (int i = 0; i < nT; i++) {
        char s[32];
        human(T[i].size, s, sizeof s);
        printf("  [%2d] %-56.56s %10s%s\n       %s\n", i + 1, T[i].label, s,
               T[i].report_only ? "  (report only)" : "", T[i].path);
    }
}

static void cmd_scan(void) {
    disk_info();
    build_targets();
    u64 sum = scan_targets();
    drop_empty();
    print_targets();
    char s[32];
    human(sum, s, sizeof s);
    printf("\nSafely reclaimable (caches/temp/trash): %s\n", s);
    printf("Config, cookies, sessions and logins are never touched.\n");
    printf("Next: 'diskmgr clean' (dry run), 'diskmgr dev', 'diskmgr dupes', 'diskmgr tips'\n");
}

static void cmd_clean(int apply) {
    disk_info();
    build_targets();
    scan_targets();
    drop_empty();
    print_targets();
    if (nT == 0) { printf("Nothing to clean.\n"); return; }

    char buf[256];
    printf("\nNever touched: config folders, browser cookies/logins/sessions, SSH/GPG keys, keyrings.\n");
    printf("%s\n", apply ? "MODE: DELETE FOR REAL" : "MODE: dry run (nothing will be deleted)");
    if (!ask("Select numbers (e.g. 1 3 4), 'all' (all non-report items), or Enter to cancel: ",
             buf, sizeof buf) || !*buf) {
        printf("Cancelled.\n");
        return;
    }

    char sel[MAX_TARGETS] = {0};
    int all = !strncmp(buf, "all", 3), any = 0;
    parse_selection(buf, sel, nT, 1);
    for (int i = 0; i < nT; i++) {
        if (!sel[i]) continue;
        if (T[i].report_only) {
            if (!all) printf("  #%d is report-only and is never deleted by this tool.\n", i + 1);
            continue;
        }
        T[i].selected = 1;
        any = 1;
    }
    if (!any) { printf("Nothing selected.\n"); return; }

    if (apply) {
        printf("\nClose your browsers and other apps first for best results.\n");
        if (!ask("Type YES to permanently delete the selected items: ", buf, sizeof buf) ||
            strcmp(buf, "YES")) {
            printf("Cancelled.\n");
            return;
        }
    }

    u64 freed = 0;
    int fails = 0, kept = 0;
    for (int i = 0; i < nT; i++) {
        if (!T[i].selected) continue;
        u64 before = freed;
        purge(T[i].path, !apply, 1, &freed, &fails, &kept);
        char s[32];
        human(freed - before, s, sizeof s);
        printf("  %s %-56.56s %10s\n", apply ? "cleaned    " : "would clean", T[i].label, s);
    }

    char s[32];
    human(freed, s, sizeof s);
    printf("\n%s %s", apply ? "Freed" : "Would free", s);
    if (kept)  printf("\n%d login/session/profile items were protected and left untouched", kept);
    if (fails) printf("\n%d items skipped (in use or no permission)", fails);
    printf("\n");

    printf("\nExtra system-level cleanups:\n");
    for (int i = 0; i < N_EXTRA; i++) {
        if (!have(EXTRA[i].req)) continue;   /* e.g. skip apt/dnf on Arch */
        if (!apply) { printf("  would offer: %s\n", EXTRA[i].label); continue; }
        char q[320];
        snprintf(q, sizeof q, "  Run '%s'? [y/N]: ", EXTRA[i].label);
        if (ask(q, buf, sizeof buf) && (buf[0] == 'y' || buf[0] == 'Y')) {
            int rc = system(EXTRA[i].cmd);
            if (rc != 0) printf("  (command exited with status %d)\n", rc);
        }
    }
    if (apply) { printf("\n"); disk_info(); }
}

/* ------------------------------------------------------------ big files */

static void big_cb(const char *p, u64 s, void *ctx) {
    BigList *L = (BigList *)ctx;
    if (L->n == L->cap && s <= L->f[L->n - 1].size) return;
    int i = (L->n < L->cap) ? L->n++ : L->n - 1;
    while (i > 0 && L->f[i - 1].size < s) { L->f[i] = L->f[i - 1]; i--; }
    snprintf(L->f[i].path, sizeof L->f[i].path, "%s", p);
    L->f[i].size = s;
}

static void cmd_big(const char *dir, int n) {
    if (!is_dir(dir)) { printf("Not a folder: %s\n", dir); return; }
    if (n < 1) n = 20;
    if (n > MAX_BIG) n = MAX_BIG;
    static BigList L;
    L.n = 0;
    L.cap = n;
    printf("Scanning %s ...\n", dir);
    walk(dir, big_cb, &L);
    for (int i = 0; i < L.n; i++) {
        char s[32];
        human(L.f[i].size, s, sizeof s);
        printf("%2d. %10s  %s\n", i + 1, s, L.f[i].path);
    }
    printf("\nReview these yourself - this command never deletes anything.\n");
}

/* ------------------------------------------------------------ apps + tips */

#if !defined(_WIN32) && !defined(__APPLE__)
typedef struct { char *name; } InstalledApp;
typedef struct { char path[PATH_LEN]; int is_dir; } AppData;

static int cmp_app(const void *a, const void *b) {
    const InstalledApp *x = a, *y = b;
    return strcmp(x->name, y->name);
}

static int run_package_listing(const char *command, InstalledApp **apps, size_t *count) {
    FILE *pipe = popen(command, "r");
    if (!pipe) {
        printf("Could not start the package listing command: %s\n", strerror(errno));
        return 0;
    }
    char *line = NULL;
    size_t line_cap = 0, cap = 0;
    ssize_t len;
    int ok = 1;
    while ((len = getline(&line, &line_cap, pipe)) >= 0) {
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = '\0';
        if (!len) continue;
        if (*count == cap) {
            size_t next = cap ? cap * 2 : 128;
            InstalledApp *tmp = realloc(*apps, next * sizeof **apps);
            if (!tmp) { ok = 0; break; }
            *apps = tmp;
            cap = next;
        }
        (*apps)[*count].name = strdup(line);
        if (!(*apps)[*count].name) { ok = 0; break; }
        (*count)++;
    }
    free(line);
    int status = pclose(pipe);
    if (!ok) {
        printf("Could not allocate memory while listing installed packages.\n");
        return 0;
    }
    if (status == -1 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("The installed-package listing command failed.\n");
        return 0;
    }
    return 1;
}

static int run_package_removal(const char *manager, const char *package) {
    pid_t pid = fork();
    if (pid < 0) {
        printf("Could not start package removal: %s\n", strerror(errno));
        return 0;
    }
    if (pid == 0) {
        if (!strcmp(manager, "pacman")) {
            execlp("sudo", "sudo", "pacman", "-Rns", "--", package, (char *)NULL);
        } else if (!strcmp(manager, "apt")) {
            execlp("sudo", "sudo", "apt-get", "purge", "--", package, (char *)NULL);
        } else if (!strcmp(manager, "dnf")) {
            execlp("sudo", "sudo", "dnf", "remove", package, (char *)NULL);
        } else {
            execlp("sudo", "sudo", "rpm", "-e", package, (char *)NULL);
        }
        fprintf(stderr, "Could not execute package manager: %s\n", strerror(errno));
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno == EINTR) continue;
        printf("Could not wait for package manager: %s\n", strerror(errno));
        return 0;
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        printf("Package removal did not complete successfully; package data was left untouched.\n");
        return 0;
    }
    return 1;
}

static int app_data_path(const char *home, const char *relative, const char *name,
                         AppData *out) {
    char candidate[PATH_LEN], resolved_home[PATH_LEN], resolved_candidate[PATH_LEN];
    struct stat st;
    if (snprintf(candidate, sizeof candidate, "%s/%s/%s", home, relative, name) >=
        (int)sizeof candidate)
        return 0;
    if (lstat(candidate, &st) != 0 || S_ISLNK(st.st_mode) ||
        (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)))
        return 0;
    if (!realpath(home, resolved_home) || !realpath(candidate, resolved_candidate)) return 0;
    size_t home_len = strlen(resolved_home);
    if (strncmp(resolved_candidate, resolved_home, home_len) ||
        (resolved_candidate[home_len] && resolved_candidate[home_len] != '/'))
        return 0;
    if (is_protected_name(name)) return 0;
    snprintf(out->path, sizeof out->path, "%s", resolved_candidate);
    out->is_dir = S_ISDIR(st.st_mode);
    return 1;
}

static size_t find_app_data(const char *home, const char *package, AppData *items, size_t cap) {
    static const char *roots[] = {
        ".config", ".cache", ".local/share", ".local/state", ".local/lib", ".var/app"
    };
    size_t count = 0;
    for (size_t i = 0; i < sizeof roots / sizeof roots[0] && count < cap; i++)
        if (app_data_path(home, roots[i], package, &items[count])) count++;
    char legacy[PATH_LEN];
    if (count < cap && snprintf(legacy, sizeof legacy, ".%s", package) < (int)sizeof legacy &&
        app_data_path(home, "", legacy, &items[count]))
        count++;
    return count;
}

static void clean_app_data(const char *home, const char *package) {
    AppData items[8];
    size_t count = find_app_data(home, package, items, sizeof items / sizeof items[0]);
    if (!count) {
        printf("No exact package-name-matched user data directories or files were found.\n");
        return;
    }
    printf("Possible remaining user data for %s (only exact package-name matches):\n", package);
    for (size_t i = 0; i < count; i++) {
        char size_text[32];
        u64 size = items[i].is_dir ? dir_size(items[i].path) : 0;
        if (!items[i].is_dir) {
            struct stat st;
            if (stat(items[i].path, &st) == 0) size = (u64)st.st_size;
        }
        human(size, size_text, sizeof size_text);
        printf("  [%zu] %10s  %s%s\n", i + 1, size_text, items[i].path,
               items[i].is_dir ? "/" : "");
    }
    char buf[256];
    if (!ask("Select leftover paths to delete (numbers; Enter keeps them): ", buf, sizeof buf) ||
        !*buf) {
        printf("User data kept.\n");
        return;
    }
    char selected[8] = {0};
    parse_selection(buf, selected, (int)count, 0);
    int any = 0;
    for (size_t i = 0; i < count; i++) any |= selected[i] != 0;
    if (!any) { printf("No valid paths selected; user data kept.\n"); return; }
    if (!ask("Type YES to permanently delete the selected app data: ", buf, sizeof buf) ||
        strcmp(buf, "YES")) {
        printf("User data kept.\n");
        return;
    }
    u64 freed = 0;
    int fails = 0, protected = 0;
    for (size_t i = 0; i < count; i++) {
        if (!selected[i]) continue;
        struct stat st;
        if (lstat(items[i].path, &st) != 0 || S_ISLNK(st.st_mode)) {
            printf("  kept (path changed or is a symlink): %s\n", items[i].path);
        } else if (S_ISDIR(st.st_mode)) {
            purge(items[i].path, 0, 1, &freed, &fails, &protected);
            if (rmdir(items[i].path) != 0 && errno != ENOTEMPTY) fails++;
        } else if (S_ISREG(st.st_mode) && unlink(items[i].path) == 0) {
            freed += (u64)st.st_size;
        } else {
            printf("  could not remove %s: %s\n", items[i].path, strerror(errno));
            fails++;
        }
    }
    char freed_text[32];
    human(freed, freed_text, sizeof freed_text);
    printf("Removed app data; freed %s.", freed_text);
    if (protected) printf(" %d protected profile/login items were left untouched.", protected);
    if (fails) printf(" %d items could not be removed.", fails);
    printf("\n");
}

static void cmd_apps(const char *home, int apply) {
    const char *manager = NULL, *command = NULL;
    if (have("pacman")) { manager = "pacman"; command = "pacman -Q 2>/dev/null | awk '{print $1}'"; }
    else if (have("dpkg-query")) {
        manager = "apt";
        command = "dpkg-query -W -f='${binary:Package}\\n' 2>/dev/null";
    } else if (have("dnf")) {
        manager = "dnf";
        command = "dnf list installed 2>/dev/null | awk 'NR > 1 {print $1}' | sed 's/\\.[^.]*$//'";
    } else if (have("rpm")) {
        manager = "rpm";
        command = "rpm -qa --qf '%{NAME}\\n' 2>/dev/null";
    }
    if (!manager) {
        printf("No supported Linux package manager found (pacman, dpkg/apt, dnf, or rpm).\n");
        return;
    }
    InstalledApp *apps = NULL;
    size_t count = 0;
    if (!run_package_listing(command, &apps, &count)) goto done;
    if (count > 1) qsort(apps, count, sizeof *apps, cmp_app);
    printf("Installed packages managed by %s (%zu total; libraries and system packages are included):\n\n",
           manager, count);
    for (size_t i = 0; i < count; i++) printf("  [%zu] %s\n", i + 1, apps[i].name);
    if (!count) {
        printf("The package manager returned no installed packages.\n");
        goto done;
    }
    if (!apply) {
        printf("\nUse 'diskmgr apps --apply' to select a package to uninstall and optionally remove its user data.\n");
        goto done;
    }
    if (count > 1000000) {
        printf("Too many packages for the interactive selector; no changes made.\n");
        goto done;
    }
    char buf[256];
    if (!ask("\nSelect package numbers to uninstall (Enter cancels): ", buf, sizeof buf) || !*buf) {
        printf("Cancelled.\n");
        goto done;
    }
    unsigned char *selected = calloc(count, 1);
    if (!selected) {
        printf("Not enough memory to accept a selection.\n");
        goto done;
    }
    parse_selection(buf, (char *)selected, (int)count, 0);
    int removed_any = 0;
    for (size_t i = 0; i < count; i++) {
        if (!selected[i]) continue;
        char prompt[512], expected[320];
        snprintf(prompt, sizeof prompt, "Type REMOVE %s to uninstall this package: ", apps[i].name);
        snprintf(expected, sizeof expected, "REMOVE %s", apps[i].name);
        if (!ask(prompt, buf, sizeof buf) || strcmp(buf, expected)) {
            printf("Skipped %s.\n", apps[i].name);
            continue;
        }
        if (run_package_removal(manager, apps[i].name)) {
            removed_any = 1;
            printf("Package removal completed for %s.\n", apps[i].name);
            clean_app_data(home, apps[i].name);
        }
    }
    if (!removed_any) printf("No packages were removed.\n");
    free(selected);
done:
    for (size_t i = 0; i < count; i++) free(apps[i].name);
    free(apps);
}
#else
static void cmd_apps(const char *home, int apply) {
    (void)home;
#ifdef _WIN32
    printf("Installed programs (largest first). Uninstall via Settings > Apps, or: winget uninstall \"<name>\"\n\n");
    int rc = system("powershell -NoProfile -Command \""
           "Get-ItemProperty "
           "'HKLM:\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\*',"
           "'HKLM:\\Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\*',"
           "'HKCU:\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\*' "
           "-ErrorAction SilentlyContinue | "
           "Where-Object { $_.DisplayName -and $_.EstimatedSize } | "
           "Sort-Object EstimatedSize -Descending | "
           "Select-Object DisplayName, @{n='SizeMB';e={[int]($_.EstimatedSize/1024)}} | "
           "Format-Table -AutoSize\"");
#elif defined(__APPLE__)
    printf("Applications by size (KB). ");
    if (apply) printf("Uninstall through Finder or the application's own uninstaller.\n\n");
    else printf("Remove through Finder or the application's own uninstaller.\n\n");
    int rc = system("du -sk /Applications/*.app ~/Applications/*.app 2>/dev/null | sort -rn");
#endif
    if (rc != 0) printf("(package listing command failed)\n");
}
#endif

static void cmd_tips(void) {
    printf(
"Arch maintenance tips (nothing here is changed automatically):\n\n"
" Pacman cache      sudo pacman -S pacman-contrib && sudo systemctl enable --now paccache.timer\n"
" Journal cap       set SystemMaxUse=200M in /etc/systemd/journald.conf, then\n"
"                   sudo systemctl restart systemd-journald\n"
" No coredumps      set Storage=none in /etc/systemd/coredump.conf\n"
" Weekly TRIM       sudo systemctl enable --now fstrim.timer\n"
" ext4 reserve      findmnt -no FSTYPE /   then, if ext4: sudo tune2fs -m 1 /dev/<root-partition>\n"
"                   (default reserves 5%% of the disk for root - about 12 GB on 256 GB)\n"
" Package review    pacman -Qet   (explicitly installed, not required by others)\n"
"                   pacman -Qm    (AUR / foreign packages)\n"
" Old kernels       pacman -Q | grep -E '^linux'   (remove linux-lts/zen etc. if you never boot them)\n"
" Config leftovers  sudo find /etc -name '*.pacnew'   (review with pacdiff, do not auto-delete)\n"
" Btrfs snapshots   snapper list   or   timeshift --list\n"
" Explorers         ncdu -x /     or     dua i /\n"
" Swap/hibernate    ls -lh /swapfile ; swapon --show\n");
}

/* ------------------------------------------------------------ POSIX-only tools */

#ifndef _WIN32

/* ---- sizes: like du -d1, sorted ---- */
typedef struct { char name[256]; u64 size; int isdir; } Ent;

static int cmp_ent(const void *a, const void *b) {
    const Ent *x = a, *y = b;
    return (y->size > x->size) - (y->size < x->size);
}

static void cmd_sizes(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) { printf("Cannot open %s\n", dir); return; }
    Ent *list = NULL;
    size_t n = 0, cap = 0;
    struct dirent *e;
    char p[PATH_LEN];
    printf("Measuring %s ...\n", dir);
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st) != 0) continue;
        u64 s;
        int isd = 0;
        if (S_ISDIR(st.st_mode)) { s = dir_size(p); isd = 1; }
        else if (S_ISREG(st.st_mode)) s = (u64)st.st_size;
        else continue;
        if (n == cap) {
            size_t nc = cap ? cap * 2 : 64;
            Ent *tmp = realloc(list, nc * sizeof *list);
            if (!tmp) break;
            list = tmp;
            cap = nc;
        }
        snprintf(list[n].name, sizeof list[n].name, "%s", e->d_name);
        list[n].size = s;
        list[n].isdir = isd;
        n++;
    }
    closedir(d);
    qsort(list, n, sizeof *list, cmp_ent);
    for (size_t i = 0; i < n && i < 40; i++) {
        char s[32];
        human(list[i].size, s, sizeof s);
        printf("%10s  %s%s\n", s, list[i].name, list[i].isdir ? "/" : "");
    }
    free(list);
}

/* ---- dev: node_modules / target / venv finder ---- */
typedef struct { char path[PATH_LEN]; u64 size; long age_days; const char *kind; } Junk;
static Junk *J = NULL;
static size_t nJ = 0, capJ = 0;

static const char *junk_kind(const char *parent, const char *name) {
    char t[PATH_LEN];
    struct stat st;
    if (!strcmp(name, "node_modules")) return "node_modules";
    if (!strcmp(name, "target")) {
        snprintf(t, sizeof t, "%s/Cargo.toml", parent);
        if (stat(t, &st) == 0) return "rust target";
        snprintf(t, sizeof t, "%s/pom.xml", parent);
        if (stat(t, &st) == 0) return "maven target";
        return NULL;
    }
    if (!strcmp(name, ".venv") || !strcmp(name, "venv")) {
        snprintf(t, sizeof t, "%s/%s/pyvenv.cfg", parent, name);
        if (stat(t, &st) == 0) return "python venv";
    }
    return NULL;
}

static void find_junk(const char *dir, int depth) {
    if (depth > 12) return;
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char p[PATH_LEN];
    while ((e = readdir(d))) {
        const char *nm = e->d_name;
        if (!strcmp(nm, ".") || !strcmp(nm, "..")) continue;
        snprintf(p, sizeof p, "%s/%s", dir, nm);
        struct stat st;
        if (lstat(p, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        const char *kind = junk_kind(dir, nm);
        if (kind) {
            if (nJ == capJ) {
                size_t nc = capJ ? capJ * 2 : 64;
                Junk *tmp = realloc(J, nc * sizeof *J);
                if (!tmp) continue;
                J = tmp;
                capJ = nc;
            }
            Junk *j = &J[nJ++];
            snprintf(j->path, sizeof j->path, "%s", p);
            j->size = dir_size(p);
            j->age_days = (long)((time(NULL) - st.st_mtime) / 86400);
            j->kind = kind;
            continue;                       /* do not descend into it */
        }
        if (nm[0] == '.') continue;         /* skip hidden dirs: .config .cache .git .local ... */
        find_junk(p, depth + 1);
    }
    closedir(d);
}

static int cmp_junk(const void *a, const void *b) {
    const Junk *x = a, *y = b;
    return (y->size > x->size) - (y->size < x->size);
}

static int junk_name_ok(const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    return !strcmp(base, "node_modules") || !strcmp(base, "target") ||
           !strcmp(base, ".venv") || !strcmp(base, "venv");
}

static void cmd_dev(const char *root, int apply) {
    printf("Searching %s for node_modules, Rust/Maven target and Python venv folders...\n", root);
    find_junk(root, 0);
    if (!nJ) { printf("None found.\n"); return; }
    qsort(J, nJ, sizeof *J, cmp_junk);
    size_t shown = nJ > 40 ? 40 : nJ;
    u64 total = 0;
    for (size_t i = 0; i < nJ; i++) total += J[i].size;
    for (size_t i = 0; i < shown; i++) {
        char s[32];
        human(J[i].size, s, sizeof s);
        printf("  [%2zu] %10s  %-12s  last changed %4ld days ago\n       %s\n",
               i + 1, s, J[i].kind, J[i].age_days, J[i].path);
    }
    char ts[32];
    human(total, ts, sizeof ts);
    printf("\nTotal in %zu folders: %s. These are rebuilt by npm install / cargo build / python -m venv.\n",
           nJ, ts);
    if (!apply) {
        printf("Report only. Re-run with --apply to pick folders to delete.\n");
        free(J);
        return;
    }

    char buf[256];
    if (!ask("Select numbers to delete (e.g. 2 5), or Enter to skip: ", buf, sizeof buf) || !*buf) {
        printf("Skipped.\n");
        free(J);
        return;
    }
    char sel[40] = {0};
    parse_selection(buf, sel, (int)shown, 0);
    int count = 0;
    for (size_t i = 0; i < shown; i++) count += sel[i];
    if (!count) { printf("Nothing selected.\n"); free(J); return; }
    if (!ask("Type YES to permanently delete the selected folders: ", buf, sizeof buf) ||
        strcmp(buf, "YES")) {
        printf("Cancelled.\n");
        free(J);
        return;
    }
    u64 freed = 0;
    int fails = 0, kept = 0;
    for (size_t i = 0; i < shown; i++) {
        if (!sel[i]) continue;
        if (!junk_name_ok(J[i].path) || path_forbidden(J[i].path)) {
            printf("  refused (not a recognised junk folder): %s\n", J[i].path);
            continue;
        }
        purge(J[i].path, 0, 0, &freed, &fails, &kept);
        if (rmdir(J[i].path) != 0) fails++;
        printf("  deleted %s\n", J[i].path);
    }
    char fs[32];
    human(freed, fs, sizeof fs);
    printf("\nFreed %s", fs);
    if (fails) printf(" (%d items could not be removed)", fails);
    printf("\n");
    free(J);
}

/* ---- dupes: same size + same content hash, verified byte-for-byte ---- */
typedef struct { char *path; u64 size; u64 hash; dev_t dev; ino_t ino; } DFile;
typedef struct { DFile *remove; DFile *keep; } DuplicateRemoval;
static DFile *DF = NULL;
static size_t nDF = 0, capDF = 0;

static void collect_files(const char *dir, u64 minsize) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char p[PATH_LEN];
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (e->d_name[0] == '.') continue;          /* skip hidden: configs, caches, .git */
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        struct stat st;
        if (lstat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            if (!path_forbidden(p) && !is_protected_name(e->d_name))
                collect_files(p, minsize);
            continue;
        }
        if (is_protected_name(e->d_name) || path_forbidden(p)) continue;
        if (!S_ISREG(st.st_mode) || (u64)st.st_size < minsize) continue;
        if (nDF == capDF) {
            size_t nc = capDF ? capDF * 2 : 1024;
            DFile *tmp = realloc(DF, nc * sizeof *DF);
            if (!tmp) break;
            DF = tmp;
            capDF = nc;
        }
        DF[nDF].path = strdup(p);
        DF[nDF].size = (u64)st.st_size;
        DF[nDF].hash = 0;
        DF[nDF].dev = st.st_dev;
        DF[nDF].ino = st.st_ino;
        if (DF[nDF].path) nDF++;
    }
    closedir(d);
}

static u64 hash_file(const char *path) {           /* FNV-1a narrows candidates; it never proves equality */
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    static unsigned char buf[1 << 16];
    u64 h = 1469598103934665603ULL;
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0)
        for (size_t i = 0; i < n; i++) { h ^= buf[i]; h *= 1099511628211ULL; }
    int failed = ferror(f);
    fclose(f);
    if (failed) return 0;
    return h ? h : 1;
}

static int same_content(const char *left, const char *right) {
    FILE *a = fopen(left, "rb"), *b = fopen(right, "rb");
    if (!a || !b) {
        if (a) fclose(a);
        if (b) fclose(b);
        return 0;
    }
    unsigned char abuf[1 << 16], bbuf[1 << 16];
    int equal = 1;
    for (;;) {
        size_t an = fread(abuf, 1, sizeof abuf, a);
        size_t bn = fread(bbuf, 1, sizeof bbuf, b);
        if (an != bn || (an && memcmp(abuf, bbuf, an))) { equal = 0; break; }
        if (an < sizeof abuf) {
            if (ferror(a) || ferror(b) || !feof(a) || !feof(b)) equal = 0;
            break;
        }
    }
    fclose(a);
    fclose(b);
    return equal;
}

static int cmp_df(const void *a, const void *b) {
    const DFile *x = a, *y = b;
    if (x->size != y->size) return x->size < y->size ? 1 : -1;
    if (x->hash != y->hash) return x->hash < y->hash ? -1 : 1;
    return strcmp(x->path, y->path);
}

static void cmd_dupes(const char *dir, u64 min_mb, int apply) {
    struct stat root_st;
    if (lstat(dir, &root_st) != 0 || !S_ISDIR(root_st.st_mode)) {
        printf("Not a folder or the folder is a symlink: %s\n", dir);
        return;
    }
    char *resolved = realpath(dir, NULL);
    if (!resolved) { printf("Cannot resolve folder %s: %s\n", dir, strerror(errno)); return; }
    if (path_forbidden(resolved)) {
        free(resolved);
        printf("Refusing to scan a protected config, profile, key or password-store path.\n");
        return;
    }
    char scan_root[PATH_LEN];
    if (snprintf(scan_root, sizeof scan_root, "%s", resolved) >= (int)sizeof scan_root) {
        free(resolved);
        printf("Folder path is too long.\n");
        return;
    }
    free(resolved);
    nDF = 0;
    printf("Collecting files >= %llu MB under %s (hidden and protected folders skipped)...\n",
           min_mb, scan_root);
    collect_files(scan_root, min_mb * 1024ULL * 1024ULL);
    if (nDF < 2) { printf("Not enough files.\n"); goto done; }
    qsort(DF, nDF, sizeof *DF, cmp_df);              /* by size first */
    for (size_t i = 0; i < nDF;) {                   /* hash only files that share a size */
        size_t j = i + 1;
        while (j < nDF && DF[j].size == DF[i].size) j++;
        if (j - i > 1) for (size_t k = i; k < j; k++) DF[k].hash = hash_file(DF[k].path);
        i = j;
    }
    qsort(DF, nDF, sizeof *DF, cmp_df);              /* now by size, then hash */
    DuplicateRemoval *removals = calloc(nDF, sizeof *removals);
    size_t *members = malloc(nDF * sizeof *members);
    unsigned char *grouped = calloc(nDF, 1);
    if (!removals || !members || !grouped) {
        printf("Not enough memory to safely compare duplicate files.\n");
        free(removals);
        free(members);
        free(grouped);
        goto done;
    }
    u64 wasted = 0;
    int groups = 0;
    size_t nremovals = 0;
    for (size_t i = 0; i < nDF;) {
        size_t end = i + 1;
        while (end < nDF && DF[end].size == DF[i].size && DF[end].hash == DF[i].hash) end++;
        if (!DF[i].hash) { i = end; continue; }
        for (size_t k = i; k < end; k++) {
            if (grouped[k]) continue;
            grouped[k] = 1;
            size_t nmember = 1;
            members[0] = k;
            for (size_t m = k + 1; m < end; m++) {
                if (grouped[m]) continue;
                if (DF[k].dev == DF[m].dev && DF[k].ino == DF[m].ino) {
                    grouped[m] = 1;
                } else if (same_content(DF[k].path, DF[m].path)) {
                    grouped[m] = 1;
                    members[nmember++] = m;
                }
            }
            if (nmember < 2) continue;
            char s[32];
            human(DF[members[0]].size, s, sizeof s);
            printf("\nGroup %d: %zu byte-identical copies (%s each)\n", groups + 1, nmember, s);
            printf("   [keep] %s\n", DF[members[0]].path);
            for (size_t m = 1; m < nmember; m++) {
                DFile *copy = &DF[members[m]];
                printf("   [%zu]   %s\n", nremovals + 1, copy->path);
                removals[nremovals].remove = copy;
                removals[nremovals].keep = &DF[members[0]];
                nremovals++;
                wasted += copy->size;
            }
            groups++;
        }
        i = end;
    }
    char ws[32];
    human(wasted, ws, sizeof ws);
    printf("\n%d duplicate groups, about %s reclaimable (hard links excluded).\n", groups, ws);
    if (apply && nremovals) {
        if (nremovals > 1000000) {
            printf("Too many duplicate files to offer a safe interactive selection.\n");
        } else {
            char buf[256];
            unsigned char *selected = calloc(nremovals, 1);
            if (!selected) {
                printf("Not enough memory to accept a deletion selection.\n");
            } else if (ask("Select duplicate copies to delete (numbers above; Enter cancels): ",
                           buf, sizeof buf) && *buf) {
                parse_selection(buf, (char *)selected, (int)nremovals, 0);
                size_t count = 0;
                for (size_t i = 0; i < nremovals; i++) count += selected[i] != 0;
                if (!count) {
                    printf("Nothing selected.\n");
                } else if (!ask("Type YES to permanently delete the selected copies: ",
                                buf, sizeof buf) || strcmp(buf, "YES")) {
                    printf("Cancelled.\n");
                } else {
                    u64 freed = 0;
                    for (size_t i = 0; i < nremovals; i++) {
                        if (!selected[i]) continue;
                        DFile *copy = removals[i].remove;
                        DFile *keep = removals[i].keep;
                        struct stat copy_st, keep_st;
                        if (lstat(copy->path, &copy_st) != 0 || !S_ISREG(copy_st.st_mode) ||
                            lstat(keep->path, &keep_st) != 0 || !S_ISREG(keep_st.st_mode) ||
                            !same_content(copy->path, keep->path)) {
                            printf("  kept (file changed or can no longer be verified): %s\n",
                                   copy->path);
                        } else if (unlink(copy->path) == 0) {
                            freed += (u64)copy_st.st_size;
                            printf("  deleted: %s\n", copy->path);
                        } else {
                            printf("  could not delete %s: %s\n", copy->path, strerror(errno));
                        }
                    }
                    human(freed, ws, sizeof ws);
                    printf("Freed %s.\n", ws);
                }
            } else {
                printf("Cancelled.\n");
            }
            free(selected);
        }
    } else if (apply) {
        printf("No removable duplicate copies found.\n");
    } else {
        printf("Report only. Re-run with --apply to select duplicate copies for deletion.\n");
    }
    free(removals);
    free(members);
    free(grouped);
done:
    for (size_t i = 0; i < nDF; i++) free(DF[i].path);
    free(DF);
    DF = NULL;
    nDF = capDF = 0;
}

#else  /* Windows stubs */
static void cmd_sizes(const char *dir) { (void)dir; printf("'sizes' is Linux/macOS only for now.\n"); }
static void cmd_dev(const char *root, int apply) { (void)root; (void)apply; printf("'dev' is Linux/macOS only for now.\n"); }
static void cmd_dupes(const char *dir, u64 mb, int apply) { (void)dir; (void)mb; (void)apply; printf("'dupes' is Linux/macOS only for now.\n"); }
#endif

/* ------------------------------------------------------------ main */

static void usage(void) {
    printf("diskmgr - storage manager (destructive actions require explicit selection and confirmation)\n\n"
           "  diskmgr scan                  disk usage + reclaimable space\n"
           "  diskmgr clean                 dry run (deletes nothing)\n"
           "  diskmgr clean --apply         delete selected caches/temp/trash\n"
           "  diskmgr sizes <folder>        size of each item in a folder\n"
           "  diskmgr big <folder> [N]      N largest files in a folder\n"
           "  diskmgr dev [root] [--apply]  node_modules / target / venv finder\n"
           "  diskmgr dupes [folder] [MB] [--apply] find/delete selected duplicate copies\n"
           "  diskmgr apps [--apply]        list installed packages; optionally uninstall\n"
           "  diskmgr tips                  Arch maintenance tips\n");
}

int main(int argc, char **argv) {
    const char *home = getenv("HOME");
#ifdef _WIN32
    if (!home) home = getenv("USERPROFILE");
#endif
    if (!home) home = ".";

    if (argc < 2)                       { cmd_scan(); return 0; }
    if (!strcmp(argv[1], "scan"))       cmd_scan();
    else if (!strcmp(argv[1], "clean")) cmd_clean(argc > 2 && !strcmp(argv[2], "--apply"));
    else if (!strcmp(argv[1], "sizes")) cmd_sizes(argc > 2 ? argv[2] : home);
    else if (!strcmp(argv[1], "big") && argc > 2)
                                        cmd_big(argv[2], argc > 3 ? atoi(argv[3]) : 20);
    else if (!strcmp(argv[1], "dev")) {
        const char *root = home;
        int apply = 0;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--apply")) apply = 1;
            else root = argv[i];
        }
        cmd_dev(root, apply);
    }
    else if (!strcmp(argv[1], "dupes")) {
        const char *dir = home;
        int dir_set = 0, apply = 0;
        u64 min_mb = 5;
        for (int i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--apply")) apply = 1;
            else if (!dir_set) { dir = argv[i]; dir_set = 1; }
            else {
                if (argv[i][0] == '-') { usage(); return 2; }
                errno = 0;
                char *end = NULL;
                unsigned long long parsed = strtoull(argv[i], &end, 10);
                if (errno == ERANGE || !end || *end || !parsed ||
                    parsed > ULLONG_MAX / (1024ULL * 1024ULL)) {
                    usage();
                    return 2;
                }
                min_mb = (u64)parsed;
            }
        }
        cmd_dupes(dir, min_mb, apply);
    }
    else if (!strcmp(argv[1], "apps"))
        cmd_apps(home, argc > 2 && !strcmp(argv[2], "--apply"));
    else if (!strcmp(argv[1], "tips"))  cmd_tips();
    else                                usage();
    return 0;
}
