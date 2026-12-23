// =============================================================================
//  ANTI OCD — personal game launcher
//  Win32 + DirectX 11 + Dear ImGui
//
//  Features
//   * Library of games (any .exe), with icons pulled from the exe
//   * Playtime tracking — whether the game is started from the launcher or
//     directly from its exe (a lightweight process watcher runs while
//     ANTI OCD is open or sitting in the system tray)
//   * Per-game save folder: open it, or zip it with one click into
//     "Save File Of - <Game Name>.zip"
//   * Per-game notes (autosaved)
//   * Themes, accent colour, custom colours, UI scale, rounding, list density
// =============================================================================

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shobjidl.h>
#include <commdlg.h>
#include <tlhelp32.h>
#include <dwmapi.h>
#include <d3d11.h>
#include <wincodec.h>
#include <winhttp.h>

#include <algorithm>
#include <atomic>
#include <set>
#include <map>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>
#include <deque>
#include <condition_variable>

#include "imgui.h"
#include "imgui_internal.h"
#include <cwctype>
#include <functional>
#include <ntsecapi.h>
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "misc/cpp/imgui_stdlib.h"

#include "miniz.h"
#include "obs_ws.h"
#include "recorder.h"
#include "savefmt.h"
#include "steamach.h"
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using json = nlohmann::json;

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

// ---------------------------------------------------------------- constants
static const wchar_t* kAppName      = L"ANTI OCD";
static const wchar_t* kWndClass     = L"ANTI_OCD_MainWindow";
static const wchar_t* kMutexName    = L"ANTI_OCD_SingleInstance_Mutex";
static const wchar_t* kRunKey       = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const UINT     WM_TRAY       = WM_APP + 1;
static const UINT     WM_SHOW_APP   = WM_APP + 2;
static const UINT     ID_TRAY_SHOW  = 1001;
static const UINT     ID_TRAY_QUIT  = 1002;

#define ICON_STAR   "\xE2\x98\x85"   // ★
#define ICON_STAR_O "\xE2\x98\x86"   // ☆
#define ICON_PLAY   "\xE2\x96\xB6"   // ▶
#define ICON_DOT    "\xE2\x97\x8F"   // ●

// ---------------------------------------------------------------- utilities
static std::wstring U2W(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
static std::string W2U(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}
static std::wstring LowerW(std::wstring s) {
    if (!s.empty()) CharLowerBuffW(s.data(), (DWORD)s.size());
    return s;
}
static std::string LowerU(const std::string& s) { return W2U(LowerW(U2W(s))); }

static std::wstring ExpandEnv(const std::wstring& in) {
    if (in.find(L'%') == std::wstring::npos) return in;
    DWORD n = ExpandEnvironmentStringsW(in.c_str(), nullptr, 0);
    if (!n) return in;
    std::wstring out(n, L'\0');
    ExpandEnvironmentStringsW(in.c_str(), out.data(), n);
    if (!out.empty() && out.back() == L'\0') out.pop_back();
    return out;
}
static std::wstring FullPathW(const std::wstring& p) {
    if (p.empty()) return p;
    wchar_t buf[4096];
    DWORD n = GetFullPathNameW(p.c_str(), 4096, buf, nullptr);
    if (n == 0 || n >= 4096) return p;
    return buf;
}
static std::wstring NormPath(const std::string& u8) { return LowerW(FullPathW(ExpandEnv(U2W(u8)))); }

static int64_t NowUnix() { return (int64_t)time(nullptr); }

static std::string Fmt(const char* f, ...) {
    char buf[1024];
    va_list ap; va_start(ap, f);
    vsnprintf(buf, sizeof(buf), f, ap);
    va_end(ap);
    return buf;
}

static std::string FmtDuration(int64_t s) {
    if (s <= 0) return "0m";
    if (s < 60) return "<1m";
    int64_t h = s / 3600, m = (s % 3600) / 60;
    if (h == 0) return Fmt("%lldm", (long long)m);
    return Fmt("%lldh %02lldm", (long long)h, (long long)m);
}
static std::string FmtClock(int64_t s) {
    return Fmt("%lld:%02lld:%02lld", (long long)(s / 3600), (long long)((s % 3600) / 60), (long long)(s % 60));
}
static std::tm LocalTm(int64_t t) { std::tm tm{}; time_t tt = (time_t)t; localtime_s(&tm, &tt); return tm; }
static int64_t LocalMidnight(int64_t t) {
    std::tm tm = LocalTm(t);
    tm.tm_hour = 0; tm.tm_min = 0; tm.tm_sec = 0; tm.tm_isdst = -1;
    return (int64_t)mktime(&tm);
}
static std::string FmtDate(int64_t t, const char* f = "%d %b %Y") {
    std::tm tm = LocalTm(t);
    char buf[64]; strftime(buf, sizeof(buf), f, &tm);
    return buf;
}
static std::string FmtAgo(int64_t t) {
    if (t <= 0) return "Never";
    int64_t today = LocalMidnight(NowUnix());
    if (t >= today) return "Today, " + FmtDate(t, "%H:%M");
    if (t >= today - 86400) return "Yesterday, " + FmtDate(t, "%H:%M");
    int64_t days = (today - LocalMidnight(t)) / 86400;
    if (days < 7) return Fmt("%lld days ago", (long long)days);
    return FmtDate(t);
}

static std::string NewId() {
    static std::mt19937_64 rng{std::random_device{}() ^ (uint64_t)NowUnix()};
    return Fmt("%016llx", (unsigned long long)rng());
}

static std::string SanitizeFileName(const std::string& in) {
    std::wstring w = U2W(in), out;
    for (wchar_t c : w) {
        if (c < 32 || wcschr(L"<>:\"/\\|?*", c)) out += L'_';
        else out += c;
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    if (out.empty()) out = L"Game";
    return W2U(out);
}

static fs::path ExeDir() {
    wchar_t buf[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
    return fs::path(buf).parent_path();
}
static std::wstring ExePathW() {
    wchar_t buf[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, buf, MAX_PATH * 4);
    return buf;
}

static fs::path DataDir() {
    static fs::path dir;
    if (!dir.empty()) return dir;
    // Portable mode: if a "data" folder (or portable.txt) sits next to the exe, use it.
    fs::path exeDir = ExeDir();
    std::error_code ec;
    if (fs::exists(exeDir / L"portable.txt", ec) || fs::exists(exeDir / L"data" / L"library.json", ec)) {
        dir = exeDir / L"data";
    } else {
        PWSTR p = nullptr;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &p))) {
            dir = fs::path(p) / L"ANTI OCD";
            CoTaskMemFree(p);
        } else {
            dir = exeDir / L"data";
        }
    }
    fs::create_directories(dir, ec);
    return dir;
}

static bool WriteFileAtomic(const fs::path& path, const std::string& data) {
    fs::path tmp = path; tmp += L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    fclose(f);
    if (!ok) return false;
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}
static bool ReadFileAll(const fs::path& path, std::string& out) {
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    out.resize(n > 0 ? n : 0);
    size_t r = n > 0 ? fread(out.data(), 1, n, f) : 0;
    fclose(f);
    out.resize(r);
    return true;
}

// ------------------------------------------------------------------- model
struct Session { int64_t start = 0; int64_t seconds = 0; float cpu = -1, gpu = -1, ramMB = -1; json perf; };   // perf: FPS, frame times, GPU... (perf.inc)   // cpu/gpu: average %, ram: peak MB (-1 = not measured)

struct Game {
    std::string id, name, exe, saveDir, args, trackProc, notes, recordingsDir;
    bool hasSaves = false;          // user chose to manage save files for this game
    bool autoSaveSearch = false;    // (not saved) added without the editor: fill in the save folder when it's found
    bool hasRecordings = false;     // user chose to keep a recordings folder for this game
    bool remindRecord = true;       // show the "Ready to record?" reminder before launching
    bool autoRecord = false;        // OBS records automatically while this game runs
    int64_t totalSeconds = 0, lastPlayed = 0, added = 0;
    bool favorite = false;
    int64_t removedAt = 0;          // set while the game sits in "Removed games"
    int64_t archivedAt = 0;         // set while the game is archived (deleted / not installed, kept for its history)
    int64_t beatenAt = 0;           // set when you've beaten it: a BEATEN mark on the game (it stays where it is)
    int lastPart = 0;               // highest "Part N" handed out - numbering never goes back, even if Drive can't be read
    std::map<std::string, int64_t> videoDates;   // video file name (lower case) -> when it was recorded
    std::string product;            // the exe's built-in product name - to recognise the game after a reinstall
    bool noReinstallAsk = false;    // "don't ask again" for the reinstall prompt
    std::string romPath;            // a game played through an emulator: its ROM (told apart from the emulator's other games by the command line)
    std::string saveReg;            // registry key the game saves in (HKEY_CURRENT_USER\Software\...), backed up with the saves
    std::string scriptBefore, scriptAfter;   // your commands before the game starts / after it closes
    bool scriptWait = false;        // start the game only after the before-script has finished
    bool scriptBeforeDone = false;  // (runtime)
    int  hdrMode = 0;               // while it runs: 0 leave HDR alone, 1 turn HDR on, 2 turn it off
    int  resW = 0, resH = 0, resHz = 0;   // while it runs: this screen mode (0 = leave it)
    bool noAutoBackup = false;      // this game: no automatic backup after playing, no "newer backup" check
    int64_t conflictSkipZip = 0;    // you chose this PC's saves over the backup from this time - not asked again for it
    ULONGLONG conflictOkAt = 0;     // (runtime) checked / answered just now
    // runtime: reinstall detection
    bool reinstallAsked = false; bool exeMissing = false; ULONGLONG exeCheckAt = 0;
    bool exeGone = false; ULONGLONG exeGoneAt = 0;     // play button shows DELETED (checked every 3 s)
    std::set<std::wstring> notThisGame;   // same file name, but checked: a different program
    int64_t firstPlayed = 0;        // first time ever played (kept even if old sessions are trimmed; editable)
    int     rating = 0;             // 0 = not rated, 1..10
    std::vector<Session> sessions;

    // runtime only
    bool running = false;
    int64_t sessionStart = 0, sessionSecs = 0;
    ULONGLONG lastTick = 0;
    double accum = 0.0;
    ULONGLONG missingSince = 0;     // tick when the process disappeared (0 = present)
    ULONGLONG launchTick = 0;       // when ANTI OCD last launched it (to tell launcher starts from direct exe starts)
    int64_t missingSinceUnix = 0;
    bool obsPauseSent = false;          // asked OBS to pause while the game is gone
    bool recUserStopped = false;        // you stopped the recording this session (stays stopped until you start it again)
    bool recManual = false;             // you started a recording this session (also for games without "Record automatically")
    ULONGLONG obsWantSince = 0;         // when this session started wanting a recording
    bool obsWarned = false;             // already told the user OBS isn't recording
    ID3D11ShaderResourceView* icon = nullptr;
    bool iconTried = false;
    nlohmann::json meta;            // game info from IGDB (+ art files) - see "game info"
    std::vector<std::string> shelves;   // "Playing", "Backlog", ... (your own groups)
    std::vector<std::string> genres;    // Horror, RPG, Souls-like... (found automatically, or set in Edit)
    int  steamAppId = 0;                // Steam game this is (0 = not known / not a Steam game)
    bool steamAppIdManual = false;      // you typed it in Edit
    struct Goal { std::string text; int64_t doneAt = 0; };
    std::vector<Goal> goals;            // your own checklist ("Beat the second boss")
    // Your own achievements, checked against what the game writes into its save file (or Steam's stats)
    struct SaveAch {
        std::string id, title, desc;
        std::string file;               // which file: "" newest in the save folder, "a/b.sav", "*.sav", or "steam:stats"
        std::string key, op = ">=", target;   // rule: <value at key> <op> <target>
        std::string icon;               // optional picture, relative to the save folder
        int64_t unlockedAt = 0;
    };
    std::vector<SaveAch> saveAchs;
    int  achUnlocked = 0, achTotal = 0; // Steam achievements (runtime)
    int64_t hltbSubmittedAt = 0;        // you ticked "submitted to HowLongToBeat"
    bool genresManual = false;          // you set them yourself - never overwritten
    int64_t genresChecked = 0;          // when the automatic lookup last ran (0 = never)
    bool genresQueued = false;
    std::string customCover, customBanner;   // your own pictures (file names in the art folder) - win over IGDB art
    float coverAccent[3] = {0, 0, 0}; bool hasCoverAccent = false;   // strongest colour of the cover (runtime)
    float thPal[6][3] = {}; bool hasThPal = false;    // game theme from its art: accent, bg, panel, panel2, text, dim (runtime)
    int   themeMode = -1;                              // game theme: -1 automatic, 0 off, 1..6 a button style of your choice
    ID3D11ShaderResourceView* coverTex = nullptr; ID3D11ShaderResourceView* bannerTex = nullptr;
    int coverW = 0, coverH = 0, bannerW = 0, bannerH = 0; bool artTried = false; bool metaQueued = false;
    bool notesDirty = false;
    double notesEditTime = 0.0;
};

struct Settings {
    int   theme = 0;
    float accent[3]  = {0.486f, 0.361f, 1.000f};
    float bg[3]      = {0.059f, 0.067f, 0.090f};
    float panel[3]   = {0.086f, 0.102f, 0.137f};
    float panel2[3]  = {0.114f, 0.133f, 0.188f};
    float text[3]    = {0.902f, 0.910f, 0.933f};
    float dim[3]     = {0.541f, 0.565f, 0.635f};
    float uiScale    = 1.0f;
    float rounding   = 10.0f;
    bool  compactList     = false;
    bool  gameThemes      = true;    // (beta) a game's page takes on its colours, from its art
    bool  gameThemeShapes = true;    // ...and button shapes to match its kind of game
    bool  setExplain      = false;   // Settings: show the long explanations (else on hover)
    bool  showBeaten      = true;    // the list and covers include beaten games
    bool  showArchived    = true;    // ... and archived ones (one list)
    bool  idleSaver       = true;    // redraw less while nobody touches the window
    bool  markIcons       = true;    // in the list: BEATEN / ARCHIVED as a small tick / bin icon instead of the word
    bool  slimList        = true;    // thin rows like Steam's left list: small icon, the name, the marks
    bool  oneList         = true;    // Library + Archived in one list; archived games get an ARCHIVED mark
    bool  steamList       = true;    // the game list sorted A-Z like Steam (no pinning)
    bool  steamGroups     = true;    // ... in foldable groups: FAVORITES, your categories, UNCATEGORIZED
    std::vector<std::string> foldedGroups;
    bool  statusCats      = true;    // Playing / Beaten / Archived as categories from the marks, and ALL GAMES at the bottom
    bool  showIcons       = true;
    bool  closeToTray     = true;
    bool  startWithWindows = false;
    bool  startShow = false;         // starting with Windows: open the window too, not just the tray icon
    bool  minimizeOnLaunch = false;
    bool  recordReminder = true;  // remind to start recording before a game launches
    bool  achSound = true;        // play the chime when an achievement unlocks
    bool  popupOn = true;         // in-game popup in a corner of the screen
    int   popupCorner = 0;        // 0 bottom right, 1 bottom left, 2 top right, 3 top left
    int   popupSecs = 5;
    int   popupStyle = 0;         // 0 the card, 1 the card with a character, 2 Sticker, 3 Manga panel, 4 Dreamy pastel, 5 Maid cafe
    std::string mascotImage;      // the character's picture; empty = mascot.png in the data folder
    std::string mascotText = "Good job!";
    std::string mascotSound;      // her voice; empty = mascot.wav/.mp3 in the data folder, else the usual sound
    bool  mascotFlip = true;      // in a left corner, mirror the picture so she faces the screen
    bool  popupSteam = false;     // also for real Steam games (Steam already shows its own)
    // --- looks (v43): 0 Original, 1 Steam, 2 Epic, 3 Bookshelf, 4 Console, 5 Ledger
    int   look = 0;
    bool  lookStash = false;      // your own colours/style, kept while another look is on
    float stAccent[3] = {}, stBg[3] = {}, stPanel[3] = {}, stPanel2[3] = {}, stText[3] = {}, stDim[3] = {};
    int   stUiStyle = 0, stFont = 0, stTheme = 0; float stRounding = 2.0f; bool stAutoAccent = true;
    bool  consoleClock = true;
    bool  obsEnabled = false;     // OBS auto-recording
    std::string obsHost = "127.0.0.1";
    int   obsPort = 4455;
    std::string obsPassword;      // stored encrypted (Windows DPAPI) in settings.json
    bool  obsAutoLaunch = true;   // start OBS if it isn't running
    std::string obsPath;          // obs64.exe (empty = auto-detect)
    bool  obsGameAudio = true;    // point OBS's Application Audio Capture at the game
    bool  obsMuteOthers = true;   // mute Desktop Audio / Mic / other audio while recording
    int   recBackend = 1;         // 0 = OBS, 1 = built-in recorder (beta) - built-in for new installs (needs nothing else)
    int   recHeight = 1080;       // built-in: video height (0 = monitor's own)
    int   recFps = 60;
    int   recMbps = 20;
    bool  recGameAudio = true;    // built-in: the game's own sound only
    bool  recPopups = true;       // built-in: draw the achievement popup into the video
    bool  recMic = true;
    std::string recMicId;         // empty = default microphone
    int   recGameVol = 100, recMicVol = 100;   // percent
    int   recCodec = -1;          // -1 auto (H.264: plays everywhere), 0 H.264, 1 HEVC, 2 AV1
    int   recRc = 1;              // 0 constant quality, 1 variable bitrate, 2 constant bitrate
    int   recQuality = 70;        // constant quality level 0..100
    bool  recBadge = true;        // a small REC badge over the game while recording (never in the video)
    int   recBadgeCorner = 0;     // 0 top left, 1 top right, 2 bottom left, 3 bottom right
    bool  recHotkey = true;       // Ctrl+Alt+R stops / starts recording
    int   recHkMods = MOD_CONTROL | MOD_ALT, recHkVk = 'R';     // which keys (changeable)
    // --- v60: while you play
    bool  pauseHotkey = true;     // freeze / unfreeze the game you're playing
    int   pauseHkMods = MOD_CONTROL | MOD_ALT, pauseHkVk = 'P';
    bool  shotHotkey = true;      // screenshot of the game
    int   shotHkMods = MOD_CONTROL | MOD_ALT, shotHkVk = 'S';
    bool  achShot = true;         // screenshot the moment an achievement unlocks ("souvenir")
    int   shotFormat = 0;         // 0 PNG, 1 JPG
    std::string shotDir;          // empty = the game's recordings folder\Screenshots, or Pictures\ANTI OCD\<game>
    std::string achSoundFile;     // your own unlock sound (.wav); empty = the built-in chime
    int   keepAwake = 2;          // while a game runs: 0 off, 1 keep the PC awake, 2 PC and screen
    // --- v60: save safety
    bool  autoBackupOnExit = true;   // back up a game's saves when it closes
    int   autoBackupMaxMB = 2048;    // skip the automatic backup for save folders bigger than this
    bool  backupVerify = true;       // test every zip after writing it
    int   achRestore = 0;            // restoring a backup's achievements: 0 add them to these, 1 replace these, 2 leave these alone
    int   backupKeep = 0;            // with dated backups: keep the newest N per game (0 = keep all)
    bool  displayOn = true;          // per-game screen mode / HDR switching
    bool  scriptsOn = true;          // before / after scripts
    std::string scriptBeforeAll, scriptAfterAll;   // for every game
    bool  perfTrack = true;          // Performance tab: measure while you play
    bool  fpsTrack = true;           // ... including FPS / frame times (Windows' frame events)
    bool  perfFgOnly = true;         // ... only while the game's window is in front
    bool  sessionSummary = true;     // a popup with the session's numbers when you stop playing
    bool  fpsOverlay = false;        // small FPS readout in a corner while playing
    int   fpsOverlayCorner = 1;      // 0 top-left, 1 top-right, 2 bottom-left, 3 bottom-right
    bool  fpsOverlayDetail = true;   // + frame time, GPU %, GPU temperature
    bool  controller = true;         // a controller moves around ANTI OCD (D-pad, A, B)
    bool  controllerFront = false;   // Back + Start on a controller brings ANTI OCD to the front
    struct Emu { std::string name, exe, args, romDir, exts; };
    std::vector<Emu> emus;           // your emulators (ROM library)
    bool  emuShelves = true;         // each emulator's games go on a shelf named after it
    bool  searchFilters = true;      // "time<10h", "unplayed", "genre:rpg"... in the search box
    std::vector<std::pair<std::string, std::string>> searchPresets;   // your saved searches (name, query)
    bool  updateCheck = true;        // look for a newer ANTI OCD on GitHub once a day
    std::string updateRepo = "";     // owner/repo on GitHub (empty = none set)
    std::string updateSkip;          // a version you said to skip
    bool  offerRestore = true;       // a game came back / was added and a backup has its saves: offer to put them back
    bool  conflictCheck = true;      // before playing: is the newest backup newer than the saves on this PC?
    bool  autoRecordNew = false;  // new games get "Record automatically" (chosen in the first-start guide)
    bool  setupDone = false;      // the first-start guide was shown (older settings files count as done)
    int   recSpeed = 2;           // encoder preset: 0 speed, 1 balanced, 2 quality
    int   recGop = 2;             // keyframe every N seconds
    int   recAudioKbps = 160;
    bool  renameRecordings = true; // "<Game> - Part <N>"
    bool  cloudMove = false;      // move finished recordings into a cloud-synced folder (Google Drive)
    std::string cloudDir;         // empty = auto-detect <Drive>:\My Drive\ANTI OCD
    bool  cloudUpload = false;    // upload straight to Drive (Drive API) instead of moving into Drive for desktop's folder
    std::string gdClientId, gdSecret, gdRefresh, gdEmail;   // your Google Cloud "Desktop app" client + the sign-in (secret/sign-in saved encrypted)
    std::string gdFolder = "ANTI OCD Recordings";            // the folder in My Drive
    int   gdAfter = 0;            // after a checked upload, the video on this PC: 0 Recycle Bin, 1 deleted
    bool  gdFull = true;          // use your existing Drive folder (asks Google for access to the whole Drive, not just ANTI OCD's own files)
    std::string gdFolderFull;     // that folder (empty = the one Drive for desktop used: My Drive\ANTI OCD)
    bool  gdSignedFull = false;   // the saved sign-in has whole-Drive access
    bool  gdPauseInGame = true;   // uploads wait while a game runs
    bool  cloudResume = true;     // moving / uploading that was cut off by closing ANTI OCD goes on at the next start
    json  cloudPending = json::array();   // the videos that were on their way when ANTI OCD closed
    int64_t lastLogon = 0;        // the Windows sign-in ANTI OCD last ran in (to notice when Windows didn't start it)
    bool  startLnk = false;       // also in the Startup folder, because Windows skipped the usual entry
    int   mergeGapSec = 120;      // a game that closes and reopens within this many seconds stays one session
    bool  backupTimestamp  = false;
    std::string backupDir;
    std::string igdbClientId, igdbSecret, sgdbKey;   // game info: IGDB (via Twitch) + SteamGridDB (optional)
    bool  showCovers = true;       // cover art instead of exe icons
    std::string metaTestBase;      // testing only: send all game-info requests to this server
    bool  archiveSaveReminder = true;   // before archiving: make sure the saves are backed up
    bool  weeklySummary = true;    // Monday notification: last week's playtime per game
    std::string lastWeeklySummary; // Monday ("YYYY-MM-DD") of the week it was last shown for
    bool  dataAutoBackup = true;   // daily backup of ANTI OCD's own data to Google Drive
    std::string dataBackupDir;     // where those backups go (empty = <Google Drive>\ANTI OCD data backups)
    std::string lastDataBackup;    // "YYYY-MM-DD" of the last automatic one
    int   sortMode = 1;   // 0 name, 1 last played, 2 playtime, 3 recently added
    // --- look & layout (v30)
    int   uiStyle = 0;            // 0 Ink (flat, hard-edged, editorial), 1 Classic (the old rounded-card look)
    int   fontChoice = 0;         // 0 Bahnschrift titles + Segoe UI, 1 Segoe UI, 2 Consolas (terminal), 3 Bahnschrift
    bool  gridView = false;       // library opens as a wall of covers
    bool  gridByGenre = false;    // the cover wall is split into one row-group per genre
    float gridCardW = 170.0f;     // cover width in the grid
    bool  autoAccent = true;      // each game page takes its accent colour from its cover art
    float sidebarW = 0.0f;        // 0 = automatic
    bool  sidebarRight = false;
    bool  showStat[4] = {true, true, true, true};   // total, last played, sessions, average
    int   hiddenTabs = 0;         // bits: 1 Info, 2 Activity, 4 Recordings, 8 Details
    int   defaultTab = 1;         // 0 Notes, 1 Info, 2 Activity, 3 Recordings, 4 Details, 5 Achievements, 6 Performance
    int   bgMode = 0;             // 0 plain, 1 your picture, 2 the selected game's banner
    std::string bgImage;
    float bgDim = 0.80f;
    std::vector<std::string> shelves = {"Playing", "Backlog"};
    int   legacyTheme = -2;       // the theme used before v30 (so "Classic" can bring it back)
    float legacyRounding = 10.0f;
    int   activityRange = 0;  // 0 = 2 weeks, 1 = 30 days, 2 = 12 months, 3 = all time
    int   winX = CW_USEDEFAULT, winY = CW_USEDEFAULT, winW = 1240, winH = 760;
    bool  winMax = false;
};

struct ThemePreset {
    const char* name;
    float accent[3], bg[3], panel[3], panel2[3], text[3], dim[3];
};
#define RGBF(r,g,b) { (r)/255.f, (g)/255.f, (b)/255.f }
static const ThemePreset kThemes[] = {
    {"Midnight", RGBF(124,92,255), RGBF(15,17,23),   RGBF(22,26,35),   RGBF(30,35,48),   RGBF(230,232,238), RGBF(138,144,162)},
    {"Carbon",   RGBF(34,197,94),  RGBF(16,16,16),   RGBF(24,24,24),   RGBF(34,34,34),   RGBF(232,232,232), RGBF(140,140,140)},
    {"Ocean",    RGBF(56,189,248), RGBF(10,21,33),   RGBF(14,30,46),   RGBF(21,40,60),   RGBF(225,236,245), RGBF(126,150,170)},
    {"Crimson",  RGBF(244,63,94),  RGBF(20,13,16),   RGBF(29,18,22),   RGBF(40,24,30),   RGBF(240,228,231), RGBF(160,136,142)},
    {"Sunset",   RGBF(251,146,60), RGBF(22,17,14),   RGBF(31,24,20),   RGBF(43,33,27),   RGBF(242,234,226), RGBF(165,148,134)},
    {"Mint",     RGBF(45,212,191), RGBF(13,20,20),   RGBF(19,29,29),   RGBF(27,40,40),   RGBF(226,240,238), RGBF(128,156,152)},
    {"Daylight", RGBF(79,70,229),  RGBF(243,244,247),RGBF(255,255,255),RGBF(233,235,240),RGBF(27,30,39),    RGBF(107,112,128)},
    // v30 - the Ink set: warm blacks / paper, one loud colour
    {"Ink",      RGBF(255,90,31),  RGBF(12,12,11),   RGBF(18,18,17),   RGBF(30,30,28),   RGBF(237,234,227), RGBF(138,134,125)},
    {"Signal",   RGBF(198,244,50), RGBF(10,11,10),   RGBF(17,18,17),   RGBF(28,30,28),   RGBF(230,232,226), RGBF(128,132,124)},
    {"Concrete", RGBF(240,240,236),RGBF(28,28,28),   RGBF(35,35,35),   RGBF(48,48,48),   RGBF(238,238,234), RGBF(150,150,146)},
    {"Paper",    RGBF(224,64,26),  RGBF(242,239,232),RGBF(233,229,220),RGBF(221,216,205),RGBF(20,20,18),    RGBF(110,106,98)},
    {"Arcade",   RGBF(255,46,136), RGBF(14,10,20),   RGBF(21,16,30),   RGBF(34,27,46),   RGBF(240,234,246), RGBF(146,136,160)},
};
static const int kInkThemeFirst = 7;     // index of the Ink preset
static const int kThemeCount = (int)(sizeof(kThemes) / sizeof(kThemes[0]));

// ------------------------------------------------------------------- state
static HWND                     g_hwnd = nullptr;
static ID3D11Device*            g_pd3dDevice = nullptr;
static ID3D11DeviceContext*     g_pd3dDeviceContext = nullptr;
static IDXGISwapChain*          g_pSwapChain = nullptr;
static ID3D11RenderTargetView*  g_mainRenderTargetView = nullptr;
static UINT                     g_ResizeWidth = 0, g_ResizeHeight = 0;
static bool                     g_SwapChainOccluded = false;
static NOTIFYICONDATAW          g_nid{};
static bool g_balloonIsWeekly = false;   // clicking the last notification opens "Your week"
static bool g_balloonOpensApp = false;   // clicking it just brings ANTI OCD up (where a question waits)
static bool                     g_quitRequested = false;

static Settings                 S;
static std::vector<Game>        G;
static std::vector<Game>        R;      // removed games (restorable, keeps playtime)
static std::string              g_selectedId;
static std::string              g_search;
static int                      g_view = 0;               // sidebar shows: 0 Library, 2 Archived
static int ViewOf(const Game& g) { return g.archivedAt ? 2 : 0; }
static bool InView(const Game& g) { return S.oneList || ViewOf(g) == g_view; }
// Leave beaten / archived games out of the list (the marks stay, nothing is a category)
static bool MarkHidden(const Game& g) { return (!S.showBeaten && g.beatenAt) || (!S.showArchived && S.oneList && g.archivedAt); }
static float                    g_dpiScale = 1.0f;
static bool                     g_fontsDirty = true;
static bool                     g_styleDirty = true;
static ULONGLONG                g_nextPoll = 0;
static ULONGLONG                g_lastPeriodicSave = 0;
static std::vector<std::wstring> g_pendingDrops;

static ImFont* F_Body  = nullptr;
static ImFont* F_Bold  = nullptr;
static ImFont* F_Small = nullptr;
static ImFont* F_Title = nullptr;
static ImFont* F_Huge  = nullptr;
static ImFont* F_Display = nullptr;   // big game titles (Ink)
static ImFont* F_Num   = nullptr;     // big numbers (Ink)
static bool  g_migratedLook = false;
static float g_legacyCols[18] = {};
static bool  g_accentOverridden = false;   // S.accent currently holds a game's cover colour
static float g_userAccent[3] = {};
static const float* UserAccent() { return g_accentOverridden ? g_userAccent : S.accent; }
static bool  g_colsOverridden = false;     // S.bg/panel/panel2/text/dim currently hold a game theme's
static float g_userCols[5][3] = {};
static float* ColPtr(int i) { return i == 0 ? S.bg : i == 1 ? S.panel : i == 2 ? S.panel2 : i == 3 ? S.text : S.dim; }
static const float* UserCol(int i) { return g_colsOverridden ? g_userCols[i] : ColPtr(i); }
static bool Ink() { return S.uiStyle == 0; }

// toasts
struct Toast { std::string text; int kind; double born; };
static std::mutex          g_toastMx;
static std::vector<Toast>  g_toasts;
static void PushToast(const std::string& t, int kind = 0) {   // 0 info, 1 success, 2 error
    std::lock_guard<std::mutex> lk(g_toastMx);
    for (auto& x : g_toasts) if (x.text == t) { x.born = -1.0; x.kind = kind; return; }     // same message again: just keep it up
    g_toasts.push_back({t, kind, -1.0});
    while (g_toasts.size() > 4) g_toasts.erase(g_toasts.begin());
}

// background backup jobs
static std::atomic<int> g_backupsRunning{0};

// UI requests
static bool  g_openEditor = false;
static bool  g_editorIsNew = false;
static Game  g_draft;
static bool  g_openSettings = false;
static bool  g_openRemove = false;
static std::string g_removeId;

// add queue + "restore playtime?" prompt
struct PendingAdd { std::string exe; bool editor; std::string nameHint; };
struct RestoreCand { bool fromBin; std::string id; };
static std::vector<PendingAdd>  g_addQueue;
static std::vector<RestoreCand> g_restoreCands;
static std::string g_restoreExe;
static bool  g_restoreEditor = false;
static std::string g_restoreNameHint;
static bool  g_openRestore = false;

// ---------------------------------------------------------------- persistence
static void SaveSettings();
static json GameToJson(const Game& g) {
    json s = json::array();
    for (auto& x : g.sessions) {
        if (!x.perf.is_null()) s.push_back({x.start, x.seconds, std::round((double)x.cpu * 10) / 10, std::round((double)x.gpu * 10) / 10, std::round((double)x.ramMB), x.perf});
        else if (x.cpu >= 0) s.push_back({x.start, x.seconds, std::round((double)x.cpu * 10) / 10, std::round((double)x.gpu * 10) / 10, std::round((double)x.ramMB)});
        else s.push_back({x.start, x.seconds});
    }
    json e = {
        {"id", g.id}, {"name", g.name}, {"exe", g.exe}, {"saveDir", g.saveDir},
        {"args", g.args}, {"trackProc", g.trackProc}, {"notes", g.notes},
        {"totalSeconds", g.totalSeconds}, {"lastPlayed", g.lastPlayed}, {"added", g.added},
        {"favorite", g.favorite}, {"sessions", s}
    };
    if (g.removedAt) e["removedAt"] = g.removedAt;
    if (g.archivedAt) e["archivedAt"] = g.archivedAt;
    if (g.beatenAt) e["beatenAt"] = g.beatenAt;
    if (g.lastPart) e["lastPart"] = g.lastPart;
    if (!g.videoDates.empty()) e["videoDates"] = g.videoDates;
    if (!g.product.empty()) e["product"] = g.product;
    if (g.noReinstallAsk) e["noReinstallAsk"] = true;
    if (g.noAutoBackup) e["noAutoBackup"] = true;
    if (!g.saveReg.empty()) e["saveReg"] = g.saveReg;
    if (!g.romPath.empty()) e["romPath"] = g.romPath;
    if (!g.scriptBefore.empty()) e["scriptBefore"] = g.scriptBefore;
    if (!g.scriptAfter.empty()) e["scriptAfter"] = g.scriptAfter;
    if (g.scriptWait) e["scriptWait"] = true;
    if (g.hdrMode) e["hdrMode"] = g.hdrMode;
    if (g.resW) e["screenMode"] = {g.resW, g.resH, g.resHz};
    if (g.conflictSkipZip) e["conflictSkipZip"] = g.conflictSkipZip;
    if (g.meta.is_object()) e["meta"] = g.meta;
    if (!g.shelves.empty()) e["shelves"] = g.shelves;
    if (!g.genres.empty()) e["genres"] = g.genres;
    if (g.themeMode != -1) e["themeMode"] = g.themeMode;
    if (g.genresManual) e["genresManual"] = true;
    if (g.genresChecked) e["genresChecked"] = g.genresChecked;
    if (g.steamAppId) e["steamAppId"] = g.steamAppId;
    if (g.hltbSubmittedAt) e["hltbSubmittedAt"] = g.hltbSubmittedAt;
    if (g.steamAppIdManual) e["steamAppIdManual"] = true;
    if (!g.goals.empty()) { json a = json::array(); for (auto& gl : g.goals) a.push_back({gl.text, gl.doneAt}); e["goals"] = a; }
    if (!g.saveAchs.empty()) {
        json a = json::array();
        for (auto& x : g.saveAchs) a.push_back({{"id", x.id}, {"title", x.title}, {"desc", x.desc}, {"file", x.file}, {"key", x.key}, {"op", x.op}, {"target", x.target}, {"icon", x.icon}, {"unlockedAt", x.unlockedAt}});
        e["saveAchs"] = a;
    }
    if (!g.customCover.empty()) e["customCover"] = g.customCover;
    if (!g.customBanner.empty()) e["customBanner"] = g.customBanner;
    if (g.firstPlayed) e["firstPlayed"] = g.firstPlayed;
    if (g.rating) e["rating"] = g.rating;
    e["hasSaves"] = g.hasSaves;
    e["hasRecordings"] = g.hasRecordings;
    if (!g.remindRecord) e["remindRecord"] = false;
    if (g.autoRecord) e["autoRecord"] = true;
    if (!g.recordingsDir.empty()) e["recordingsDir"] = g.recordingsDir;
    return e;
}

static Game GameFromJson(const json& e) {
    Game g;
    g.id = e.value("id", NewId());
    g.name = e.value("name", "");
    g.exe = e.value("exe", "");
    g.saveDir = e.value("saveDir", "");
    g.args = e.value("args", "");
    g.trackProc = e.value("trackProc", "");
    g.notes = e.value("notes", "");
    g.totalSeconds = e.value("totalSeconds", (int64_t)0);
    g.lastPlayed = e.value("lastPlayed", (int64_t)0);
    g.added = e.value("added", (int64_t)0);
    g.favorite = e.value("favorite", false);
    g.removedAt = e.value("removedAt", (int64_t)0);
    g.archivedAt = e.value("archivedAt", (int64_t)0);
    g.beatenAt = e.value("beatenAt", (int64_t)0);
    g.lastPart = e.value("lastPart", 0);
    g.product = e.value("product", std::string());
    g.noReinstallAsk = e.value("noReinstallAsk", false);
    g.noAutoBackup = e.value("noAutoBackup", false);
    g.saveReg = e.value("saveReg", std::string());
    g.romPath = e.value("romPath", std::string());
    g.scriptBefore = e.value("scriptBefore", std::string()); g.scriptAfter = e.value("scriptAfter", std::string());
    g.scriptWait = e.value("scriptWait", false); g.hdrMode = std::clamp(e.value("hdrMode", 0), 0, 2);
    if (e.contains("screenMode") && e["screenMode"].is_array() && e["screenMode"].size() == 3) { g.resW = e["screenMode"][0]; g.resH = e["screenMode"][1]; g.resHz = e["screenMode"][2]; }
    g.conflictSkipZip = e.value("conflictSkipZip", (int64_t)0);
    if (e.contains("meta") && e["meta"].is_object()) g.meta = e["meta"];
    if (e.contains("shelves") && e["shelves"].is_array()) for (auto& x : e["shelves"]) if (x.is_string()) g.shelves.push_back(x.get<std::string>());
    g.customCover = e.value("customCover", std::string());
    if (e.contains("genres") && e["genres"].is_array()) for (auto& x : e["genres"]) if (x.is_string()) g.genres.push_back(x.get<std::string>());
    g.genresManual = e.value("genresManual", false);
    g.themeMode = e.value("themeMode", -1);
    g.genresChecked = e.value("genresChecked", (int64_t)0);
    g.steamAppId = e.value("steamAppId", 0);
    g.hltbSubmittedAt = e.value("hltbSubmittedAt", (int64_t)0);
    g.steamAppIdManual = e.value("steamAppIdManual", false);
    if (e.contains("saveAchs") && e["saveAchs"].is_array())
        for (auto& x : e["saveAchs"]) if (x.is_object()) {
            Game::SaveAch a;
            a.id = x.value("id", std::string()); a.title = x.value("title", std::string()); a.desc = x.value("desc", std::string());
            a.file = x.value("file", std::string()); a.key = x.value("key", std::string()); a.op = x.value("op", std::string(">="));
            a.target = x.value("target", std::string()); a.unlockedAt = x.value("unlockedAt", (int64_t)0);
            a.icon = x.value("icon", std::string());
            if (!a.title.empty()) g.saveAchs.push_back(a);
        }
    if (e.contains("goals") && e["goals"].is_array())
        for (auto& x : e["goals"]) if (x.is_array() && x.size() == 2 && x[0].is_string()) g.goals.push_back({x[0].get<std::string>(), x[1].is_number() ? x[1].get<int64_t>() : 0});
    g.customBanner = e.value("customBanner", std::string());
    if (e.contains("videoDates") && e["videoDates"].is_object()) for (auto& [k, v] : e["videoDates"].items()) if (v.is_number()) g.videoDates[k] = v.get<int64_t>();
    g.firstPlayed = e.value("firstPlayed", (int64_t)0);
    g.rating = std::clamp(e.value("rating", 0), 0, 10);
    g.recordingsDir = e.value("recordingsDir", "");
    // Older libraries have no flags: a game "has saves" if a save folder was set
    g.hasSaves = e.value("hasSaves", !g.saveDir.empty());
    g.hasRecordings = e.value("hasRecordings", !g.recordingsDir.empty());
    g.remindRecord = e.value("remindRecord", true);
    g.autoRecord = e.value("autoRecord", false);
    for (auto& s : e.value("sessions", json::array()))
        if (s.is_array() && s.size() >= 2) {
            Session x{s[0].get<int64_t>(), s[1].get<int64_t>()};
            if (s.size() >= 5 && s[2].is_number()) { x.cpu = s[2].get<float>(); x.gpu = s[3].get<float>(); x.ramMB = s[4].get<float>(); }
            if (s.size() >= 6 && s[5].is_object()) x.perf = s[5];
            g.sessions.push_back(x);
        }
    // Older libraries: work out the first-played date from the earliest session
    if (!g.firstPlayed)
        for (auto& x : g.sessions)
            if (x.start > 0 && (!g.firstPlayed || x.start < g.firstPlayed)) g.firstPlayed = x.start;
    return g;
}

static void SaveLibrary() {
    json j;
    j["version"] = 1;
    json arr = json::array();
    for (auto& g : G) arr.push_back(GameToJson(g));
    j["games"] = arr;
    json rem = json::array();
    for (auto& g : R) rem.push_back(GameToJson(g));
    j["removed"] = rem;
    if (!WriteFileAtomic(DataDir() / L"library.json", j.dump(2)))
        PushToast("Could not save the library file!", 2);
}

// Joins sessions that were split by a game restarting itself (gap <= maxGap seconds).
// The gap itself is not counted as playtime.
static bool MergeSplitSessions(Game& g, int maxGap) {
    if (maxGap <= 0 || g.sessions.size() < 2) return false;
    std::sort(g.sessions.begin(), g.sessions.end(), [](const Session& a, const Session& b) { return a.start < b.start; });
    std::vector<Session> out;
    out.reserve(g.sessions.size());
    int64_t lastEnd = 0;    // real end time of the merged session (its seconds exclude the gaps)
    for (auto& x : g.sessions) {
        if (!out.empty() && x.start - lastEnd <= maxGap) {
            out.back().seconds += x.seconds;
            lastEnd = std::max(lastEnd, x.start + x.seconds);
            continue;
        }
        out.push_back(x);
        lastEnd = x.start + x.seconds;
    }
    bool changed = out.size() != g.sessions.size();
    g.sessions.swap(out);
    return changed;
}

static void LoadLibrary() {
    std::string data;
    if (!ReadFileAll(DataDir() / L"library.json", data)) return;
    try {
        json j = json::parse(data);
        for (auto& e : j.value("games", json::array())) G.push_back(GameFromJson(e));
        for (auto& e : j.value("removed", json::array())) R.push_back(GameFromJson(e));
        bool merged = false;
        for (auto& g : G) merged |= MergeSplitSessions(g, S.mergeGapSec);
        for (auto& g : R) merged |= MergeSplitSessions(g, S.mergeGapSec);
        if (merged) SaveLibrary();
    } catch (...) {
        // keep a copy of the broken file so nothing is lost
        std::error_code ec;
        fs::copy_file(DataDir() / L"library.json", DataDir() / L"library.broken.json", fs::copy_options::overwrite_existing, ec);
        PushToast("library.json was damaged — a copy was kept as library.broken.json", 2);
    }
}

// Password protection for settings.json (Windows DPAPI, tied to your Windows account)
static std::string ProtectString(const std::string& plain) {
    if (plain.empty()) return "";
    DATA_BLOB in{(DWORD)plain.size(), (BYTE*)plain.data()}, out{};
    if (!CryptProtectData(&in, L"ANTI OCD", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    DWORD n = 0;
    CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n);
    std::string b64(n, '\0');
    CryptBinaryToStringA(out.pbData, out.cbData, CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, b64.data(), &n);
    LocalFree(out.pbData);
    while (!b64.empty() && b64.back() == '\0') b64.pop_back();
    return b64;
}
static std::string UnprotectString(const std::string& b64) {
    if (b64.empty()) return "";
    DWORD n = 0;
    if (!CryptStringToBinaryA(b64.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr)) return "";
    std::vector<BYTE> buf(n);
    if (!CryptStringToBinaryA(b64.c_str(), 0, CRYPT_STRING_BASE64, buf.data(), &n, nullptr, nullptr)) return "";
    DATA_BLOB in{n, buf.data()}, out{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) return "";
    std::string plain((char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    return plain;
}

static json Arr3(const float* f) { return json::array({f[0], f[1], f[2]}); }
static void Get3(const json& j, const char* k, float* f) {
    if (j.contains(k) && j[k].is_array() && j[k].size() == 3)
        for (int i = 0; i < 3; i++) f[i] = j[k][i].get<float>();
}

static json EmusToJson() {
    json a = json::array();
    for (auto& e : S.emus) a.push_back({{"name", e.name}, {"exe", e.exe}, {"args", e.args}, {"romDir", e.romDir}, {"exts", e.exts}});
    return a;
}
static void SaveSettings() {
    json j = {
        {"theme", S.theme}, {"uiStyle", S.uiStyle}, {"fontChoice", S.fontChoice}, {"gridView", S.gridView}, {"gridByGenre", S.gridByGenre}, {"gridCardW", S.gridCardW},
        {"autoAccent", S.autoAccent}, {"sidebarW", S.sidebarW}, {"sidebarRight", S.sidebarRight},
        {"showStat", json::array({S.showStat[0], S.showStat[1], S.showStat[2], S.showStat[3]})}, {"hiddenTabs", S.hiddenTabs},
        {"defaultTab", S.defaultTab}, {"notesLast", true}, {"bgMode", S.bgMode}, {"bgImage", S.bgImage}, {"bgDim", S.bgDim}, {"shelves", S.shelves},
        {"legacyTheme", S.legacyTheme}, {"legacyRounding", S.legacyRounding}, {"legacyCols", std::vector<float>(g_legacyCols, g_legacyCols + 18)}, {"accent", Arr3(UserAccent())}, {"bg", Arr3(UserCol(0))}, {"panel", Arr3(UserCol(1))},
        {"panel2", Arr3(UserCol(2))}, {"text", Arr3(UserCol(3))}, {"dim", Arr3(UserCol(4))},
        {"uiScale", S.uiScale}, {"rounding", S.rounding}, {"compactList", S.compactList}, {"slimList", S.slimList}, {"markIcons", S.markIcons}, {"idleSaver", S.idleSaver}, {"showBeaten", S.showBeaten}, {"setExplain", S.setExplain}, {"gameThemes", S.gameThemes}, {"gameThemeShapes", S.gameThemeShapes}, {"showArchived", S.showArchived}, {"oneList", S.oneList}, {"steamList", S.steamList}, {"steamGroups", S.steamGroups}, {"statusCats", S.statusCats}, {"foldedGroups", S.foldedGroups},
        {"showIcons", S.showIcons}, {"closeToTray", S.closeToTray}, {"startWithWindows", S.startWithWindows}, {"startShow", S.startShow},
        {"minimizeOnLaunch", S.minimizeOnLaunch}, {"backupTimestamp", S.backupTimestamp}, {"mergeGapSec", S.mergeGapSec}, {"recordReminder", S.recordReminder},
        {"obsEnabled", S.obsEnabled}, {"obsHost", S.obsHost}, {"obsPort", S.obsPort}, {"obsPasswordEnc", ProtectString(S.obsPassword)},
        {"obsAutoLaunch", S.obsAutoLaunch}, {"obsPath", S.obsPath}, {"cloudMove", S.cloudMove}, {"dataAutoBackup", S.dataAutoBackup}, {"dataBackupDir", S.dataBackupDir}, {"weeklySummary", S.weeklySummary}, {"archiveSaveReminder", S.archiveSaveReminder}, {"igdbClientId", S.igdbClientId}, {"igdbSecretEnc", ProtectString(S.igdbSecret)}, {"sgdbKeyEnc", ProtectString(S.sgdbKey)}, {"showCovers", S.showCovers}, {"metaTestBase", S.metaTestBase}, {"lastWeeklySummary", S.lastWeeklySummary}, {"lastDataBackup", S.lastDataBackup}, {"renameRecordings", S.renameRecordings}, {"obsGameAudio", S.obsGameAudio}, {"obsMuteOthers", S.obsMuteOthers}, {"achSound", S.achSound}, {"popupOn", S.popupOn}, {"popupCorner", S.popupCorner}, {"popupSecs", S.popupSecs}, {"popupStyle", S.popupStyle}, {"mascotImage", S.mascotImage}, {"mascotText", S.mascotText}, {"mascotSound", S.mascotSound}, {"mascotFlip", S.mascotFlip}, {"popupSteam", S.popupSteam},
        {"look", S.look}, {"lookStash", S.lookStash}, {"stAccent", Arr3(S.stAccent)}, {"stBg", Arr3(S.stBg)}, {"stPanel", Arr3(S.stPanel)}, {"stPanel2", Arr3(S.stPanel2)},
        {"stText", Arr3(S.stText)}, {"stDim", Arr3(S.stDim)}, {"stUiStyle", S.stUiStyle}, {"stFont", S.stFont}, {"stTheme", S.stTheme}, {"stRounding", S.stRounding},
        {"stAutoAccent", S.stAutoAccent}, {"consoleClock", S.consoleClock}, {"recBackend", S.recBackend}, {"recHeight", S.recHeight}, {"recFps", S.recFps}, {"recMbps", S.recMbps}, {"recGameAudio", S.recGameAudio}, {"recPopups", S.recPopups}, {"recMic", S.recMic}, {"recMicId", S.recMicId}, {"recGameVol", S.recGameVol}, {"recMicVol", S.recMicVol}, {"recCodec", S.recCodec}, {"recRc", S.recRc}, {"recV2", true}, {"recBadge", S.recBadge}, {"recBadgeCorner", S.recBadgeCorner}, {"recHotkey", S.recHotkey}, {"recHk", {S.recHkMods, S.recHkVk}}, {"pauseHotkey", S.pauseHotkey}, {"pauseHk", {S.pauseHkMods, S.pauseHkVk}}, {"shotHotkey", S.shotHotkey}, {"shotHk", {S.shotHkMods, S.shotHkVk}}, {"achShot", S.achShot}, {"shotFormat", S.shotFormat}, {"shotDir", S.shotDir}, {"achSoundFile", S.achSoundFile}, {"keepAwake", S.keepAwake}, {"autoBackupOnExit", S.autoBackupOnExit}, {"autoBackupMaxMB", S.autoBackupMaxMB}, {"backupVerify", S.backupVerify}, {"achRestore", S.achRestore}, {"backupKeep", S.backupKeep}, {"conflictCheck", S.conflictCheck}, {"offerRestore", S.offerRestore}, {"displayOn", S.displayOn}, {"scriptsOn", S.scriptsOn}, {"scriptBeforeAll", S.scriptBeforeAll}, {"scriptAfterAll", S.scriptAfterAll}, {"perfTrack", S.perfTrack}, {"fpsTrack", S.fpsTrack}, {"perfFgOnly", S.perfFgOnly}, {"sessionSummary", S.sessionSummary}, {"fpsOverlay", S.fpsOverlay}, {"fpsOverlayCorner", S.fpsOverlayCorner}, {"fpsOverlayDetail", S.fpsOverlayDetail}, {"controller", S.controller}, {"controllerFront", S.controllerFront}, {"emuShelves", S.emuShelves}, {"emus", EmusToJson()}, {"searchFilters", S.searchFilters}, {"searchPresets", S.searchPresets}, {"updateCheck", S.updateCheck}, {"updateRepo", S.updateRepo}, {"updateSkip", S.updateSkip}, {"autoRecordNew", S.autoRecordNew}, {"setupDone", S.setupDone}, {"recQuality", S.recQuality}, {"recSpeed", S.recSpeed}, {"recGop", S.recGop}, {"recAudioKbps", S.recAudioKbps}, {"cloudDir", S.cloudDir}, {"cloudUpload", S.cloudUpload}, {"gdClientId", S.gdClientId}, {"gdSecretEnc", ProtectString(S.gdSecret)}, {"gdRefreshEnc", ProtectString(S.gdRefresh)}, {"gdEmail", S.gdEmail}, {"gdFolder", S.gdFolder}, {"gdAfter", S.gdAfter}, {"gdFull", S.gdFull}, {"gdFolderFull", S.gdFolderFull}, {"gdSignedFull", S.gdSignedFull}, {"gdPauseInGame", S.gdPauseInGame}, {"cloudResume", S.cloudResume}, {"cloudPending", S.cloudPending}, {"lastLogon", S.lastLogon}, {"startLnk", S.startLnk},
        {"backupDir", S.backupDir}, {"sortMode", S.sortMode}, {"activityRange", S.activityRange},
        {"winX", S.winX}, {"winY", S.winY}, {"winW", S.winW}, {"winH", S.winH}, {"winMax", S.winMax},
        {"selected", g_selectedId}
    };
    WriteFileAtomic(DataDir() / L"settings.json", j.dump(2));
}

static void LoadSettings() {
    std::string data;
    if (!ReadFileAll(DataDir() / L"settings.json", data)) return;
    try {
        json j = json::parse(data);
        S.theme = std::clamp(j.value("theme", 0), -1, kThemeCount - 1);
        Get3(j, "accent", S.accent); Get3(j, "bg", S.bg); Get3(j, "panel", S.panel);
        Get3(j, "panel2", S.panel2); Get3(j, "text", S.text); Get3(j, "dim", S.dim);
        if (!j.contains("uiStyle")) {      // keep the old colours for "Classic"
            memcpy(g_legacyCols, S.accent, 12); memcpy(g_legacyCols + 3, S.bg, 12); memcpy(g_legacyCols + 6, S.panel, 12);
            memcpy(g_legacyCols + 9, S.panel2, 12); memcpy(g_legacyCols + 12, S.text, 12); memcpy(g_legacyCols + 15, S.dim, 12);
        }
        S.uiScale = std::clamp(j.value("uiScale", 1.0f), 0.75f, 1.75f);
        S.fontChoice = std::clamp(j.value("fontChoice", 0), 0, 3);
        S.gridView = j.value("gridView", false);
        S.gridByGenre = j.value("gridByGenre", false);
        S.gridCardW = std::clamp(j.value("gridCardW", 170.0f), 110.0f, 300.0f);
        S.autoAccent = j.value("autoAccent", true);
        S.sidebarW = std::clamp(j.value("sidebarW", 0.0f), 0.0f, 600.0f);
        S.sidebarRight = j.value("sidebarRight", false);
        if (j.contains("showStat") && j["showStat"].is_array()) for (int i = 0; i < 4 && i < (int)j["showStat"].size(); i++) S.showStat[i] = j["showStat"][i].get<bool>();
        S.hiddenTabs = j.value("hiddenTabs", 0) & 63;
        S.defaultTab = std::clamp(j.value("defaultTab", 1), 0, 6);
        if (!j.value("notesLast", false) && S.defaultTab == 0) S.defaultTab = 1;    // Notes moved to the end: games open on Info (the first tab) now
        S.bgMode = std::clamp(j.value("bgMode", 0), 0, 2);
        S.bgImage = j.value("bgImage", std::string());
        S.bgDim = std::clamp(j.value("bgDim", 0.80f), 0.0f, 0.97f);
        if (j.contains("shelves") && j["shelves"].is_array()) { S.shelves.clear(); for (auto& x : j["shelves"]) if (x.is_string()) S.shelves.push_back(x.get<std::string>()); }
        S.legacyRounding = j.value("legacyRounding", 10.0f);
        S.rounding = std::clamp(j.value("rounding", 10.0f), 0.0f, 18.0f);
        if (!j.contains("uiStyle")) {
            // first start of v30: remember the old look (Settings > Appearance > Classic brings it back), switch to Ink
            S.legacyTheme = S.theme; S.legacyRounding = S.rounding;
            S.uiStyle = 0; S.theme = kInkThemeFirst; S.rounding = 2.0f;
            const ThemePreset& t = kThemes[kInkThemeFirst];
            memcpy(S.accent, t.accent, sizeof(S.accent)); memcpy(S.bg, t.bg, sizeof(S.bg)); memcpy(S.panel, t.panel, sizeof(S.panel));
            memcpy(S.panel2, t.panel2, sizeof(S.panel2)); memcpy(S.text, t.text, sizeof(S.text)); memcpy(S.dim, t.dim, sizeof(S.dim));
            g_migratedLook = true;
        } else {
            S.uiStyle = std::clamp(j.value("uiStyle", 0), 0, 1);
            S.legacyTheme = j.value("legacyTheme", -2);
            if (j.contains("legacyCols") && j["legacyCols"].is_array() && j["legacyCols"].size() == 18)
                for (int i = 0; i < 18; i++) g_legacyCols[i] = j["legacyCols"][i].get<float>();
        }
        S.compactList = j.value("compactList", false); S.slimList = j.value("slimList", true); S.markIcons = j.value("markIcons", true); S.idleSaver = j.value("idleSaver", true); S.showBeaten = j.value("showBeaten", true); S.setExplain = j.value("setExplain", false); S.gameThemes = j.value("gameThemes", true); S.gameThemeShapes = j.value("gameThemeShapes", true); S.showArchived = j.value("showArchived", true);
        S.oneList = j.value("oneList", true); S.steamList = j.value("steamList", true); S.steamGroups = j.value("steamGroups", true); S.statusCats = j.value("statusCats", true);
        if (j.contains("foldedGroups") && j["foldedGroups"].is_array()) { S.foldedGroups.clear(); for (auto& x : j["foldedGroups"]) if (x.is_string()) S.foldedGroups.push_back(x.get<std::string>()); }
        S.showIcons = j.value("showIcons", true);
        S.closeToTray = j.value("closeToTray", true);
        S.startWithWindows = j.value("startWithWindows", false); S.startShow = j.value("startShow", false);
        S.minimizeOnLaunch = j.value("minimizeOnLaunch", false);
        S.mergeGapSec = std::clamp(j.value("mergeGapSec", 120), 0, 3600);
        S.recordReminder = j.value("recordReminder", true);
        S.obsEnabled = j.value("obsEnabled", false);
        S.obsHost = j.value("obsHost", std::string("127.0.0.1"));
        S.obsPort = std::clamp(j.value("obsPort", 4455), 1, 65535);
        S.obsPassword = UnprotectString(j.value("obsPasswordEnc", std::string()));
        S.obsAutoLaunch = j.value("obsAutoLaunch", true);
        S.obsPath = j.value("obsPath", std::string());
        S.cloudMove = j.value("cloudMove", false);
        S.dataAutoBackup = j.value("dataAutoBackup", true);
        S.dataBackupDir = j.value("dataBackupDir", std::string());
        S.weeklySummary = j.value("weeklySummary", true);
        S.archiveSaveReminder = j.value("archiveSaveReminder", true);
        S.igdbClientId = j.value("igdbClientId", std::string());
        S.igdbSecret = UnprotectString(j.value("igdbSecretEnc", std::string()));
        if (S.igdbSecret.empty()) S.igdbSecret = j.value("igdbSecret", std::string());   // typed into settings.json by hand: encrypted on next save
        S.sgdbKey = UnprotectString(j.value("sgdbKeyEnc", std::string()));
        if (S.sgdbKey.empty()) S.sgdbKey = j.value("sgdbKey", std::string());     // typed into settings.json by hand: encrypted on next save
        S.showCovers = j.value("showCovers", true);
        S.metaTestBase = j.value("metaTestBase", std::string());
        S.lastWeeklySummary = j.value("lastWeeklySummary", std::string());
        S.lastDataBackup = j.value("lastDataBackup", std::string());
        S.renameRecordings = j.value("renameRecordings", true);
        S.obsGameAudio = j.value("obsGameAudio", true);
        S.obsMuteOthers = j.value("obsMuteOthers", true);
        S.achSound = j.value("achSound", true);
        S.popupOn = j.value("popupOn", true); S.popupCorner = std::clamp(j.value("popupCorner", 0), 0, 3);
        S.popupSecs = std::clamp(j.value("popupSecs", 5), 2, 15);
        S.popupStyle = std::clamp(j.value("popupStyle", 0), 0, 5); S.mascotImage = j.value("mascotImage", std::string());
        S.mascotText = j.value("mascotText", std::string("Good job!")); S.mascotSound = j.value("mascotSound", std::string()); S.mascotFlip = j.value("mascotFlip", true); S.popupSteam = j.value("popupSteam", false);
        S.look = std::clamp(j.value("look", 0), 0, 5); S.lookStash = j.value("lookStash", false);
        Get3(j, "stAccent", S.stAccent); Get3(j, "stBg", S.stBg); Get3(j, "stPanel", S.stPanel); Get3(j, "stPanel2", S.stPanel2); Get3(j, "stText", S.stText); Get3(j, "stDim", S.stDim);
        S.stUiStyle = j.value("stUiStyle", 0); S.stFont = std::clamp(j.value("stFont", 0), 0, 3); S.stTheme = j.value("stTheme", 0); S.stRounding = j.value("stRounding", 2.0f);
        S.stAutoAccent = j.value("stAutoAccent", true); S.consoleClock = j.value("consoleClock", true);
        S.recBackend = std::clamp(j.value("recBackend", 0), 0, 1);      // a settings file without it is from before the built-in recorder
        S.recHeight = j.value("recHeight", 1080);
        S.recFps = j.value("recFps", 60) >= 45 ? 60 : 30;
        S.recMbps = std::clamp(j.value("recMbps", 20), 2, 100);
        S.recGameAudio = j.value("recGameAudio", true); S.recPopups = j.value("recPopups", true);
        S.recMic = j.value("recMic", true);
        S.recMicId = j.value("recMicId", std::string());
        S.recGameVol = std::clamp(j.value("recGameVol", 100), 0, 300);
        S.recMicVol = std::clamp(j.value("recMicVol", 100), 0, 300);
        S.recCodec = std::clamp(j.value("recCodec", -1), -1, 2);
        S.recRc = std::clamp(j.value("recRc", 1), 0, 2);
        S.recBadge = j.value("recBadge", true); S.recBadgeCorner = std::clamp(j.value("recBadgeCorner", 0), 0, 3); S.recHotkey = j.value("recHotkey", true);
        auto hk = [&](const char* k, int& mods, int& vk) { if (j.contains(k) && j[k].is_array() && j[k].size() == 2 && j[k][1].get<int>() > 0) { mods = j[k][0].get<int>() & 0xF; vk = j[k][1].get<int>() & 0xFF; } };
        hk("recHk", S.recHkMods, S.recHkVk); hk("pauseHk", S.pauseHkMods, S.pauseHkVk); hk("shotHk", S.shotHkMods, S.shotHkVk);
        S.pauseHotkey = j.value("pauseHotkey", true); S.shotHotkey = j.value("shotHotkey", true);
        S.achShot = j.value("achShot", true); S.shotFormat = std::clamp(j.value("shotFormat", 0), 0, 1);
        S.shotDir = j.value("shotDir", std::string()); S.achSoundFile = j.value("achSoundFile", std::string());
        S.keepAwake = std::clamp(j.value("keepAwake", 2), 0, 2);
        S.autoBackupOnExit = j.value("autoBackupOnExit", true); S.autoBackupMaxMB = std::clamp(j.value("autoBackupMaxMB", 2048), 10, 1000000);
        S.backupVerify = j.value("backupVerify", true); S.achRestore = std::clamp(j.value("achRestore", 0), 0, 2); S.backupKeep = std::clamp(j.value("backupKeep", 0), 0, 999);
        S.conflictCheck = j.value("conflictCheck", true); S.offerRestore = j.value("offerRestore", true);
        S.displayOn = j.value("displayOn", true); S.scriptsOn = j.value("scriptsOn", true); S.perfTrack = j.value("perfTrack", true);
        S.scriptBeforeAll = j.value("scriptBeforeAll", std::string()); S.scriptAfterAll = j.value("scriptAfterAll", std::string());
        S.searchFilters = j.value("searchFilters", true);
        S.fpsTrack = j.value("fpsTrack", true); S.perfFgOnly = j.value("perfFgOnly", true);
        S.sessionSummary = j.value("sessionSummary", true); S.fpsOverlay = j.value("fpsOverlay", false);
        S.fpsOverlayCorner = std::clamp(j.value("fpsOverlayCorner", 1), 0, 3); S.fpsOverlayDetail = j.value("fpsOverlayDetail", true);
        S.controller = j.value("controller", true); S.controllerFront = j.value("controllerFront", false); S.emuShelves = j.value("emuShelves", true);
        if (j.contains("emus") && j["emus"].is_array()) for (auto& x : j["emus"]) if (x.is_object())
            S.emus.push_back({x.value("name", std::string()), x.value("exe", std::string()), x.value("args", std::string()), x.value("romDir", std::string()), x.value("exts", std::string())});
        if (j.contains("searchPresets") && j["searchPresets"].is_array()) for (auto& x : j["searchPresets"]) if (x.is_array() && x.size() == 2 && x[0].is_string() && x[1].is_string()) S.searchPresets.push_back({x[0], x[1]});
        S.updateCheck = j.value("updateCheck", true); S.updateRepo = j.value("updateRepo", std::string()); S.updateSkip = j.value("updateSkip", std::string());
        S.autoRecordNew = j.value("autoRecordNew", false); S.setupDone = j.value("setupDone", true);
        if (!j.value("recV2", false)) {       // older settings: "constant quality" made unwatchable files on some cards - bitrate instead
            if (S.recRc == 0) S.recRc = 1;
            if (S.recMbps < 8) S.recMbps = 20;
        }
        S.recQuality = std::clamp(j.value("recQuality", 70), 0, 100);
        S.recSpeed = std::clamp(j.value("recSpeed", 2), 0, 2);
        S.recGop = std::clamp(j.value("recGop", 2), 1, 10);
        S.recAudioKbps = std::clamp(j.value("recAudioKbps", 160), 96, 192);
        S.cloudDir = j.value("cloudDir", std::string());
        S.cloudUpload = j.value("cloudUpload", false);
        S.gdClientId = j.value("gdClientId", std::string()); S.gdSecret = UnprotectString(j.value("gdSecretEnc", std::string()));
        S.gdRefresh = UnprotectString(j.value("gdRefreshEnc", std::string())); S.gdEmail = j.value("gdEmail", std::string());
        S.gdFolder = j.value("gdFolder", std::string("ANTI OCD Recordings")); S.gdAfter = j.value("gdAfter", 0); S.gdFull = j.value("gdFull", true); S.gdFolderFull = j.value("gdFolderFull", std::string()); S.gdSignedFull = j.value("gdSignedFull", false);
        S.gdPauseInGame = j.value("gdPauseInGame", true); S.cloudResume = j.value("cloudResume", true);
        if (j.contains("cloudPending") && j["cloudPending"].is_array()) S.cloudPending = j["cloudPending"];
        S.lastLogon = j.value("lastLogon", (int64_t)0); S.startLnk = j.value("startLnk", false);
        S.backupTimestamp = j.value("backupTimestamp", false);
        S.backupDir = j.value("backupDir", "");
        S.sortMode = std::clamp(j.value("sortMode", 1), 0, 5);
        S.activityRange = std::clamp(j.value("activityRange", 0), 0, 3);
        S.winX = j.value("winX", (int)CW_USEDEFAULT); S.winY = j.value("winY", (int)CW_USEDEFAULT);
        S.winW = std::max(900, j.value("winW", 1240)); S.winH = std::max(560, j.value("winH", 760));
        S.winMax = j.value("winMax", false);
        g_selectedId = j.value("selected", "");
    } catch (...) {}
}

static void SetStartWithWindows(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        std::wstring cmd = L"\"" + ExePathW() + L"\" --tray";
        RegSetValueExW(k, kAppName, 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, kAppName);
    }
    RegCloseKey(k);
}

// Windows can switch a startup entry off (Task Manager > Startup apps, or on its own) without removing it: it keeps
// that in Explorer\StartupApproved\Run - an odd first byte means off
static const wchar_t* kStartupApprovedKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";
enum StartState { START_OFF, START_ON, START_DISABLED_BY_WINDOWS, START_WRONG_PATH };
static StartState StartWithWindowsState() {
    HKEY k; wchar_t buf[2048] = {}; DWORD sz = sizeof(buf), type = 0;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE, &k) != ERROR_SUCCESS) return START_OFF;
    LSTATUS r = RegQueryValueExW(k, kAppName, nullptr, &type, (BYTE*)buf, &sz); RegCloseKey(k);
    if (r != ERROR_SUCCESS) return START_OFF;
    std::wstring want = L"\"" + ExePathW() + L"\" --tray";
    if (_wcsicmp(buf, want.c_str()) != 0) return START_WRONG_PATH;
    BYTE ap[16] = {}; DWORD asz = sizeof(ap);
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kStartupApprovedKey, 0, KEY_QUERY_VALUE, &k) == ERROR_SUCCESS) {
        r = RegQueryValueExW(k, kAppName, nullptr, nullptr, ap, &asz); RegCloseKey(k);
        if (r == ERROR_SUCCESS && asz >= 1 && (ap[0] & 1)) return START_DISABLED_BY_WINDOWS;
    }
    return START_ON;
}
// "Fix start with Windows": write the entry again and switch it back on where Windows had switched it off
static bool RepairStartWithWindows() {
    SetStartWithWindows(true);
    HKEY k;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kStartupApprovedKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) == ERROR_SUCCESS) {
        BYTE on[12] = {0x02};                                   // 02 = enabled, no "disabled at" time
        RegSetValueExW(k, kAppName, 0, REG_BINARY, on, sizeof(on));
        RegCloseKey(k);
    }
    return StartWithWindowsState() == START_ON;
}
// One line per start from Windows' startup list, so it's clear whether Windows launched ANTI OCD at all
static void StartupLog(const std::string& line) {
    fs::path f = DataDir() / L"startup.log";
    std::string old; ReadFileAll(f, old);
    std::vector<std::string> lines; size_t i = 0;
    while (i < old.size()) { size_t e = old.find('\n', i); if (e == std::string::npos) e = old.size(); if (e > i) lines.push_back(old.substr(i, e - i)); i = e + 1; }
    SYSTEMTIME st; GetLocalTime(&st);
    lines.push_back(Fmt("%04d-%02d-%02d %02d:%02d:%02d  ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond) + line);
    if (lines.size() > 60) lines.erase(lines.begin(), lines.end() - 60);
    std::string out; for (auto& l : lines) out += l + "\n";
    WriteFileAtomic(f, out);
}

// The Startup folder is Windows' other way to start a program at sign-in. Used too when the usual entry was skipped.
static bool SetStartupShortcut(bool on) {
    PWSTR dir = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &dir))) return false;
    fs::path lnk = fs::path(dir) / L"ANTI OCD.lnk"; CoTaskMemFree(dir);
    std::error_code ec;
    if (!on) { fs::remove(lnk, ec); return true; }
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) return false;
    sl->SetPath(ExePathW().c_str()); sl->SetArguments(L"--tray"); sl->SetWorkingDirectory(ExeDir().wstring().c_str());
    IPersistFile* pf = nullptr;
    bool ok = SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))) && SUCCEEDED(pf->Save(lnk.c_str(), TRUE));
    if (pf) pf->Release();
    sl->Release();
    return ok;
}
static int64_t WindowsSignInTime() {                       // when you signed in to Windows (unix), 0 = unknown
    HANDLE tok = nullptr; int64_t t = 0;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return 0;
    TOKEN_STATISTICS ts{}; DWORD n = 0;
    if (GetTokenInformation(tok, TokenStatistics, &ts, sizeof(ts), &n)) {
        PSECURITY_LOGON_SESSION_DATA d = nullptr;
        if (LsaGetLogonSessionData(&ts.AuthenticationId, &d) == 0 && d) { t = d->LogonTime.QuadPart / 10000000LL - 11644473600LL; LsaFreeReturnBuffer(d); }
    }
    CloseHandle(tok);
    return t > 0 ? t : 0;
}
// Once per start: did Windows start ANTI OCD at this sign-in, or did you have to?
static void CheckWindowsStartedUs(bool fromStartup) {
    int64_t logon = WindowsSignInTime(), now = NowUnix();
    bool newSignIn = logon && llabs(logon - S.lastLogon) > 60, known = S.lastLogon != 0;
    if (newSignIn) S.lastLogon = logon;
    if (S.startWithWindows && newSignIn && known && !fromStartup && now - logon > 120) {
        StartupLog(Fmt("Windows did NOT start ANTI OCD at this sign-in (opened by hand %d min after)", (int)((now - logon) / 60)));
        RepairStartWithWindows();
        if (!S.startLnk && SetStartupShortcut(true)) {
            S.startLnk = true; StartupLog("added to the Startup folder as well");
            PushToast("Windows didn't start ANTI OCD when you signed in - it's now in the Startup folder too, a second way in", 0);
        }
    }
    if (newSignIn) SaveSettings();
}

static fs::path BackupDir() {
    fs::path p = S.backupDir.empty() ? DataDir() / L"Backups" : fs::path(ExpandEnv(U2W(S.backupDir)));
    std::error_code ec; fs::create_directories(p, ec);
    return p;
}

static Game* FindGame(const std::string& id) {
    for (auto& g : G) if (g.id == id) return &g;
    return nullptr;
}

// ------------------------------------------------------------- dialogs/shell
static std::string PickFileOpen(HWND owner, const wchar_t* filter, const wchar_t* title) {
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn); ofn.hwndOwner = owner; ofn.lpstrFilter = filter;
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH; ofn.lpstrTitle = title; ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetOpenFileNameW(&ofn) ? W2U(file) : std::string();
}
static std::string PickFileSave(HWND owner, const wchar_t* filter, const wchar_t* defName, const wchar_t* defExt, const wchar_t* title) {
    wchar_t file[MAX_PATH] = L""; wcsncpy(file, defName, MAX_PATH - 1);
    OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn); ofn.hwndOwner = owner; ofn.lpstrFilter = filter; ofn.lpstrDefExt = defExt;
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH; ofn.lpstrTitle = title; ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    return GetSaveFileNameW(&ofn) ? W2U(file) : std::string();
}
static const wchar_t* kImageFilter = L"Pictures (*.jpg;*.jpeg;*.png;*.webp;*.bmp)\0*.jpg;*.jpeg;*.png;*.webp;*.bmp\0All files\0*.*\0";

static std::string PickExe(HWND owner) {
    wchar_t file[MAX_PATH * 4] = L"";
    OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = owner;
    ofn.lpstrFilter = L"Programs (*.exe)\0*.exe\0All files\0*.*\0";
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrTitle = L"Choose the game's .exe";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (GetOpenFileNameW(&ofn)) return W2U(file);
    return "";
}

static std::string PickFolder(HWND owner, const std::string& start, const wchar_t* title) {
    std::string result;
    IFileOpenDialog* dlg = nullptr;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg)))) return result;
    DWORD opts = 0; dlg->GetOptions(&opts);
    dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    dlg->SetTitle(title);
    if (!start.empty()) {
        IShellItem* si = nullptr;
        std::wstring ws = ExpandEnv(U2W(start));
        if (SUCCEEDED(SHCreateItemFromParsingName(ws.c_str(), nullptr, IID_PPV_ARGS(&si)))) { dlg->SetFolder(si); si->Release(); }
    }
    if (SUCCEEDED(dlg->Show(owner))) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dlg->GetResult(&item))) {
            PWSTR p = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &p))) { result = W2U(p); CoTaskMemFree(p); }
            item->Release();
        }
    }
    dlg->Release();
    return result;
}

static void OpenInExplorer(const std::wstring& path) {
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
static void SelectInExplorer(const std::wstring& file) {
    std::wstring args = L"/select,\"" + file + L"\"";
    ShellExecuteW(nullptr, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

static std::string VersionString(const std::wstring& exe, const wchar_t* key) {
    DWORD h = 0, n = GetFileVersionInfoSizeW(exe.c_str(), &h);
    if (!n) return "";
    std::vector<BYTE> buf(n);
    if (!GetFileVersionInfoW(exe.c_str(), 0, n, buf.data())) return "";
    struct LangCp { WORD lang, cp; } *tr = nullptr; UINT trLen = 0;
    if (!VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (void**)&tr, &trLen) || trLen < sizeof(LangCp)) return "";
    wchar_t q[128];
    swprintf(q, 128, L"\\StringFileInfo\\%04x%04x\\%ls", tr[0].lang, tr[0].cp, key);
    wchar_t* val = nullptr; UINT vl = 0;
    if (VerQueryValueW(buf.data(), q, (void**)&val, &vl) && vl > 1) return W2U(val);
    return "";
}

static std::string GuessName(const std::string& exeU8) {
    std::wstring exe = U2W(exeU8);
    fs::path p(exe);
    std::string stem = W2U(p.stem().wstring());
    std::string prod = VersionString(exe, L"ProductName");
    if (prod.empty()) prod = VersionString(exe, L"FileDescription");
    static const char* generic[] = {"game", "start", "launcher", "launch", "play", "nw", "rpg_rt", "main", "app",
                                     "run", "client", "shipping", "win64", "x64", "bin", "binaries"};
    auto isGeneric = [&](const std::string& s) {
        std::string l = LowerU(s);
        for (auto* g : generic) if (l == g) return true;
        return l.size() <= 2;
    };
    auto badProduct = [&](const std::string& s) {
        std::string l = LowerU(s);
        return s.empty() || isGeneric(s) || l.find("nw.js") != std::string::npos || l.find("electron") != std::string::npos ||
               l.find("unity") != std::string::npos || l.find("rpg maker") != std::string::npos || l.find("godot") != std::string::npos ||
               l.find("ren'py") != std::string::npos || l.find("unreal") != std::string::npos;
    };
    if (!badProduct(prod)) return prod;
    if (!isGeneric(stem)) return stem;
    // walk up folders until something non-generic
    fs::path dir = p.parent_path();
    for (int i = 0; i < 4 && !dir.empty(); i++) {
        std::string dn = W2U(dir.filename().wstring());
        if (!dn.empty() && !isGeneric(dn)) return dn;
        dir = dir.parent_path();
    }
    return stem.empty() ? "New Game" : stem;
}

// ----------------------------------------------------------------- icons
static ID3D11ShaderResourceView* TextureFromBGRA(const uint32_t* px, int w, int h) {
    D3D11_TEXTURE2D_DESC d{};
    d.Width = w; d.Height = h; d.MipLevels = 1; d.ArraySize = 1;
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM; d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sd{}; sd.pSysMem = px; sd.SysMemPitch = w * 4;
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(g_pd3dDevice->CreateTexture2D(&d, &sd, &tex))) return nullptr;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = d.Format; sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; sv.Texture2D.MipLevels = 1;
    ID3D11ShaderResourceView* srv = nullptr;
    g_pd3dDevice->CreateShaderResourceView(tex, &sv, &srv);
    tex->Release();
    return srv;
}

static ID3D11ShaderResourceView* TextureFromHICON(HICON hIcon);

// Textures may still be referenced by the frame being drawn, so they're released after Present()
static std::vector<ID3D11ShaderResourceView*> g_texTrash;
static void TrashTexture(ID3D11ShaderResourceView* t) { if (t) g_texTrash.push_back(t); }
static void EmptyTextureTrash() { for (auto* t : g_texTrash) t->Release(); g_texTrash.clear(); }
static ID3D11ShaderResourceView* g_appLogo = nullptr;
static bool g_appLogoTried = false;

static ID3D11ShaderResourceView* LoadExeIcon(const std::wstring& path) {
    HICON hIcon = nullptr;
    UINT got = PrivateExtractIconsW(path.c_str(), 0, 128, 128, &hIcon, nullptr, 1, 0);
    if (got == 0 || got == 0xFFFFFFFF || !hIcon) {
        hIcon = nullptr;
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(path.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON)) hIcon = sfi.hIcon;
    }
    if (!hIcon) return nullptr;
    ID3D11ShaderResourceView* srv = TextureFromHICON(hIcon);
    DestroyIcon(hIcon);
    return srv;
}

static ID3D11ShaderResourceView* TextureFromHICON(HICON hIcon) {
    if (!hIcon) return nullptr;
    ICONINFO ii{};
    ID3D11ShaderResourceView* srv = nullptr;
    if (GetIconInfo(hIcon, &ii)) {
        if (ii.hbmColor) {
            BITMAP bm{}; GetObject(ii.hbmColor, sizeof(bm), &bm);
            int w = bm.bmWidth, h = bm.bmHeight;
            std::vector<uint32_t> px((size_t)w * h), mask((size_t)w * h);
            BITMAPINFO bi{}; bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h; bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
            HDC dc = GetDC(nullptr);
            GetDIBits(dc, ii.hbmColor, 0, h, px.data(), &bi, DIB_RGB_COLORS);
            bool hasAlpha = false;
            for (auto p : px) if (p >> 24) { hasAlpha = true; break; }
            if (!hasAlpha && ii.hbmMask) {
                GetDIBits(dc, ii.hbmMask, 0, h, mask.data(), &bi, DIB_RGB_COLORS);
                for (size_t i = 0; i < px.size(); i++) px[i] = (px[i] & 0x00FFFFFF) | ((mask[i] & 0x00FFFFFF) ? 0 : 0xFF000000u);
            }
            ReleaseDC(nullptr, dc);
            srv = TextureFromBGRA(px.data(), w, h);
            DeleteObject(ii.hbmColor);
        }
        if (ii.hbmMask) DeleteObject(ii.hbmMask);
    }
    return srv;
}

static void ReleaseIcon(Game& g) {
    if (g.icon) { TrashTexture(g.icon); g.icon = nullptr; }
    g.iconTried = false;
    if (g.coverTex) { TrashTexture(g.coverTex); g.coverTex = nullptr; }      // cover art reloads from disk too
    if (g.bannerTex) { TrashTexture(g.bannerTex); g.bannerTex = nullptr; }
    g.artTried = false;
}

// ----------------------------------------------------------------- OBS
// ------------------------------------------------- cloud folder (Google Drive)
// Finished recordings are moved from the game's local recordings folder into
// <cloud base>\<game folder name>. Drive for desktop (in "Stream files" mode) then
// uploads them and frees the local space. Moves run on their own thread so a
// multi-GB copy never blocks OBS or the UI.
static std::wstring DetectGoogleDrive() {
    static const wchar_t* names[] = { L"My Drive", L"Meine Ablage", L"Mon Drive", L"Mi unidad", L"Il mio Drive" };
    DWORD mask = GetLogicalDrives();
    for (int i = 2; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        wchar_t root[] = { wchar_t(L'A' + i), L':', L'\\', 0 };
        UINT t = GetDriveTypeW(root);
        if (t != DRIVE_FIXED && t != DRIVE_REMOTE && t != DRIVE_REMOVABLE) continue;
        for (auto* n : names) {
            std::wstring d = std::wstring(root) + n;
            DWORD a = GetFileAttributesW(d.c_str());
            if (a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) return d + L"\\ANTI OCD";
        }
    }
    return L"";
}

static std::wstring DetectGoogleDriveCached() {
    static std::wstring cached; static ULONGLONG at = 0;
    ULONGLONG now = GetTickCount64();
    if (at == 0 || now - at > 10000) { cached = DetectGoogleDrive(); at = now; }
    return cached;
}

static std::wstring CloudBase() {           // "" when nothing is configured or detected
    if (!S.cloudDir.empty()) return ExpandEnv(U2W(S.cloudDir));
    return DetectGoogleDriveCached();
}

static std::wstring GdFolderPath();   // gdrive.inc
// Cloud folder for one game: <base>\<name of the game's local recordings folder>
static std::wstring CloudDirFor(const Game& g) {
    std::wstring base = CloudBase();
    if (S.cloudUpload) base = L"gdrive:\\" + GdFolderPath();   // see gdrive.inc
    if (base.empty() || g.recordingsDir.empty()) return L"";
    fs::path local = fs::path(ExpandEnv(U2W(g.recordingsDir)));
    std::wstring leaf = local.filename().wstring();
    if (leaf.empty()) leaf = local.parent_path().filename().wstring();
    if (leaf.empty()) leaf = U2W(SanitizeFileName(g.name));
    return (fs::path(base) / leaf).wstring();
}

static std::atomic<bool> g_gdNeedSignIn{false}, g_gdWantSignIn{false};   // gdrive.inc
static bool g_gdResumeAfterSignIn = false; static std::string g_gdResumeGame;   // after the sign-in, upload these
static bool IsGdPath(const std::wstring& p); static bool GdSignedIn(); static std::wstring GdFolderPath(); static void GdStartSignIn(); static void GdTick();
struct CloudMove;
static bool GdUploadMove(const CloudMove& m, std::string& err);
struct CloudMove { std::wstring src, dstDir; std::string gameName; int waitSecs; bool quiet;
                   std::string gameId; std::wstring partBase; int lastPart = 0; int64_t date = 0; };   // partBase: give it the next "Part N" name in Drive
static int PartNumberOf(const std::wstring& stem, const std::wstring& gameBase);
static fs::path DateName(const fs::path& file, const std::wstring& base, int64_t when, const std::vector<std::wstring>& dirs, const std::set<std::wstring>* alsoTaken = nullptr);
static bool ListVideos(const std::wstring& dir, std::vector<fs::path>& out);
static void ReportCloudName(const std::string& gameId, const std::string& key, int64_t date, int part);
static std::mutex             g_cloudMx;
static std::condition_variable g_cloudCv;
static std::deque<CloudMove>  g_cloudJobs;
static bool                   g_cloudThreadUp = false;
static std::atomic<bool>      g_localVidsDirty{true};    // recount the videos still on this PC   // exactly ONE mover: copies to Drive one after another
static int                    g_cloudBusy = 0, g_cloudDone = 0, g_cloudFailed = 0;
static std::string            g_cloudStatus;
static std::wstring           g_cloudCurrent;            // the video being moved (under g_cloudMx)
static std::atomic<int>       g_cloudPct{-1};            // the video on its way: 0-100 (-1 = none)
static std::atomic<bool>      g_cloudCancel{false};      // "Stop" was pressed
static std::atomic<bool>      g_gdPauseInGame{true}, g_gameRunning{false};
struct CopyProg { std::string name; uint64_t t0; };
static DWORD CALLBACK CloudCopyProgress(LARGE_INTEGER total, LARGE_INTEGER done, LARGE_INTEGER, LARGE_INTEGER, DWORD, DWORD, HANDLE, HANDLE, LPVOID ctx) {
    int pct = total.QuadPart ? (int)(done.QuadPart * 100 / total.QuadPart) : 100;
    if (pct != g_cloudPct) {
        g_cloudPct = pct;
        std::lock_guard<std::mutex> lk(g_cloudMx);
        g_cloudStatus = "Moving " + ((CopyProg*)ctx)->name + " - " + std::to_string(pct) + "%" + (g_cloudJobs.empty() ? "" : "  (" + std::to_string(g_cloudJobs.size()) + " more waiting)");
    }
    return g_cloudCancel ? PROGRESS_CANCEL : PROGRESS_CONTINUE;
}

static bool FileUnlocked(const std::wstring& p) {   // nobody (OBS) still has it open
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

static bool DoCloudMove(const CloudMove& m, std::string& err) {
    std::error_code ec;
    if (!fs::exists(m.src, ec)) { err = "file is gone"; return false; }
    for (int i = 0; !FileUnlocked(m.src); i++) {
        if (i >= m.waitSecs * 2) { err = "file is still in use"; return false; }
        Sleep(500);
    }
    if (IsGdPath(m.dstDir)) return GdUploadMove(m, err);   // "Upload straight to Google Drive"
    fs::create_directories(m.dstDir, ec);
    if (!fs::is_directory(m.dstDir, ec)) { err = "can't reach " + W2U(m.dstDir) + " (is Google Drive running?)"; return false; }
    fs::path src(m.src);
    fs::path dst = fs::path(m.dstDir) / src.filename();
    uint64_t srcSize = fs::file_size(src, ec);
    {   // the very same video already in Drive (an earlier move copied it but couldn't delete it here)?
        std::error_code e2;
        if (fs::exists(dst, e2) && fs::file_size(dst, e2) == srcSize && !e2) {
            if (!DeleteFileW(src.c_str())) err = "already in Drive, but the copy on this PC couldn't be deleted";
            return true;
        }
    }
    if (!m.partBase.empty()) {
        // a leftover named the old way ("Game - Part 2"): it gets its date name in Drive instead
        dst = fs::path(m.dstDir) / DateName(src, m.partBase, m.date, {m.dstDir}).filename();
        ReportCloudName(m.gameId, W2U(LowerW(dst.filename().wstring())), m.date, 0);
    }
    for (int n = 2; fs::exists(dst, ec) && n < 1000; n++)      // never overwrite something already in the cloud
        dst = fs::path(m.dstDir) / (src.stem().wstring() + L" (" + std::to_wstring(n) + L")" + src.extension().wstring());
    // Copy to a temporary name first, so a half-copied file never looks like a finished video
    fs::path part = dst; part += L".part";
    CopyProg cp{W2U(src.filename().wstring()), GetTickCount64()};
    if (!CopyFileExW(src.c_str(), part.c_str(), CloudCopyProgress, &cp, nullptr, 0)) {
        DWORD ce = GetLastError();
        DeleteFileW(part.c_str());
        err = g_cloudCancel ? "stopped" : "copy failed (error " + std::to_string(ce) + ")"; return false;
    }
    uint64_t a = srcSize, b = fs::file_size(part, ec);
    if (ec || a != b) { DeleteFileW(part.c_str()); err = "copy was incomplete"; return false; }
    if (!MoveFileExW(part.c_str(), dst.c_str(), 0)) { DeleteFileW(part.c_str()); err = "couldn't finish the copy"; return false; }
    if (!DeleteFileW(src.c_str())) { err = "copied, but the local file couldn't be deleted"; return true; }
    return true;
}

static void CloudWorker() {
    for (;;) {
        CloudMove m;
        {
            std::unique_lock<std::mutex> lk(g_cloudMx);
            g_cloudCv.wait(lk, [] { return !g_cloudJobs.empty(); });
            m = g_cloudJobs.front(); g_cloudJobs.pop_front();
            g_cloudCurrent = m.src;
            g_cloudBusy = 1; g_cloudPct = 0;
            g_cloudStatus = "Moving " + W2U(fs::path(m.src).filename().wstring()) + "  (" + std::to_string(g_cloudJobs.size()) + " more waiting)";
        }
        std::string err;
        bool ok = DoCloudMove(m, err);
        g_cloudPct = -1;
        if (!ok && g_cloudCancel) {                       // "Stop": the rest stays on this PC, nothing is lost
            { std::lock_guard<std::mutex> lk(g_cloudMx); g_cloudJobs.clear(); g_cloudBusy = 0; g_cloudCancel = false; g_cloudStatus = "Stopped - the videos left stay on this PC"; }
            PushToast(IsGdPath(m.dstDir) ? "Upload stopped. Next time it goes on from where it was." : "Stopped. The videos left stay on this PC.", 0);
            continue;
        }
        {
            std::lock_guard<std::mutex> lk(g_cloudMx);
            if (g_cloudCancel) { g_cloudJobs.clear(); g_cloudCancel = false; }
            g_cloudBusy = 0;
            if (ok) g_cloudDone++; else g_cloudFailed++;
            if (g_cloudJobs.empty())
                g_cloudStatus = "Done - " + std::to_string(g_cloudDone) + (IsGdPath(m.dstDir) ? " uploaded" : " moved") + (g_cloudFailed ? ", " + std::to_string(g_cloudFailed) + " failed" : std::string());
        }
        std::string fn = W2U(fs::path(m.src).filename().wstring());
        bool up = IsGdPath(m.dstDir);
        if (!ok && up && g_gdNeedSignIn) {                // the Google sign-in ran out: stop here, sign in, then carry on
            size_t left;
            { std::lock_guard<std::mutex> lk(g_cloudMx); left = g_cloudJobs.size(); g_cloudJobs.clear(); g_cloudFailed--; g_cloudStatus = "Waiting for the Google sign-in"; }
            (void)left;
            g_gdWantSignIn = true;
            continue;
        }
        if (!ok) PushToast((up ? "Couldn't upload " : "Couldn't move ") + fn + " to Google Drive: " + err +
                           (up ? ". It stays on this PC - press the button again to retry." : ". It stays on this PC and is tried again in a few minutes."), 2);
        else if (!err.empty()) PushToast(fn + " is in Google Drive - " + err, 0);
        else if (!m.quiet) PushToast(m.gameName + (up ? " recording uploaded to Google Drive" : " recording moved to Google Drive"), 1);
    }
}

static void EnqueueCloudMove(const std::wstring& src, const std::wstring& dstDir, const std::string& gameName, int waitSecs, bool quiet,
                             const std::string& gameId = "", const std::wstring& partBase = L"", int lastPart = 0, int64_t date = 0) {
    std::lock_guard<std::mutex> lk(g_cloudMx);
    for (auto& j : g_cloudJobs) if (_wcsicmp(j.src.c_str(), src.c_str()) == 0) return;   // already queued
    // (v27 and older started a new mover for every file - 5 videos were copied into Drive at once)
    if (!g_cloudThreadUp) { g_cloudThreadUp = true; std::thread(CloudWorker).detach(); }
    CloudMove m; m.src = src; m.dstDir = dstDir; m.gameName = gameName; m.waitSecs = waitSecs; m.quiet = quiet;
    m.gameId = gameId; m.partBase = partBase; m.lastPart = lastPart; m.date = date;
    g_cloudJobs.push_back(m);
    g_cloudCv.notify_one();
}
static bool CloudIdle() { std::lock_guard<std::mutex> lk(g_cloudMx); return !g_cloudBusy && g_cloudJobs.empty(); }

static bool IsMediaFile(const fs::path& p) {
    static const wchar_t* exts[] = { L".mp4", L".mkv", L".mov", L".avi", L".webm", L".flv", L".wmv", L".m4v", L".ts" };
    std::wstring ext = LowerW(p.extension().wstring());
    for (auto* e : exts) if (ext == e) return true;
    return false;
}

enum ObsJobType { OBSJ_START, OBSJ_PAUSE, OBSJ_RESUME, OBSJ_STOP, OBSJ_TEST, OBSJ_ENSURE };
struct ObsJob {
    ObsJobType type;
    std::string gameId, gameName, dir;
    std::wstring host; int port; std::string pass; bool autoLaunch; std::wstring obsPath;
    std::wstring cloudDir;   // move the finished file here (empty = keep it local)
    std::wstring cloudLeaf, cloudCfg;   // to find Drive later if it isn't there yet
    bool rename = false; int64_t sessionSecs = 0; int lastPart = 0;
    std::map<std::string, int64_t> videoDates;
    std::wstring exeName; bool gameAudio = false, muteOthers = false;
};
static std::mutex              g_obsMx;
static std::condition_variable g_obsCv;
static std::deque<ObsJob>      g_obsJobs;
static std::thread             g_obsThread;
static bool                    g_obsQuit = false;
static int                     g_obsBusy = 0;
static std::string             g_obsStatus = "Not tested yet";
static std::string             g_obsRecordingId;     // game OBS is recording for us right now
static std::string             g_obsBusyGame;        // game whose job the worker is running right now
static std::string             g_obsProblem;         // why OBS isn't recording (empty = fine)
static bool                    g_obsBlack = false;   // recording, but the picture has been black for a minute

static std::wstring FindObsExe(const std::string& configured) {
    std::error_code ec;
    if (!configured.empty()) return ExpandEnv(U2W(configured));
    wchar_t buf[MAX_PATH * 2]; DWORD sz = sizeof(buf);
    std::vector<std::wstring> dirs;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OBS Studio", nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6464KEY, nullptr, buf, &sz) == ERROR_SUCCESS) dirs.push_back(buf);
    sz = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\OBS Studio", nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, nullptr, buf, &sz) == ERROR_SUCCESS) dirs.push_back(buf);
    dirs.push_back(ExpandEnv(L"%ProgramFiles%\\obs-studio"));
    dirs.push_back(L"C:\\Program Files\\obs-studio");
    for (auto& d : dirs) {
        fs::path p = fs::path(d) / L"bin" / L"64bit" / L"obs64.exe";
        if (fs::exists(p, ec)) return p.wstring();
    }
    return L"";
}

static bool IsProcessRunning(const wchar_t* exeName) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) do { if (_wcsicmp(pe.szExeFile, exeName) == 0) { found = true; break; } } while (Process32NextW(snap, &pe));
    CloseHandle(snap);
    return found;
}

static bool LaunchObs(const std::wstring& exe) {
    if (exe.empty()) return false;
    std::wstring cmd = L"\"" + exe + L"\" --minimize-to-tray --disable-shutdown-check";
    std::wstring dir = fs::path(exe).parent_path().wstring();   // OBS must start in its own bin folder
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) return false;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return true;
}

static void SetObsStatus(const std::string& st) { std::lock_guard<std::mutex> lk(g_obsMx); g_obsStatus = st; }

// OBS runs on this PC, so 127.0.0.1 always reaches it. The address from OBS's "Show Connect Info"
// is the PC's network address, which the router can change at any time (it did: .26 -> .32,
// and every recording after that failed) - so it's only tried second.
static bool ObsTryConnect(const ObsJob& j, ObsWs& ws) {
    if (ws.Connect(L"127.0.0.1", j.port, j.pass, 2500)) return true;
    std::string err = ws.error;
    if (!j.host.empty() && j.host != L"127.0.0.1" && j.host != L"localhost" && ws.Connect(j.host, j.port, j.pass, 2500)) return true;
    if (err.find("password") != std::string::npos) ws.error = err;    // the more useful message
    return false;
}

// Right after OBS starts, its WebSocket answers before OBS has finished loading and refuses
// requests with "not ready" (code 207). Wait for it instead of giving up.
static bool ObsWaitReady(ObsWs& ws, int maxSecs) {
    for (int i = 0; i < maxSecs * 2; i++) {
        auto r = ws.Request("GetRecordStatus");
        if (r.ok) return true;
        if (r.code != 207 && r.comment.find("ready") == std::string::npos && i > 4) { ws.error = "OBS error: " + r.comment; return false; }
        Sleep(500);
    }
    ws.error = "OBS didn't finish starting";
    return false;
}

static bool ObsConnectJob(const ObsJob& j, ObsWs& ws, bool allowLaunch) {
    bool ok = ObsTryConnect(j, ws);
    if (!ok && allowLaunch && j.autoLaunch && !IsProcessRunning(L"obs64.exe")) {
        std::wstring exe = FindObsExe(W2U(j.obsPath));
        if (!LaunchObs(exe)) { ws.error = "OBS isn't running and couldn't be started (set its path in Settings > Recording)"; return false; }
        PushToast("Starting OBS...", 0);
        for (int i = 0; i < 60 && !ok; i++) {   // OBS needs a few seconds to boot
            Sleep(1000);
            ok = ObsTryConnect(j, ws);
        }
    }
    if (!ok) {
        if (ws.error.empty()) ws.error = "OBS isn't reachable";
        if (IsProcessRunning(L"obs64.exe") && ws.error.find("password") == std::string::npos)
            ws.error = "OBS is open but its WebSocket server isn't reachable (OBS: Tools > WebSocket Server Settings > Enable)";
        return false;
    }
    return ObsWaitReady(ws, 45);
}

static bool SamePath(const std::string& a, const std::string& b) {
    return NormPath(a) == NormPath(b);
}

// ------------------------------------------------ OBS audio: game-only capture
// Before recording: point "Application Audio Capture" at the game's exe (create one in the
// current scene if there is none) and mute every other audio source. After: put it all back.
struct AudioState {
    std::string appInput;              // the Application Audio Capture we changed
    nlohmann::json appOrig;            // its settings before (window / priority)
    bool appWasMuted = false, created = false;
    std::vector<std::string> mutedByUs;
    std::vector<std::string> unmutedByUs;  // Desktop Audio we switched on for the recording
};

static std::string ObsEncode(const std::string& in) {   // OBS window strings use ':' as separator
    std::string o;
    for (char c : in) { if (c == '#') o += "#22"; else if (c == ':') o += "#3A"; else o += c; }
    return o;
}

// "<title>:<class>:<exe>" for the game's main window, or "::<exe>" if it has no window yet
static std::string GameWindowString(const std::wstring& exeName) {
    struct Ctx { std::wstring exe; HWND hwnd = nullptr; } ctx{LowerW(exeName)};
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = (Ctx*)lp;
        if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER) || GetWindowTextLengthW(h) == 0) return TRUE;
        DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
        HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!ph) return TRUE;
        wchar_t buf[MAX_PATH * 4]; DWORD sz = MAX_PATH * 4;
        bool match = QueryFullProcessImageNameW(ph, 0, buf, &sz) && LowerW(fs::path(buf).filename().wstring()) == c->exe;
        CloseHandle(ph);
        if (match) { c->hwnd = h; return FALSE; }
        return TRUE;
    }, (LPARAM)&ctx);
    std::string title, cls;
    if (ctx.hwnd) {
        wchar_t t[512] = {}, k[256] = {};
        GetWindowTextW(ctx.hwnd, t, 512); GetClassNameW(ctx.hwnd, k, 256);
        title = W2U(t); cls = W2U(k);
    }
    return ObsEncode(title) + ":" + ObsEncode(cls) + ":" + ObsEncode(W2U(exeName));
}

static void ObsSetupAudio(ObsWs& ws, const std::wstring& exeName, bool gameAudio, bool muteOthers, AudioState& as) {
    if (exeName.empty() || (!gameAudio && !muteOthers)) return;
    auto list = ws.Request("GetInputList");
    if (!list.ok) return;
    std::vector<std::pair<std::string, std::string>> inputs;   // name, kind
    for (auto& in : list.data.value("inputs", nlohmann::json::array()))
        inputs.push_back({in.value("inputName", std::string()), in.value("inputKind", std::string())});
    const std::string appKind = "wasapi_process_output_capture";
    if (gameAudio) {
        nlohmann::json settings = {{"window", GameWindowString(exeName)}, {"priority", 2}};   // 2 = match by exe
        for (auto& [name, kind] : inputs) if (kind == appKind) { as.appInput = name; break; }
        if (!as.appInput.empty()) {
            auto cur = ws.Request("GetInputSettings", {{"inputName", as.appInput}});
            if (cur.ok) {
                auto& is = cur.data["inputSettings"];
                as.appOrig = {{"window", is.value("window", std::string())}, {"priority", is.value("priority", 2)}};
            }
            auto m = ws.Request("GetInputMute", {{"inputName", as.appInput}});
            as.appWasMuted = m.ok && m.data.value("inputMuted", false);
            if (!ws.Request("SetInputSettings", {{"inputName", as.appInput}, {"inputSettings", settings}, {"overlay", true}}).ok) as.appInput.clear();
            else if (as.appWasMuted) ws.Request("SetInputMute", {{"inputName", as.appInput}, {"inputMuted", false}});
        } else {
            auto sc = ws.Request("GetCurrentProgramScene");
            std::string scene = sc.data.value("currentProgramSceneName", sc.data.value("sceneName", std::string()));
            if (!scene.empty() && ws.Request("CreateInput", {{"sceneName", scene}, {"inputName", "ANTI OCD Game Audio"},
                    {"inputKind", appKind}, {"inputSettings", settings}, {"sceneItemEnabled", true}}).ok) {
                as.appInput = "ANTI OCD Game Audio"; as.created = true;
            }
        }
    }
    if (muteOthers) {
        for (auto& [name, kind] : inputs) {
            if (name == as.appInput) continue;
            if (gameAudio && as.appInput.empty() && kind == appKind) continue;   // couldn't set up game audio: leave app captures alone
            auto m = ws.Request("GetInputMute", {{"inputName", name}});
            if (!m.ok || m.data.value("inputMuted", false)) continue;            // no audio, or already muted
            if (ws.Request("SetInputMute", {{"inputName", name}, {"inputMuted", true}}).ok) as.mutedByUs.push_back(name);
        }
    }
}

static void ObsRestoreAudio(ObsWs& ws, const AudioState& as) {
    for (auto& name : as.mutedByUs) ws.Request("SetInputMute", {{"inputName", name}, {"inputMuted", false}});
    for (auto& name : as.unmutedByUs) ws.Request("SetInputMute", {{"inputName", name}, {"inputMuted", true}});
    if (as.appInput.empty()) return;
    if (as.created) { ws.Request("RemoveInput", {{"inputName", as.appInput}}); return; }
    if (!as.appOrig.is_null()) ws.Request("SetInputSettings", {{"inputName", as.appInput}, {"inputSettings", as.appOrig}, {"overlay", true}});
    if (as.appWasMuted) ws.Request("SetInputMute", {{"inputName", as.appInput}, {"inputMuted", true}});
}

// ------------------------------------------------ OBS: whole screen + all sound
// Record everything you hear: Desktop Audio on. Application Audio Captures are muted while
// recording (they would play the game's sound a second time on top of Desktop Audio).
static void ObsSetupAllAudio(ObsWs& ws, AudioState& as) {
    auto list = ws.Request("GetInputList");
    if (!list.ok) return;
    for (auto& in : list.data.value("inputs", nlohmann::json::array())) {
        std::string name = in.value("inputName", std::string()), kind = in.value("inputKind", std::string());
        bool desktop = kind == "wasapi_output_capture", app = kind == "wasapi_process_output_capture";
        if (!desktop && !app) continue;
        auto m = ws.Request("GetInputMute", {{"inputName", name}});
        if (!m.ok) continue;
        bool muted = m.data.value("inputMuted", false);
        if (desktop && muted && ws.Request("SetInputMute", {{"inputName", name}, {"inputMuted", false}}).ok) as.unmutedByUs.push_back(name);
        if (app && !muted && ws.Request("SetInputMute", {{"inputName", name}, {"inputMuted", true}}).ok) as.mutedByUs.push_back(name);
    }
}

// Display Capture remembers ONE monitor. Plug in a different monitor and it captures nothing
// (OBS log: "display: (0x0)") - every video is black. Before each recording: make sure the scene
// has a Display Capture, that it shows a monitor that's actually connected (the primary one if
// not), that it's visible, and that it fills the whole video.
static std::string ObsEnsureScreen(ObsWs& ws) {
    std::string note;
    auto sc = ws.Request("GetCurrentProgramScene");
    std::string scene = sc.data.value("currentProgramSceneName", sc.data.value("sceneName", std::string()));
    if (scene.empty()) return note;
    auto items = ws.Request("GetSceneItemList", {{"sceneName", scene}});
    std::string input; int itemId = -1;
    for (auto& it : items.data.value("sceneItems", nlohmann::json::array())) {
        if (it.value("inputKind", std::string()) != "monitor_capture") continue;
        input = it.value("sourceName", std::string()); itemId = it.value("sceneItemId", -1);
        break;
    }
    if (input.empty()) {
        auto c = ws.Request("CreateInput", {{"sceneName", scene}, {"inputName", "ANTI OCD Screen"}, {"inputKind", "monitor_capture"},
                                             {"inputSettings", nlohmann::json::object()}, {"sceneItemEnabled", true}});
        if (!c.ok) return note;
        input = "ANTI OCD Screen"; itemId = c.data.value("sceneItemId", -1);
        note = "Added a Display Capture to your OBS scene";
    }
    // Which monitors exist right now, and is the captured one among them?
    auto props = ws.Request("GetInputPropertiesListPropertyItems", {{"inputName", input}, {"propertyName", "monitor_id"}});
    auto cur = ws.Request("GetInputSettings", {{"inputName", input}});
    std::string curId = cur.data.contains("inputSettings") ? cur.data["inputSettings"].value("monitor_id", std::string()) : std::string();
    std::string pickId, pickName; bool present = false;
    for (auto& pi : props.data.value("propertyItems", nlohmann::json::array())) {
        if (!pi.value("itemEnabled", true)) continue;
        std::string v = pi["itemValue"].is_string() ? pi["itemValue"].get<std::string>() : pi["itemValue"].dump();
        std::string n = pi.value("itemName", std::string());
        if (v.empty() || v == "DUMMY") continue;
        if (v == curId) present = true;
        if (pickId.empty() || n.find("Primary") != std::string::npos) { pickId = v; pickName = n; }
    }
    if (!present && !pickId.empty()) {
        ws.Request("SetInputSettings", {{"inputName", input}, {"inputSettings", {{"monitor_id", pickId}}}, {"overlay", true}});
        note = "OBS was capturing a monitor that isn't connected - switched it to " + pickName;
    }
    if (itemId >= 0) {
        ws.Request("SetSceneItemEnabled", {{"sceneName", scene}, {"sceneItemId", itemId}, {"sceneItemEnabled", true}});
        auto vs = ws.Request("GetVideoSettings");
        int bw = vs.data.value("baseWidth", 0), bh = vs.data.value("baseHeight", 0);
        if (bw > 0 && bh > 0)        // fit the whole screen into the video, whatever the monitor's size
            ws.Request("SetSceneItemTransform", {{"sceneName", scene}, {"sceneItemId", itemId}, {"sceneItemTransform", {
                {"positionX", 0}, {"positionY", 0}, {"alignment", 5}, {"rotation", 0},
                {"boundsType", "OBS_BOUNDS_SCALE_INNER"}, {"boundsWidth", bw}, {"boundsHeight", bh}, {"boundsAlignment", 0},
                {"cropLeft", 0}, {"cropRight", 0}, {"cropTop", 0}, {"cropBottom", 0}}}});
    }
    return note;
}

// Is what OBS records right now black? Takes a tiny screenshot of the scene (32 px wide BMP).
// Returns 1 = black, 0 = picture, -1 = couldn't tell.
static int ObsSceneIsBlack(ObsWs& ws) {
    auto sc = ws.Request("GetCurrentProgramScene");
    std::string scene = sc.data.value("currentProgramSceneName", sc.data.value("sceneName", std::string()));
    if (scene.empty()) return -1;
    auto shot = ws.Request("GetSourceScreenshot", {{"sourceName", scene}, {"imageFormat", "bmp"}, {"imageWidth", 32}});
    if (!shot.ok) return -1;
    std::string d = shot.data.value("imageData", std::string());
    size_t comma = d.find(',');
    if (comma != std::string::npos) d = d.substr(comma + 1);
    DWORD n = 0;
    if (!CryptStringToBinaryA(d.c_str(), (DWORD)d.size(), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr) || n < 54) return -1;
    std::vector<BYTE> b(n);
    if (!CryptStringToBinaryA(d.c_str(), (DWORD)d.size(), CRYPT_STRING_BASE64, b.data(), &n, nullptr, nullptr)) return -1;
    if (b[0] != 'B' || b[1] != 'M') return -1;
    uint32_t off = *(uint32_t*)&b[10];
    int bpp = *(uint16_t*)&b[28];
    if ((bpp != 24 && bpp != 32) || off >= n) return -1;
    int step = bpp / 8, bright = 0;
    for (size_t i = off; i + 2 < n; i += step) { int m = std::max({(int)b[i], (int)b[i + 1], (int)b[i + 2]}); if (m > 24) bright++; }
    return bright < 3 ? 1 : 0;
}

static std::string FileDuration(int64_t s) {   // for file names: "45s", "12m", "1h 12m"
    if (s < 60) return Fmt("%llds", (long long)std::max<int64_t>(s, 0));
    int64_t h = s / 3600, m = (s % 3600) / 60;
    if (h == 0) return Fmt("%lldm", (long long)m);
    return Fmt("%lldh %lldm", (long long)h, (long long)m);
}

// ------------------------------------------------ recording names: "<Game> - Part <N>"
// Numbering runs across ALL of a game's videos: its local recordings folder and its Google Drive
// folder. The next part is one past the highest "Part N" there - or, for older videos that aren't
// numbered yet, one past how many videos there are (4 old videos -> the next one is Part 5).
static int64_t FileWriteUnix(const fs::path& p) {
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) return 0;
    ULARGE_INTEGER u; u.LowPart = fa.ftLastWriteTime.dwLowDateTime; u.HighPart = fa.ftLastWriteTime.dwHighDateTime;
    return (int64_t)(u.QuadPart / 10000000ULL) - 11644473600LL;
}

// The date written in a file name ("... 2026-12-03 22-14" or OBS's "2026-12-03 22-14-05"), else 0.
static int64_t DateInName(const std::wstring& st) {
    auto dig = [&](size_t i) { return i < st.size() && st[i] >= L'0' && st[i] <= L'9'; };
    for (size_t i = 0; i + 16 <= st.size(); i++) {
        if (!(dig(i) && dig(i+1) && dig(i+2) && dig(i+3) && st[i+4] == L'-' && dig(i+5) && dig(i+6) && st[i+7] == L'-' &&
              dig(i+8) && dig(i+9) && (st[i+10] == L' ' || st[i+10] == L'_') && dig(i+11) && dig(i+12) &&
              (st[i+13] == L'-' || st[i+13] == L'.') && dig(i+14) && dig(i+15))) continue;
        std::tm tm{};
        tm.tm_year = _wtoi(st.substr(i, 4).c_str()) - 1900; tm.tm_mon = _wtoi(st.substr(i + 5, 2).c_str()) - 1;
        tm.tm_mday = _wtoi(st.substr(i + 8, 2).c_str()); tm.tm_hour = _wtoi(st.substr(i + 11, 2).c_str());
        tm.tm_min = _wtoi(st.substr(i + 14, 2).c_str());
        if (i + 18 < st.size() + 0 && st[i + 16] == L'-' && dig(i + 17) && dig(i + 18)) tm.tm_sec = _wtoi(st.substr(i + 17, 2).c_str());
        tm.tm_isdst = -1;
        time_t t = mktime(&tm);
        if (t > 0 && tm.tm_year > 100) return (int64_t)t;
    }
    return 0;
}

// "<Game> - 2026-12-03 22-14.mp4" - a name no other video has, in any of the folders given
// (seconds are added if two recordings started in the same minute, then " (2)", " (3)"...).
static fs::path DateName(const fs::path& file, const std::wstring& base, int64_t when, const std::vector<std::wstring>& dirs,
                         const std::set<std::wstring>* alsoTaken) {
    time_t t = (time_t)(when > 0 ? when : NowUnix());
    std::tm tm{}; localtime_s(&tm, &t);
    wchar_t m[32], sec[32];
    wcsftime(m, 32, L"%Y-%m-%d %H-%M", &tm);
    wcsftime(sec, 32, L"%Y-%m-%d %H-%M-%S", &tm);
    std::wstring ext = file.extension().wstring();
    auto taken = [&](const std::wstring& name) {
        if (_wcsicmp(name.c_str(), file.filename().c_str()) == 0) return false;      // that's this file's own name already
        if (alsoTaken && alsoTaken->count(LowerW(name))) return true;
        std::error_code ec;
        for (auto& d : dirs) if (!d.empty() && fs::exists(fs::path(d) / name, ec)) return true;
        return false;
    };
    std::vector<std::wstring> tries = {base + L" - " + m + ext, base + L" - " + sec + ext};
    for (int n = 2; n < 1000; n++) tries.push_back(base + L" - " + sec + L" (" + std::to_wstring(n) + L")" + ext);
    for (auto& name : tries) if (!taken(name)) return file.parent_path() / name;
    return file;
}

static int PartNumberOf(const std::wstring& stem, const std::wstring& gameBase) {   // "Game - Part 12" -> 12, else 0
    std::wstring pre = LowerW(gameBase + L" - Part ");
    std::wstring st = LowerW(stem);
    if (st.rfind(pre, 0) != 0) return 0;
    std::wstring rest = st.substr(pre.size());
    if (rest.empty() || rest.size() > 6) return 0;
    for (wchar_t c : rest) if (c < L'0' || c > L'9') return 0;
    return _wtoi(rest.c_str());
}

// The video files in a folder. Google Drive's G: drive sometimes fails a listing for a moment while
// it's busy - and a silently empty list once made a new recording "Part 2" again. So: retry, and
// report failure instead of pretending the folder is empty.
static bool ListVideos(const std::wstring& dir, std::vector<fs::path>& out) {
    out.clear();
    if (dir.empty() || IsGdPath(dir)) return true;       // uploaded videos aren't a folder on this PC
    for (int attempt = 0; attempt < 5; attempt++) {
        std::error_code ec;
        std::vector<fs::path> v;
        if (!fs::is_directory(fs::path(dir), ec)) { if (!fs::exists(fs::path(dir), ec) && !ec) return true; Sleep(600); continue; }
        fs::directory_iterator it(fs::path(dir), ec), end;
        bool bad = (bool)ec;
        for (; !bad && it != end; it.increment(ec)) {
            if (ec) { bad = true; break; }
            std::error_code e2;
            if (it->is_regular_file(e2) && IsMediaFile(it->path())) v.push_back(it->path());
        }
        if (!bad) { out = v; return true; }
        Sleep(600);
    }
    return false;
}

static int NextPartNumber(const std::wstring& gameBase, const std::vector<std::wstring>& dirs, const std::vector<fs::path>& ignore, int floor = 0) {
    std::set<std::wstring> names;      // by name: a file being copied to Drive briefly exists in both places
    int maxPart = floor;
    for (auto& d : dirs) {
        std::vector<fs::path> vids;
        ListVideos(d, vids);
        for (auto& p : vids) {
            fs::directory_entry e(p);
            bool skip = false;
            for (auto& ig : ignore) if (_wcsicmp(ig.c_str(), e.path().c_str()) == 0) { skip = true; break; }
            if (skip) continue;
            names.insert(LowerW(e.path().filename().wstring()));
            maxPart = std::max(maxPart, PartNumberOf(e.path().stem().wstring(), gameBase));
        }
    }
    return std::max(maxPart, (int)names.size()) + 1;
}

// Part numbers handed out on the OBS thread -> saved into the library on the main thread
static std::mutex g_partMx;
static std::vector<std::pair<std::string, int>> g_partUpdates;   // game id, highest part (negative = set exactly)
struct DateUpdate { std::string gameId, name; int64_t date; };
static std::vector<DateUpdate> g_dateUpdates;                    // a video got a new name: remember its recording date under it
static std::string VideoKey(const fs::path& p) { return W2U(LowerW(p.filename().wstring())); }
static void ReportCloudName(const std::string& gameId, const std::string& key, int64_t date, int part) {
    if (gameId.empty()) return;
    std::lock_guard<std::mutex> lk(g_partMx);
    if (part > 0) g_partUpdates.push_back({gameId, part});
    if (date > 0) g_dateUpdates.push_back({gameId, key, date});
}

static fs::path RenameToPart(const fs::path& p, const std::wstring& gameBase, int part) {
    fs::path dst = p.parent_path() / (gameBase + L" - Part " + std::to_wstring(part) + p.extension().wstring());
    if (_wcsicmp(dst.c_str(), p.c_str()) == 0) return p;
    std::error_code ec;
    if (fs::exists(dst, ec)) return p;
    for (int i = 0; i < 40; i++) {                 // OBS may still be finalising the file
        if (MoveFileExW(p.c_str(), dst.c_str(), 0)) return dst;
        Sleep(500);
    }
    return p;
}

// Names this session's files, oldest first, as the next parts of the game.
// Names this session's files "<Game> - <date> <time>" (when each recording started). Every name is
// different forever, so nothing ever has to be renumbered or renamed again.
static std::vector<fs::path> NameSessionParts(std::vector<fs::path> files, const std::string& gameName, const std::wstring& localDir, const std::wstring& cloudDir, int& lastPart,
                                              std::vector<std::pair<std::string, int64_t>>& dates) {
    (void)lastPart;
    std::stable_sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b) { return FileWriteUnix(a) < FileWriteUnix(b); });
    std::wstring base = U2W(SanitizeFileName(gameName));
    for (auto& f : files) {
        int64_t started = DateInName(f.stem().wstring());               // OBS names files by when they started
        if (!started) started = FileWriteUnix(f);
        fs::path want = DateName(f, base, started, {localDir, cloudDir});
        fs::path named = f;
        if (want != f) for (int i = 0; i < 40; i++) {                   // OBS may still be finalising the file
            if (MoveFileExW(f.c_str(), want.c_str(), 0)) { named = want; break; }
            Sleep(500);
        }
        dates.push_back({VideoKey(named), started});
        f = named;
    }
    return files;
}

static void ShowTrayBalloon(const std::wstring& title, const std::wstring& text);
static void ShowTrayBalloonAsync(const std::string& title, const std::string& text) { ShowTrayBalloon(U2W(title), U2W(text)); }

static void ObsWorker() {
    struct RecState {
        bool weStarted = false, dirSet = false, paused = false; std::string origDir, dir; int64_t startedAt = 0;
        int64_t segStartedAt = 0;
        int blackCount = 0; bool blackWarned = false;   // screenshots that came back black in a row   // start of the current file (a session has several if OBS had to be restarted)
        AudioState audio;
    };
    std::unordered_map<std::string, RecState> recs;
    for (;;) {
        ObsJob j;
        {
            std::unique_lock<std::mutex> lk(g_obsMx);
            g_obsCv.wait(lk, [] { return g_obsQuit || !g_obsJobs.empty(); });
            if (g_obsJobs.empty() && g_obsQuit) return;
            j = g_obsJobs.front(); g_obsJobs.pop_front();
            g_obsBusy++;
            g_obsBusyGame = j.gameId;
        }
        ObsWs ws;
        // Makes sure OBS is recording this game. Used for the first start and by the watchdog
        // (every 10 s while the game runs): if OBS was closed, crashed, restarted, or the
        // recording stopped for any other reason, it's started again - into the same folder.
        auto ensure = [&](bool first) {
            if (!ObsConnectJob(j, ws, true)) {
                std::string why = ws.error;
                { std::lock_guard<std::mutex> lk(g_obsMx); g_obsStatus = why; g_obsProblem = why; if (g_obsRecordingId == j.gameId) g_obsRecordingId.clear(); }
                if (first) PushToast("OBS auto-record: " + why + " - retrying", 2);
                return;
            }
            auto it = recs.find(j.gameId);
            bool ours = it != recs.end() && it->second.weStarted;
            auto st = ws.Request("GetRecordStatus");
            if (st.ok && st.data.value("outputActive", false)) {
                if (ours && st.data.value("outputPaused", false) && !it->second.paused) ws.Request("ResumeRecord");
                if (ours) {                       // is the picture actually there?
                    int black = ObsSceneIsBlack(ws);
                    auto& r = it->second;
                    if (black == 0) { r.blackCount = 0; r.blackWarned = false; std::lock_guard<std::mutex> lk(g_obsMx); g_obsBlack = false; }
                    else if (black == 1) {
                        r.blackCount++;
                        if (r.blackCount == 3) { std::string note = ObsEnsureScreen(ws); if (!note.empty()) PushToast(note, 0); }
                        if (r.blackCount >= 6 && !r.blackWarned) {      // a minute of black
                            r.blackWarned = true;
                            { std::lock_guard<std::mutex> lk(g_obsMx); g_obsBlack = true; }
                            ShowTrayBalloonAsync("ANTI OCD - black screen", "OBS has been recording a black screen for " + j.gameName + " for a minute. Open OBS and check Display Capture.");
                            PushToast("OBS is recording a BLACK screen for " + j.gameName + " - check Display Capture in OBS", 2);
                        }
                    }
                }
                if (!ours && first) PushToast("OBS is already recording - ANTI OCD won't touch it", 0);
                std::lock_guard<std::mutex> lk(g_obsMx);
                g_obsRecordingId = j.gameId; g_obsProblem.clear(); g_obsStatus = "Recording " + j.gameName;
                return;
            }
            // Not recording: start (or start again). Keep what we saved the first time - after an OBS
            // restart its folder and audio still carry our changes, which mustn't become the "original".
            bool have = it != recs.end();          // an earlier attempt already saved OBS's originals
            RecState rs = have ? it->second : RecState();
            rs.dir = j.dir; rs.paused = false;
            std::error_code ec; fs::create_directories(fs::path(U2W(j.dir)), ec);
            if (!have) {
                auto gd = ws.Request("GetRecordDirectory");
                if (gd.ok) rs.origDir = gd.data.value("recordDirectory", std::string());
            }
            rs.dirSet = ws.Request("SetRecordDirectory", {{"recordDirectory", j.dir}}).ok || rs.dirSet;
            std::string screenNote = ObsEnsureScreen(ws);
            if (!screenNote.empty()) PushToast(screenNote, 0);
            AudioState fresh;
            ObsSetupAudio(ws, j.exeName, j.gameAudio, j.muteOthers, fresh);   // game sound only
            if (rs.audio.appInput.empty()) { rs.audio.appInput = fresh.appInput; rs.audio.appOrig = fresh.appOrig; rs.audio.appWasMuted = fresh.appWasMuted; rs.audio.created = fresh.created; }
            for (auto& n : fresh.mutedByUs) if (std::find(rs.audio.mutedByUs.begin(), rs.audio.mutedByUs.end(), n) == rs.audio.mutedByUs.end()) rs.audio.mutedByUs.push_back(n);
            for (auto& n : fresh.unmutedByUs) if (std::find(rs.audio.unmutedByUs.begin(), rs.audio.unmutedByUs.end(), n) == rs.audio.unmutedByUs.end()) rs.audio.unmutedByUs.push_back(n);
            bool active = false;
            std::string err;
            for (int attempt = 0; attempt < 5 && !active; attempt++) {
                auto sr = ws.Request("StartRecord");
                if (!sr.ok) err = sr.comment.empty() ? "code " + std::to_string(sr.code) : sr.comment;
                for (int i = 0; i < 24 && !active; i++) {      // StartRecord returns before the output is actually running
                    auto s2 = ws.Request("GetRecordStatus");
                    active = s2.ok && s2.data.value("outputActive", false);
                    if (!active) Sleep(250);
                }
            }
            if (!active) {
                std::string why = "OBS couldn't start recording: " + (err.empty() ? std::string("unknown error") : err);
                rs.weStarted = false; recs[j.gameId] = rs;   // remember the originals for the retry
                { std::lock_guard<std::mutex> lk(g_obsMx); g_obsStatus = why; g_obsProblem = why; if (g_obsRecordingId == j.gameId) g_obsRecordingId.clear(); }
                if (first) PushToast(why + " - retrying", 2);
                return;
            }
            bool restarted = have;
            if (!ours) rs.startedAt = NowUnix();
            rs.segStartedAt = NowUnix();
            rs.weStarted = true;
            recs[j.gameId] = rs;
            { std::lock_guard<std::mutex> lk(g_obsMx); g_obsRecordingId = j.gameId; g_obsProblem.clear(); g_obsStatus = "Recording " + j.gameName; }
            PushToast(restarted ? "OBS is recording " + j.gameName + " now" : "OBS is recording " + j.gameName, 1);
            if (restarted) ShowTrayBalloonAsync("ANTI OCD", "OBS is recording " + j.gameName + " now.");
            // The game often has no window yet when it's detected - once it does, give OBS the full
            // window details (title/class) as well, which makes the audio match more reliable.
            if (!rs.audio.appInput.empty() && GameWindowString(j.exeName).rfind("::", 0) == 0) {
                for (int i = 0; i < 20; i++) {
                    { std::lock_guard<std::mutex> lk(g_obsMx); if (!g_obsJobs.empty()) break; }   // don't hold up other jobs
                    Sleep(1000);
                    std::string w = GameWindowString(j.exeName);
                    if (w.rfind("::", 0) != 0) {
                        ws.Request("SetInputSettings", {{"inputName", rs.audio.appInput}, {"inputSettings", {{"window", w}, {"priority", 2}}}, {"overlay", true}});
                        break;
                    }
                }
            }
        };
        switch (j.type) {
        case OBSJ_TEST:
            if (ObsConnectJob(j, ws, false)) {
                auto v = ws.Request("GetVersion");
                std::string st = "Connected to OBS " + v.data.value("obsVersion", std::string("?")) + " (WebSocket " + ws.obsVersion + ")";
                SetObsStatus(st); PushToast(st, 1);
            } else { SetObsStatus(ws.error); PushToast("OBS: " + ws.error, 2); }
            break;
        case OBSJ_START:  ensure(true);  break;
        case OBSJ_ENSURE: ensure(false); break;
        case OBSJ_PAUSE:
        case OBSJ_RESUME: {
            auto it = recs.find(j.gameId);
            if (it == recs.end() || !it->second.weStarted) break;
            bool pause = j.type == OBSJ_PAUSE;
            it->second.paused = pause;                     // what we want, even if OBS can't be reached now
            if (!ObsTryConnect(j, ws) || !ObsWaitReady(ws, 10)) break;
            // Check OBS's real state and retry until it matches - a request sent while the
            // recording is still starting up can be refused, which once left a whole session paused.
            for (int i = 0; i < 20; i++) {
                auto st = ws.Request("GetRecordStatus");
                if (!st.ok || !st.data.value("outputActive", false)) break;            // not recording anymore
                if (st.data.value("outputPaused", false) == pause) { it->second.paused = pause; break; }
                ws.Request(pause ? "PauseRecord" : "ResumeRecord");
                Sleep(250);
            }
            break;
        }
        case OBSJ_STOP: {
            auto it = recs.find(j.gameId);
            if (it == recs.end()) break;
            RecState rs = it->second;
            recs.erase(it);
            if (!rs.weStarted) {                 // never got going - still put OBS's folder and audio back
                if (ObsTryConnect(j, ws) && ObsWaitReady(ws, 10)) {
                    if (rs.dirSet && !rs.origDir.empty()) ws.Request("SetRecordDirectory", {{"recordDirectory", rs.origDir}});
                    ObsRestoreAudio(ws, rs.audio);
                }
                { std::lock_guard<std::mutex> lk(g_obsMx); g_obsProblem.clear(); if (g_obsRecordingId == j.gameId) g_obsRecordingId.clear(); }
                break;
            }
            { std::lock_guard<std::mutex> lk(g_obsMx); if (g_obsRecordingId == j.gameId) g_obsRecordingId.clear(); g_obsStatus = "Idle"; }
            { std::lock_guard<std::mutex> lk(g_obsMx); g_obsProblem.clear(); g_obsBlack = false; }
            bool conn = false;
            for (int i = 0; i < 5 && !conn; i++) { conn = ObsTryConnect(j, ws) && ObsWaitReady(ws, 10); if (!conn) Sleep(2000); }
            if (!conn) { PushToast("Couldn't reach OBS to stop the recording - stop it in OBS", 2); break; }
            auto sr = ws.Request("StopRecord");
            std::string outPath = sr.data.value("outputPath", std::string());
            if (rs.dirSet && !rs.origDir.empty()) ws.Request("SetRecordDirectory", {{"recordDirectory", rs.origDir}});
            ObsRestoreAudio(ws, rs.audio);
            ws.Close();
            // Naming / moving the files happens on its own thread, so this queue is free right away for the
            // next "start recording" (v34 and older waited here - up to 3 minutes when Google Drive wasn't
            // running - and a game started in that time wasn't recorded).
            int64_t stopAt = NowUnix();
            std::thread([j, rs, sr, outPath, stopAt]() mutable {
                // Every file of this session: the one OBS just stopped, plus any earlier parts (if OBS was
                // closed, crashed or stopped mid-game, the watchdog started a new file each time).
                std::vector<fs::path> files;
                std::string where;
                if (sr.ok && !outPath.empty()) {
                    fs::path src = fs::path(U2W(outPath));
                    fs::path finalPath = src;
                    if (!SamePath(W2U(src.parent_path().wstring()), rs.dir)) {
                        // Older OBS without SetRecordDirectory: move the finished file into the game's folder
                        fs::path dst = fs::path(U2W(rs.dir)) / src.filename();
                        bool moved = false;
                        for (int i = 0; i < 40 && !moved; i++) {          // OBS may still be finalising the file
                            if (MoveFileExW(src.c_str(), dst.c_str(), MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING)) moved = true;
                            else Sleep(500);
                        }
                        if (moved) finalPath = dst; else PushToast("Recording saved, but couldn't move it: " + outPath, 2);
                    }
                    files.push_back(finalPath);
                }
                {
                    std::error_code ec;
                    for (auto& e : fs::directory_iterator(fs::path(U2W(rs.dir)), ec)) {
                        if (!e.is_regular_file(ec) || !IsMediaFile(e.path())) continue;
                        if (!files.empty() && e.path() == files.front()) continue;
                        if (FileWriteUnix(e.path()) < rs.startedAt - 5) continue;     // from an earlier session
                        if (int64_t st = DateInName(e.path().stem().wstring())) if (st > stopAt + 1) continue;   // the next session's file
                        if (PartNumberOf(e.path().stem().wstring(), U2W(SanitizeFileName(j.gameName))) > 0) continue;   // already named
                        files.push_back(e.path());
                    }
                }
                if (j.rename && !files.empty()) {
                    int lp = j.lastPart;
                    std::vector<std::pair<std::string, int64_t>> dates;
                    files = NameSessionParts(files, j.gameName, U2W(rs.dir), j.cloudDir, lp, dates);
                    std::lock_guard<std::mutex> lk(g_partMx); g_partUpdates.push_back({j.gameId, lp});
                    for (auto& [n, d] : dates) g_dateUpdates.push_back({j.gameId, n, d});
                }
                if (!files.empty()) where = W2U(files.back().filename().wstring());
                if (files.empty()) { PushToast("Recording for " + j.gameName + " was already stopped in OBS", 0); return; }
                // Videos stay on this PC until you press "Move all local videos to Google Drive".
                g_localVidsDirty = true;
                PushToast(files.size() == 1 ? "Recording saved to " + j.gameName + "'s folder: " + where
                                            : "Recording saved to " + j.gameName + "'s folder in " + std::to_string(files.size()) + " parts", 1);
                return;
            }).detach();
            break;
        }
        }
        std::lock_guard<std::mutex> lk(g_obsMx);
        g_obsBusy--;
        g_obsBusyGame.clear();
    }
}

// ---------------------------------------------------------------------------------------------
// Built-in recorder (beta) - used instead of OBS when Settings > Recording > Recorder is "Built-in".
// Same jobs as OBS (start / pause / resume / stop); one recording at a time.
static std::mutex                      g_brMx;
static bool OvlForRecording(rec::OvlShot& o);   // overlay.inc
static std::unique_ptr<rec::Recorder>  g_br;          // the recording running now
static std::string                     g_brGameId;    // whose ("" = the settings test)
static std::map<std::string, int>      g_brFails;     // failed starts this session (stop retrying after 3)
static std::atomic<int>                g_brStopping{0};
static std::string                     g_brTestStatus;

static void BrLog(const std::string& line) {
    static std::mutex mx;
    std::lock_guard<std::mutex> lk(mx);
    fs::path p = DataDir() / L"recorder.log";
    std::error_code ec;
    if (fs::exists(p, ec) && fs::file_size(p, ec) > 1024 * 1024) fs::rename(p, DataDir() / L"recorder.old.log", ec);
    FILE* f = _wfopen(p.c_str(), L"ab");
    if (!f) return;
    time_t t = time(nullptr); std::tm tm{}; localtime_s(&tm, &t);
    char ts[32]; strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M:%S", &tm);
    fprintf(f, "%s  %s\r\n", ts, line.c_str());
    fclose(f);
}

static const char* RecorderName() { return S.recBackend == 1 ? "The built-in recorder" : "OBS"; }

// Hands the current recording to a thread that stops it and closes the file (can take a moment)
static void BrStopLocked() {
    if (!g_br) return;
    rec::Recorder* r = g_br.release();
    std::string id = g_brGameId;
    g_brGameId.clear();
    { std::lock_guard<std::mutex> lk(g_obsMx); if (g_obsRecordingId == id || id.empty()) g_obsRecordingId.clear(); g_obsStatus = "Idle"; }
    g_brStopping++;
    std::thread([r] { r->RequestStop(); r->Join(); delete r; g_brStopping--; }).detach();
}

static rec::Config BrConfig() {
    rec::Config c;
    c.outHeight = S.recHeight; c.fps = S.recFps; c.bitrateMbps = S.recMbps;
    c.gameAudio = S.recGameAudio; c.mic = S.recMic; c.micId = U2W(S.recMicId);
    c.gameVol = S.recGameVol / 100.0f; c.micVol = S.recMicVol / 100.0f;
    c.codec = S.recCodec; c.rc = S.recRc; c.quality = S.recQuality; c.speed = S.recSpeed; c.gopSec = S.recGop; c.audioKbps = S.recAudioKbps;
    return c;
}

static void BuiltinRecJob(ObsJobType t, const Game* g) {
    std::lock_guard<std::mutex> lk(g_brMx);
    if (g_br && !g_br->Running()) { g_br->Join(); g_br.reset(); g_brGameId.clear(); }   // ended by itself (failed)
    if (!g) return;
    bool ours = g_br && g_brGameId == g->id;
    switch (t) {
    case OBSJ_PAUSE:  if (ours) g_br->SetPaused(true);  return;
    case OBSJ_RESUME: if (ours) g_br->SetPaused(false); return;
    case OBSJ_STOP:   g_brFails.erase(g->id); if (ours) { BrLog("Stop: " + g->name); BrStopLocked(); } return;
    case OBSJ_START: case OBSJ_ENSURE: {
        if (ours) { g_br->SetPaused(false); return; }
        if (g_br) {
            if (t == OBSJ_START) PushToast("Already recording another game - " + g->name + " isn't recorded", 2);
            return;
        }
        if (g_brFails[g->id] >= 3) return;
        std::wstring dir = ExpandEnv(U2W(g->recordingsDir));
        std::error_code ec; fs::create_directories(dir, ec);
        std::wstring cloud = S.cloudMove ? CloudDirFor(*g) : std::wstring();
        rec::Config c = BrConfig();
        c.path = DateName(fs::path(dir) / L"x.mp4", U2W(SanitizeFileName(g->name)), NowUnix(), {dir, cloud}).wstring();
        std::string target = g->trackProc.empty() ? g->exe : g->trackProc;
        c.exeName = LowerW(fs::path(ExpandEnv(U2W(target))).filename().wstring());
        auto r = std::make_unique<rec::Recorder>();
        std::string id = g->id, name = g->name;
        bool rename = S.renameRecordings;
        r->log = BrLog;
        r->overlay = OvlForRecording;
        r->onStarted = [id, name]() {
            { std::lock_guard<std::mutex> lk2(g_obsMx); g_obsRecordingId = id; g_obsProblem.clear(); g_obsStatus = "Recording " + name; }
            PushToast("Recording " + name, 1);
        };
        r->onFailed = [id, name](const std::string& why) {
            { std::lock_guard<std::mutex> lk2(g_obsMx); g_obsProblem = why; g_obsStatus = "Not recording: " + why; }
            { std::lock_guard<std::mutex> lk3(g_brMx); g_brFails[id]++; }
            PushToast("Built-in recorder couldn't record " + name + ": " + why, 2);
        };
        r->onFinished = [id, name, dir, cloud, rename](const std::wstring& path, int64_t secs) {
            std::vector<fs::path> files{fs::path(path)};
            int lp = 0;
            std::vector<std::pair<std::string, int64_t>> dates;
            files = NameSessionParts(files, name, dir, cloud, lp, dates);
            { std::lock_guard<std::mutex> lk2(g_partMx); for (auto& [n, d] : dates) g_dateUpdates.push_back({id, n, d}); }
            g_localVidsDirty = true;
            (void)rename;
            PushToast("Recording saved to " + name + "'s folder: " + W2U(files.front().filename().wstring()) + " (" + FmtClock(secs) + ")", 1);
        };
        BrLog("Start: " + g->name + " -> " + W2U(c.path));
        { std::lock_guard<std::mutex> lk2(g_obsMx); g_obsProblem.clear(); g_obsStatus = "Starting..."; }
        r->Start(c);
        g_br = std::move(r);
        g_brGameId = id;
        return;
    }
    default: return;
    }
}

// Settings > Recording > "Test recorder": 10 s of the monitor ANTI OCD is on, every sound but ANTI OCD's own
static void BuiltinRecTest() {
    std::lock_guard<std::mutex> lk(g_brMx);
    if (g_br && !g_br->Running()) { g_br->Join(); g_br.reset(); g_brGameId.clear(); }
    if (g_br) { PushToast(g_brGameId.empty() ? "A test is already running" : "A game is being recorded right now", 2); return; }
    rec::Config c = BrConfig();
    c.testAllAudio = true; c.gameAudio = true;
    c.monitor = MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTOPRIMARY);
    c.window = g_hwnd;                 // ANTI OCD's own window, captured exactly like a game's
    fs::path dir = DataDir() / L"Recorder test";
    std::error_code ec; fs::create_directories(dir, ec);
    c.path = DateName(dir / L"x.mp4", L"Recorder test", NowUnix(), {dir.wstring()}).wstring();
    auto r = std::make_unique<rec::Recorder>();
    r->log = BrLog;
    rec::Recorder* raw = r.get();
    r->onStarted = [] { std::lock_guard<std::mutex> lk2(g_obsMx); g_brTestStatus = "Recording 10 seconds - play some sound and talk into the mic..."; };
    r->onFailed = [](const std::string& why) { std::lock_guard<std::mutex> lk2(g_obsMx); g_brTestStatus = "Failed: " + why + " (details in recorder.log)"; };
    r->onFinished = [raw](const std::wstring& path, int64_t secs) {
        std::error_code fec;
        double mb = (double)fs::file_size(fs::path(path), fec) / 1e6;
        std::string st = Fmt("Saved %ds (%.1f MB, about %.1f GB per hour - real games are usually more): %s, %s. %lld frames, %lld dropped. "
                             "Sound: system %s, mic %s.", (int)secs, mb, secs > 0 ? mb * 3600.0 / secs / 1000.0 : 0.0,
                             raw->stats.source == 1 ? "window capture" : "whole-monitor capture",
                             raw->stats.Encoding().c_str(), (long long)raw->stats.frames.load(), (long long)raw->stats.dropped.load(),
                             raw->stats.gameAudioOn ? "on" : "OFF", raw->stats.micOn ? "on" : "off");
        { std::lock_guard<std::mutex> lk2(g_obsMx); g_brTestStatus = st; }
        SelectInExplorer(path);
    };
    BrLog("Test recording -> " + W2U(c.path));
    { std::lock_guard<std::mutex> lk2(g_obsMx); g_brTestStatus = "Starting..."; }
    r->Start(c);
    g_br = std::move(r);
    g_brGameId.clear();
    std::thread([raw] {
        // 10 s from the first frame (starting can take a moment); a failed start ends by itself
        auto state = [raw]() -> int {     // 0 gone/ended, 1 starting, 2 recording
            std::lock_guard<std::mutex> lk(g_brMx);
            if (g_br.get() != raw || !raw->Running()) return 0;
            return raw->stats.frames > 0 ? 2 : 1;
        };
        int st = 1;
        for (int i = 0; i < 300 && (st = state()) == 1; i++) Sleep(50);
        if (st == 0) return;
        Sleep(10000);
        std::lock_guard<std::mutex> lk(g_brMx);
        if (g_br.get() == raw) BrStopLocked();
    }).detach();
}

// On exit: stop and close the file properly (an unfinished .mp4 can't be played)
static void BuiltinRecShutdown(int maxWaitMs) {
    { std::lock_guard<std::mutex> lk(g_brMx); if (g_br) { BrLog("ANTI OCD closing - stopping the recording"); BrStopLocked(); } }
    for (int i = 0; i < maxWaitMs / 50 && g_brStopping > 0; i++) Sleep(50);
}

static void EnqueueObs(ObsJobType t, const Game* g) {
    if (S.recBackend == 1 && t != OBSJ_TEST) { BuiltinRecJob(t, g); return; }
    ObsJob j;
    j.type = t;
    if (g) {
        j.gameId = g->id; j.gameName = g->name;
        j.dir = g->recordingsDir.empty() ? std::string() : W2U(fs::path(ExpandEnv(U2W(g->recordingsDir))).wstring());
        if (t == OBSJ_STOP && S.cloudMove) {
            j.cloudDir = CloudDirFor(*g);
            fs::path local = fs::path(ExpandEnv(U2W(g->recordingsDir)));
            j.cloudLeaf = local.filename().wstring();
            if (j.cloudLeaf.empty()) j.cloudLeaf = U2W(SanitizeFileName(g->name));
            j.cloudCfg = S.cloudDir.empty() ? std::wstring() : ExpandEnv(U2W(S.cloudDir));
        }
        if (t == OBSJ_STOP) { j.rename = S.renameRecordings; j.sessionSecs = g->sessionSecs; j.lastPart = g->lastPart; j.videoDates = g->videoDates; }
        if (t == OBSJ_START || t == OBSJ_ENSURE) {
            std::string target = g->trackProc.empty() ? g->exe : g->trackProc;
            j.exeName = fs::path(ExpandEnv(U2W(target))).filename().wstring();
            j.gameAudio = S.obsGameAudio; j.muteOthers = S.obsMuteOthers;
        }
    }
    j.host = U2W(S.obsHost.empty() ? std::string("127.0.0.1") : S.obsHost);
    j.port = S.obsPort; j.pass = S.obsPassword; j.autoLaunch = S.obsAutoLaunch; j.obsPath = U2W(S.obsPath);
    std::lock_guard<std::mutex> lk(g_obsMx);
    if (!g_obsThread.joinable()) g_obsThread = std::thread(ObsWorker);
    if (t == OBSJ_RESUME) {                       // a pause that never reached OBS cancels out with this resume
        for (auto it = g_obsJobs.rbegin(); it != g_obsJobs.rend(); ++it) {
            if (it->gameId != j.gameId) continue;
            if (it->type == OBSJ_PAUSE) { g_obsJobs.erase(std::next(it).base()); return; }
            break;
        }
    }
    g_obsJobs.push_back(std::move(j));
    g_obsCv.notify_one();
}

static bool ObsJobPendingFor(const std::string& id) {
    if (S.recBackend == 1) return false;
    std::lock_guard<std::mutex> lk(g_obsMx);
    if (g_obsBusyGame == id) return true;
    for (auto& q : g_obsJobs) if (q.gameId == id) return true;
    return false;
}

static std::string DefaultRecordingsDir(const std::string& gameName);
// Should this game be recording right now (when it runs)? "Record automatically", or you started it by hand -
// unless you stopped it for this session.
static bool UsesObs(const Game& g) {
    return !g.recordingsDir.empty() && !g.recUserStopped && ((S.obsEnabled && g.autoRecord) || g.recManual);
}

// ---- stopping / starting by hand (REC badge, Ctrl+Alt+R, tray, the app) ----
static ULONGLONG g_recSince = 0;            // when the current recording started (for the timer)
static std::string g_recSinceId;
static ULONGLONG g_recStoppedAt = 0;        // a short "stopped" flash on the badge
static std::string g_recStoppedName;
static bool g_hotkeyOk = false;
static bool g_pauseHkOk = false, g_shotHkOk = false;
static std::string g_pausedGameId;      // the game frozen with the pause hotkey (its playtime isn't counted)
// "Ctrl+Alt+R" from Windows modifier bits + a virtual key
static std::string HkName(int mods, int vk) {
    std::string s;
    if (mods & MOD_CONTROL) s += "Ctrl+";
    if (mods & MOD_ALT) s += "Alt+";
    if (mods & MOD_SHIFT) s += "Shift+";
    if (mods & MOD_WIN) s += "Win+";
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) s += (char)vk;
    else if (vk >= VK_F1 && vk <= VK_F24) s += "F" + std::to_string(vk - VK_F1 + 1);
    else switch (vk) {
        case VK_PAUSE: s += "Pause"; break; case VK_SCROLL: s += "Scroll Lock"; break; case VK_SNAPSHOT: s += "Print Screen"; break;
        case VK_INSERT: s += "Insert"; break; case VK_HOME: s += "Home"; break; case VK_END: s += "End"; break;
        case VK_PRIOR: s += "Page Up"; break; case VK_NEXT: s += "Page Down"; break; case VK_DELETE: s += "Delete"; break;
        default: if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) s += "Num " + std::to_string(vk - VK_NUMPAD0); else s += Fmt("Key %d", vk);
    }
    return s;
}
static std::string RecHk() { return HkName(S.recHkMods, S.recHkVk); }
struct RecNow { int state = 0; std::string gameId, name; bool paused = false; ULONGLONG since = 0; };   // state: 0 off, 1 waiting for the game, 2 recording
static RecNow RecState() {
    RecNow r;
    std::string id; { std::lock_guard<std::mutex> lk(g_obsMx); id = g_obsRecordingId; }
    bool test = false, waiting = false; std::string brId;
    {
        std::lock_guard<std::mutex> lk(g_brMx);
        if (g_br && g_br->Running()) { brId = g_brGameId; test = brId.empty(); waiting = g_br->stats.waiting && g_br->stats.frames == 0; }
    }
    if (!id.empty()) {
        r.state = 2; r.gameId = id;
        if (Game* g = FindGame(id)) { r.name = g->name; r.paused = g->obsPauseSent; }
    } else if (test && !waiting) {
        r.state = 2; r.name = "Recorder test";
    } else if (!brId.empty() && waiting) {
        r.state = 1; r.gameId = brId;
        if (Game* g = FindGame(brId)) r.name = g->name;
    }
    if (r.state == 2) {
        std::string key = r.gameId.empty() ? "#test" : r.gameId;
        if (key != g_recSinceId) { g_recSinceId = key; g_recSince = GetTickCount64(); }
        r.since = g_recSince;
    } else g_recSinceId.clear();
    return r;
}
static void RecStopNow() {
    RecNow r = RecState();
    if (r.state == 0) { PushToast("Nothing is being recorded", 0); return; }
    if (r.gameId.empty()) {                 // the settings test
        std::lock_guard<std::mutex> lk(g_brMx);
        if (g_br && g_brGameId.empty()) BrStopLocked();
        return;
    }
    Game* g = FindGame(r.gameId);
    if (!g) return;
    g->recUserStopped = true; g->recManual = false;
    EnqueueObs(OBSJ_STOP, g);
    g_recStoppedAt = GetTickCount64(); g_recStoppedName = g->name;
    PushToast("Recording stopped - " + g->name + (S.recHotkey && g_hotkeyOk ? " (" + RecHk() + " records again)" : std::string()), 1);
}
static void RecStartNow(Game& g) {
    if (!g.running) { PushToast(g.name + " isn't running", 2); return; }
    if (g.recordingsDir.empty()) { g.recordingsDir = DefaultRecordingsDir(g.name); g.hasRecordings = true; SaveLibrary(); }
    g.recUserStopped = false; g.recManual = true;
    g.obsWantSince = GetTickCount64(); g.obsWarned = false;
    EnqueueObs(OBSJ_START, &g);
    PushToast("Recording " + g.name + (S.recHotkey && g_hotkeyOk ? " - " + RecHk() + " stops it" : std::string()), 1);
}
// Ctrl+Alt+R: stop what's recording; if nothing is, record the game you're playing
static void RecHotkey() {
    RecNow r = RecState();
    if (r.state != 0) { RecStopNow(); return; }
    Game* best = nullptr;
    for (auto& g : G) if (g.running && (!best || g.sessionStart > best->sessionStart)) best = &g;
    if (best) RecStartNow(*best); else PushToast("No game is running to record", 0);
}
// All global hotkeys: record (0xA0C), pause the game (0xA0D), screenshot (0xA0E)
static void RegisterRecHotkey(HWND h) {
    UnregisterHotKey(h, 0xA0C); UnregisterHotKey(h, 0xA0D); UnregisterHotKey(h, 0xA0E);
    g_hotkeyOk = S.recHotkey && RegisterHotKey(h, 0xA0C, S.recHkMods | MOD_NOREPEAT, S.recHkVk);
    g_pauseHkOk = S.pauseHotkey && RegisterHotKey(h, 0xA0D, S.pauseHkMods | MOD_NOREPEAT, S.pauseHkVk);
    g_shotHkOk = S.shotHotkey && RegisterHotKey(h, 0xA0E, S.shotHkMods | MOD_NOREPEAT, S.shotHkVk);
}

static void StopObsWorker(int maxWaitMs) {
    {
        std::lock_guard<std::mutex> lk(g_obsMx);
        if (!g_obsThread.joinable()) return;
        g_obsQuit = true;
        g_obsCv.notify_one();
    }
    for (int waited = 0; waited < maxWaitMs; waited += 50) {
        { std::lock_guard<std::mutex> lk(g_obsMx); if (g_obsJobs.empty() && g_obsBusy == 0) break; }
        Sleep(50);
    }
    bool idle;
    { std::lock_guard<std::mutex> lk(g_obsMx); idle = g_obsJobs.empty() && g_obsBusy == 0; }
    if (idle) g_obsThread.join(); else g_obsThread.detach();
}

// Moves every video still sitting in a game's local recordings folder into its Drive folder - oldest
// first, each one numbered against what's really in Drive (see DoCloudMove).
// cleanParts: also delete half-copied ".part" files left in Drive (only safe when no move is running).
static std::atomic<bool> g_renumbering{false};
static void StartResort(const std::string& gameId);
static int64_t VideoDate(const fs::path& p, const std::map<std::string, int64_t>* known = nullptr);
static std::set<std::wstring> g_moveOnly;      // not empty: only these videos (going on with a cut-off move)
static int MoveExistingRecordings(bool cleanParts, const std::string& onlyGame = "", bool manual = false) {
    int n = 0;
    std::string recId; { std::lock_guard<std::mutex> lk(g_obsMx); recId = g_obsRecordingId; }
    int64_t now = NowUnix();
    if (cleanParts) for (auto& g : G) {
        if (g.recordingsDir.empty()) continue;
        std::wstring cd = CloudDirFor(g);
        std::error_code ec;
        if (!cd.empty() && fs::is_directory(cd, ec)) {
            for (auto it = fs::recursive_directory_iterator(cd, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
                if (it->is_regular_file(ec) && LowerW(it->path().extension().wstring()) == L".part") DeleteFileW(it->path().c_str());
            }
        }
    }
    for (auto& g : G) {
        if (g.recordingsDir.empty() || (!onlyGame.empty() && g.id != onlyGame)) continue;
        std::wstring cd = CloudDirFor(g);
        if (cd.empty()) continue;
        std::error_code ec;
        if (g.running || recId == g.id) continue;         // its recording may still be going / being saved
        fs::path root = fs::path(ExpandEnv(U2W(g.recordingsDir)));
        if (SamePath(W2U(root.wstring()), W2U(cd)) || !fs::is_directory(root, ec)) continue;
        // a re-sort that was cut off (ANTI OCD closed during its 2-minute pause) is finished first
        bool resortLeft = false;
        std::vector<fs::path> lv, cv;
        if (ListVideos(root.wstring(), lv)) for (auto& v : lv) if (v.stem().wstring().find(L" - re-sorting ") != std::wstring::npos) resortLeft = true;
        if (ListVideos(cd, cv)) for (auto& v : cv) if (v.stem().wstring().find(L" - re-sorting ") != std::wstring::npos) resortLeft = true;
        if (resortLeft && !manual) {
            if (!g_renumbering) { PushToast("Finishing the renaming of " + g.name + "'s videos that was cut off", 0); StartResort(g.id); }
            return n;                                    // one thing at a time; moves continue on the next check
        }
        std::vector<std::pair<int64_t, fs::path>> todo;
        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
             it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
            if (!it->is_regular_file(ec) || !IsMediaFile(it->path())) continue;
            if (!g_moveOnly.empty() && !g_moveOnly.count(LowerW(it->path().wstring()))) continue;
            if (now - FileWriteUnix(it->path()) < (manual ? 20 : 90)) continue;   // still being written
            if (!FileUnlocked(it->path().wstring())) continue;          // OBS or a player has it open
            if (it->path().stem().wstring().find(L" - re-sorting ") != std::wstring::npos) continue;   // a cut-off rename: leave it
            todo.push_back({VideoDate(it->path(), &g.videoDates), it->path()});
        }
        std::stable_sort(todo.begin(), todo.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (auto& [date, path] : todo) {
            fs::path rel = fs::relative(path.parent_path(), root, ec);
            fs::path dd = fs::path(cd);
            bool sub = !ec && !rel.empty() && rel != L".";
            if (sub) dd /= rel;
            EnqueueCloudMove(path.wstring(), dd.wstring(), g.name, 0, !manual, g.id,
                             S.renameRecordings && !sub && !(DateInName(path.stem().wstring()) &&
                                 LowerW(path.stem().wstring()).rfind(LowerW(U2W(SanitizeFileName(g.name)) + L" - "), 0) == 0)
                                 ? U2W(SanitizeFileName(g.name)) : std::wstring(), g.lastPart, date);
            n++;
        }
    }
    return n;
}

// Moving to Google Drive only happens when you press the button. If Drive for desktop isn't running
// then, ANTI OCD starts it and waits (up to 3 minutes) for its drive to appear before moving.
static std::string g_driveWaitGame;        // which game ("" = all)
static ULONGLONG   g_driveWaitUntil = 0;   // 0 = not waiting
static ULONGLONG   g_driveWaitNext = 0;

static std::wstring GoogleDriveExe() {
    std::error_code ec;
    for (const wchar_t* base : {L"C:\\Program Files\\Google\\Drive File Stream", L"C:\\Program Files (x86)\\Google\\Drive File Stream"}) {
        std::wstring best;
        for (auto& e : fs::directory_iterator(base, fs::directory_options::skip_permission_denied, ec)) {
            fs::path exe = e.path() / L"GoogleDriveFS.exe";
            if (e.is_directory(ec) && fs::exists(exe, ec) && exe.wstring() > best) best = exe.wstring();   // newest version folder
        }
        if (!best.empty()) return best;
    }
    return L"";
}
static bool DriveReady() {
    if (S.cloudUpload) return GdSignedIn();
    if (!S.cloudDir.empty()) {
        std::error_code ec;
        fs::path p(ExpandEnv(U2W(S.cloudDir)));
        return fs::is_directory(p.root_path(), ec) && (fs::is_directory(p, ec) || fs::create_directories(p, ec));
    }
    return !DetectGoogleDrive().empty();
}
static int CountLocalVideos(const std::string& onlyGame = "");
static void MoveToDriveNow(const std::string& onlyGame) {
    int n = MoveExistingRecordings(true, onlyGame, true);
    bool goingOn = !g_moveOnly.empty(); g_moveOnly.clear();
    if (goingOn) {
        if (n) PushToast("Going on with " + std::to_string(n) + " video" + (n == 1 ? "" : "s") + " that " + (n == 1 ? "was" : "were") + " on the way to Google Drive", 0);
        g_localVidsDirty = true;
        return;
    }
    std::string who = onlyGame.empty() ? std::string() : (FindGame(onlyGame) ? " of " + FindGame(onlyGame)->name : std::string());
    PushToast(n ? (S.cloudUpload ? "Uploading " : "Moving ") + std::to_string(n) + " video" + (n == 1 ? "" : "s") + who + " to Google Drive, one at a time..."
                : "Nothing to move" + who + " (videos still being recorded or saved, or open in another program, are skipped)", n ? 0 : 1);
    g_localVidsDirty = true;
}
static void StartMoveToDrive(const std::string& onlyGame) {
    if (!CloudIdle() || g_driveWaitUntil) { PushToast("Already moving videos to Google Drive", 0); return; }
    if (DriveReady()) { MoveToDriveNow(onlyGame); return; }
    if (S.cloudUpload) {                                  // not signed in yet: sign in, then upload
        g_gdResumeAfterSignIn = true; g_gdResumeGame = onlyGame;
        GdStartSignIn();
        return;
    }
    std::wstring exe = GoogleDriveExe();
    if (exe.empty()) { PushToast("Google Drive for desktop isn't installed (or choose a Drive folder in Settings > Recording)", 2); return; }
    ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWMINNOACTIVE);
    g_driveWaitGame = onlyGame;
    g_driveWaitUntil = GetTickCount64() + 180000;
    g_driveWaitNext = 0;
    PushToast("Starting Google Drive - the videos move as soon as it's ready", 0);
}
static void TickCloudRecovery() {
    GdTick();
    if (g_gdWantSignIn.exchange(false)) {
        PushToast("Google asks you to sign in again (for a personal Google Cloud app it does that every 7 days) - opening the sign-in page. "
                  "The videos left wait on this PC and upload right after.", 0);
        for (auto& x : S.cloudPending) if (x.is_string()) g_moveOnly.insert(LowerW(U2W(x.get<std::string>())));   // just those that were queued
        g_gdResumeAfterSignIn = true; g_gdResumeGame = "";
        GdStartSignIn();
    }
    ULONGLONG now = GetTickCount64();
    {   // remember what's on its way; what a shutdown cut off goes on a little after the next start
        static bool first = true, tracking = false; static ULONGLONG startAt = 0;
        if (first) {
            first = false;
            if (S.cloudResume && S.cloudMove && !S.cloudPending.empty()) startAt = now + 20000;
        }
        bool any = !CloudIdle();
        if (startAt && any) startAt = 0;                  // you were quicker
        if (startAt && now > startAt) {
            startAt = 0;
            if (DriveReady()) {
                for (auto& x : S.cloudPending) if (x.is_string()) g_moveOnly.insert(LowerW(U2W(x.get<std::string>())));
                MoveToDriveNow("");
                any = !CloudIdle();
            }
            if (!any) { S.cloudPending = json::array(); SaveSettings(); }
        }
        static size_t lastN = 0;
        if (any) {
            json l = json::array();
            { std::lock_guard<std::mutex> lk(g_cloudMx); if (!g_cloudCurrent.empty()) l.push_back(W2U(g_cloudCurrent)); for (auto& q : g_cloudJobs) l.push_back(W2U(q.src)); }
            if (!l.empty() && (!tracking || l.size() != lastN)) { tracking = true; lastN = l.size(); S.cloudPending = l; SaveSettings(); }
        } else if (tracking && !g_gdNeedSignIn) { tracking = false; lastN = 0; S.cloudPending = json::array(); SaveSettings(); }
    }
    if (g_driveWaitUntil) {
        if (now < g_driveWaitNext) return;
        g_driveWaitNext = now + 2000;
        if (DriveReady()) { g_driveWaitUntil = 0; MoveToDriveNow(g_driveWaitGame); }
        else if (now > g_driveWaitUntil) { g_driveWaitUntil = 0; PushToast("Google Drive didn't come up within 3 minutes - the videos stay on this PC. Try again once Drive is signed in.", 2); }
    }
    static bool wasBusy = false;
    bool busy = !CloudIdle();
    if (wasBusy && !busy) g_localVidsDirty = true;      // a move finished: recount
    wasBusy = busy;
}

// How many videos are still on this PC (all games, or one) - for the button's label
static int CountLocalVideos(const std::string& onlyGame) {
    static int cached = 0; static ULONGLONG at = 0;
    if (onlyGame.empty() && !g_localVidsDirty && at && GetTickCount64() - at < 60000) return cached;
    int n = 0;
    for (auto& g : G) {
        if (g.recordingsDir.empty() || (!onlyGame.empty() && g.id != onlyGame)) continue;
        fs::path root = fs::path(ExpandEnv(U2W(g.recordingsDir)));
        std::wstring cd = CloudDirFor(g);
        if (!cd.empty() && SamePath(W2U(root.wstring()), W2U(cd))) continue;
        std::error_code ec;
        if (!fs::is_directory(root, ec)) continue;
        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (ec) break;
            if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
            if (it->is_regular_file(ec) && IsMediaFile(it->path())) n++;
        }
    }
    if (onlyGame.empty()) { cached = n; at = GetTickCount64(); g_localVidsDirty = false; }
    return n;
}

// ----------------------------------------------------------- playtime tracking
static void ShowTrayBalloon(const std::wstring& title, const std::wstring& text);
static void SaveWatchSessionEnded(const Game& g, int64_t from, int64_t to);   // savefind.inc
static void AfterSessionEnded(Game& g);   // extras.inc
static bool ConflictBeforeLaunch(Game& g);   // extras.inc
static void PauseHotkey(); static void ShotHotkey(); static void ResumePausedGame(bool quiet);   // extras.inc
static void AskRestore(const Game& g); static void OfferBackupRestore(Game& g);   // extras.inc
static std::string g_offerRestoreId;     // after the editor closes: offer a waiting backup for this game
static void DrawPerformanceTab(Game& g); static void PerfShutdown(); static int PerfAllowMain(const std::wstring& account); static void PerfStatusLine();   // perf.inc
static void AddToSteam(const Game& g); static void LookupMenu(const Game& g);   // extras2.inc
static void OnSessionStart(Game& g); static void OnSessionEnd(Game& g); static bool BeforeLaunch(Game& g);   // extras.inc
static void EndSession(Game& g) {
    if (!g.running) return;
    if (g.saveDir.empty()) SaveWatchSessionEnded(g, g.sessionStart, NowUnix());   // where did it save? (suggested on its page)
    g.running = false;
    g.obsPauseSent = false;
    if (UsesObs(g)) EnqueueObs(OBSJ_STOP, &g);
    g.recUserStopped = false; g.recManual = false;
    if (g.sessionSecs > 0) g.sessions.push_back({g.sessionStart, g.sessionSecs});
    OnSessionEnd(g);                     // performance numbers onto the session, screen mode back
    if (g.sessions.size() > 20000) g.sessions.erase(g.sessions.begin(), g.sessions.begin() + (g.sessions.size() - 20000));
    g.lastPlayed = g.missingSince ? g.missingSinceUnix : NowUnix();
    g.missingSince = 0;
    PushToast("Stopped tracking " + g.name + " — session " + FmtDuration(g.sessionSecs), 0);
}

// ------------------------------------------------------------- reinstalled games
static void ShowTrayBalloon(const std::wstring& title, const std::wstring& text);
static void ReleaseIcon(Game& g);
static std::string NormWords(const std::string& s) {          // "Phantom Blade: Zero" -> "phantombladezero"
    std::string o;
    for (unsigned char c : s) if (std::isalnum(c)) o += (char)std::tolower(c);
    return o;
}
static bool GenericExeWord(const std::string& s) {
    static const char* generic[] = {"game", "start", "launcher", "launch", "play", "nw", "rpg_rt", "main", "app",
                                     "run", "client", "shipping", "win64", "x64", "bin", "binaries", "setup", "unitycrashhandler64"};
    std::string l = LowerU(s);
    for (auto* g : generic) if (l == g) return true;
    return l.size() <= 2;
}
static std::string ExeProduct(const std::wstring& exe) {
    std::string p = VersionString(exe, L"ProductName");
    if (p.empty()) p = VersionString(exe, L"FileDescription");
    return p;
}

struct ReinstallAsk { std::string gameId; std::wstring path; bool viaTrack = false; };
static ReinstallAsk g_reinstall;
static bool g_openReinstall = false;

// A game's file name is running from a new place. Is it really that game? Then ask once.
static void CheckReinstall(Game& g, const std::wstring& path) {
    if (path.empty() || !g_reinstall.gameId.empty()) return;
    std::wstring key = LowerW(path);
    if (g.notThisGame.count(key)) return;                      // already looked at this one
    g.notThisGame.insert(key);
    std::string newProd = ExeProduct(path);
    std::string stem = W2U(fs::path(path).stem().wstring());
    std::string nName = NormWords(g.name), nProd = NormWords(newProd), nPath = NormWords(W2U(path));
    bool productKnown = !g.product.empty() && g.product != "-" && !nProd.empty();
    bool sameProduct = productKnown && NormWords(g.product) == nProd;
    if (productKnown && !sameProduct && !GenericExeWord(newProd)) return;    // a different program with the same file name
    bool nameInPath = nName.size() >= 4 && (nPath.find(nName) != std::string::npos || nProd.find(nName) != std::string::npos ||
                                            (!nProd.empty() && nName.find(nProd) != std::string::npos && nProd.size() >= 4));
    if (!sameProduct && GenericExeWord(stem) && !nameInPath) return;         // game.exe / launcher.exe: need more proof
    g.reinstallAsked = true;                                   // ask once per game per ANTI OCD run
    g_reinstall = {g.id, path, !g.trackProc.empty()};
    g_openReinstall = true;
    ShowTrayBalloon(L"ANTI OCD", U2W(g.name + (g.archivedAt ? " is archived, but it's running again from a new place. Move it back to your library?"
                                                             : " is running from a new place. Track it there?")));
    g_balloonOpensApp = true;
}

static void ApplyReinstall(bool accept, bool never) {
    Game* g = FindGame(g_reinstall.gameId);
    if (g && accept) {
        std::string p = W2U(g_reinstall.path);
        if (g_reinstall.viaTrack) g->trackProc = p; else g->exe = p;
        if (g->product.empty()) g->product = ExeProduct(g_reinstall.path);
        bool wasArchived = g->archivedAt != 0;
        g->archivedAt = 0; g->exeMissing = false; g->reinstallAsked = false; g->exeCheckAt = 0;
        ReleaseIcon(*g);
        SaveLibrary();
        g_view = ViewOf(*g); g_selectedId = g->id;
        PushToast(g->name + (wasArchived ? " is back in your library - tracking it from its new location" : " - tracking it from its new location"), 1);
        g_offerRestoreId = g->id;
    } else if (g && never) { g->noReinstallAsk = true; SaveLibrary(); }
    g_reinstall = ReinstallAsk();
}

// Remember each game's product name while its exe still exists (checked once a minute, a few at a time)
static void TickProductNames() {
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 60000;
    int done = 0; bool dirty = false;
    for (auto& g : G) {
        if (!g.product.empty() || g.exe.empty() || done >= 5) continue;
        std::wstring exe = ExpandEnv(U2W(g.trackProc.empty() || g.trackProc.find_first_of("\\/") == std::string::npos ? g.exe : g.trackProc));
        std::error_code ec;
        if (!fs::exists(exe, ec)) continue;
        done++;
        std::string p = ExeProduct(exe);
        g.product = p.empty() ? std::string("-") : p;        // "-" = looked, has none
        dirty = true;
    }
    if (dirty) SaveLibrary();
}

// Does this process's command line mention `what`? (emulator games: which ROM is it playing)
static bool CmdLineHas(DWORD pid, const std::string& what) {
    static std::map<DWORD, std::pair<ULONGLONG, std::wstring>> cache;
    ULONGLONG now = GetTickCount64();
    auto it = cache.find(pid);
    if (it == cache.end() || now - it->second.first > 15000) {
        std::wstring cl;
        typedef LONG (NTAPI* QIP)(HANDLE, ULONG, PVOID, ULONG, PULONG);
        static QIP q = (QIP)(void*)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess");
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (h && q) {
            std::vector<BYTE> buf(65536); ULONG got = 0;
            if (q(h, 60 /*ProcessCommandLineInformation*/, buf.data(), (ULONG)buf.size(), &got) == 0) {
                struct US { USHORT Length, MaximumLength; PWSTR Buffer; }; auto* us = (US*)buf.data();
                if (us->Buffer && us->Length) cl.assign(us->Buffer, us->Length / 2);
            }
        }
        if (h) CloseHandle(h);
        if (cache.size() > 500) cache.clear();
        cache[pid] = {now, LowerW(cl)};
        it = cache.find(pid);
    }
    if (it->second.second.empty()) return true;            // couldn't read it (older Windows): can't tell games apart
    std::wstring w = LowerW(ExpandEnv(U2W(what)));
    if (it->second.second.find(w) != std::wstring::npos) return true;
    std::wstring alt = w; std::replace(alt.begin(), alt.end(), L'\\', L'/');     // some emulators get forward slashes
    return it->second.second.find(alt) != std::wstring::npos;
}
static void PollProcesses() {
    // Map lowercase exe file name -> games that could match it
    std::unordered_map<std::wstring, std::vector<size_t>> byName;
    std::vector<std::wstring> wantFull(G.size());
    std::vector<bool> nameOnly(G.size(), false);
    for (size_t i = 0; i < G.size(); i++) {
        Game& g = G[i];
        std::string target = g.trackProc.empty() ? g.exe : g.trackProc;
        if (target.empty()) continue;
        std::wstring t = ExpandEnv(U2W(target));
        bool hasDir = t.find(L'\\') != std::wstring::npos || t.find(L'/') != std::wstring::npos;
        nameOnly[i] = !hasDir;
        if (hasDir) wantFull[i] = LowerW(FullPathW(t));
        byName[LowerW(fs::path(t).filename().wstring())].push_back(i);
    }
    std::vector<bool> found(G.size(), false);
    // Archived games (and library games whose exe is gone) may come back from somewhere else after a
    // reinstall: same file name, new folder. Which of them are worth watching for? (exe checked every 30 s)
    ULONGLONG nowT = GetTickCount64();
    std::vector<bool> watchMoved(G.size(), false);
    for (size_t i = 0; i < G.size(); i++) {
        Game& g = G[i];
        if (nameOnly[i] || g.running || g.reinstallAsked || g.noReinstallAsk || wantFull[i].empty()) continue;
        if (nowT >= g.exeCheckAt) { std::error_code ec; g.exeMissing = !fs::exists(fs::path(wantFull[i]), ec) && !ec; g.exeCheckAt = nowT + 30000; }
        watchMoved[i] = g.exeMissing;
    }
    std::vector<std::pair<size_t, std::wstring>> moved;   // game, where it runs from now

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;   // Windows couldn't list processes this time: change nothing
    {
        PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
        if (Process32FirstW(snap, &pe)) {
            do {
                auto it = byName.find(LowerW(pe.szExeFile));
                if (it == byName.end()) continue;
                std::wstring full, fullOrig;
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (h) {
                    wchar_t buf[MAX_PATH * 4]; DWORD sz = MAX_PATH * 4;
                    if (QueryFullProcessImageNameW(h, 0, buf, &sz)) { fullOrig = buf; full = LowerW(buf); }
                    CloseHandle(h);
                }
                for (size_t idx : it->second) {
                    if (!G[idx].romPath.empty() && !CmdLineHas(pe.th32ProcessID, G[idx].romPath)) continue;     // the emulator, but another game
                    if (nameOnly[idx] || full.empty() || full == wantFull[idx]) found[idx] = true;
                    else if (watchMoved[idx]) moved.push_back({idx, fullOrig});
                }
            } while (Process32NextW(snap, &pe));
        }
        CloseHandle(snap);
    }
    for (auto& [idx, path] : moved) if (!found[idx]) CheckReinstall(G[idx], path);

    ULONGLONG now = GetTickCount64();
    int64_t nowU = NowUnix();
    ULONGLONG grace = (ULONGLONG)std::max(0, S.mergeGapSec) * 1000ULL;
    bool changed = false;
    auto accumulate = [&](Game& g) {
        double dt = (now - g.lastTick) / 1000.0;
        g.lastTick = now;
        if (g.id == g_pausedGameId) return;          // frozen with the pause hotkey: not playing
        if (dt > 0 && dt < 120) g.accum += dt;     // ignore sleep/hibernate gaps
        int64_t whole = (int64_t)g.accum;
        g.accum -= (double)whole;
        g.totalSeconds += whole;
        g.sessionSecs += whole;
    };
    for (size_t i = 0; i < G.size(); i++) {
        Game& g = G[i];
        if (found[i]) {
            if (!g.running) {
                // Reopened shortly after the last session ended (e.g. ANTI OCD itself was restarted)? Continue it.
                bool resumed = false;
                if (S.mergeGapSec > 0 && !g.sessions.empty()) {
                    Session last = g.sessions.back();
                    int64_t lastEnd = std::max(last.start + last.seconds, g.lastPlayed);   // lastPlayed = when it really closed
                    int64_t gap = nowU - lastEnd;
                    if (gap >= 0 && gap <= S.mergeGapSec) {
                        g.sessions.pop_back();
                        g.sessionStart = last.start;
                        g.sessionSecs = last.seconds;
                        resumed = true;
                        if (UsesObs(g)) EnqueueObs(OBSJ_START, &g);   // the previous recording was already stopped
                    }
                }
                if (!resumed) {
                    g.sessionStart = nowU;
                    g.sessionSecs = 0;
                    PushToast("Tracking playtime: " + g.name, 1);
                    // Started directly from its exe (not via ANTI OCD)? We couldn't remind before, so remind now.
                    bool viaLauncher = g.launchTick && now - g.launchTick < 120000;
                    if (UsesObs(g)) EnqueueObs(OBSJ_START, &g);
                    else if (S.recordReminder && g.remindRecord && !viaLauncher)
                        ShowTrayBalloon(U2W(g.name) + L" started", L"Don't forget to start recording!");
                }
                g.running = true;
                OnSessionStart(g);
                g.obsPauseSent = false;
                g.recUserStopped = false; g.recManual = false;
                g.obsWantSince = now; g.obsWarned = false;
                g.accum = 0;
                g.lastTick = now;
                g.missingSince = 0;
                g.lastPlayed = nowU;
                if (!g.firstPlayed || g.sessionStart < g.firstPlayed) g.firstPlayed = g.sessionStart;
                changed = true;
            } else {
                if (g.missingSince) {                                         // back after a restart - the gap isn't counted
                    g.missingSince = 0; g.lastTick = now;
                    if (g.obsPauseSent) { g.obsPauseSent = false; if (UsesObs(g)) EnqueueObs(OBSJ_RESUME, &g); }
                }
                accumulate(g);
            }
        } else if (g.running) {
            if (!g.missingSince) {
                accumulate(g);
                g.missingSince = now;
                g.missingSinceUnix = nowU;
            }
            // Pause OBS while we wait to see if it comes back - but ignore blips of a few seconds
            // (games that relaunch themselves on startup, like Factorio)
            if (!g.obsPauseSent && UsesObs(g) && S.mergeGapSec > 5 && now - g.missingSince >= 5000) {
                EnqueueObs(OBSJ_PAUSE, &g); g.obsPauseSent = true;
            }
            // Only end the session once the game has been gone for the whole merge window
            if (now - g.missingSince >= grace) { EndSession(g); AfterSessionEnded(g); changed = true; }
        }
    }
    bool anyRunning = false;
    for (auto& g : G) anyRunning |= g.running;
    if (changed || (anyRunning && now - g_lastPeriodicSave > 30000)) {
        SaveLibrary();
        g_lastPeriodicSave = now;
    }
}

static void TickTracking() {
    ULONGLONG now = GetTickCount64();
    {
        std::vector<std::pair<std::string, int>> ups;
        { std::lock_guard<std::mutex> lk(g_partMx); ups.swap(g_partUpdates); }
        std::vector<DateUpdate> dups;
        { std::lock_guard<std::mutex> lk(g_partMx); dups.swap(g_dateUpdates); }
        bool dirty = false;
        for (auto& d : dups) if (Game* g = FindGame(d.gameId)) { if (d.date > 0) { g->videoDates[d.name] = d.date; dirty = true; } }
        for (auto& [id, v] : ups) if (Game* g = FindGame(id)) {
            int nv = v < 0 ? -v - 1 : std::max(g->lastPart, v);
            if (nv != g->lastPart) { g->lastPart = nv; dirty = true; }
        }
        if (dirty) SaveLibrary();
    }
    if (now >= g_nextPoll) {
        PollProcesses();
        g_nextPoll = now + 1000;
    }
    // OBS watchdog: every 10 s, every game that should be recording gets checked. If OBS was
    // closed, crashed, restarted, changed address or refused - it's fixed and recording again.
    static ULONGLONG nextWatch = 0;
    if (now >= nextWatch) {
        nextWatch = now + 10000;
        std::string recId, problem;
        { std::lock_guard<std::mutex> lk(g_obsMx); recId = g_obsRecordingId; problem = g_obsProblem; }
        RecNow rn = RecState();
        for (auto& g : G) {
            if (!g.running || !UsesObs(g) || g.obsPauseSent || g.missingSince) continue;
            if (!ObsJobPendingFor(g.id)) EnqueueObs(OBSJ_ENSURE, &g);
            if (recId == g.id || (rn.state == 1 && rn.gameId == g.id)) { g.obsWarned = false; continue; }   // recording, or waiting for its window
            if (!g.obsWarned && g.obsWantSince && now - g.obsWantSince > 25000) {
                g.obsWarned = true;     // games are usually fullscreen, so a tray notification, not just a toast
                ShowTrayBalloon(L"ANTI OCD - not recording", U2W(std::string(RecorderName()) + " isn't recording " + g.name + (problem.empty() ? std::string() : ": " + problem) + (S.recBackend == 1 ? std::string(".") : std::string(". Retrying every 10 seconds."))));
                PushToast(std::string(RecorderName()) + " isn't recording " + g.name + (problem.empty() ? std::string() : ": " + problem), 2);
            }
        }
    }
    // debounce note saves
    double t = ImGui::GetCurrentContext() ? ImGui::GetTime() : 0.0;
    bool save = false;
    for (auto& g : G) if (g.notesDirty && t - g.notesEditTime > 0.8) { g.notesDirty = false; save = true; }
    if (save) SaveLibrary();
}

static bool g_openWeekly = false;
static bool g_weeklyAllTime = false;      // open "Your week" on All time
static bool g_openScan = false, g_openRandom = false, g_openDupes = false;   // extras.inc popups
static void ShowTrayBalloon(const std::wstring& title, const std::wstring& text) {
    if (!g_nid.hWnd) return;
    g_balloonIsWeekly = false; g_balloonOpensApp = false;
    NOTIFYICONDATAW n = g_nid;
    n.uFlags = NIF_INFO;
    wcsncpy_s(n.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(n.szInfo, text.c_str(), _TRUNCATE);
    n.dwInfoFlags = NIIF_INFO;
    Shell_NotifyIconW(NIM_MODIFY, &n);
}

// ----------------------------------------------------------------- actions
static void LaunchGame(Game& g) {
    std::wstring exe = ExpandEnv(U2W(g.exe));
    std::error_code ec;
    if (exe.empty() || !fs::exists(exe, ec)) { PushToast("Can't find the exe for " + g.name + ". Check its path in Edit.", 2); return; }
    if (BeforeLaunch(g)) return;         // your before-game script runs first; the game starts when it's done
    std::wstring dir = fs::path(exe).parent_path().wstring();
    std::wstring args = U2W(g.args);
    SHELLEXECUTEINFOW sei{}; sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.hwnd = g_hwnd; sei.lpVerb = L"open"; sei.lpFile = exe.c_str();
    sei.lpParameters = args.empty() ? nullptr : args.c_str();
    sei.lpDirectory = dir.c_str(); sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) {
        DWORD e = GetLastError();
        if (e != ERROR_CANCELLED) PushToast(Fmt("Failed to start %s (error %lu)", g.name.c_str(), e), 2);
        return;
    }
    PushToast("Launching " + g.name + "...", 0);
    g.launchTick = GetTickCount64();
    g_nextPoll = GetTickCount64() + 400;
    if (S.minimizeOnLaunch) ShowWindow(g_hwnd, S.closeToTray ? SW_HIDE : SW_MINIMIZE);
}

// "Ready to record?" reminder
static std::string g_reminderId;
static bool        g_openReminder = false;
static std::string g_pendingPlayId;     // from a desktop shortcut (--play <id>)
static void ShowMainWindow();

// Every "play" goes through here so the record reminder can appear first
static void RequestLaunch(Game& g) {
    if (g.running) { PushToast(g.name + " is already running", 0); return; }
    if (ConflictBeforeLaunch(g)) return;           // a backup has newer saves: ask first
    if (S.recordReminder && g.remindRecord && !UsesObs(g)) {
        g_reminderId = g.id;
        g_openReminder = true;
        ShowMainWindow();
        return;
    }
    LaunchGame(g);
}

static void CreateDesktopShortcut(const Game& g) {
    PWSTR desk = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Desktop, 0, nullptr, &desk))) { PushToast("Couldn't find your Desktop folder", 2); return; }
    fs::path lnk = fs::path(desk) / (U2W(SanitizeFileName(g.name)) + L".lnk");
    CoTaskMemFree(desk);
    IShellLinkW* sl = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)))) { PushToast("Couldn't create the shortcut", 2); return; }
    std::wstring args = L"--play " + U2W(g.id);
    std::wstring gameExe = ExpandEnv(U2W(g.exe));
    sl->SetPath(ExePathW().c_str());
    sl->SetArguments(args.c_str());
    sl->SetWorkingDirectory(ExeDir().wstring().c_str());
    sl->SetIconLocation(gameExe.c_str(), 0);
    sl->SetDescription((L"Play " + U2W(g.name) + L" through ANTI OCD (record reminder + playtime)").c_str());
    IPersistFile* pf = nullptr;
    bool ok = SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))) && SUCCEEDED(pf->Save(lnk.c_str(), TRUE));
    if (pf) pf->Release();
    sl->Release();
    if (ok) PushToast("Desktop shortcut created: " + W2U(lnk.filename().wstring()), 1);
    else PushToast("Couldn't save the shortcut to your Desktop", 2);
}

static bool ResolveSaveDir(const Game& g, fs::path& out) {
    if (g.saveDir.empty()) return false;
    out = fs::path(ExpandEnv(U2W(g.saveDir)));
    std::error_code ec;
    return fs::is_directory(out, ec);
}

static fs::path RecordingsPath(const Game& g) {
    return fs::path(ExpandEnv(U2W(g.recordingsDir)));
}

static std::string DefaultRecordingsDir(const std::string& gameName) {
    PWSTR p = nullptr;
    std::wstring base;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Videos, 0, nullptr, &p))) { base = p; CoTaskMemFree(p); }
    else base = ExpandEnv(L"%USERPROFILE%\\Videos");
    return W2U((fs::path(base) / L"ANTI OCD" / U2W(SanitizeFileName(gameName))).wstring());
}

static void OpenRecordings(const Game& g) {
    if (g.recordingsDir.empty()) { PushToast("Set a recordings folder in Edit first.", 2); return; }
    fs::path rp = RecordingsPath(g);
    std::error_code ec;
    if (!fs::is_directory(rp, ec)) {
        fs::create_directories(rp, ec);
        if (ec) { PushToast("Couldn't create the recordings folder: " + g.recordingsDir, 2); return; }
        PushToast("Created recordings folder", 1);
    }
    OpenInExplorer(rp.wstring());
}

static std::wstring AchRecordFileFor(const Game& g, std::string& label);   // emu_ach.inc
static bool ReadWholeShared(const fs::path& p, std::string& out, uint64_t maxBytes);
static void BackupSaves(const Game& g);   // extras.inc

static void SetArchived(Game& g, bool archived);

static void StartSaveSearch(const Game& g);   // savefind.inc
static void AddNewGame(const std::string& exe, bool openEditor, const std::string& nameHint = "") {
    Game g;
    g.id = NewId();
    g.exe = exe;
    g.name = nameHint.empty() ? GuessName(exe) : nameHint;
    g.added = NowUnix();
    if (S.autoRecordNew) { g.autoRecord = true; g.hasRecordings = true; g.recordingsDir = DefaultRecordingsDir(g.name); }
    if (openEditor) {
        g_draft = g; g_editorIsNew = true; g_openEditor = true;
    } else {
        g.autoSaveSearch = true;
        G.push_back(g);
        g_selectedId = g.id;
        SaveLibrary();
        PushToast("Added " + g.name, 1);
        StartSaveSearch(G.back());
    }
}

// All adds go through a queue so a "restore playtime?" prompt can be shown first
static void AddGameFromExe(const std::string& exe, bool openEditor, const std::string& nameHint = "") {
    g_addQueue.push_back({exe, openEditor, nameHint});
}

static std::wstring ExeFileNameLower(const std::string& exe) {
    return LowerW(fs::path(ExpandEnv(U2W(exe))).filename().wstring());
}

static Game* FindRemoved(const std::string& id) {
    for (auto& g : R) if (g.id == id) return &g;
    return nullptr;
}

static void RestoreGame(bool fromBin, const std::string& id, const std::string& exe) {
    std::string name; int64_t secs = 0;
    if (fromBin) {
        auto it = std::find_if(R.begin(), R.end(), [&](const Game& x) { return x.id == id; });
        if (it == R.end()) return;
        Game g = *it;
        R.erase(it);
        g.exe = exe;
        g.removedAt = 0;
        g.icon = nullptr; g.iconTried = false;
        g.running = false;
        name = g.name; secs = g.totalSeconds;
        g_selectedId = g.id;
        G.push_back(std::move(g));
    } else {
        Game* g = FindGame(id);
        if (!g) return;
        g->exe = exe;
        g->archivedAt = 0;
        g_view = ViewOf(*g);
        ReleaseIcon(*g);
        name = g->name; secs = g->totalSeconds;
        g_selectedId = g->id;
    }
    SaveLibrary();
    g_nextPoll = 0;
    PushToast("Restored " + name + " - " + FmtDuration(secs) + " of playtime kept", 1);
    g_offerRestoreId = g_selectedId;          // its saves may be in a backup
    std::error_code ec;
    if (!fs::exists(fs::path(ExpandEnv(U2W(exe))), ec))
        PushToast("Its .exe isn't at the old location - use Edit > Browse to point to it", 2);
}

static void ProcessAddQueue() {
    if (g_addQueue.empty() || g_openEditor || g_openRemove || g_openRestore || g_openSettings) return;
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) return;

    PendingAdd p = g_addQueue.front();
    g_addQueue.erase(g_addQueue.begin());

    // Already in the library with this exact path?
    std::wstring full = NormPath(p.exe);
    for (auto& g : G) {
        if (NormPath(g.exe) == full) {
            if (g.archivedAt) { SetArchived(g, false); return; }      // re-adding an archived game brings it back
            g_view = ViewOf(g);
            g_selectedId = g.id;
            PushToast(g.name + " is already in your library", 0);
            return;
        }
    }

    // Same exe file name as a removed game, or as a game whose exe went missing?
    std::wstring fname = ExeFileNameLower(p.exe);
    g_restoreCands.clear();
    for (auto& g : R)
        if (ExeFileNameLower(g.exe) == fname) g_restoreCands.push_back({true, g.id});
    for (auto& g : G) {
        std::error_code ec;
        if (ExeFileNameLower(g.exe) == fname && !fs::exists(fs::path(ExpandEnv(U2W(g.exe))), ec))
            g_restoreCands.push_back({false, g.id});
    }

    if (g_restoreCands.empty()) { AddNewGame(p.exe, p.editor, p.nameHint); return; }

    g_restoreExe = p.exe;
    g_restoreEditor = p.editor;
    g_restoreNameHint = p.nameHint;
    g_openRestore = true;
}

// ------------------------------------------------------------------ styling
static ImVec4 V4(const float* c, float a = 1.0f) { return ImVec4(c[0], c[1], c[2], a); }
static ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t) {
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}
static ImU32 U32(const ImVec4& v) { return ImGui::GetCurrentContext() ? ImGui::GetColorU32(v) : ImGui::ColorConvertFloat4ToU32(v); }   // GetColorU32: dims with the disabled state
static float Luma(const float* c) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; }
static bool  IsLight() { return Luma(S.bg) > 0.5f; }
static ImVec4 OnAccent() { return Luma(S.accent) > 0.62f ? ImVec4(0.06f, 0.06f, 0.08f, 1) : ImVec4(1, 1, 1, 1); }
// The game's .exe isn't where its path says (deleted, uninstalled, drive unplugged)
static bool ExeGone(Game& g) {
    ULONGLONG now = GetTickCount64();
    if (now >= g.exeGoneAt) {
        std::error_code ec;
        std::wstring exe = ExpandEnv(U2W(g.exe));
        g.exeGone = !exe.empty() && !fs::exists(fs::path(exe), ec) && !ec;
        g.exeGoneAt = now + 3000;
    }
    return g.exeGone && !g.running;
}
static ImVec4 DeletedRed() { return ImVec4(0.80f, 0.16f, 0.18f, 1); }
static ImVec4 GreenCol() { return IsLight() ? ImVec4(0.09f, 0.58f, 0.29f, 1) : ImVec4(0.30f, 0.85f, 0.47f, 1); }
static float Sc(float v) { return v * g_dpiScale * S.uiScale; }

static void ApplyTheme(int idx) {
    if (idx < 0 || idx >= kThemeCount) return;
    const ThemePreset& t = kThemes[idx];
    S.theme = idx;
    memcpy(S.accent, t.accent, sizeof(S.accent)); memcpy(S.bg, t.bg, sizeof(S.bg));
    memcpy(S.panel, t.panel, sizeof(S.panel));    memcpy(S.panel2, t.panel2, sizeof(S.panel2));
    memcpy(S.text, t.text, sizeof(S.text));       memcpy(S.dim, t.dim, sizeof(S.dim));
    g_styleDirty = true;
}

#include "designs.inc"
static bool g_buildDesignStyle = false;   // BuildStyle is making the game page's style

static void BuildStyle() {
    ImGuiStyle st;
    if (IsLight()) ImGui::StyleColorsLight(&st); else ImGui::StyleColorsDark(&st);
    float r = S.rounding;
    st.WindowRounding = r; st.ChildRounding = r; st.PopupRounding = r;
    st.FrameRounding = r * 0.7f; st.GrabRounding = r * 0.7f; st.TabRounding = r * 0.6f;
    st.ScrollbarRounding = 12.0f;
    st.WindowPadding = ImVec2(16, 16); st.FramePadding = ImVec2(10, 7);
    st.ItemSpacing = ImVec2(10, 8); st.ItemInnerSpacing = ImVec2(8, 6);
    st.ScrollbarSize = 10; st.GrabMinSize = 12;
    st.WindowBorderSize = 0; st.ChildBorderSize = 0; st.PopupBorderSize = 1; st.FrameBorderSize = 0;
    st.TabBarBorderSize = 1; st.TabBarOverlineSize = 2;
    st.SeparatorTextBorderSize = 1;
    st.WindowTitleAlign = ImVec2(0.5f, 0.5f);

    ImVec4 bg = V4(S.bg), p1 = V4(S.panel), p2 = V4(S.panel2), tx = V4(S.text), dm = V4(S.dim), ac = V4(S.accent);
    ImVec4 border = Mix(bg, tx, 0.12f);
    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = tx;                 c[ImGuiCol_TextDisabled] = dm;
    c[ImGuiCol_WindowBg] = bg;             c[ImGuiCol_ChildBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_PopupBg] = p1;              c[ImGuiCol_Border] = border;
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_FrameBg] = p2;              c[ImGuiCol_FrameBgHovered] = Mix(p2, tx, 0.06f);
    c[ImGuiCol_FrameBgActive] = Mix(p2, ac, 0.18f);
    c[ImGuiCol_TitleBg] = p1;              c[ImGuiCol_TitleBgActive] = p1; c[ImGuiCol_TitleBgCollapsed] = p1;
    c[ImGuiCol_MenuBarBg] = p1;
    c[ImGuiCol_ScrollbarBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ScrollbarGrab] = Mix(bg, tx, 0.18f);
    c[ImGuiCol_ScrollbarGrabHovered] = Mix(bg, tx, 0.28f);
    c[ImGuiCol_ScrollbarGrabActive] = ac;
    c[ImGuiCol_CheckMark] = ac;            c[ImGuiCol_SliderGrab] = ac;
    c[ImGuiCol_SliderGrabActive] = Mix(ac, tx, 0.25f);
    c[ImGuiCol_Button] = p2;               c[ImGuiCol_ButtonHovered] = Mix(p2, ac, 0.30f);
    c[ImGuiCol_ButtonActive] = Mix(p2, ac, 0.55f);
    c[ImGuiCol_Header] = Mix(p1, ac, 0.22f);
    c[ImGuiCol_HeaderHovered] = Mix(p1, ac, 0.12f);
    c[ImGuiCol_HeaderActive] = Mix(p1, ac, 0.32f);
    c[ImGuiCol_Separator] = border;        c[ImGuiCol_SeparatorHovered] = ac; c[ImGuiCol_SeparatorActive] = ac;
    c[ImGuiCol_ResizeGrip] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_ResizeGripHovered] = ac;    c[ImGuiCol_ResizeGripActive] = ac;
    c[ImGuiCol_Tab] = ImVec4(0, 0, 0, 0);  c[ImGuiCol_TabHovered] = Mix(p1, ac, 0.20f);
    c[ImGuiCol_TabSelected] = Mix(p1, ac, 0.12f);
    c[ImGuiCol_TabSelectedOverline] = ac;
    c[ImGuiCol_TabDimmed] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TabDimmedSelected] = Mix(p1, ac, 0.08f);
    c[ImGuiCol_PlotHistogram] = ac;        c[ImGuiCol_PlotLines] = ac;
    c[ImGuiCol_TableHeaderBg] = p2;        c[ImGuiCol_TableBorderStrong] = border;
    c[ImGuiCol_TableBorderLight] = Mix(bg, tx, 0.07f);
    c[ImGuiCol_TableRowBg] = ImVec4(0, 0, 0, 0);
    c[ImGuiCol_TableRowBgAlt] = ImVec4(tx.x, tx.y, tx.z, 0.025f);
    c[ImGuiCol_TextSelectedBg] = ImVec4(ac.x, ac.y, ac.z, 0.35f);
    c[ImGuiCol_DragDropTarget] = ac;
    c[ImGuiCol_NavCursor] = ac;
    c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, IsLight() ? 0.30f : 0.60f);

    if (Ink()) {
        // Ink: flat surfaces, hairline borders, outlined buttons, underline tabs - nothing floats or glows
        st.WindowPadding = ImVec2(18, 18); st.FramePadding = ImVec2(12, 8);
        st.ItemSpacing = ImVec2(10, 9);
        st.FrameBorderSize = 1; st.PopupBorderSize = 1; st.TabBarBorderSize = 1; st.TabBarOverlineSize = 0;
        st.ScrollbarRounding = r; st.ScrollbarSize = 8; st.TabRounding = 0;
        ImVec4 hair = Mix(bg, tx, 0.16f);
        c[ImGuiCol_Border] = hair;
        c[ImGuiCol_FrameBg] = Mix(bg, tx, 0.035f);      c[ImGuiCol_FrameBgHovered] = Mix(bg, tx, 0.07f);
        c[ImGuiCol_FrameBgActive] = Mix(bg, tx, 0.09f);
        c[ImGuiCol_Button] = ImVec4(0, 0, 0, 0);         c[ImGuiCol_ButtonHovered] = Mix(bg, tx, 0.10f);
        c[ImGuiCol_ButtonActive] = Mix(bg, tx, 0.18f);
        c[ImGuiCol_Header] = Mix(bg, tx, 0.07f);         c[ImGuiCol_HeaderHovered] = Mix(bg, tx, 0.05f);
        c[ImGuiCol_HeaderActive] = Mix(bg, tx, 0.10f);
        c[ImGuiCol_Tab] = ImVec4(0, 0, 0, 0);            c[ImGuiCol_TabHovered] = Mix(bg, tx, 0.06f);
        c[ImGuiCol_TabSelected] = ImVec4(0, 0, 0, 0);    c[ImGuiCol_TabSelectedOverline] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_TabDimmedSelected] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_PopupBg] = Mix(bg, tx, 0.03f);
        c[ImGuiCol_TableHeaderBg] = ImVec4(0, 0, 0, 0);
        c[ImGuiCol_ModalWindowDimBg] = ImVec4(0, 0, 0, IsLight() ? 0.35f : 0.72f);
    }
    if (g_design && g_buildDesignStyle) {                  // a game's design (the game page only): its own corners and lines
        const Design& D = kDesigns[g_design];
        st.FrameRounding = D.round; st.GrabRounding = D.round; st.TabRounding = D.round * 0.6f;
        st.PopupRounding = D.round; st.ChildRounding = D.round; st.WindowRounding = D.round;
        st.FrameBorderSize = D.border > 0 ? 1.0f : 0.0f; st.PopupBorderSize = D.border > 0 ? D.border : 1.0f;
        ImVec4 bdr = g_design == DS_CRYSTAL ? ImVec4(0.85f, 0.89f, 1.0f, 0.75f) : g_design == DS_COMIC ? ImVec4(0, 0, 0, 1)
                   : Mix(V4(S.bg), V4(S.accent), 0.35f);
        c[ImGuiCol_Border] = bdr;
        if (g_design == DS_CRYSTAL) { st.ChildBorderSize = 1.0f; st.WindowBorderSize = 1.0f; }
    }
    st.ScaleAllSizes(g_dpiScale * S.uiScale);
    ImGui::GetStyle() = st;
}

// ---- a game design's typefaces: an atlas of their own each, made on a second thread and kept. Opening a game
// never waits for it (your own letters show until it's there - a blink), and your own fonts aren't rebuilt.
struct DesignFonts {
    int design = 0; float scale = 0;
    std::unique_ptr<ImFontAtlas> atlas; ImFont* f[7] = {};
    ID3D11ShaderResourceView* tex = nullptr; ULONGLONG used = 0;
    std::vector<unsigned char> px; int w = 0, h = 0;       // filled by the thread, gone once it's on the graphics card
};
static std::mutex g_dfMx;
static std::vector<std::unique_ptr<DesignFonts>> g_dfDone;  // finished by the thread, waiting for the UI thread
static std::map<int, std::unique_ptr<DesignFonts>> g_dfCache;
static std::set<int> g_dfAsked;                             // being made right now (UI thread only)
static void MakeDesignFonts(int design, float s) {          // second thread
    auto out = std::make_unique<DesignFonts>(); out->design = design; out->scale = s;
    out->atlas = std::make_unique<ImFontAtlas>();
    ImFontAtlas& at = *out->atlas;
    at.Flags |= ImFontAtlasFlags_NoMouseCursors;
    static const ImWchar latin[] = {0x0020, 0x024F, 0x2000, 0x206F, 0x20A0, 0x20CF, 0x2100, 0x214F, 0};
    static const ImWchar all[] = {0x0020, 0x024F, 0x0370, 0x03FF, 0x0400, 0x052F, 0x1E00, 0x1EFF, 0x2000, 0x206F, 0x20A0, 0x20CF, 0x2100, 0x214F, 0};
    static const ImWchar sym[] = {0x2190, 0x21FF, 0x2500, 0x26FF, 0x2700, 0x27BF, 0};
    wchar_t winDir[MAX_PATH]; GetWindowsDirectoryW(winDir, MAX_PATH);
    auto winFont = [&](const wchar_t* n) { std::string d; ReadFileAll(fs::path(winDir) / L"Fonts" / n, d); return d; };
    const std::string segoe = winFont(L"segoeui.ttf"), segsym = winFont(L"seguisym.ttf"), tah = winFont(L"tahoma.ttf"), tahb = winFont(L"tahomabd.ttf");
    auto mem = [&](const std::string& d, float size, const ImWchar* rg, bool merge) -> ImFont* {
        if (d.empty()) return nullptr;
        ImFontConfig c; c.FontDataOwnedByAtlas = false; c.OversampleH = 2; c.OversampleV = 1; c.MergeMode = merge;
        return at.AddFontFromMemoryTTF((void*)d.data(), (int)d.size(), size, &c, rg);
    };
    auto add = [&](int id, float px, bool body) -> ImFont* {
        float size = px * s; ImFont* f = nullptr;
        if (id == DF_TAHOMA || id == DF_TAHOMA_B) {
            f = mem(id == DF_TAHOMA ? tah : tahb, size, latin, false);
            if (!f) id = id == DF_TAHOMA ? DF_GROTESK : DF_GROTESK_SEMI;
        }
        if (!f && id) {
            HRSRC r = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
            HGLOBAL hg = r ? LoadResource(nullptr, r) : nullptr; void* data = hg ? LockResource(hg) : nullptr;
            if (data) {
                ImFontConfig c; c.FontDataOwnedByAtlas = false;
                bool pix = id == DF_PIXEL || id == DF_TERMINAL;
                c.OversampleH = pix ? 1 : 2; c.OversampleV = 1; c.PixelSnapH = pix;
                f = at.AddFontFromMemoryTTF(data, (int)SizeofResource(nullptr, r), size, &c, latin);
            }
        }
        if (!f) return nullptr;
        mem(segoe, size, body ? all : latin, true);         // letters the face doesn't have
        mem(segsym, size, sym, true);
        return f;
    };
    const Design& D = kDesigns[design];
    out->f[0] = add(D.fBody, 16.5f * D.bodyK, true);  out->f[1] = add(D.fBody, 13.5f * D.bodyK, true);
    out->f[2] = add(D.fBold, 16.5f * D.bodyK, true);  out->f[3] = add(D.fDisplay, 28.0f * D.displayK, false);
    out->f[4] = add(D.fDisplay, 40.0f * D.displayK, false); out->f[5] = add(D.fDisplay, 58.0f * D.displayK, false);
    out->f[6] = add(D.fDisplay, 32.0f * D.displayK, false);
    bool ok = true; for (auto* f : out->f) ok = ok && f;
    unsigned char* px = nullptr;
    if (ok) at.GetTexDataAsRGBA32(&px, &out->w, &out->h);
    if (px) out->px.assign(px, px + (size_t)out->w * out->h * 4);
    at.ClearTexData(); at.ClearInputData();
    std::lock_guard<std::mutex> lk(g_dfMx);
    g_dfDone.push_back(std::move(out));
}
// The typefaces for a design, or nothing while they're being made. Called before a frame starts.
static DesignFonts* GetDesignFonts(int design) {
    float s = g_dpiScale * S.uiScale;
    {
        std::vector<std::unique_ptr<DesignFonts>> got;
        { std::lock_guard<std::mutex> lk(g_dfMx); got.swap(g_dfDone); }
        for (auto& d : got) {
            g_dfAsked.erase(d->design);
            if (d->px.empty() || d->scale != s) { if (d->px.empty()) g_dfCache[d->design] = std::move(d); continue; }   // empty = couldn't: don't try forever
            D3D11_TEXTURE2D_DESC td{}; td.Width = d->w; td.Height = d->h; td.MipLevels = 1; td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_IMMUTABLE; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA sd{d->px.data(), (UINT)d->w * 4, 0};
            ID3D11Texture2D* t = nullptr;
            if (SUCCEEDED(g_pd3dDevice->CreateTexture2D(&td, &sd, &t))) { g_pd3dDevice->CreateShaderResourceView(t, nullptr, &d->tex); t->Release(); }
            d->px.clear(); d->px.shrink_to_fit();
            if (d->tex) d->atlas->SetTexID((ImTextureID)(intptr_t)d->tex);
            d->used = GetTickCount64();
            g_dfCache[d->design] = std::move(d);
        }
    }
    for (auto it = g_dfCache.begin(); it != g_dfCache.end();) {                 // other size now, or not looked at for long
        bool old = it->second->scale != s || (g_dfCache.size() > 6 && it->first != design && GetTickCount64() - it->second->used > 60000);
        if (old) { TrashTexture(it->second->tex); it = g_dfCache.erase(it); } else ++it;
    }
    if (!design) return nullptr;
    auto it = g_dfCache.find(design);
    if (it != g_dfCache.end()) { it->second->used = GetTickCount64(); return it->second->tex ? it->second.get() : nullptr; }
    if (g_dfAsked.insert(design).second) std::thread(MakeDesignFonts, design, s).detach();
    return nullptr;
}

static void BuildFonts() {
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    float s = g_dpiScale * S.uiScale;

    static const ImWchar textRanges[] = {
        0x0020, 0x024F,   // Latin + Latin Extended A/B
        0x0370, 0x03FF,   // Greek
        0x0400, 0x052F,   // Cyrillic
        0x1E00, 0x1EFF,   // Latin Extended Additional
        0x2000, 0x206F,   // General punctuation
        0x20A0, 0x20CF,   // Currency
        0x2100, 0x214F,   // Letterlike
        0,
    };
    static const ImWchar symRanges[] = { 0x2190, 0x21FF, 0x2500, 0x26FF, 0x2700, 0x27BF, 0 };

    wchar_t winDir[MAX_PATH]; GetWindowsDirectoryW(winDir, MAX_PATH);
    auto fontPath = [&](const wchar_t* f) { return W2U(std::wstring(winDir) + L"\\Fonts\\" + f); };
    auto exists = [](const std::string& p) { std::error_code ec; return fs::exists(fs::path(U2W(p)), ec); };

    std::string regular = fontPath(L"segoeui.ttf");
    std::string semibold = fontPath(L"seguisb.ttf");
    std::string bold = fontPath(L"segoeuib.ttf");
    std::string display = fontPath(L"bahnschrift.ttf");          // Windows 10+ (DIN-style); Segoe if missing
    if (S.fontChoice == 2) {                                     // terminal
        std::string mono = fontPath(L"consola.ttf"), monob = fontPath(L"consolab.ttf");
        if (exists(mono)) { regular = mono; semibold = exists(monob) ? monob : mono; bold = semibold; display = semibold; }
    }
    if (S.fontChoice == 3 && exists(display)) { regular = display; semibold = display; bold = display; }
    std::string symbol = fontPath(L"seguisym.ttf");
    if (!exists(semibold)) semibold = exists(bold) ? bold : regular;
    if (!exists(bold)) bold = semibold;
    if (S.fontChoice == 1 || !exists(display)) display = bold;
    bool haveSegoe = exists(regular);
    bool haveSym = exists(symbol);

    auto add = [&](const std::string& path, float px) -> ImFont* {
        ImFont* f = nullptr;
        if (haveSegoe) {
            ImFontConfig cfg; cfg.OversampleH = 2; cfg.OversampleV = 1; cfg.PixelSnapH = false;
            f = io.Fonts->AddFontFromFileTTF(path.c_str(), px * s, &cfg, textRanges);
        }
        if (!f) {
            ImFontConfig cfg; cfg.SizePixels = px * s;
            f = io.Fonts->AddFontDefault(&cfg);
        }
        if (haveSym) {
            ImFontConfig m; m.MergeMode = true; m.OversampleH = 2; m.GlyphMinAdvanceX = 0;
            io.Fonts->AddFontFromFileTTF(symbol.c_str(), px * s, &m, symRanges);
        }
        return f;
    };
    F_Body  = add(regular, 16.5f);
    F_Small = add(regular, 13.5f);
    F_Bold  = add(semibold, 16.5f);
    bool disp = S.fontChoice == 0 || S.fontChoice == 3;
    F_Title = add(disp ? display : bold, disp ? 28.0f : 26.0f);
    F_Huge  = add(disp ? display : bold, disp ? 40.0f : 34.0f);
    F_Display = add(disp ? display : bold, 58.0f);
    F_Num   = add(disp ? display : bold, 32.0f);
    io.FontDefault = F_Body;
    io.Fonts->Build();
    ImGui_ImplDX11_InvalidateDeviceObjects();   // atlas texture re-created on next NewFrame
}

// --------------------------------------------------------------- UI helpers
static float ContentRightLocal() { return ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x; }
static void HelpTip(const char* text) {
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", text);
}

static ImU32 NameColor(const std::string& name) {
    uint32_t h = 2166136261u;
    for (unsigned char c : name) h = (h ^ c) * 16777619u;
    float hue = (h % 360) / 360.0f, r, g, b;
    ImGui::ColorConvertHSVtoRGB(hue, 0.55f, IsLight() ? 0.80f : 0.72f, r, g, b);
    return U32(ImVec4(r, g, b, 1));
}

// ------------------------------------------------------------- game info (IGDB + SteamGridDB)
// IGDB (owned by Twitch) gives the facts: name, release date, developer, genres, ratings, summary,
// time-to-beat, cover and artwork. SteamGridDB (optional) gives nicer community covers/banners.
// Everything runs on its own thread; results are saved in library.json ("meta") and the images in
// the data folder's "art" folder, so it all works offline afterwards.
struct HttpResp { int status = 0; std::string body, err; };

static HttpResp HttpDo(const std::wstring& method, const std::string& url, const std::vector<std::wstring>& headers,
                       const std::string& body, DWORD timeoutMs = 15000) {
    HttpResp r;
    std::wstring wurl = U2W(url);
    URL_COMPONENTS uc{}; uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {}, path[4096] = {}, extra[4096] = {};
    uc.lpszHostName = host; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path; uc.dwUrlPathLength = 4096;
    uc.lpszExtraInfo = extra; uc.dwExtraInfoLength = 4096;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { r.err = "bad address"; return r; }
    bool https = uc.nScheme == INTERNET_SCHEME_HTTPS;
    HINTERNET ses = WinHttpOpen(L"ANTI OCD", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { r.err = "no internet access"; return r; }
    WinHttpSetTimeouts(ses, (int)timeoutMs, (int)timeoutMs, (int)timeoutMs, (int)timeoutMs);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    std::wstring obj = std::wstring(path) + extra;
    HINTERNET req = con ? WinHttpOpenRequest(con, method.c_str(), obj.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, https ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (!req) { r.err = "can't connect"; if (con) WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return r; }
    std::wstring hdr;
    for (auto& h : headers) hdr += h + L"\r\n";
    bool ok = WinHttpSendRequest(req, hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(), hdr.empty() ? 0 : (DWORD)-1L,
                                 body.empty() ? WINHTTP_NO_REQUEST_DATA : (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0)
              && WinHttpReceiveResponse(req, nullptr);
    if (!ok) r.err = "no answer (internet down?)";
    else {
        DWORD code = 0, sz = sizeof(code);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
        r.status = (int)code;
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
            size_t old = r.body.size();
            r.body.resize(old + avail);
            DWORD got = 0;
            if (!WinHttpReadData(req, &r.body[old], avail, &got)) { r.body.resize(old); break; }
            r.body.resize(old + got);
            if (r.body.size() > 40u * 1024 * 1024) break;          // nothing we fetch is that big
        }
    }
    WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
    return r;
}

static std::string JsonEsc(const std::string& s) { std::string o; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; } return o; }
static std::string UrlEnc(const std::string& s) {
    std::string o; char b[4];
    for (unsigned char c : s) { if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { snprintf(b, 4, "%%%02X", c); o += b; } }
    return o;
}

// Where requests go (a test server can stand in for all three services)
static std::string MetaUrl(const char* service, const std::string& rest, const std::string& testBase) {
    if (!testBase.empty()) return testBase + "/" + service + rest;
    if (!strcmp(service, "twitch")) return "https://id.twitch.tv" + rest;
    if (!strcmp(service, "igdb"))   return "https://api.igdb.com" + rest;
    if (!strcmp(service, "steam"))  return "https://store.steampowered.com" + rest;
    if (!strcmp(service, "steamspy")) return "https://steamspy.com" + rest;
    return "https://www.steamgriddb.com" + rest;                       // sgdb
}

struct MetaCreds { std::string clientId, secret, sgdb, testBase; };
struct MetaCandidate { int64_t id = 0; std::string name, year, platforms; bool edition = false; };

class Igdb {
public:
    MetaCreds c; std::string token; ULONGLONG tokenUntil = 0; std::string err;
    bool Auth() {
        if (!token.empty() && GetTickCount64() < tokenUntil) return true;
        if (c.clientId.empty() || c.secret.empty()) { err = "IGDB isn't set up (Settings > Game info)"; return false; }
        auto r = HttpDo(L"POST", MetaUrl("twitch", "/oauth2/token?client_id=" + UrlEnc(c.clientId) + "&client_secret=" + UrlEnc(c.secret) +
                                         "&grant_type=client_credentials", c.testBase), {}, "");
        if (r.status != 200) { err = r.status ? (r.status == 400 || r.status == 403 ? "Twitch rejected the Client ID / Secret" : "Twitch login failed (" + std::to_string(r.status) + ")") : r.err; return false; }
        try {
            auto j = nlohmann::json::parse(r.body);
            token = j.value("access_token", std::string());
            tokenUntil = GetTickCount64() + (ULONGLONG)std::max<int64_t>(60, j.value("expires_in", (int64_t)3600) - 300) * 1000ULL;
        } catch (...) { err = "unexpected answer from Twitch"; return false; }
        if (token.empty()) { err = "Twitch gave no access token"; return false; }
        return true;
    }
    bool Query(const std::string& endpoint, const std::string& body, nlohmann::json& out) {
        for (int attempt = 0; attempt < 3; attempt++) {
            if (!Auth()) return false;
            Sleep(260);                                              // IGDB allows 4 requests a second
            auto r = HttpDo(L"POST", MetaUrl("igdb", "/v4/" + endpoint, c.testBase),
                            {L"Client-ID: " + U2W(c.clientId), L"Authorization: Bearer " + U2W(token), L"Accept: application/json", L"Content-Type: text/plain"}, body);
            if (r.status == 401) { token.clear(); continue; }        // token expired: log in again
            if (r.status == 429) { Sleep(1200); continue; }          // too many requests: slow down
            if (r.status != 200) { err = r.status ? "IGDB error " + std::to_string(r.status) : r.err; return false; }
            try { out = nlohmann::json::parse(r.body); } catch (...) { err = "unexpected answer from IGDB"; return false; }
            if (!out.is_array()) { err = "unexpected answer from IGDB"; return false; }
            return true;
        }
        err = "IGDB isn't answering"; return false;
    }
    bool Search(const std::string& q, std::vector<MetaCandidate>& out) {
        nlohmann::json j;
        if (!Query("games", "search \"" + JsonEsc(q) + "\"; fields name,first_release_date,platforms.abbreviation,version_parent; limit 20;", j)) return false;
        for (auto& g : j) {
            if (!g.is_object()) continue;
            MetaCandidate m; m.id = g.value("id", (int64_t)0); m.name = g.value("name", std::string());
            if (g.contains("first_release_date") && g["first_release_date"].is_number()) m.year = FmtDate(g["first_release_date"].get<int64_t>(), "%Y");
            if (g.contains("platforms") && g["platforms"].is_array())
                for (auto& p : g["platforms"]) if (p.is_object() && p.contains("abbreviation")) { if (!m.platforms.empty()) m.platforms += ", "; m.platforms += p.value("abbreviation", std::string()); }
            m.edition = g.contains("version_parent");
            if (m.id) out.push_back(m);
        }
        return true;
    }
};

// Pick the right search result automatically - and say whether it's sure.
static int64_t BestMatch(const std::string& wanted, const std::vector<MetaCandidate>& c, bool& sure) {
    std::string w = NormWords(wanted);
    sure = false;
    int64_t best = 0; std::string bestYear;
    for (auto& m : c) {                                             // exact name: newest release wins (remakes)
        if (m.edition) continue;
        if (NormWords(m.name) == w && (best == 0 || m.year > bestYear)) { best = m.id; bestYear = m.year; }
    }
    if (best) { sure = true; return best; }
    for (auto& m : c) {                                             // "RESIDENT EVIL 7 biohazard" vs "Resident Evil 7: Biohazard"
        std::string n = NormWords(m.name);
        if (m.edition || n.empty()) continue;
        if (w.size() >= 4 && (n.find(w) != std::string::npos || w.find(n) != std::string::npos)) return m.id;
    }
    for (auto& m : c) if (!m.edition) return m.id;
    return c.empty() ? 0 : c[0].id;
}

static fs::path ArtDir() { return DataDir() / L"art"; }

static bool DownloadTo(const std::string& url, const fs::path& dst) {
    if (url.empty()) return false;
    auto r = HttpDo(L"GET", url, {}, "", 30000);
    if (r.status != 200 || r.body.size() < 100) return false;
    std::error_code ec; fs::create_directories(dst.parent_path(), ec);
    return WriteFileAtomic(dst, r.body);
}

// Everything about one game: facts, time to beat, art.
static bool FetchGameMeta(Igdb& ig, int64_t igdbId, const std::string& gameId, const std::string& query, bool automatic, nlohmann::json& meta, std::string& err,
                          int steamAppId = 0, int depth = 0) {
    nlohmann::json j;
    if (!ig.Query("games", "fields name,summary,first_release_date,cover.image_id,artworks.image_id,screenshots.image_id,genres.name,themes.name,"
                           "involved_companies.company.name,involved_companies.developer,involved_companies.publisher,version_parent,"
                           "external_games.category,external_games.external_game_source,external_games.uid,"
                           "total_rating,total_rating_count,aggregated_rating,aggregated_rating_count,url; where id = " + std::to_string(igdbId) + ";", j) || j.empty() || !j[0].is_object()) {
        err = ig.err.empty() ? "game not found on IGDB" : ig.err; return false;
    }
    auto& g = j[0];
    // "Resident Evil 4: Gold Edition" is a bundle entry with almost no info of its own - use the game it belongs to
    if (depth == 0 && g.contains("version_parent") && g["version_parent"].is_number()) {
        std::string edition = g.value("name", std::string());
        if (FetchGameMeta(ig, g["version_parent"].get<int64_t>(), gameId, query, automatic, meta, err, steamAppId, 1)) { meta["pickedEdition"] = edition; return true; }
        err.clear();
    }
    // its Steam app id (IGDB knows it for most PC games)
    int steamFromIgdb = 0;
    if (g.contains("external_games") && g["external_games"].is_array())
        for (auto& x : g["external_games"]) if (x.is_object() && (x.value("category", 0) == 1 || x.value("external_game_source", 0) == 1)) {
            std::string uid = x.value("uid", std::string()); int v = atoi(uid.c_str()); if (v > 0) { steamFromIgdb = v; break; }
        }
    meta = nlohmann::json::object();
    meta["igdbId"] = igdbId; meta["query"] = query; meta["auto"] = automatic; meta["fetched"] = NowUnix();
    if (steamFromIgdb) meta["steamAppId"] = steamFromIgdb;
    int steamForArt = steamAppId ? steamAppId : steamFromIgdb;
    meta["name"] = g.value("name", std::string());
    meta["summary"] = g.value("summary", std::string());
    if (g.contains("first_release_date") && g["first_release_date"].is_number()) meta["released"] = g["first_release_date"].get<int64_t>();
    std::string genres, dev, pub;
    if (g.contains("genres") && g["genres"].is_array()) for (auto& x : g["genres"]) if (x.is_object()) { if (!genres.empty()) genres += ", "; genres += x.value("name", std::string()); }
    if (g.contains("involved_companies") && g["involved_companies"].is_array())
        for (auto& x : g["involved_companies"]) if (x.is_object() && x.contains("company") && x["company"].is_object()) {
            std::string n = x["company"].value("name", std::string());
            if (x.value("developer", false) && dev.find(n) == std::string::npos) dev += (dev.empty() ? "" : ", ") + n;
            if (x.value("publisher", false) && pub.find(n) == std::string::npos) pub += (pub.empty() ? "" : ", ") + n;
        }
    meta["genres"] = genres; meta["developer"] = dev; meta["publisher"] = pub;
    std::string themes;
    if (g.contains("themes") && g["themes"].is_array()) for (auto& x : g["themes"]) if (x.is_object()) { if (!themes.empty()) themes += ", "; themes += x.value("name", std::string()); }
    meta["themes"] = themes;
    for (const char* k : {"total_rating", "aggregated_rating"}) if (g.contains(k) && g[k].is_number()) meta[k] = g[k].get<double>();
    for (const char* k : {"total_rating_count", "aggregated_rating_count"}) if (g.contains(k) && g[k].is_number()) meta[k] = g[k].get<int64_t>();
    meta["url"] = g.value("url", std::string());
    // time to beat (seconds) - not every game has it yet
    nlohmann::json t;
    if (ig.Query("game_time_to_beats", "fields hastily,normally,completely,count; where game_id = " + std::to_string(igdbId) + ";", t) && !t.empty() && t[0].is_object()) {
        nlohmann::json ttb = nlohmann::json::object();
        for (const char* k : {"hastily", "normally", "completely", "count"}) if (t[0].contains(k) && t[0][k].is_number()) ttb[k] = t[0][k].get<int64_t>();
        if (!ttb.empty()) meta["ttb"] = ttb;
    }
    // art: SteamGridDB if set up (nicer), else IGDB's own cover / artwork
    std::string coverUrl, bannerUrl;
    auto imgUrl = [&](const char* size, const std::string& id) {
        return ig.c.testBase.empty() ? "https://images.igdb.com/igdb/image/upload/" + std::string(size) + "/" + id + ".jpg"
                                     : ig.c.testBase + "/img/" + size + "/" + id + ".jpg"; };
    if (g.contains("cover") && g["cover"].is_object()) coverUrl = imgUrl("t_cover_big_2x", g["cover"].value("image_id", std::string()));
    for (const char* k : {"artworks", "screenshots"})
        if (bannerUrl.empty() && g.contains(k) && g[k].is_array() && !g[k].empty() && g[k][0].is_object())
            bannerUrl = imgUrl("t_1080p", g[k][0].value("image_id", std::string()));
    if (!ig.c.sgdb.empty()) {
        std::vector<std::wstring> h = {L"Authorization: Bearer " + U2W(ig.c.sgdb)};
        int64_t pick = 0;
        try {
            // 1) by Steam app id - exact, no mix-ups between a remake and the original
            if (steamForArt) {
                auto br = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/games/steam/" + std::to_string(steamForArt), ig.c.testBase), h, "");
                auto bj = nlohmann::json::parse(br.body);
                if (br.status == 200 && bj.value("success", false) && bj["data"].is_object()) pick = bj["data"].value("id", (int64_t)0);
            }
            // 2) by name: same name, and the release year closest to IGDB's
            if (!pick) {
                auto sr = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/search/autocomplete/" + UrlEnc(meta["name"].get<std::string>()), ig.c.testBase), h, "");
                auto sj = nlohmann::json::parse(sr.body);
                if (sr.status == 200 && sj.value("success", false) && sj["data"].is_array() && !sj["data"].empty()) {
                    int64_t rel = meta.value("released", (int64_t)0);
                    std::string want = NormWords(meta["name"].get<std::string>());
                    double best = 1e18;
                    for (auto& c : sj["data"]) {
                        if (!c.is_object()) continue;
                        double score = NormWords(c.value("name", std::string())) == want ? 0 : 1e12;
                        int64_t cr = c.contains("release_date") && c["release_date"].is_number() ? c["release_date"].get<int64_t>() : 0;
                        score += (rel && cr) ? (double)std::llabs(rel - cr) : 5e8;
                        if (score < best) { best = score; pick = c.value("id", (int64_t)0); }
                    }
                }
            }
            if (pick) {
                std::string sid = std::to_string(pick);
                auto gr = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/grids/game/" + sid + "?dimensions=600x900&types=static&nsfw=false", ig.c.testBase), h, "");
                auto gj = nlohmann::json::parse(gr.body);
                if (gr.status == 200 && gj["data"].is_array() && !gj["data"].empty()) coverUrl = gj["data"][0].value("url", coverUrl);
                auto hr = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/heroes/game/" + sid + "?types=static&nsfw=false", ig.c.testBase), h, "");
                auto hj = nlohmann::json::parse(hr.body);
                if (hr.status == 200 && hj["data"].is_array() && !hj["data"].empty()) bannerUrl = hj["data"][0].value("url", bannerUrl);
                meta["sgdbId"] = pick;
            }
        } catch (...) {}
    }
    auto ext = [](const std::string& u) {
        std::string base = u.substr(0, u.find('?'));
        size_t d = base.rfind('.');
        std::string e = d == std::string::npos ? "" : LowerU(base.substr(d));
        return e == ".png" || e == ".webp" ? e : std::string(".jpg"); };
    std::string stamp = std::to_string(NowUnix());
    if (!coverUrl.empty()) { std::string f = gameId + "-cover-" + stamp + ext(coverUrl); if (DownloadTo(coverUrl, ArtDir() / U2W(f))) meta["cover"] = f; }
    if (!bannerUrl.empty()) { std::string f = gameId + "-banner-" + stamp + ext(bannerUrl); if (DownloadTo(bannerUrl, ArtDir() / U2W(f))) meta["banner"] = f; }
    return true;
}

// ------------------------------------------------------------- genres ("what kind of game is it")
// IGDB genres + themes, or (no key needed) Steam's store + SteamSpy's player tags, boiled down to
// one short list of names everyone uses: Horror, RPG, Souls-like, Shooter...
static std::string NormGenre(std::string t) {
    std::string l = LowerU(t);
    static const std::pair<const char*, const char*> map[] = {
        {"survival horror", "Horror"}, {"psychological horror", "Horror"}, {"horror", "Horror"},
        {"souls-like", "Souls-like"}, {"soulslike", "Souls-like"}, {"metroidvania", "Metroidvania"},
        {"roguelite", "Roguelike"}, {"roguelike", "Roguelike"}, {"rogue-like", "Roguelike"}, {"action roguelike", "Roguelike"},
        {"role-playing (rpg)", "RPG"}, {"action rpg", "RPG"}, {"rpg", "RPG"}, {"jrpg", "JRPG"},
        {"fps", "Shooter"}, {"shooter", "Shooter"}, {"third-person shooter", "Shooter"}, {"hero shooter", "Shooter"}, {"tactical shooter", "Shooter"},
        {"hack and slash/beat 'em up", "Hack and slash"}, {"hack and slash", "Hack and slash"}, {"beat 'em up", "Hack and slash"},
        {"platform", "Platformer"}, {"platformer", "Platformer"}, {"2d platformer", "Platformer"}, {"puzzle", "Puzzle"},
        {"real time strategy (rts)", "Strategy"}, {"turn-based strategy (tbs)", "Strategy"}, {"strategy", "Strategy"}, {"rts", "Strategy"},
        {"simulator", "Simulation"}, {"simulation", "Simulation"}, {"racing", "Racing"}, {"sport", "Sports"}, {"sports", "Sports"},
        {"fighting", "Fighting"}, {"stealth", "Stealth"}, {"survival", "Survival"}, {"open world", "Open world"}, {"sandbox", "Sandbox"},
        {"automation", "Automation"}, {"base building", "Building"}, {"city builder", "Building"}, {"building", "Building"},
        {"science fiction", "Sci-fi"}, {"sci-fi", "Sci-fi"}, {"fantasy", "Fantasy"}, {"dark fantasy", "Fantasy"},
        {"adventure", "Adventure"}, {"point-and-click", "Adventure"}, {"action", "Action"}, {"indie", "Indie"},
        {"battle royale", "Battle royale"}, {"moba", "MOBA"}, {"card & board game", "Card game"}, {"card game", "Card game"},
        {"visual novel", "Visual novel"}, {"tactical", "Tactics"}, {"tactics", "Tactics"}, {"turn-based tactics", "Tactics"},
        {"music", "Rhythm"}, {"rhythm", "Rhythm"}, {"warfare", "War"}, {"historical", "Historical"}, {"comedy", "Comedy"},
        {"mystery", "Mystery"}, {"thriller", "Thriller"}, {"zombies", "Zombies"}, {"cyberpunk", "Cyberpunk"}, {"post-apocalyptic", "Post-apocalyptic"},
        {"co-op", "Co-op"}, {"online co-op", "Co-op"}, {"pvp", "PvP"}, {"competitive", "PvP"}, {"mmorpg", "MMO"}, {"massively multiplayer", "MMO"},
        {"quick-time events", ""}, {"arcade", "Arcade"}};
    for (auto& [k, v] : map) if (l == k) return v;
    return "";
}
static void AddGenre(std::vector<std::string>& out, const std::string& raw) {
    std::string n = NormGenre(raw);
    if (!n.empty() && std::find(out.begin(), out.end(), n) == out.end()) out.push_back(n);
}
static std::vector<std::string> GenresFromMeta(const nlohmann::json& m) {
    std::vector<std::string> out;
    if (!m.is_object()) return out;
    for (const char* k : {"themes", "genres"}) {          // themes first: "Horror" beats "Adventure"
        std::string all = m.value(k, std::string());
        size_t a = 0;
        while (a < all.size()) {
            size_t b = all.find(", ", a); if (b == std::string::npos) b = all.size();
            AddGenre(out, all.substr(a, b - a)); a = b + 2;
        }
    }
    if (out.size() > 6) out.resize(6);
    return out;
}
// No key needed: find the game in the Steam store, take its most-voted SteamSpy tags.
static bool SteamGenres(const std::string& name, const std::string& testBase, std::vector<std::string>& out, std::string& err) {
    auto r = HttpDo(L"GET", MetaUrl("steam", "/api/storesearch/?term=" + UrlEnc(name) + "&l=english&cc=US", testBase), {}, "");
    if (r.status != 200) { err = r.status ? "Steam store error " + std::to_string(r.status) : r.err; return false; }
    int64_t appid = 0;
    try {
        auto j = nlohmann::json::parse(r.body);
        std::string want = NormWords(name);
        if (j.contains("items") && j["items"].is_array()) {
            for (auto& it : j["items"]) if (NormWords(it.value("name", std::string())) == want) { appid = it.value("id", (int64_t)0); break; }
            if (!appid) for (auto& it : j["items"]) {
                std::string n = NormWords(it.value("name", std::string()));
                if (want.size() >= 4 && !n.empty() && (n.find(want) == 0 || want.find(n) == 0)) { appid = it.value("id", (int64_t)0); break; }
            }
        }
    } catch (...) {}
    if (!appid) return true;                               // not on Steam - nothing found, not an error
    auto sp = HttpDo(L"GET", MetaUrl("steamspy", "/api.php?request=appdetails&appid=" + std::to_string(appid), testBase), {}, "");
    try {
        auto j = nlohmann::json::parse(sp.body);
        if (sp.status == 200 && j.contains("tags") && j["tags"].is_object()) {
            std::vector<std::pair<int64_t, std::string>> tags;
            for (auto& [k, v] : j["tags"].items()) tags.push_back({v.is_number() ? v.get<int64_t>() : 0, k});
            std::sort(tags.begin(), tags.end(), [](auto& a, auto& b) { return a.first > b.first; });
            for (size_t i = 0; i < tags.size() && i < 14 && out.size() < 6; i++) AddGenre(out, tags[i].second);
        }
    } catch (...) {}
    if (out.empty()) {                                     // SteamSpy down: the store's own (broad) genres
        auto ad = HttpDo(L"GET", MetaUrl("steam", "/api/appdetails?appids=" + std::to_string(appid) + "&filters=genres", testBase), {}, "");
        try {
            auto j = nlohmann::json::parse(ad.body);
            auto& d = j[std::to_string(appid)];
            if (d.value("success", false) && d["data"].contains("genres"))
                for (auto& x : d["data"]["genres"]) AddGenre(out, x.value("description", std::string()));
        } catch (...) {}
    }
    return true;
}

// --- the worker
enum MetaJobType { META_AUTO, META_SEARCH, META_APPLY, META_TEST, META_GENRES, META_REFRESH };
struct MetaJob { MetaJobType type; std::string gameId, query; int64_t igdbId = 0; int steamAppId = 0; };
struct MetaResult { MetaJobType type; std::string gameId, err; nlohmann::json meta; std::vector<MetaCandidate> cands; bool ok = false; std::vector<std::string> genres; };
static std::mutex              g_metaMx;
static std::condition_variable g_metaCv;
static std::deque<MetaJob>     g_metaJobs;
static std::vector<MetaResult> g_metaResults;
static bool                    g_metaThreadUp = false;
static MetaCreds               g_metaCreds;           // copy of the keys for the worker
static std::atomic<int>        g_metaBusy{0};
static std::string             g_metaStatus;          // last test / error, shown in Settings

static void MetaWorker() {
    Igdb ig;
    for (;;) {
        MetaJob j;
        {
            std::unique_lock<std::mutex> lk(g_metaMx);
            g_metaCv.wait(lk, [] { return !g_metaJobs.empty(); });
            j = g_metaJobs.front(); g_metaJobs.pop_front();
            if (ig.c.clientId != g_metaCreds.clientId || ig.c.secret != g_metaCreds.secret || ig.c.testBase != g_metaCreds.testBase) ig.token.clear();
            ig.c = g_metaCreds;
            g_metaBusy++;
        }
        MetaResult r; r.type = j.type; r.gameId = j.gameId; ig.err.clear();
        if (j.type == META_TEST) {
            std::vector<MetaCandidate> c;
            r.ok = ig.Search("Phantom Blade Zero", c);
            r.err = r.ok ? Fmt("Connected - IGDB answered (%d results for \"Phantom Blade Zero\")", (int)c.size()) : ig.err;
            if (r.ok && !ig.c.sgdb.empty()) {
                auto sr = HttpDo(L"GET", MetaUrl("sgdb", "/api/v2/search/autocomplete/" + UrlEnc("Phantom Blade Zero"), ig.c.testBase), {L"Authorization: Bearer " + U2W(ig.c.sgdb)}, "");
                r.err += sr.status == 200 ? ", SteamGridDB OK" : sr.status == 401 ? ", but SteamGridDB rejected the API key" : ", but SteamGridDB isn't reachable";
            }
        } else if (j.type == META_GENRES) {
            Sleep(400);                                    // be gentle with Steam
            r.ok = SteamGenres(j.query, ig.c.testBase, r.genres, r.err);
        } else if (j.type == META_SEARCH) {
            r.ok = ig.Search(j.query, r.cands); if (!r.ok) r.err = ig.err;
        } else {
            int64_t id = j.igdbId;
            bool automatic = j.type == META_AUTO, sure = true;
            if (automatic) {
                std::vector<MetaCandidate> c;
                if (!ig.Search(j.query, c)) r.err = ig.err;
                else {
                    id = BestMatch(j.query, c, sure);
                    if (!id) { r.ok = true; r.meta = {{"igdbId", -1}, {"query", j.query}, {"auto", true}, {"fetched", NowUnix()}}; }
                }
            }
            if (id > 0 && r.err.empty()) {
                r.ok = FetchGameMeta(ig, id, j.gameId, j.query, automatic || j.type == META_REFRESH, r.meta, r.err, j.steamAppId);
                if (r.ok && !sure) r.meta["unsure"] = true;            // Info tab asks "Is this the right game?"
            }
        }
        {
            std::lock_guard<std::mutex> lk(g_metaMx);
            g_metaResults.push_back(std::move(r));
            g_metaBusy--;
        }
    }
}

static void QueueMeta(MetaJob j) {
    if (!j.steamAppId) if (Game* g = FindGame(j.gameId)) j.steamAppId = g->steamAppId;
    std::lock_guard<std::mutex> lk(g_metaMx);
    g_metaCreds = {S.igdbClientId, S.igdbSecret, S.sgdbKey, S.metaTestBase};
    if (!g_metaThreadUp) { g_metaThreadUp = true; std::thread(MetaWorker).detach(); }
    if (j.type == META_AUTO || j.type == META_REFRESH || j.type == META_GENRES) g_metaJobs.push_back(j); else g_metaJobs.push_front(j);   // what you clicked goes first
    g_metaCv.notify_one();
}

static bool MetaReady() { return !S.igdbClientId.empty() && !S.igdbSecret.empty(); }

// --- art textures (WIC decodes jpg/png/webp)
// The cover's strongest colour: hue buckets weighted by saturation, the busiest one wins, pushed to a usable brightness.
static bool DominantColor(const uint32_t* px, size_t n, float out[3]) {
    double sum[12][3] = {}, wsum[12] = {};
    size_t step = std::max<size_t>(1, n / 20000);
    for (size_t i = 0; i < n; i += step) {
        uint32_t c = px[i];
        float b = (c & 255) / 255.f, g = ((c >> 8) & 255) / 255.f, r = ((c >> 16) & 255) / 255.f, hh, ss, vv;
        ImGui::ColorConvertRGBtoHSV(r, g, b, hh, ss, vv);
        if (ss < 0.25f || vv < 0.20f) continue;
        double wgt = ss * ss * vv;
        int k = std::min(11, (int)(hh * 12));
        sum[k][0] += r * wgt; sum[k][1] += g * wgt; sum[k][2] += b * wgt; wsum[k] += wgt;
    }
    int best = -1; for (int k = 0; k < 12; k++) if (wsum[k] > 0 && (best < 0 || wsum[k] > wsum[best])) best = k;
    if (best < 0 || wsum[best] < n / step * 0.01) return false;            // grey / black-and-white cover
    float r = (float)(sum[best][0] / wsum[best]), g = (float)(sum[best][1] / wsum[best]), b = (float)(sum[best][2] / wsum[best]), hh, ss, vv;
    ImGui::ColorConvertRGBtoHSV(r, g, b, hh, ss, vv);
    ss = std::clamp(ss * 1.15f, 0.55f, 0.95f); vv = std::clamp(vv, 0.78f, 1.0f);
    ImGui::ColorConvertHSVtoRGB(hh, ss, vv, out[0], out[1], out[2]);
    return true;
}

// A whole colour scheme from a game's art: the art's main hue tints the dark backgrounds, its strongest
// colour becomes the accent. out: accent, bg, panel, panel2, text, dim.
static bool GamePalette(const uint32_t* px, size_t n, float out[6][3]) {
    double hw[36] = {}, aw[36] = {}, ac[36][3] = {}, sat = 0, val = 0, cnt = 0;
    size_t step = std::max<size_t>(1, n / 12000);
    for (size_t i = 0; i < n; i += step) {
        uint32_t c = px[i];
        float b = (c & 255) / 255.f, g = ((c >> 8) & 255) / 255.f, r = ((c >> 16) & 255) / 255.f, hh, ss, vv;
        ImGui::ColorConvertRGBtoHSV(r, g, b, hh, ss, vv);
        sat += ss; val += vv; cnt++;
        int k = std::min(35, (int)(hh * 36));
        if (ss > 0.15f && vv > 0.12f) hw[k] += ss * vv;
        if (ss > 0.30f && vv > 0.30f) { double w = ss * ss * vv; aw[k] += w; ac[k][0] += r * w; ac[k][1] += g * w; ac[k][2] += b * w; }
    }
    if (cnt < 16) return false;
    auto peak = [](const double* hist) { int best = -1; double bw = 0;
        for (int k = 0; k < 36; k++) { double w = hist[k] + 0.5 * (hist[(k + 35) % 36] + hist[(k + 1) % 36]); if (w > bw) { bw = w; best = k; } }
        return best; };
    float meanS = (float)(sat / cnt), meanV = (float)(val / cnt);
    int dom = peak(hw), ak = peak(aw);
    float H = dom >= 0 ? (dom + 0.5f) / 36.0f : 0.6f;
    float tint = dom >= 0 ? std::clamp(meanS * 1.1f, 0.16f, 0.55f) : 0.03f;
    if (ak >= 0 && aw[ak] > cnt * 0.002) {
        float r = (float)(ac[ak][0] / aw[ak]), g = (float)(ac[ak][1] / aw[ak]), b = (float)(ac[ak][2] / aw[ak]), hh, ss, vv;
        ImGui::ColorConvertRGBtoHSV(r, g, b, hh, ss, vv);
        ImGui::ColorConvertHSVtoRGB(hh, std::clamp(ss * 1.1f, 0.55f, 0.95f), std::clamp(vv, 0.80f, 1.0f), out[0][0], out[0][1], out[0][2]);
    } else ImGui::ColorConvertHSVtoRGB(H, dom >= 0 ? 0.25f : 0.0f, 0.92f, out[0][0], out[0][1], out[0][2]);   // black-and-white art
    float bv = std::clamp(0.055f + meanV * 0.08f, 0.06f, 0.11f);
    ImGui::ColorConvertHSVtoRGB(H, tint, bv, out[1][0], out[1][1], out[1][2]);
    ImGui::ColorConvertHSVtoRGB(H, tint * 0.95f, bv + 0.035f, out[2][0], out[2][1], out[2][2]);
    ImGui::ColorConvertHSVtoRGB(H, tint * 0.85f, bv + 0.085f, out[3][0], out[3][1], out[3][2]);
    ImGui::ColorConvertHSVtoRGB(H, 0.05f, 0.94f, out[4][0], out[4][1], out[4][2]);
    ImGui::ColorConvertHSVtoRGB(H, 0.13f, 0.64f, out[5][0], out[5][1], out[5][2]);
    return true;
}

static ID3D11ShaderResourceView* LoadImageTexture(const fs::path& file, int& w, int& h, int maxSide, float* accentOut = nullptr, bool* accentOk = nullptr,
                                                  float (*palOut)[3] = nullptr, bool* palOk = nullptr) {
    IWICImagingFactory* fac = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&fac)) || !fac) return nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* fr = nullptr; IWICBitmapScaler* sc = nullptr; IWICFormatConverter* cv = nullptr;
    if (SUCCEEDED(fac->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)) && SUCCEEDED(dec->GetFrame(0, &fr))) {
        UINT iw = 0, ih = 0; fr->GetSize(&iw, &ih);
        IWICBitmapSource* src = fr;
        if (iw && ih && (int)std::max(iw, ih) > maxSide) {
            double f = (double)maxSide / std::max(iw, ih);
            UINT nw = std::max(1u, (UINT)(iw * f)), nh = std::max(1u, (UINT)(ih * f));
            if (SUCCEEDED(fac->CreateBitmapScaler(&sc)) && SUCCEEDED(sc->Initialize(fr, nw, nh, WICBitmapInterpolationModeFant))) { src = sc; iw = nw; ih = nh; }
        }
        if (iw && ih && SUCCEEDED(fac->CreateFormatConverter(&cv)) &&
            SUCCEEDED(cv->Initialize(src, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) {
            std::vector<uint32_t> px((size_t)iw * ih);
            if (SUCCEEDED(cv->CopyPixels(nullptr, iw * 4, (UINT)(px.size() * 4), (BYTE*)px.data()))) {
                srv = TextureFromBGRA(px.data(), (int)iw, (int)ih); w = (int)iw; h = (int)ih;
                if (accentOut && accentOk) *accentOk = DominantColor(px.data(), px.size(), accentOut);
                if (palOut && palOk) *palOk = GamePalette(px.data(), px.size(), palOut);
            }
        }
    }
    if (cv) cv->Release();
    if (sc) sc->Release();
    if (fr) fr->Release();
    if (dec) dec->Release();
    fac->Release();
    return srv;
}

static void ReleaseArt(Game& g) {
    if (g.coverTex) { TrashTexture(g.coverTex); g.coverTex = nullptr; }
    if (g.bannerTex) { TrashTexture(g.bannerTex); g.bannerTex = nullptr; }
    g.artTried = false;
}

static void EnsureArt(Game& g) {
    if (g.artTried) return;
    g.artTried = true;
    std::string c = g.meta.is_object() ? g.meta.value("cover", std::string()) : std::string();
    std::string b = g.meta.is_object() ? g.meta.value("banner", std::string()) : std::string();
    if (!g.customCover.empty()) c = g.customCover;          // your own pictures win
    if (!g.customBanner.empty()) b = g.customBanner;
    std::error_code ec;
    // the game theme comes from the big art (or the cover when there's none)
    bool bannerOk = !b.empty() && fs::exists(ArtDir() / U2W(b), ec);
    if (!c.empty() && fs::exists(ArtDir() / U2W(c), ec)) g.coverTex = LoadImageTexture(ArtDir() / U2W(c), g.coverW, g.coverH, 600, g.coverAccent, &g.hasCoverAccent,
                                                                                         bannerOk ? nullptr : g.thPal, &g.hasThPal);
    if (bannerOk) g.bannerTex = LoadImageTexture(ArtDir() / U2W(b), g.bannerW, g.bannerH, 1920, nullptr, nullptr, g.thPal, &g.hasThPal);
}

// Search results for the "pick the right game" window
static std::vector<MetaCandidate> g_metaPick;
static std::string g_metaPickFor, g_metaPickQuery, g_metaPickErr;
static bool g_metaPickBusy = false, g_openMetaPick = false;
static std::unordered_map<std::string, ULONGLONG> g_metaRetryAt;   // failed automatic lookups wait before trying again

static void DeleteArtFiles(const nlohmann::json& meta) {
    if (!meta.is_object()) return;
    for (const char* k : {"cover", "banner"}) { std::string f = meta.value(k, std::string()); if (!f.empty()) DeleteFileW((ArtDir() / U2W(f)).c_str()); }
}

static bool MetaWorking() { std::lock_guard<std::mutex> lk(g_metaMx); return g_metaBusy > 0 || !g_metaJobs.empty(); }

// Main thread: take in finished results, and queue lookups for games that need one.
static void TickMeta() {
    std::vector<MetaResult> res;
    { std::lock_guard<std::mutex> lk(g_metaMx); res.swap(g_metaResults); }
    bool dirty = false;
    for (auto& r : res) {
        if (r.type == META_TEST) { g_metaStatus = r.err; PushToast(r.ok ? r.err : "Game info: " + r.err, r.ok ? 1 : 2); continue; }
        if (r.type == META_GENRES) {
            if (Game* gg = FindGame(r.gameId)) {
                gg->genresQueued = false;
                if (r.ok) { gg->genresChecked = NowUnix(); if (!gg->genresManual && !r.genres.empty()) gg->genres = r.genres; dirty = true; }
            }
            continue;
        }
        if (r.type == META_SEARCH) {
            g_metaPickBusy = false; g_metaPick = r.cands;
            g_metaPickErr = r.ok ? (r.cands.empty() ? "Nothing found - try a shorter or different name" : "") : r.err;
            continue;
        }
        Game* g = FindGame(r.gameId);
        if (!g) continue;
        g->metaQueued = false;
        if (!r.ok) {
            g_metaStatus = r.err;
            g_metaRetryAt[g->id] = GetTickCount64() + 15 * 60 * 1000ULL;     // try again in 15 minutes
            if (r.type == META_APPLY) PushToast("Game info for " + g->name + ": " + r.err, 2);
            continue;
        }
        g_metaRetryAt.erase(g->id);
        DeleteArtFiles(g->meta);                 // new files have new names; the old ones go
        g->meta = r.meta;
        ReleaseArt(*g);
        if (!g->genresManual) { auto gn = GenresFromMeta(g->meta); if (!gn.empty()) { g->genres = gn; g->genresChecked = NowUnix(); } }
        if (!g->steamAppIdManual && g->meta.value("steamAppId", 0) > 0 && g->steamAppId != g->meta.value("steamAppId", 0)) g->steamAppId = g->meta.value("steamAppId", 0);
        dirty = true;
        if (r.type == META_APPLY) PushToast("Game info updated: " + r.meta.value("name", g->name), 1);
    }
    if (dirty) SaveLibrary();

    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 5000;
    // genres: from game info when there is some, else a key-free Steam lookup (one game at a time)
    {
        bool busy = false; for (auto& g : G) busy |= g.genresQueued;
        for (auto& g : G) {
            if (busy) break;
            if (g.genresManual || !g.genres.empty() || g.genresQueued) continue;
            if (g.genresChecked && NowUnix() - g.genresChecked < 7 * 86400) continue;      // nothing found: try again in a week
            auto fromMeta = GenresFromMeta(g.meta);
            if (!fromMeta.empty()) { g.genres = fromMeta; g.genresChecked = NowUnix(); SaveLibrary(); continue; }
            if (g.metaQueued || (MetaReady() && !g.meta.is_object())) continue;          // IGDB first if it's set up
            g.genresQueued = true; busy = true;
            QueueMeta({META_GENRES, g.id, g.meta.is_object() && !g.meta.value("name", std::string()).empty() ? g.meta.value("name", std::string()) : g.name, 0});
        }
    }
    if (!MetaReady()) return;
    // older game info has no "themes" (Horror lives there): refresh those once, quietly
    for (auto& g : G) {
        if (g.metaQueued || !g.meta.is_object() || g.meta.value("igdbId", (int64_t)0) <= 0 || g.meta.contains("themes")) continue;
        g.metaQueued = true;
        QueueMeta({META_REFRESH, g.id, g.meta.value("query", g.name), g.meta.value("igdbId", (int64_t)0)});
        break;
    }
    for (auto& g : G) {
        if (g.metaQueued) continue;
        auto ra = g_metaRetryAt.find(g.id);
        if (ra != g_metaRetryAt.end() && now < ra->second) continue;
        bool need = !g.meta.is_object();
        // renamed a game whose info was found automatically? look it up again under the new name
        if (!need && g.meta.value("auto", false) && g.meta.value("query", g.name) != g.name) need = true;
        if (!need) continue;
        g.metaQueued = true;
        QueueMeta({META_AUTO, g.id, g.name, 0});
    }
}

static void OpenMetaSearch(Game& g) {
    g_metaPickFor = g.id;
    g_metaPickQuery = g.meta.is_object() && !g.meta.value("name", std::string()).empty() ? g.meta.value("name", std::string()) : g.name;
    g_metaPick.clear(); g_metaPickErr.clear();
    g_metaPickBusy = true;
    QueueMeta({META_SEARCH, g.id, g_metaPickQuery, 0});
    g_openMetaPick = true;
}

static void DrawGameIcon(ImDrawList* dl, Game& g, ImVec2 p, float size, float round) {
    if (S.showIcons && !g.iconTried) {
        g.iconTried = true;
        std::wstring exe = ExpandEnv(U2W(g.exe));
        std::error_code ec;
        if (!exe.empty() && fs::exists(exe, ec)) g.icon = LoadExeIcon(exe);
    }
    ImVec2 q(p.x + size, p.y + size);
    if (S.showCovers) EnsureArt(g);
    if (S.showCovers && g.coverTex && g.coverW > 0 && g.coverH > 0) {     // cover art, cropped to a square
        float ar = (float)g.coverW / (float)g.coverH;
        ImVec2 uv0(0, 0), uv1(1, 1);
        if (ar < 1) { uv0.y = (1 - ar) * 0.30f; uv1.y = uv0.y + ar; }    // portrait: keep the upper part (titles sit there)
        else { float u = 1 / ar; uv0.x = (1 - u) * 0.5f; uv1.x = uv0.x + u; }
        dl->AddImageRounded((ImTextureID)(intptr_t)g.coverTex, p, q, uv0, uv1, IM_COL32_WHITE, round);
        return;
    }
    if (S.showIcons && g.icon) {
        dl->AddRectFilled(p, q, U32(Mix(V4(S.panel2), V4(S.text), 0.04f)), round);
        float pad = size * 0.10f;
        dl->AddImageRounded((ImTextureID)(intptr_t)g.icon, ImVec2(p.x + pad, p.y + pad), ImVec2(q.x - pad, q.y - pad),
                            ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, round * 0.6f);
    } else {
        dl->AddRectFilled(p, q, NameColor(g.name), round);
        std::wstring wn = U2W(g.name);
        std::string letter = wn.empty() ? "?" : W2U(std::wstring(1, (wchar_t)towupper(wn[0])));
        ImFont* f = size > Sc(48) ? F_Huge : F_Bold;
        float fs_ = size > Sc(48) ? f->FontSize : std::min(f->FontSize, size * 0.62f);
        ImVec2 ts = f->CalcTextSizeA(fs_, FLT_MAX, 0, letter.c_str());
        dl->AddText(f, fs_, ImVec2(p.x + (size - ts.x) * 0.5f, p.y + (size - ts.y) * 0.5f), IM_COL32(255, 255, 255, 235), letter.c_str());
    }
}

static bool AccentButton(const char* label, const ImVec2& size = ImVec2(0, 0)) {
    ImVec4 ac = V4(S.accent);
    ImGui::PushStyleColor(ImGuiCol_Button, ac);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(ac, ImVec4(1, 1, 1, 1), 0.12f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, Mix(ac, ImVec4(0, 0, 0, 1), 0.15f));
    ImGui::PushStyleColor(ImGuiCol_Text, OnAccent());
    ImGui::PushStyleColor(ImGuiCol_Border, ac);
    bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor(5);
    return r;
}

static bool DangerButton(const char* label, const ImVec2& size = ImVec2(0, 0)) {
    ImVec4 red(0.86f, 0.24f, 0.27f, 1);
    ImGui::PushStyleColor(ImGuiCol_Button, Mix(V4(S.panel2), red, 0.25f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(V4(S.panel2), red, 0.6f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, red);
    bool r = ImGui::Button(label, size);
    ImGui::PopStyleColor(3);
    return r;
}

static std::string Titled(const char* t) {          // "BACK UP ANTI OCD" -> "Back up anti ocd" for Ink
    std::string o(t); bool first = true;
    for (auto& ch : o) { if (isalpha((unsigned char)ch)) { ch = first ? (char)toupper((unsigned char)ch) : (char)tolower((unsigned char)ch); first = false; } }
    for (const char* keep : {"ANTI OCD", "OBS", "IGDB", "SteamGridDB", "HowLongToBeat", "Google", "Drive", "Windows", "Steam"}) {
        std::string lk = keep, lo = lk; for (auto& ch : lo) ch = (char)tolower((unsigned char)ch);
        std::string lower = o; for (auto& ch : lower) ch = (char)tolower((unsigned char)ch);
        for (size_t at = lower.find(lo); at != std::string::npos; at = lower.find(lo, at + 1)) o.replace(at, lk.size(), lk);
    }
    if (o.rfind("Anti ocd", 0) == 0) o.replace(0, 8, "ANTI OCD");
    return o;
}
static std::string g_setJump, g_setFlash; static ULONGLONG g_setFlashAt = 0;     // Settings search: jump to a section
static void SectionLabel(const char* t) {
    if (!g_setJump.empty() && g_setJump == t) { ImGui::SetScrollHereY(0.0f); g_setJump.clear(); g_setFlash = t; g_setFlashAt = GetTickCount64(); }
    if (!g_setFlash.empty() && g_setFlash == t) {          // the section you jumped to lights up for a moment
        float k = 1.0f - (GetTickCount64() - g_setFlashAt) / 1600.0f;
        if (k <= 0) g_setFlash.clear();
        else { ImVec2 p = ImGui::GetCursorScreenPos(); ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x - Sc(8), p.y - Sc(3)), ImVec2(p.x + ImGui::GetContentRegionAvail().x, p.y + ImGui::GetFontSize() + Sc(5)), U32(ImVec4(S.accent[0], S.accent[1], S.accent[2], 0.28f * k)), Sc(3)); }
    }
    if (Ink()) {      // a small heading with a hairline running to the edge
        ImGui::PushFont(F_Bold);
        std::string tt = Titled(t);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::TextUnformatted(tt.c_str());
        float tw = ImGui::CalcTextSize(tt.c_str()).x, y = p.y + ImGui::GetFontSize() * 0.55f;
        float x1 = p.x + tw + Sc(10), x2 = p.x + ImGui::GetContentRegionAvail().x;
        if (x2 > x1) ImGui::GetWindowDrawList()->AddLine(ImVec2(x1, y), ImVec2(x2, y), U32(Mix(V4(S.bg), V4(S.text), 0.14f)), 1.0f);
        ImGui::PopFont();
        return;
    }
    ImGui::PushFont(F_Small);
    ImGui::PushStyleColor(ImGuiCol_Text, V4(S.dim));
    ImGui::TextUnformatted(t);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// width 0: up to the right edge (then nothing may follow on the same line, or an auto-sized window keeps growing)
static bool PathField(const char* id, const char* hint, std::string* value, bool folder, const wchar_t* title, float width = 0, const wchar_t* filter = nullptr) {
    bool changed = false;
    float bw = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2;
    ImGui::SetNextItemWidth(width > 0 ? std::max(Sc(80), width - bw - ImGui::GetStyle().ItemSpacing.x) : -bw - ImGui::GetStyle().ItemSpacing.x);
    changed |= ImGui::InputTextWithHint(id, hint, value);
    ImGui::SameLine();
    ImGui::PushID(id);
    if (ImGui::Button("Browse...")) {
        std::string r = folder ? PickFolder(g_hwnd, *value, title) : filter ? PickFileOpen(g_hwnd, filter, title) : PickExe(g_hwnd);
        if (!r.empty()) { *value = r; changed = true; }
    }
    ImGui::PopID();
    return changed;
}

// ---------------------------------------------------- add from running programs
static void BeginModalCentered(float w);
struct RunningProc {
    std::wstring path;
    std::string pathU8, title, exeName;
    bool windowed = false, inLibrary = false;
    ID3D11ShaderResourceView* icon = nullptr;
    bool iconTried = false;
};
static std::vector<RunningProc> g_running;
static bool        g_openRunning = false;
static bool        g_runShowAll = false;
static std::string g_runSearch;
static double      g_runScanTime = -100.0;
static int         g_runUnreadable = 0;

static BOOL CALLBACK CollectWindowTitles(HWND h, LPARAM lp) {
    auto* titles = (std::unordered_map<DWORD, std::wstring>*)lp;
    if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    if (GetWindowLongW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    int cloaked = 0;
    DwmGetWindowAttribute(h, 14 /*DWMWA_CLOAKED*/, &cloaked, sizeof(cloaked));
    if (cloaked) return TRUE;
    wchar_t t[256];
    if (GetWindowTextW(h, t, 256) <= 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid && !titles->count(pid)) (*titles)[pid] = t;
    return TRUE;
}

static void ReleaseRunningIcons() {
    for (auto& r : g_running) if (r.icon) { TrashTexture(r.icon); r.icon = nullptr; }
}

static void ScanRunning() {
    ReleaseRunningIcons();
    g_running.clear();
    g_runUnreadable = 0;
    g_runScanTime = ImGui::GetTime();

    std::unordered_map<DWORD, std::wstring> titles;
    EnumWindows(CollectWindowTitles, (LPARAM)&titles);

    wchar_t winDir[MAX_PATH]; GetWindowsDirectoryW(winDir, MAX_PATH);
    std::wstring winLower = LowerW(winDir) + L"\\";
    DWORD self = GetCurrentProcessId();
    std::unordered_map<std::wstring, size_t> byPath;

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe{}; pe.dwSize = sizeof(pe);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == self || pe.th32ProcessID == 0) continue;
            auto tit = titles.find(pe.th32ProcessID);
            bool hasWin = tit != titles.end();
            if (!hasWin && !g_runShowAll) continue;
            std::wstring path;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
            if (h) {
                wchar_t buf[MAX_PATH * 4]; DWORD sz = MAX_PATH * 4;
                if (QueryFullProcessImageNameW(h, 0, buf, &sz)) path = buf;
                CloseHandle(h);
            }
            if (path.empty()) { if (hasWin) g_runUnreadable++; continue; }
            std::wstring lower = LowerW(path);
            if (lower.rfind(winLower, 0) == 0) continue;                       // Windows' own programs
            if (LowerW(fs::path(path).extension().wstring()) != L".exe") continue;
            auto it = byPath.find(lower);
            if (it != byPath.end()) {
                RunningProc& r = g_running[it->second];
                if (hasWin && r.title.empty()) { r.title = W2U(tit->second); r.windowed = true; }
                continue;
            }
            RunningProc r;
            r.path = path;
            r.pathU8 = W2U(path);
            r.exeName = W2U(pe.szExeFile);
            r.windowed = hasWin;
            if (hasWin) r.title = W2U(tit->second);
            for (auto& g : G) if (NormPath(g.exe) == lower) { r.inLibrary = true; break; }
            byPath[lower] = g_running.size();
            g_running.push_back(std::move(r));
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    std::sort(g_running.begin(), g_running.end(), [](const RunningProc& a, const RunningProc& b) {
        if (a.windowed != b.windowed) return a.windowed;
        if (a.inLibrary != b.inLibrary) return !a.inLibrary;
        std::string an = LowerU(a.title.empty() ? a.exeName : a.title), bn = LowerU(b.title.empty() ? b.exeName : b.title);
        return an < bn;
    });
}

static void DrawRunningPicker() {
    if (g_openRunning) {
        ImGui::OpenPopup("Add from running programs");
        g_openRunning = false;
        g_runSearch.clear();
        g_runScanTime = -100.0;
    }
    BeginModalCentered(Sc(660));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (ImGui::BeginPopupModal("Add from running programs", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        if (ImGui::GetTime() - g_runScanTime > 3.0) ScanRunning();

        ImGui::TextDisabled("Start your game, then pick it here - its .exe path is filled in for you.");
        ImGui::Dummy(ImVec2(0, Sc(2)));
        float rbw = ImGui::CalcTextSize("Refresh").x + ImGui::GetStyle().FramePadding.x * 2;
        ImGui::SetNextItemWidth(Sc(616) - rbw - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##runsearch", "Search by name or path...", &g_runSearch);
        ImGui::SameLine();
        if (ImGui::Button("Refresh")) ScanRunning();
        if (ImGui::Checkbox("Show background programs too (no window)", &g_runShowAll)) ScanRunning();

        std::string q = LowerU(g_runSearch);
        std::string chosenPath, chosenName;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(S.panel));
        ImGui::BeginChild("##runlist", ImVec2(Sc(616), Sc(360)), ImGuiChildFlags_None);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        int shown = 0;
        float rowH = Sc(50), iconSz = Sc(32);
        for (size_t i = 0; i < g_running.size(); i++) {
            RunningProc& r = g_running[i];
            if (!q.empty() && LowerU(r.title).find(q) == std::string::npos && LowerU(r.exeName).find(q) == std::string::npos
                && LowerU(r.pathU8).find(q) == std::string::npos) continue;
            shown++;
            ImGui::PushID((int)i);
            ImVec2 p = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x;
            ImGui::BeginDisabled(r.inLibrary);
            if (ImGui::Selectable("##run", false, 0, ImVec2(w, rowH))) {
                chosenPath = r.pathU8;
                chosenName = r.title;
            }
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s", r.pathU8.c_str());
            if (!r.iconTried) { r.iconTried = true; r.icon = LoadExeIcon(r.path); }
            float x = p.x + Sc(10), cy = p.y + rowH * 0.5f;
            if (r.icon) dl->AddImage((ImTextureID)(intptr_t)r.icon, ImVec2(x, cy - iconSz * 0.5f), ImVec2(x + iconSz, cy + iconSz * 0.5f));
            else dl->AddRectFilled(ImVec2(x, cy - iconSz * 0.5f), ImVec2(x + iconSz, cy + iconSz * 0.5f), U32(V4(S.panel2)), Sc(6));
            x += iconSz + Sc(12);
            float right = p.x + w - Sc(12);
            const char* tag = r.inLibrary ? "In library" : "Add";
            ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, tag);
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(right - ts.x, cy - ts.y * 0.5f),
                        U32(r.inLibrary ? V4(S.dim) : V4(S.accent)), tag);
            right -= ts.x + Sc(12);
            ImGui::PushClipRect(ImVec2(x, p.y), ImVec2(right, p.y + rowH), true);
            std::string title = r.title.empty() ? r.exeName : r.title;
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(x, cy - F_Bold->FontSize + Sc(1)), U32(r.inLibrary ? V4(S.dim) : V4(S.text)), title.c_str());
            std::string sub = r.title.empty() ? r.pathU8 : r.exeName + "   " + r.pathU8;
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(x, cy + Sc(2)), U32(V4(S.dim)), sub.c_str());
            ImGui::PopClipRect();
            ImGui::PopID();
        }
        if (!shown) {
            ImGui::Dummy(ImVec2(0, Sc(20)));
            ImGui::Indent(Sc(16));
            ImGui::TextDisabled(g_running.empty() ? "No programs found. Start the game and press Refresh." : "Nothing matches your search.");
            ImGui::Unindent(Sc(16));
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        if (g_runUnreadable > 0) {
            ImGui::PushFont(F_Small);
            ImGui::TextDisabled("%d window%s couldn't be read (running as administrator). Run ANTI OCD as admin to see %s, or use Browse.",
                                g_runUnreadable, g_runUnreadable == 1 ? "" : "s", g_runUnreadable == 1 ? "it" : "them");
            ImGui::PopFont();
        }
        ImGui::Dummy(ImVec2(0, Sc(4)));
        if (ImGui::Button("Browse for .exe instead...")) {
            ImGui::CloseCurrentPopup();
            ReleaseRunningIcons(); g_running.clear();
            std::string exe = PickExe(g_hwnd);
            if (!exe.empty()) AddGameFromExe(exe, true);
        }
        ImGui::SameLine();
        float bw = Sc(110);
        ImGui::SetCursorPosX(ContentRightLocal() - bw);
        bool cancel = ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape);
        if (!chosenPath.empty() || cancel) {
            ImGui::CloseCurrentPopup();
            ReleaseRunningIcons(); g_running.clear();
            if (!chosenPath.empty()) AddGameFromExe(chosenPath, true, chosenName);
        }
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleVar();
    }
}

// The "+ Add Game" choice menu (call right after the button)
static void AddGameMenu(const char* popupId) {
    if (ImGui::BeginPopup(popupId)) {
        if (ImGui::MenuItem("Browse for .exe...")) {
            ImGui::CloseCurrentPopup();
            std::string exe = PickExe(g_hwnd);
            if (!exe.empty()) AddGameFromExe(exe, true);
        }
        if (ImGui::MenuItem("From running programs...")) g_openRunning = true;
        if (ImGui::MenuItem("Scan this PC for games...")) g_openScan = true;
        ImGui::Separator();
        ImGui::TextDisabled("Tip: you can also drag .exe files onto the window");
        ImGui::EndPopup();
    }
}

// ------------------------------------------------------------------ rating
static ImVec4 RatingColor(int r) {
    float t = std::clamp((r - 1) / 9.0f, 0.0f, 1.0f);
    ImVec4 red(0.91f, 0.30f, 0.30f, 1), amber(0.97f, 0.70f, 0.18f, 1), green(0.22f, 0.76f, 0.42f, 1);
    return t < 0.5f ? Mix(red, amber, t * 2.0f) : Mix(amber, green, (t - 0.5f) * 2.0f);
}

static void SetRating(Game& g, int r) {
    g.rating = std::clamp(r, 0, 10);
    SaveLibrary();
    if (g.rating) PushToast(Fmt("Rated %s %d/10", g.name.c_str(), g.rating), 1);
    else PushToast("Rating cleared for " + g.name, 0);
}

// Small coloured "8" badge used in the game list
static float DrawRatingBadge(ImDrawList* dl, int r, float rightX, float cy) {
    std::string t = std::to_string(r);
    ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, t.c_str());
    float h = F_Small->FontSize + Sc(6), w = std::max(h, ts.x + Sc(10));
    ImVec2 a(rightX - w, cy - h * 0.5f), b(rightX, cy + h * 0.5f);
    if (Ink()) {      // just the number, in a hairline box
        dl->AddRect(a, b, U32(V4(S.text, 0.25f)), S.rounding);
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(a.x + (w - ts.x) * 0.5f, a.y + (h - ts.y) * 0.5f), U32(V4(S.text)), t.c_str());
        return w;
    }
    dl->AddRectFilled(a, b, U32(RatingColor(r)), h * 0.35f);
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(a.x + (w - ts.x) * 0.5f, a.y + (h - ts.y) * 0.5f), IM_COL32(255, 255, 255, 255), t.c_str());
    return w;
}

// Row of 10 clickable boxes. Click = rate, click the same number again = clear.
static void DrawRatingBar(Game& g) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float box = Sc(26), gap = Sc(4);
    ImVec2 p = ImGui::GetCursorScreenPos();
    int hover = 0, clicked = 0;
    for (int i = 1; i <= 10; i++) {
        ImGui::PushID(i);
        ImGui::SetCursorScreenPos(ImVec2(p.x + (i - 1) * (box + gap), p.y));
        if (ImGui::InvisibleButton("##rate", ImVec2(box, box))) clicked = i;
        if (ImGui::IsItemHovered()) { hover = i; ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
        ImGui::PopID();
    }
    if (clicked) SetRating(g, g.rating == clicked ? 0 : clicked);

    int shown = hover ? hover : g.rating;
    ImVec4 fill = RatingColor(shown);
    if (Ink()) {      // ten slim bars: filled up to the rating, the number beside them
        for (int i = 1; i <= 10; i++) {
            ImVec2 a(p.x + (i - 1) * (box + gap), p.y + box * 0.5f - Sc(3)), b(a.x + box, a.y + Sc(6));
            bool on = i <= shown;
            ImVec4 c = on ? (hover ? V4(S.text, 0.6f) : V4(S.text)) : V4(S.text, 0.12f);
            dl->AddRectFilled(a, b, U32(c));
        }
        ImGui::SetCursorScreenPos(p);
        ImGui::Dummy(ImVec2(10 * box + 9 * gap, box));
        ImGui::SameLine(0, Sc(12));
        ImGui::PushFont(F_Small);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (box - F_Small->FontSize) * 0.5f);
        if (hover && hover == g.rating) ImGui::TextDisabled("Click to clear rating");
        else if (hover) ImGui::Text("Rate %d/10", hover);
        else if (g.rating) ImGui::Text("%d/10", g.rating);
        else ImGui::TextDisabled("Not rated - click a bar");
        ImGui::PopFont();
        return;
    }
    for (int i = 1; i <= 10; i++) {
        ImVec2 a(p.x + (i - 1) * (box + gap), p.y), b(a.x + box, a.y + box);
        bool on = i <= shown;
        ImVec4 bg = on ? (hover ? Mix(fill, V4(S.bg), 0.15f) : fill) : Mix(V4(S.panel2), V4(S.text), IsLight() ? 0.07f : 0.06f);
        dl->AddRectFilled(a, b, U32(bg), Sc(5));
        if (!on) dl->AddRect(a, b, U32(Mix(V4(S.panel2), V4(S.text), IsLight() ? 0.18f : 0.14f)), Sc(5), 0, Sc(1));
        std::string n = std::to_string(i);
        ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, n.c_str());
        ImU32 tc = on ? IM_COL32(255, 255, 255, 255) : U32(V4(S.dim));
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(a.x + (box - ts.x) * 0.5f, a.y + (box - ts.y) * 0.5f), tc, n.c_str());
    }
    ImGui::SetCursorScreenPos(p);
    ImGui::Dummy(ImVec2(10 * box + 9 * gap, box));
    ImGui::SameLine(0, Sc(12));
    ImGui::PushFont(F_Small);
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (box - F_Small->FontSize) * 0.5f);
    if (hover && hover == g.rating) ImGui::TextDisabled("Click to clear rating");
    else if (hover) ImGui::TextColored(RatingColor(hover), "Rate %d/10", hover);
    else if (g.rating) ImGui::TextColored(RatingColor(g.rating), "Your rating: %d/10", g.rating);
    else ImGui::TextDisabled("Not rated - click a number");
    ImGui::PopFont();
}

// ------------------------------------------------------------------ sidebar
static std::string g_shelfFilter;        // "" = every game
static std::string g_genreFilter;        // "" = every genre
static bool HasShelf(const Game& g, const std::string& sh) { return std::find(g.shelves.begin(), g.shelves.end(), sh) != g.shelves.end(); }
// Playing / Beaten / Archived come from the marks: not beaten and not archived = Playing.
// While they're on, your own categories with those names are hidden (kept, back when you turn it off).
static const char* kStatusCats[3] = {"Playing", "Beaten", "Archived"};
static int StatusIndex(const std::string& name) {
    if (!S.statusCats) return -1;
    std::string l = LowerU(name);
    for (int k = 0; k < 3; k++) if (l == LowerU(kStatusCats[k])) return k;
    return -1;
}
static bool InStatus(const Game& g, int k) { return k == 0 ? (!g.beatenAt && !g.archivedAt) : k == 1 ? g.beatenAt != 0 : g.archivedAt != 0; }
static bool StatusShown(int k) { return k == 0; }      // only Playing is a category - beaten and archived are just marks on the game
static bool InShelfFilter(const Game& g, const std::string& f) { int k = StatusIndex(f); return k >= 0 ? InStatus(g, k) : HasShelf(g, f); }
static int StatusRank(const Game* g) { return g->beatenAt ? 0 : g->archivedAt ? 1 : 2; }     // ALL GAMES: beaten, then archived, then the rest
// Search with filters: "time<10h", "unplayed", "genre:horror", "rating>=7", "last>30d", "ttb<12h", "fav", "installed"...
// Words that aren't filters search the name (and genres).
static bool ParseDur(const std::string& t, int64_t& out) {          // "10h", "90m", "30min", "2d", "45s", plain number = hours
    char* e = nullptr; double v = strtod(t.c_str(), &e);
    if (e == t.c_str()) return false;
    std::string u = e;
    double mul = 3600;
    if (u == "m" || u == "min" || u == "mins") mul = 60; else if (u == "s") mul = 1; else if (u == "d") mul = 86400; else if (u == "w") mul = 604800;
    else if (!(u.empty() || u == "h" || u == "hr" || u == "hrs")) return false;
    out = (int64_t)(v * mul); return true;
}
static bool CmpOp(const std::string& tok, const char* key, std::string& op, std::string& val) {
    size_t kl = strlen(key);
    if (tok.size() <= kl || tok.compare(0, kl, key) != 0) return false;
    std::string r = tok.substr(kl);
    for (const char* o : {">=", "<=", ">", "<", "=", ":"}) if (r.rfind(o, 0) == 0) { op = o; val = r.substr(strlen(o)); return !val.empty(); }
    return false;
}
static bool Cmp(int64_t a, const std::string& op, int64_t b) {
    if (op == ">") return a > b; if (op == "<") return a < b; if (op == ">=") return a >= b; if (op == "<=") return a <= b; return a == b;
}
static bool MatchQuery(const Game& g, const std::string& query) {
    std::string q = LowerU(query);
    std::vector<std::string> words;
    { std::string cur; bool quote = false; for (char c : q) { if (c == '"') quote = !quote; else if (c == ' ' && !quote) { if (!cur.empty()) words.push_back(cur); cur.clear(); } else cur += c; } if (!cur.empty()) words.push_back(cur); }
    std::string nameWords;
    int64_t now = NowUnix();
    for (auto& w : words) {
        std::string op, val; int64_t d = 0;
        bool neg = w.size() > 1 && w[0] == '!';
        std::string t = neg ? w.substr(1) : w;
        int r = -1;                                   // -1 not a filter, 0 fails, 1 passes
        if (!S.searchFilters) r = -1;
        else if ((CmpOp(t, "time", op, val) || CmpOp(t, "played", op, val)) && ParseDur(val, d)) r = Cmp(g.totalSeconds, op, d);
        else if (CmpOp(t, "ttb", op, val) && ParseDur(val, d)) {
            int64_t tt = 0; if (g.meta.is_object() && g.meta.contains("ttb") && g.meta["ttb"].is_object()) tt = g.meta["ttb"].value("normally", (int64_t)0);
            r = tt > 0 && Cmp(tt, op, d);
        }
        else if (CmpOp(t, "last", op, val) && ParseDur(val, d)) r = g.lastPlayed && Cmp(now - g.lastPlayed, op, d);
        else if (CmpOp(t, "added", op, val) && ParseDur(val, d)) r = g.added && Cmp(now - g.added, op, d);
        else if (CmpOp(t, "rating", op, val)) r = g.rating && Cmp(g.rating, op, atoi(val.c_str()));
        else if (CmpOp(t, "sessions", op, val)) r = Cmp((int64_t)g.sessions.size(), op, atoi(val.c_str()));
        else if (CmpOp(t, "genre", op, val)) { r = 0; for (auto& ge : g.genres) if (LowerU(ge).find(val) != std::string::npos) r = 1; }
        else if (CmpOp(t, "shelf", op, val)) { r = 0; for (auto& sh : g.shelves) if (LowerU(sh).find(val) != std::string::npos) r = 1; }
        else if (t == "unplayed" || t == "new") r = g.totalSeconds == 0;
        else if (t == "played") r = g.totalSeconds > 0;
        else if (t == "fav" || t == "favorite") r = g.favorite;
        else if (t == "saves") r = !g.saveDir.empty() || !g.saveReg.empty();
        else if (t == "nosaves") r = g.saveDir.empty() && g.saveReg.empty();
        else if (t == "ach" || t == "achievements") r = g.achTotal > 0;
        else if (t == "running" || t == "playing") r = g.running;
        else if (t == "installed") { std::error_code ec; r = fs::exists(fs::path(ExpandEnv(U2W(g.exe))), ec); }
        else if (t == "recorded") r = !g.recordingsDir.empty();
        if (r == -1) { nameWords += (nameWords.empty() ? "" : " ") + w; continue; }
        if (neg) r = !r;
        if (!r) return false;
    }
    if (nameWords.empty()) return true;
    if (LowerU(g.name).find(nameWords) != std::string::npos) return true;
    for (auto& ge : g.genres) if (LowerU(ge).find(nameWords) == 0) return true;      // "horror" finds horror games
    return false;
}
static void SearchPresetsPopup() {
    if (!ImGui::BeginPopup("##searchpresets")) return;
    static std::string newName;
    if (S.searchPresets.empty()) ImGui::TextDisabled("No saved searches yet");
    for (size_t i = 0; i < S.searchPresets.size(); i++) {
        ImGui::PushID((int)i);
        if (ImGui::Selectable((S.searchPresets[i].first + "##p").c_str(), g_search == S.searchPresets[i].second, 0, ImVec2(Sc(220), 0))) { g_search = S.searchPresets[i].second; ImGui::CloseCurrentPopup(); }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", S.searchPresets[i].second.c_str());
        ImGui::SameLine(); if (ImGui::SmallButton("x")) { S.searchPresets.erase(S.searchPresets.begin() + i); SaveSettings(); ImGui::PopID(); break; }
        ImGui::PopID();
    }
    ImGui::Separator();
    ImGui::BeginDisabled(g_search.empty());
    ImGui::SetNextItemWidth(Sc(160)); ImGui::InputTextWithHint("##pname", "name", &newName);
    ImGui::SameLine();
    if (ImGui::Button("Save this search")) { S.searchPresets.push_back({newName.empty() ? g_search : newName, g_search}); newName.clear(); SaveSettings(); }
    ImGui::EndDisabled();
    ImGui::Separator();
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("Filters you can type (combine them, ! means not):");
    ImGui::TextDisabled("  time<10h  time>=30m   playtime");
    ImGui::TextDisabled("  ttb<12h               time to beat (IGDB)");
    ImGui::TextDisabled("  last>30d  added<7d    days since last played / added");
    ImGui::TextDisabled("  rating>=7  sessions>10");
    ImGui::TextDisabled("  genre:horror  shelf:backlog");
    ImGui::TextDisabled("  unplayed  played  fav  installed  saves  nosaves  ach  recorded");
    if (ImGui::Checkbox("Use filters in the search box", &S.searchFilters)) SaveSettings();
    ImGui::PopFont();
    ImGui::EndPopup();
}
static std::vector<Game*> SortedFiltered() {
    std::vector<Game*> v;
    for (auto& g : G) {
        if (!InView(g) || MarkHidden(g)) continue;
        if (!g_shelfFilter.empty() && !InShelfFilter(g, g_shelfFilter)) continue;
        if (!g_genreFilter.empty() && std::find(g.genres.begin(), g.genres.end(), g_genreFilter) == g.genres.end()) continue;
        if (MatchQuery(g, g_search)) v.push_back(&g);
    }
    if (S.steamList) {
        std::stable_sort(v.begin(), v.end(), [](Game* a, Game* b) { return LowerU(a->name) < LowerU(b->name); });
        if (S.statusCats && g_shelfFilter.empty())
            std::stable_sort(v.begin(), v.end(), [](Game* a, Game* b) { return StatusRank(a) < StatusRank(b); });
        return v;
    }
    std::stable_sort(v.begin(), v.end(), [](Game* a, Game* b) {
        if (a->running != b->running) return a->running;
        if (g_view == 2 && S.sortMode == 3 && a->archivedAt != b->archivedAt) return a->archivedAt > b->archivedAt;
        if (a->favorite != b->favorite) return a->favorite;
        switch (S.sortMode) {
            case 1: if (a->lastPlayed != b->lastPlayed) return a->lastPlayed > b->lastPlayed; break;
            case 2: if (a->totalSeconds != b->totalSeconds) return a->totalSeconds > b->totalSeconds; break;
            case 3: if (a->added != b->added) return a->added > b->added; break;
            case 4: if (a->rating != b->rating) return a->rating > b->rating; break;
            case 5: {
                double x = a->achTotal ? (double)a->achUnlocked / a->achTotal : -1, y = b->achTotal ? (double)b->achUnlocked / b->achTotal : -1;
                if (x != y) return x > y; break;
            }
        }
        return LowerU(a->name) < LowerU(b->name);
    });
    return v;
}

static int CountView(int view) {
    int n = 0;
    for (auto& g : G) if (S.oneList || ViewOf(g) == view) n++;
    return n;
}

static void ShowView(int view) {
    g_view = view;
    auto v = SortedFiltered();
    g_selectedId = v.empty() ? std::string() : v[0]->id;
}

// Archive = deleted / not installed any more: off the main list, but playtime, sessions, notes, rating, recordings
// and saves all stay (unlike Remove). Tracking and auto-record keep working if you play it again.
static void SetArchived(Game& g, bool archived) {
    std::string id = g.id, name = g.name;
    int was = g_view;
    g.archivedAt = archived ? NowUnix() : 0;
    SaveLibrary();
    if (S.oneList) {                                    // just a mark: the game stays where it is
        PushToast(archived ? name + " marked as archived" : name + ": ARCHIVED mark removed", 1);
        return;
    }
    if (archived) {
        PushToast(name + " archived - find it under Archived", 1);
        if (was != 2 && g_selectedId == id) { auto v = SortedFiltered(); g_selectedId = v.empty() ? std::string() : v[0]->id; }
    } else {
        PushToast(name + " is back in your library", 1);
        g_view = ViewOf(g);
        g_selectedId = id;
    }
}
// Beaten = you've finished it: just a mark on the game (it stays in the library, or in Archived)
static void SetBeaten(Game& g, bool beaten) {
    g.beatenAt = beaten ? NowUnix() : 0;
    SaveLibrary();
    PushToast(beaten ? g.name + " marked as beaten" : g.name + " no longer marked as beaten", 1);
}
// The BEATEN mark: a gold tag with a tick. Returns its width.
static ImU32 BeatenGold() { return IM_COL32(236, 186, 64, 255); }
static float DrawMarkTag(ImDrawList* dl, ImVec2 at, bool small, bool shadow, const char* t, ImU32 bg, ImU32 ink, bool tickMark);
static float DrawBeatenTag(ImDrawList* dl, ImVec2 at, bool small = false, bool shadow = false) {
    return DrawMarkTag(dl, at, small, shadow, "BEATEN", BeatenGold(), IM_COL32(40, 28, 6, 255), true);
}
// The ARCHIVED mark (one-list mode): grey, a little box instead of the tick
static float DrawArchivedTag(ImDrawList* dl, ImVec2 at, bool small = false, bool shadow = false) {
    return DrawMarkTag(dl, at, small, shadow, "ARCHIVED", IM_COL32(150, 156, 166, 255), IM_COL32(24, 26, 30, 255), false);
}
// The marks as a small round icon (the list): gold with a tick = beaten, grey with a bin = archived. Returns its width.
static float DrawMarkIcon(ImDrawList* dl, ImVec2 at, float d, bool beaten) {
    if (!dl) return d;
    ImVec2 c(at.x + d * 0.5f, at.y + d * 0.5f);
    float r = d * 0.5f;
    dl->AddCircleFilled(c, r, beaten ? BeatenGold() : IM_COL32(150, 156, 166, 255), 20);
    ImU32 ink = beaten ? IM_COL32(40, 28, 6, 255) : IM_COL32(24, 26, 30, 255);
    float th = std::max(1.2f, d * 0.11f);
    if (beaten) {
        ImVec2 pts[3] = {ImVec2(c.x - r * 0.45f, c.y + r * 0.02f), ImVec2(c.x - r * 0.12f, c.y + r * 0.34f), ImVec2(c.x + r * 0.48f, c.y - r * 0.34f)};
        dl->AddPolyline(pts, 3, ink, 0, th);
    } else {                                                   // a bin: lid, handle, body with two lines
        float bw = r * 0.80f, top = c.y - r * 0.30f, bot = c.y + r * 0.52f;
        dl->AddLine(ImVec2(c.x - bw * 0.62f, top), ImVec2(c.x + bw * 0.62f, top), ink, th);
        dl->AddRect(ImVec2(c.x - bw * 0.20f, top - r * 0.20f), ImVec2(c.x + bw * 0.20f, top), ink, 0, 0, th * 0.8f);
        ImVec2 body[4] = {ImVec2(c.x - bw * 0.46f, top + th), ImVec2(c.x - bw * 0.34f, bot), ImVec2(c.x + bw * 0.34f, bot), ImVec2(c.x + bw * 0.46f, top + th)};
        dl->AddPolyline(body, 4, ink, 0, th * 0.9f);
        dl->AddLine(ImVec2(c.x - bw * 0.12f, top + r * 0.22f), ImVec2(c.x - bw * 0.10f, bot - r * 0.14f), ink, th * 0.7f);
        dl->AddLine(ImVec2(c.x + bw * 0.12f, top + r * 0.22f), ImVec2(c.x + bw * 0.10f, bot - r * 0.14f), ink, th * 0.7f);
    }
    return d;
}
static float DrawMarkTag(ImDrawList* dl, ImVec2 at, bool small, bool shadow, const char* t, ImU32 bg, ImU32 inkC, bool tickMark) {
    ImFont* f = small ? F_Small : F_Bold;
    float fs = small ? F_Small->FontSize * 0.92f : F_Small->FontSize * 1.02f;
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, t);
    float padX = Sc(small ? 5 : 7), padY = Sc(small ? 1.5f : 3), tick = ts.y * 0.62f;
    ImVec2 a = at, b(at.x + padX * 2 + tick + Sc(4) + ts.x, at.y + ts.y + padY * 2);
    if (!dl) return b.x - a.x;                              // just measuring
    float r = (b.y - a.y) * 0.5f;
    if (shadow) dl->AddRectFilled(ImVec2(a.x + Sc(1), a.y + Sc(2)), ImVec2(b.x + Sc(1), b.y + Sc(2)), IM_COL32(0, 0, 0, 110), r);
    dl->AddRectFilled(a, b, bg, r);
    ImU32 ink = inkC;
    float cx = a.x + padX, cy = (a.y + b.y) * 0.5f;
    if (tickMark) {                                            // the tick
        ImVec2 pts[3] = {ImVec2(cx, cy), ImVec2(cx + tick * 0.38f, cy + tick * 0.36f), ImVec2(cx + tick, cy - tick * 0.42f)};
        dl->AddPolyline(pts, 3, ink, 0, Sc(small ? 1.6f : 2.0f));
    } else {                                                   // a little box
        float bx = tick * 0.9f;
        dl->AddRect(ImVec2(cx, cy - bx * 0.35f), ImVec2(cx + bx, cy + bx * 0.5f), ink, 0, 0, Sc(small ? 1.3f : 1.6f));
        dl->AddLine(ImVec2(cx - Sc(1), cy - bx * 0.35f), ImVec2(cx + bx + Sc(1), cy - bx * 0.35f), ink, Sc(small ? 2.2f : 2.8f));
    }
    dl->AddText(f, fs, ImVec2(cx + tick + Sc(4), a.y + padY), ink, t);
    return b.x - a.x;
}

// ------------------------------------------------------------ archive: "back up your saves first?"
static std::string g_archiveAskId;
static bool g_openArchiveAsk = false;

// Newest "Save File Of - <game>....zip" in the backups folder (0 = none)
static int64_t LastSaveBackup(const Game& g) {
    std::wstring a = LowerW(U2W("Save File Of - " + SanitizeFileName(g.name)));
    int64_t best = 0; std::error_code ec;
    for (auto& e : fs::directory_iterator(BackupDir(), fs::directory_options::skip_permission_denied, ec)) {
        if (!e.is_regular_file(ec)) continue;
        std::wstring n = LowerW(e.path().filename().wstring());
        bool mine = n == a + L".zip" || (n.rfind(a + L" (", 0) == 0 && e.path().extension() == L".zip");   // not "My Game 2"
        if (mine) best = std::max(best, FileWriteUnix(e.path()));
    }
    return best;
}
static bool SavesNeedAttention(const Game& g) {
    fs::path sp;
    if (!g.hasSaves || g.saveDir.empty() || !ResolveSaveDir(g, sp)) return true;     // no save folder yet
    int64_t last = LastSaveBackup(g);
    return last == 0 || (g.lastPlayed && last < g.lastPlayed);                         // never backed up / played since
}
static void RequestArchive(Game& g) {
    if (!S.archiveSaveReminder || !SavesNeedAttention(g)) { SetArchived(g, true); return; }
    g_archiveAskId = g.id; g_openArchiveAsk = true;
}
static void BeginModalCentered(float w);
static bool DangerButton(const char* label, const ImVec2& size);
static bool AccentButton(const char* label, const ImVec2& size);
static void DrawArchiveAsk() {
    if (g_openArchiveAsk) { ImGui::OpenPopup("Before you archive"); g_openArchiveAsk = false; }
    BeginModalCentered(Sc(560));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (!ImGui::BeginPopupModal("Before you archive", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    Game* g = FindGame(g_archiveAskId);
    if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    fs::path sp;
    bool haveFolder = g->hasSaves && !g->saveDir.empty() && ResolveSaveDir(*g, sp);
    ImGui::PushTextWrapPos(Sc(516));
    if (!haveFolder) {
        ImGui::TextWrapped("%s doesn't have a save folder set yet, so its saves won't be backed up before it's archived.", g->name.c_str());
        ImGui::TextDisabled("If you delete the game, its saves may go with it. Set the folder now and ANTI OCD backs it up right away.");
    } else {
        int64_t last = LastSaveBackup(*g);
        if (!last) ImGui::TextWrapped("%s's saves have never been backed up.", g->name.c_str());
        else ImGui::TextWrapped("%s's last save backup is from %s - you've played since then.", g->name.c_str(), FmtDate(last, "%d %b %Y, %H:%M").c_str());
        ImGui::TextDisabled("Back them up now so the latest progress is kept with the archived game?");
    }
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    if (!haveFolder) {
        if (AccentButton("Choose save folder...", ImVec2(0, 0))) {
            std::string start = W2U(fs::path(ExpandEnv(U2W(g->exe))).parent_path().wstring());
            std::string r = PickFolder(g_hwnd, start, L"Choose the folder where this game keeps its saves");
            if (!r.empty()) { g->hasSaves = true; g->saveDir = r; SaveLibrary(); }       // next frame: "Back up and archive"
        }
    } else {
        if (AccentButton("Back up and archive", ImVec2(0, 0))) {
            BackupSaves(*g);                     // runs in the background from the save folder - archiving doesn't touch it
            SetArchived(*g, true);
            ImGui::CloseCurrentPopup();
        }
    }
    ImGui::SameLine();
    if (ImGui::Button("Archive without backing up")) { SetArchived(*g, true); ImGui::CloseCurrentPopup(); }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    bool dont = !S.archiveSaveReminder;
    ImGui::PushFont(F_Small);
    if (ImGui::Checkbox("Don't remind me when archiving", &dont)) { S.archiveSaveReminder = !dont; SaveSettings(); }
    ImGui::PopFont();
    ImGui::EndPopup();
}

// ------------------------------------------------------------ library: shelves, cover grid, quick launch
static bool        g_showHome = false;   // main area shows the cover grid instead of a game page
static bool        g_openPalette = false;
static std::unordered_map<ImGuiID, float> g_anim;

// smooth 0..1 that follows `on` (hover effects)
static float Anim(ImGuiID id, bool on, float speed = 14.0f) {
    float& v = g_anim[id];
    float dt = ImGui::GetIO().DeltaTime;
    v += ((on ? 1.0f : 0.0f) - v) * std::min(1.0f, dt * speed);
    if (std::fabs(v - (on ? 1.0f : 0.0f)) < 0.002f) v = on ? 1.0f : 0.0f;
    return v;
}

static void ToggleShelf(Game& g, const std::string& sh) {
    auto it = std::find(g.shelves.begin(), g.shelves.end(), sh);
    if (it == g.shelves.end()) g.shelves.push_back(sh); else g.shelves.erase(it);
    SaveLibrary();
}
static int ShelfCount(const std::string& sh) { int n = 0; for (auto& g : G) if (InView(g) && !MarkHidden(g) && InShelfFilter(g, sh)) n++; return n; }

// "Shelves" submenu items for a game (used by right-click menus and the game page)
static void ShelfMenuItems(Game& g) {
    for (auto& sh : S.shelves) if (StatusIndex(sh) < 0 && ImGui::MenuItem(sh.c_str(), nullptr, HasShelf(g, sh))) ToggleShelf(g, sh);
    if (!S.shelves.empty()) ImGui::Separator();
    static std::string fresh;
    ImGui::SetNextItemWidth(Sc(180));
    bool go = ImGui::InputTextWithHint("##newshelf", "New category...", &fresh, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::SmallButton("Add") || go) && !fresh.empty()) {
        if (std::find(S.shelves.begin(), S.shelves.end(), fresh) == S.shelves.end()) S.shelves.push_back(fresh);
        if (!HasShelf(g, fresh)) g.shelves.push_back(fresh);
        fresh.clear(); SaveSettings(); SaveLibrary(); ImGui::CloseCurrentPopup();
    }
}

// Sidebar: All / Playing / Backlog / ... - click to filter, right-click to rename or delete
static void DrawShelfChips() {      // categories work the same for the library and the archive
    ImGui::PushFont(F_Small);
    float maxX = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    auto chip = [&](const std::string& label, int count, bool on) -> bool {
        std::string t = count >= 0 ? Fmt("%s %d", label.c_str(), count) : label;
        ImVec2 ts = ImGui::CalcTextSize(t.c_str());
        float w = ts.x + Sc(16);
        ImVec2 last = ImGui::GetItemRectMax();
        if (ImGui::GetCursorScreenPos().x + w > maxX) ImGui::NewLine();
        (void)last;
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(8), Sc(3)));
        ImGui::PushStyleColor(ImGuiCol_Button, on ? V4(S.text) : ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? V4(S.text) : Mix(V4(S.bg), V4(S.text), 0.10f));
        ImGui::PushStyleColor(ImGuiCol_Text, on ? V4(S.bg) : V4(S.dim));
        ImGui::PushStyleColor(ImGuiCol_Border, on ? V4(S.text) : Mix(V4(S.bg), V4(S.text), 0.18f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        bool r = ImGui::Button(t.c_str());
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(4);
        return r;
    };
    if (chip("All", -1, g_shelfFilter.empty())) g_shelfFilter.clear();
    if (S.statusCats) for (int k = 0; k < 3; k++) if (StatusShown(k)) {
        std::string sh = kStatusCats[k];
        ImGui::SameLine(0, Sc(4));
        ImGui::PushID(k + 6900);
        if (chip(sh, ShelfCount(sh), g_shelfFilter == sh)) g_shelfFilter = g_shelfFilter == sh ? std::string() : sh;
        HelpTip(k == 0 ? "Games without the BEATEN or ARCHIVED mark" : k == 1 ? "Games with the BEATEN mark" : "Games with the ARCHIVED mark");
        ImGui::PopID();
    }
    static std::string renaming, renameTo;
    for (size_t i = 0; i < S.shelves.size(); i++) {
        std::string sh = S.shelves[i];
        if (StatusIndex(sh) >= 0) continue;          // shown above, from the marks
        ImGui::SameLine(0, Sc(4));
        ImGui::PushID((int)i + 7000);
        if (chip(sh, ShelfCount(sh), g_shelfFilter == sh)) g_shelfFilter = g_shelfFilter == sh ? std::string() : sh;
        if (ImGui::BeginPopupContextItem("##shelfctx")) {
            if (renaming != sh) { renaming = sh; renameTo = sh; }
            ImGui::SetNextItemWidth(Sc(180));
            bool go = ImGui::InputText("##rn", &renameTo, ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            if ((ImGui::SmallButton("Rename") || go) && !renameTo.empty() && renameTo != sh) {
                for (auto& g : G) for (auto& x : g.shelves) if (x == sh) x = renameTo;
                S.shelves[i] = renameTo; if (g_shelfFilter == sh) g_shelfFilter = renameTo;
                SaveSettings(); SaveLibrary(); renaming.clear(); ImGui::CloseCurrentPopup();
            }
            if (i > 0 && ImGui::MenuItem("Move left")) { std::swap(S.shelves[i], S.shelves[i - 1]); SaveSettings(); }
            if (i + 1 < S.shelves.size() && ImGui::MenuItem("Move right")) { std::swap(S.shelves[i], S.shelves[i + 1]); SaveSettings(); }
            if (ImGui::MenuItem(Fmt("Delete category \"%s\"", sh.c_str()).c_str())) {      // games stay, only the label goes
                for (auto& g : G) g.shelves.erase(std::remove(g.shelves.begin(), g.shelves.end(), sh), g.shelves.end());
                S.shelves.erase(S.shelves.begin() + i);
                if (g_shelfFilter == sh) g_shelfFilter.clear();
                SaveSettings(); SaveLibrary();
                ImGui::EndPopup(); ImGui::PopID(); break;
            }
            ImGui::EndPopup();
        }
        HelpTip("Click to show only this category - right-click to rename, reorder or delete");
        ImGui::PopID();
    }
    ImGui::SameLine(0, Sc(4));
    if (chip("+", -1, false)) ImGui::OpenPopup("##newshelfpop");
    HelpTip("New category");
    if (ImGui::BeginPopup("##newshelfpop")) {
        static std::string fresh;
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(Sc(200));
        if (ImGui::InputTextWithHint("##ns", "Category name, e.g. Souls-likes", &fresh, ImGuiInputTextFlags_EnterReturnsTrue) && !fresh.empty()) {
            if (std::find(S.shelves.begin(), S.shelves.end(), fresh) == S.shelves.end()) S.shelves.push_back(fresh);
            fresh.clear(); SaveSettings(); ImGui::CloseCurrentPopup();
        }
        ImGui::TextDisabled("Add games to it from their right-click menu");
        ImGui::EndPopup();
    }
    ImGui::PopFont();
}

static std::string GameSubline(const Game& g) {
    if (g.running) return "Playing  " + FmtClock(g.sessionSecs);
    if (g.archivedAt && !S.oneList) return FmtDuration(g.totalSeconds) + "  \xC2\xB7  archived";
    std::string t = FmtDuration(g.totalSeconds) + "  \xC2\xB7  " + (g.lastPlayed ? FmtAgo(g.lastPlayed) : std::string("new"));
    if (g.achTotal) t += Fmt("  \xC2\xB7  %d/%d", g.achUnlocked, g.achTotal);
    return t;
}

static void GameContextMenu(Game& g);   // the right-click menu (defined with the sidebar)

// One cover in the grid. Returns true when it was clicked (open the page).
static bool DrawCoverCard(Game& g, float w) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float h = w * 1.5f, textH = F_Bold->FontSize + F_Small->FontSize + Sc(12);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(g.id.c_str());
    bool clicked = ImGui::InvisibleButton("##card", ImVec2(w, h + textH));
    bool hov = ImGui::IsItemHovered();
    if (hov && ImGui::IsMouseDoubleClicked(0)) RequestLaunch(g);
    if (ImGui::BeginPopupContextItem("##cardctx")) { GameContextMenu(g); ImGui::EndPopup(); }
    float a = Anim(ImGui::GetItemID(), hov);
    float lift = Sc(4) * a;
    ImVec2 c0(p.x, p.y - lift), c1(p.x + w, p.y + h - lift);
    float r = S.rounding;
    EnsureArt(g);
    if (a > 0.01f) dl->AddRectFilled(ImVec2(c0.x + Sc(3), c0.y + Sc(8)), ImVec2(c1.x + Sc(3), c1.y + Sc(8)), IM_COL32(0, 0, 0, (int)(90 * a)), r);
    if (S.showCovers && g.coverTex && g.coverW > 0) {
        float ar = (float)g.coverW / g.coverH, box = w / h;
        ImVec2 uv0(0, 0), uv1(1, 1);
        if (ar > box) { float u = box / ar; uv0.x = (1 - u) * 0.5f; uv1.x = uv0.x + u; }
        else { float v = ar / box; uv0.y = (1 - v) * 0.5f; uv1.y = uv0.y + v; }
        dl->AddImageRounded((ImTextureID)(intptr_t)g.coverTex, c0, c1, uv0, uv1, IM_COL32_WHITE, r);
    } else {
        // no art: a typographic card - the name set big, a colour strip from the name
        dl->AddRectFilled(c0, c1, U32(Mix(V4(S.panel2), V4(S.text), 0.03f)), r);
        dl->AddRectFilled(c0, ImVec2(c1.x, c0.y + Sc(5)), NameColor(g.name), r, ImDrawFlags_RoundCornersTop);
        ImGui::PushClipRect(c0, c1, true);
        float pad = Sc(12);
        ImVec2 ts = F_Title->CalcTextSizeA(F_Title->FontSize, FLT_MAX, w - pad * 2, g.name.c_str());
        dl->AddText(F_Title, F_Title->FontSize, ImVec2(c0.x + pad, c1.y - pad - ts.y), U32(V4(S.text)), g.name.c_str(), nullptr, w - pad * 2);
        ImGui::PopClipRect();
    }
    dl->AddRect(c0, c1, U32(a > 0.01f ? V4(S.accent, a) : Mix(V4(S.bg), V4(S.text), 0.10f)), r, 0, a > 0.01f ? Sc(2) : 1.0f);
    if (g.running) {
        const char* t = "PLAYING";
        ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, t);
        dl->AddRectFilled(ImVec2(c0.x + Sc(8), c0.y + Sc(8)), ImVec2(c0.x + Sc(16) + ts.x, c0.y + Sc(12) + ts.y), U32(GreenCol()));
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(c0.x + Sc(12), c0.y + Sc(10)), IM_COL32(0, 0, 0, 255), t);
    }
    if (g.favorite) dl->AddText(F_Body, F_Body->FontSize, ImVec2(c1.x - Sc(22), c0.y + Sc(6)), U32(ImVec4(0.98f, 0.78f, 0.20f, 1)), ICON_STAR);
    {
        float tx = c0.x + Sc(8), ty = c1.y - Sc(8) - F_Small->FontSize - Sc(6);
        if (g.beatenAt) tx += DrawBeatenTag(dl, ImVec2(tx, ty), false, true) + Sc(5);
        if (g.archivedAt && S.oneList) DrawArchivedTag(dl, ImVec2(tx, ty), false, true);
    }
    // play strip slides up on hover
    bool played = false;
    if (a > 0.01f && !g.running) {
        float bh = Sc(36) * a;
        ImVec2 b0(c0.x, c1.y - bh), b1(c1.x, c1.y);
        bool overPlay = ImGui::IsMouseHoveringRect(b0, b1);
        bool gone = ExeGone(g);
        ImVec4 sc = gone ? DeletedRed() : V4(S.accent);
        dl->AddRectFilled(b0, b1, U32(overPlay ? Mix(sc, ImVec4(1, 1, 1, 1), 0.15f) : sc), r, ImDrawFlags_RoundCornersBottom);
        if (a > 0.6f && gone) {
            const char* lbl = "DELETED";
            ImVec2 ts = F_Bold->CalcTextSizeA(F_Bold->FontSize, FLT_MAX, 0, lbl);
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(b0.x + (w - ts.x) * 0.5f, (b0.y + b1.y) * 0.5f - ts.y * 0.5f), IM_COL32(255, 255, 255, 255), lbl);
        } else if (a > 0.6f) {
            ImU32 tc = U32(OnAccent());
            const char* lbl = "PLAY";
            ImVec2 ts = F_Bold->CalcTextSizeA(F_Bold->FontSize, FLT_MAX, 0, lbl);
            float tri = Sc(8), x0 = b0.x + (w - tri - Sc(8) - ts.x) * 0.5f, cy = (b0.y + b1.y) * 0.5f;
            dl->AddTriangleFilled(ImVec2(x0, cy - tri * 0.6f), ImVec2(x0, cy + tri * 0.6f), ImVec2(x0 + tri, cy), tc);
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(x0 + tri + Sc(8), cy - ts.y * 0.5f), tc, lbl);
        }
        if (clicked && overPlay) {
            if (gone) { g_draft = g; g_editorIsNew = false; g_openEditor = true; }
            else RequestLaunch(g);
            played = true;
        }
    }
    ImGui::PushClipRect(ImVec2(p.x, p.y + h), ImVec2(p.x + w, p.y + h + textH), true);
    dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x, p.y + h + Sc(6)), U32(V4(S.text)), g.name.c_str());
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x, p.y + h + Sc(8) + F_Bold->FontSize), U32(g.running ? GreenCol() : V4(S.dim)), GameSubline(g).c_str());
    ImGui::PopClipRect();
    ImGui::PopID();
    return clicked && !played;
}

static std::vector<Game*> SortedFiltered();
static void DrawLibraryGrid() {
    auto list = SortedFiltered();
    // header
    ImGui::PushFont(F_Huge);
    static const char* viewNames[] = {"Library", "Beaten", "Archived"};
    std::string title = g_shelfFilter.empty() ? std::string(viewNames[g_view]) : (g_view ? std::string(viewNames[g_view]) + " - " + g_shelfFilter : g_shelfFilter);
    if (!g_genreFilter.empty()) title += " - " + g_genreFilter;
    if (Ink()) for (auto& ch : title) ch = (char)toupper((unsigned char)ch);
    ImGui::TextUnformatted(title.c_str());
    ImGui::PopFont();
    ImGui::SameLine(0, Sc(14));
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + F_Huge->FontSize - F_Body->FontSize - Sc(4));
    ImGui::TextDisabled("%d game%s", (int)list.size(), list.size() == 1 ? "" : "s");
    ImGui::SameLine();
    float sw = Sc(160);
    ImGui::SetCursorPosX(ContentRightLocal() - sw);
    ImGui::SetNextItemWidth(sw);
    ImGui::PushFont(F_Small);
    if (ImGui::SliderFloat("##cardw", &S.gridCardW, 110.0f, 300.0f, "Cover size")) {}
    if (ImGui::IsItemDeactivatedAfterEdit()) SaveSettings();
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(10)));
    if (ImGui::Checkbox("Group by genre", &S.gridByGenre)) SaveSettings();
    ImGui::BeginChild("##grid", ImVec2(0, 0), ImGuiChildFlags_None);
    float avail = ImGui::GetContentRegionAvail().x;
    float gap = Sc(22), want = Sc(S.gridCardW);
    int cols = std::max(1, (int)((avail + gap) / (want + gap)));
    float w = (avail - gap * (cols - 1)) / cols;
    ImGui::Dummy(ImVec2(0, Sc(6)));
    auto drawRun = [&](const std::vector<Game*>& run, const char* idp) {
        ImGui::PushID(idp);
        for (int i = 0; i < (int)run.size(); i++) {
            if (i % cols) ImGui::SameLine(0, gap);
            if (DrawCoverCard(*run[i], w)) { g_selectedId = run[i]->id; g_showHome = false; }
            if (i % cols == cols - 1) ImGui::Dummy(ImVec2(0, Sc(8)));
        }
        ImGui::PopID();
    };
    if (S.gridByGenre && g_genreFilter.empty() && g_search.empty()) {
        // one section per genre (a game shows in each of its genres), biggest first, "Other" last
        std::map<std::string, std::vector<Game*>> by;
        std::vector<Game*> other;
        for (auto* g : list) { if (g->genres.empty()) other.push_back(g); for (auto& ge : g->genres) by[ge].push_back(g); }
        std::vector<std::pair<int, std::string>> order;
        for (auto& [k, v] : by) order.push_back({-(int)v.size(), k});
        std::sort(order.begin(), order.end());
        for (auto& [nv, k] : order) {
            ImGui::Dummy(ImVec2(0, Sc(4)));
            SectionLabel(Fmt("%s  %d", k.c_str(), -nv).c_str());
            ImGui::Dummy(ImVec2(0, Sc(4)));
            drawRun(by[k], k.c_str());
            ImGui::NewLine();
        }
        if (!other.empty()) {
            SectionLabel(Fmt("Genre unknown  %d", (int)other.size()).c_str());
            ImGui::Dummy(ImVec2(0, Sc(4)));
            drawRun(other, "##other");
        }
    } else drawRun(list, "##all");
    if (list.empty()) ImGui::TextDisabled(g_shelfFilter.empty() ? "No games here yet." : "Nothing in this category here - right-click a game > Categories to add it.");
    ImGui::Dummy(ImVec2(0, Sc(20)));
    ImGui::EndChild();
}

// Ctrl+K: type a few letters, Enter opens the game, Shift+Enter plays it
static bool FuzzyMatch(const std::string& hay, const std::string& q, int& score) {
    std::string h = LowerU(hay), n = LowerU(q);
    if (n.empty()) { score = 0; return true; }
    size_t at = h.find(n);
    if (at != std::string::npos) { score = 1000 - (int)at * 4 - (int)h.size(); return true; }
    size_t j = 0; int gaps = 0; size_t last = 0;
    for (size_t i = 0; i < h.size() && j < n.size(); i++) if (h[i] == n[j]) { if (j && i > last + 1) gaps++; last = i; j++; }
    if (j < n.size()) return false;
    score = 500 - gaps * 20 - (int)h.size();
    return true;
}
static void DrawPalette() {
    static std::string q; static int sel = 0;
    if (g_openPalette) { ImGui::OpenPopup("##palette"); g_openPalette = false; q.clear(); sel = 0; }
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.16f), ImGuiCond_Always, ImVec2(0.5f, 0));
    ImGui::SetNextWindowSize(ImVec2(Sc(560), 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(14), Sc(14)));
    if (!ImGui::BeginPopupModal("##palette", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) { ImGui::PopStyleVar(); return; }
    ImGui::PopStyleVar();
    struct Hit { Game* g; const char* cmd; int score; };
    std::vector<Hit> hits;
    for (auto& g : G) { int sc; if (FuzzyMatch(g.name, q, sc)) hits.push_back({&g, nullptr, sc + (g.running ? 50 : 0) + (int)std::min<int64_t>(40, g.lastPlayed / 86400 % 1 + 0)}); }
    static const char* cmds[] = {"Settings", "Your week", "Stats (all time)", "Library grid", "Add game", "Scan for games", "Random game", "Find duplicates"};
    for (auto c : cmds) { int sc; if (!q.empty() && FuzzyMatch(c, q, sc)) hits.push_back({nullptr, c, sc - 100}); }
    std::stable_sort(hits.begin(), hits.end(), [&](const Hit& a, const Hit& b) {
        if (q.empty() && a.g && b.g) return a.g->lastPlayed > b.g->lastPlayed;
        return a.score > b.score; });
    if (hits.size() > 9) hits.resize(9);
    if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) sel = std::min(sel + 1, (int)hits.size() - 1);
    if (ImGui::IsKeyPressed(ImGuiKey_UpArrow)) sel = std::max(sel - 1, 0);
    sel = std::clamp(sel, 0, std::max(0, (int)hits.size() - 1));
    ImGui::PushFont(F_Title);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    if (ImGui::InputTextWithHint("##pq", "Find a game...", &q)) sel = 0;
    ImGui::PopFont();
    bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
    bool shift = ImGui::GetIO().KeyShift;
    auto run = [&](const Hit& h, bool play) {
        if (h.g) {
            g_selectedId = h.g->id; g_showHome = false;
            if (!InView(*h.g)) ShowView(ViewOf(*h.g));
            g_selectedId = h.g->id;
            if (play && !h.g->running) RequestLaunch(*h.g);
        } else if (!strcmp(h.cmd, "Settings")) g_openSettings = true;
        else if (!strcmp(h.cmd, "Your week")) g_openWeekly = true;
        else if (!strcmp(h.cmd, "Stats (all time)")) { g_openWeekly = true; g_weeklyAllTime = true; }
        else if (!strcmp(h.cmd, "Scan for games")) g_openScan = true;
        else if (!strcmp(h.cmd, "Random game")) g_openRandom = true;
        else if (!strcmp(h.cmd, "Find duplicates")) g_openDupes = true;
        else if (!strcmp(h.cmd, "Library grid")) g_showHome = true;
        else if (!strcmp(h.cmd, "Add game")) { g_draft = Game(); g_editorIsNew = true; g_openEditor = true; }
        ImGui::CloseCurrentPopup();
    };
    ImGui::Dummy(ImVec2(0, Sc(4)));
    for (int i = 0; i < (int)hits.size(); i++) {
        auto& h = hits[i];
        ImGui::PushID(i);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float rowH = Sc(40), w = ImGui::GetContentRegionAvail().x;
        if (ImGui::Selectable("##hit", i == sel, 0, ImVec2(w, rowH))) run(h, false);
        if (ImGui::IsItemHovered() && ImGui::GetIO().MouseDelta.x + ImGui::GetIO().MouseDelta.y != 0) sel = i;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (i == sel) dl->AddRectFilled(p, ImVec2(p.x + Sc(3), p.y + rowH), U32(V4(S.accent)));
        float x = p.x + Sc(12);
        if (h.g) {
            DrawGameIcon(dl, *h.g, ImVec2(x, p.y + Sc(6)), rowH - Sc(12), S.rounding * 0.5f);
            x += rowH;
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(x, p.y + Sc(3)), U32(V4(S.text)), h.g->name.c_str());
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(x, p.y + Sc(4) + F_Bold->FontSize), U32(V4(S.dim)), GameSubline(*h.g).c_str());
        } else {
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(x, p.y + (rowH - F_Bold->FontSize) * 0.5f), U32(V4(S.text)), h.cmd);
        }
        if (i == sel) {
            const char* hint = h.g ? (h.g->running ? "Enter  open" : "Enter  open     Shift+Enter  play") : "Enter";
            ImVec2 ts = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, hint);
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + w - ts.x - Sc(10), p.y + (rowH - ts.y) * 0.5f), U32(V4(S.dim)), hint);
        }
        ImGui::PopID();
    }
    if (hits.empty()) ImGui::TextDisabled("No match");
    if (enter && !hits.empty()) run(hits[sel], shift);
    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

static void GameContextMenu(Game& g) {
    if (ImGui::MenuItem(ICON_PLAY "  Play", nullptr, false, !g.running)) RequestLaunch(g);
    if (ImGui::MenuItem(g.favorite ? "Unfavorite" : "Favorite")) { g.favorite = !g.favorite; SaveLibrary(); }
    if (ImGui::BeginMenu(g.rating ? Fmt("Rating: %d/10", g.rating).c_str() : "Rate")) {
        for (int r = 10; r >= 1; r--) {
            ImGui::PushStyleColor(ImGuiCol_Text, RatingColor(r));
            if (ImGui::MenuItem(Fmt("%d", r).c_str(), nullptr, g.rating == r)) SetRating(g, r);
            ImGui::PopStyleColor();
        }
        if (g.rating) { ImGui::Separator(); if (ImGui::MenuItem("Clear rating")) SetRating(g, 0); }
        ImGui::EndMenu();
    }
    if (!S.shelves.empty() || true) {
        if (ImGui::BeginMenu("Categories")) { ShelfMenuItems(g); ImGui::EndMenu(); }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Open game folder")) SelectInExplorer(ExpandEnv(U2W(g.exe)));
    if (ImGui::MenuItem("Create desktop shortcut")) CreateDesktopShortcut(g);
    if (ImGui::MenuItem("Add to Steam (as a non-Steam game)")) AddToSteam(g);
    LookupMenu(g);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Starts it through ANTI OCD from Steam / Big Picture, so playtime and backups still work.\nSteam has to be closed.");
    if (g.hasSaves) {
        if (ImGui::MenuItem("Open save folder", nullptr, false, !g.saveDir.empty())) {
            fs::path sp; if (ResolveSaveDir(g, sp)) OpenInExplorer(sp.wstring()); else PushToast("Save folder not found.", 2);
        }
        if (ImGui::MenuItem("Back up saves", nullptr, false, !g.saveDir.empty() || !g.saveReg.empty())) BackupSaves(g);
        if (ImGui::MenuItem("Restore saves from a backup...", nullptr, false, !g.saveDir.empty() || !g.saveReg.empty())) AskRestore(g);
    }
    if (g.hasRecordings && ImGui::MenuItem("Open recordings folder", nullptr, false, !g.recordingsDir.empty())) OpenRecordings(g);
    ImGui::Separator();
    if (ImGui::MenuItem("Edit...")) { g_draft = g; g_editorIsNew = false; g_openEditor = true; }
    if (g.beatenAt) { if (ImGui::MenuItem("Remove the BEATEN mark")) SetBeaten(g, false); }
    else if (ImGui::MenuItem("Mark as beaten")) SetBeaten(g, true);
    if (g.archivedAt) { if (ImGui::MenuItem(S.oneList ? "Remove the ARCHIVED mark" : "Move back to library")) SetArchived(g, false); }
    else if (ImGui::MenuItem(S.oneList ? "Mark as archived (deleted / not installed)" : "Archive (deleted / not installed)")) RequestArchive(g);
    if (S.gameThemes && ImGui::BeginMenu("Game theme (beta)")) {
        if (ImGui::MenuItem("Automatic", nullptr, g.themeMode == -1)) { g.themeMode = -1; SaveLibrary(); }
        if (ImGui::MenuItem("Off - use my own colours", nullptr, g.themeMode == 0)) { g.themeMode = 0; SaveLibrary(); }
        ImGui::Separator();
        ImGui::TextDisabled("Or give it this design:");
        for (int k = 1; k < kDesignCount; k++) if (ImGui::MenuItem(kDesigns[k].name, nullptr, g.themeMode == k)) { g.themeMode = k; SaveLibrary(); }
        ImGui::EndMenu();
    }
    if (ImGui::MenuItem("Remove...")) { g_removeId = g.id; g_openRemove = true; }
}

static bool g_bgActive = false;
static bool g_settingsVisible = false;   // Settings was on screen last frame   // a wallpaper is drawn behind everything this frame
static void DrawSidebar(float width) {
    ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(S.panel, g_bgActive ? 0.78f : 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(14), Sc(16)));
    ImGui::BeginChild("##sidebar", ImVec2(width, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar();

    // Brand
    if (S.look != 1) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float sz = Sc(32);
        if (!g_appLogoTried) {
            g_appLogoTried = true;
            HICON h = (HICON)LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON, 64, 64, 0);
            if (h) { g_appLogo = TextureFromHICON(h); DestroyIcon(h); }
        }
        if (Ink()) {                 // wordmark: an accent block and the name in the display face
            float bs = Sc(14);
            dl->AddRectFilled(ImVec2(p.x, p.y + (sz - bs) * 0.5f), ImVec2(p.x + bs, p.y + (sz + bs) * 0.5f), U32(V4(S.accent)));
            sz = bs;
        }
        else if (g_appLogo) dl->AddImage((ImTextureID)(intptr_t)g_appLogo, p, ImVec2(p.x + sz, p.y + sz));
        else dl->AddRectFilled(p, ImVec2(p.x + sz, p.y + sz), U32(V4(S.accent)), Sc(8));
        ImGui::Dummy(ImVec2(sz, Sc(32)));
        sz = Sc(32);
        ImGui::SameLine(0, Sc(10));
        ImGui::BeginGroup();
        ImGui::PushFont(F_Title);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (sz - F_Title->FontSize) * 0.5f - Sc(1));
        ImGui::TextUnformatted("ANTI OCD");
        ImGui::PopFont();
        ImGui::EndGroup();
    }
    ImGui::Dummy(ImVec2(0, Sc(4)));

    // Search + sort
    ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + ImGui::GetStyle().ItemSpacing.x));
    ImGui::InputTextWithHint("##search", g_view == 2 ? "Search archived...      Ctrl+K" : "Search library...      Ctrl+K", &g_search);
    ImGui::SameLine();
    if (ImGui::ArrowButton("##spre", ImGuiDir_Down)) ImGui::OpenPopup("##searchpresets");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Saved searches and search filters");
    SearchPresetsPopup();
    // Library | Archived (unless it's one list)
    if (!S.oneList) {
        int nIn[3] = {CountView(0), 0, CountView(2)};
        float avail = ImGui::GetContentRegionAvail().x, gap = Sc(4), bw = (avail - gap) * 0.5f;
        ImGui::PushFont(F_Small);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, S.rounding * 0.7f);
        for (int i = 0; i < 3; i += 2) {
            bool on = i == g_view;
            if (i) ImGui::SameLine(0, gap);
            if (Ink()) {
                ImGui::PushStyleColor(ImGuiCol_Button, on ? V4(S.text) : ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? V4(S.text) : Mix(V4(S.bg), V4(S.text), 0.08f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4(S.text));
                ImGui::PushStyleColor(ImGuiCol_Text, on ? V4(S.bg) : V4(S.dim));
            } else {
            ImGui::PushStyleColor(ImGuiCol_Button, on ? V4(S.accent, 0.85f) : V4(S.panel2));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? V4(S.accent, 0.95f) : Mix(V4(S.panel2), V4(S.accent), 0.25f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, V4(S.accent));
            ImGui::PushStyleColor(ImGuiCol_Text, on ? OnAccent() : V4(S.dim));
            }
            std::string lbl = i == 0 ? Fmt("Library  %d##vlib", nIn[0]) : Fmt("Archived  %d##varc", nIn[2]);
            if (ImGui::Button(lbl.c_str(), ImVec2(bw, 0)) && !on) ShowView(i);
            ImGui::PopStyleColor(4);
            if (i == 2) HelpTip("Games you've deleted or don't have installed - their playtime, notes, recordings and saves are all kept here");
        }
        ImGui::PopStyleVar();
        ImGui::PopFont();
    }
    DrawShelfChips();
    {   // genre picker: every genre in this view, with how many games
        std::map<std::string, int> cnt;
        for (auto& g : G) if (InView(g)) for (auto& ge : g.genres) cnt[ge]++;
        if (!cnt.empty() || !g_genreFilter.empty()) {
            ImGui::PushFont(F_Small);
            ImGui::SetNextItemWidth(-FLT_MIN);
            std::string cur = g_genreFilter.empty() ? "All genres" : g_genreFilter;
            if (ImGui::BeginCombo("##genre", cur.c_str())) {
                if (ImGui::Selectable("All genres", g_genreFilter.empty())) g_genreFilter.clear();
                std::vector<std::pair<int, std::string>> order;
                for (auto& [k, v] : cnt) order.push_back({-v, k});
                std::sort(order.begin(), order.end());
                for (auto& [nv, k] : order) if (ImGui::Selectable(Fmt("%s  (%d)", k.c_str(), -nv).c_str(), g_genreFilter == k)) g_genreFilter = k;
                ImGui::EndCombo();
            }
            HelpTip("Show one kind of game. Genres are found automatically - fix them in Edit.");
            ImGui::PopFont();
        }
    }
    static const char* sorts[] = {"Name", "Last played", "Most played", "Recently added", "Top rated", "Achievements %"};
    ImGui::PushFont(F_Small);
    {   // List | Covers
        const char* lbl = g_showHome ? "Covers" : "List";
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(8), ImGui::GetStyle().FramePadding.y));
        if (ImGui::Button(g_showHome ? "Show page##vt" : "Covers##vt")) { g_showHome = !g_showHome; S.gridView = g_showHome; SaveSettings(); }
        ImGui::PopStyleVar();
        HelpTip(g_showHome ? "Back to the selected game's page" : "Show the library as a wall of covers");
        (void)lbl;
        ImGui::SameLine();
    }
    ImGui::AlignTextToFramePadding();
    int shown = CountView(g_view), hiddenN = 0;
    for (auto& g : G) if (InView(g) && MarkHidden(g)) hiddenN++;
    {                                                   // "14 games v": click to leave out beaten / archived games
        std::string lbl = hiddenN ? Fmt("%d/%d games", shown - hiddenN, shown)
                                  : Fmt("%d %s%s", shown, g_view == 2 && !S.oneList ? "archived" : "game", (g_view == 0 || S.oneList) && shown != 1 ? "s" : "");
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, hiddenN ? V4(S.text) : V4(S.dim));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(4), ImGui::GetStyle().FramePadding.y));
        if (ImGui::Button((lbl + "    ##showmarks").c_str())) ImGui::OpenPopup("##showmarkspop");
        {   // a little down arrow at the end
            ImVec2 mx = ImGui::GetItemRectMax(), mn = ImGui::GetItemRectMin();
            float cx = mx.x - Sc(8), cy = (mn.y + mx.y) * 0.5f, a = Sc(3.5f);
            ImGui::GetWindowDrawList()->AddTriangleFilled(ImVec2(cx - a, cy - a * 0.5f), ImVec2(cx + a, cy - a * 0.5f), ImVec2(cx, cy + a * 0.7f),
                                                          U32(hiddenN ? V4(S.text) : V4(S.dim)));
        }
        ImGui::PopStyleVar(); ImGui::PopStyleColor(2);
        HelpTip(hiddenN ? "Some games are left out - click to show them again" : "Leave beaten or archived games out of the list");
        if (ImGui::BeginPopup("##showmarkspop")) {
            ImGui::TextDisabled("Show in the list");
            bool ch = ImGui::Checkbox("Beaten games", &S.showBeaten);
            ImGui::BeginDisabled(!S.oneList);
            ch |= ImGui::Checkbox("Archived games", &S.showArchived);
            ImGui::EndDisabled();
            if (ch) SaveSettings();
            ImGui::EndPopup();
        }
    }
    ImGui::SameLine();
    float comboW = Sc(120);
    ImGui::SetCursorPosX(ContentRightLocal() - comboW);
    ImGui::SetNextItemWidth(comboW);
    if (S.steamList) {                                  // sorted like Steam: A-Z (Settings > Layout)
        ImGui::BeginDisabled();
        if (ImGui::BeginCombo("##sortst", "A-Z (Steam)")) ImGui::EndCombo();
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Sorted A-Z like Steam - turn it off in Settings > Layout to pick another order");
    } else if (ImGui::Combo("##sort", &S.sortMode, sorts, IM_ARRAYSIZE(sorts))) SaveSettings();
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(2)));

    // List
    float footer = ImGui::GetFrameHeight() * 2 + ImGui::GetStyle().ItemSpacing.y * 2 + Sc(10);
    bool moveBtn = S.cloudMove && (CountLocalVideos() > 0 || !CloudIdle() || g_driveWaitUntil);
    if (moveBtn) footer += F_Small->FontSize + ImGui::GetStyle().FramePadding.y * 2 + ImGui::GetStyle().ItemSpacing.y;
    ImGui::BeginChild("##list", ImVec2(0, -footer), ImGuiChildFlags_None);
    auto list = SortedFiltered();
    const bool slim = S.slimList;                                  // Steam-thin rows
    const bool oneLine = slim || S.compactList;
    float rowH = slim ? Sc(24) : S.compactList ? Sc(40) : Sc(58);
    float iconSz = slim ? Sc(18) : rowH - (S.compactList ? Sc(12) : Sc(16));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Steam-style groups: FAVORITES, each category, UNCATEGORIZED - a game can be in more than one, like in Steam
    struct Row { Game* g = nullptr; std::string head; int count = 0; int grp = 0; };
    std::vector<Row> rows;
    {
        bool grouping = S.steamList && S.steamGroups && g_shelfFilter.empty();
        std::vector<std::pair<std::string, std::vector<Game*>>> groups;
        if (grouping) {
            std::vector<Game*> az = list, fav, unc;                  // groups are A-Z; ALL GAMES keeps beaten, archived, rest
            std::stable_sort(az.begin(), az.end(), [](Game* a, Game* b) { return LowerU(a->name) < LowerU(b->name); });
            for (Game* x : az) { if (x->favorite) fav.push_back(x); if (x->shelves.empty()) unc.push_back(x); }
            if (!fav.empty()) groups.push_back({"FAVORITES", fav});
            if (S.statusCats) for (int k = 0; k < 3; k++) if (StatusShown(k)) {
                std::vector<Game*> in; for (Game* x : az) if (InStatus(*x, k)) in.push_back(x);
                if (!in.empty()) groups.push_back({kStatusCats[k], in});
            }
            for (auto& sh : S.shelves) {
                if (StatusIndex(sh) >= 0) continue;
                std::vector<Game*> in; for (Game* x : az) if (HasShelf(*x, sh)) in.push_back(x);
                if (!in.empty()) groups.push_back({sh, in});
            }
            if (groups.empty()) grouping = false;                    // nothing to group by: a plain list
            else if (S.statusCats) groups.push_back({"All games", list});
            else if (!unc.empty()) groups.push_back({"UNCATEGORIZED", unc});
        }
        if (!grouping) for (Game* x : list) rows.push_back({x, "", 0, 0});
        else for (size_t gi = 0; gi < groups.size(); gi++) {
            auto& [name, games] = groups[gi];
            rows.push_back({nullptr, name, (int)games.size(), (int)gi});
            bool folded = std::find(S.foldedGroups.begin(), S.foldedGroups.end(), name) != S.foldedGroups.end();
            if (!folded) for (Game* x : games) rows.push_back({x, "", 0, (int)gi});
        }
    }
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, slim ? Sc(1) : ImGui::GetStyle().ItemSpacing.y));
    for (auto& row : rows) {
        if (!row.g) {                                               // a group header
            ImGui::PushID(("##grp" + row.head).c_str());
            bool folded = std::find(S.foldedGroups.begin(), S.foldedGroups.end(), row.head) != S.foldedGroups.end();
            ImVec2 hp = ImGui::GetCursorScreenPos(); float hw = ImGui::GetContentRegionAvail().x, hh = slim ? Sc(24) : Sc(26);
            if (ImGui::InvisibleButton("##h", ImVec2(hw, hh))) {
                if (folded) S.foldedGroups.erase(std::remove(S.foldedGroups.begin(), S.foldedGroups.end(), row.head), S.foldedGroups.end());
                else S.foldedGroups.push_back(row.head);
                SaveSettings();
            }
            bool hov = ImGui::IsItemHovered();
            ImU32 hc = U32(hov ? V4(S.text) : V4(S.dim));
            float cx = hp.x + Sc(12), cy = hp.y + hh * 0.5f, a = Sc(4);
            if (folded) dl->AddTriangleFilled(ImVec2(cx - a * 0.5f, cy - a), ImVec2(cx - a * 0.5f, cy + a), ImVec2(cx + a * 0.8f, cy), hc);
            else dl->AddTriangleFilled(ImVec2(cx - a, cy - a * 0.5f), ImVec2(cx + a, cy - a * 0.5f), ImVec2(cx, cy + a * 0.8f), hc);
            std::string label = row.head; for (auto& ch : label) ch = (char)toupper((unsigned char)ch);
            label += Fmt("  (%d)", row.count);
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(cx + Sc(12), cy - F_Small->FontSize * 0.5f), hc, label.c_str());
            ImGui::PopID();
            continue;
        }
        Game& g = *row.g;
        ImGui::PushID(row.grp);
        ImGui::PushID(g.id.c_str());
        bool sel = g.id == g_selectedId;
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Ink() ? 0.0f : S.rounding * 0.8f);
        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0, 0.5f));
        if (Ink()) { ImGui::PushStyleColor(ImGuiCol_Header, Mix(V4(S.panel), V4(S.text), 0.07f)); ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0)); ImGui::PushStyleColor(ImGuiCol_HeaderActive, Mix(V4(S.panel), V4(S.text), 0.10f)); }
        if (ImGui::Selectable("##row", sel, ImGuiSelectableFlags_None, ImVec2(w, rowH))) { g_selectedId = g.id; g_showHome = false; }
        if (Ink()) ImGui::PopStyleColor(3);
        ImGui::PopStyleVar(2);
        bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) RequestLaunch(g);
        if (ImGui::BeginPopupContextItem("##ctx")) {
            g_selectedId = g.id;
            GameContextMenu(g);
            ImGui::EndPopup();
        }
        float hv = Anim(ImGui::GetID("##rowanim"), hovered || sel, 16.0f);
        if (Ink()) {
            if (hv > 0.01f && !sel) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), U32(Mix(V4(S.panel), V4(S.text), 0.05f * hv)));
            if (sel) dl->AddRectFilled(p, ImVec2(p.x + Sc(3), p.y + rowH), U32(V4(S.accent)));
        } else if (sel) {
            dl->AddRectFilled(ImVec2(p.x, p.y + rowH * 0.25f), ImVec2(p.x + Sc(3), p.y + rowH * 0.75f), U32(V4(S.accent)), Sc(2));
        }
        float x = p.x + (slim ? Sc(8) : Sc(10));
        float ir = slim ? std::min(Sc(3), std::max(2.0f, S.rounding * 0.4f)) : std::max(4.0f, S.rounding * 0.7f);
        DrawGameIcon(dl, g, ImVec2(x, p.y + (rowH - iconSz) * 0.5f), iconSz, ir);
        x += iconSz + (slim ? Sc(8) : Sc(10));
        float right = p.x + w - (slim ? Sc(6) : Sc(10));
        // favourite star
        if (g.favorite) {
            ImVec2 ss = ImGui::CalcTextSize(ICON_STAR);
            right -= ss.x;
            dl->AddText(ImVec2(right, p.y + (rowH - ss.y) * 0.5f), U32(ImVec4(0.98f, 0.78f, 0.20f, 1)), ICON_STAR);
            right -= Sc(6);
        }
        const float md = std::min(rowH - Sc(6), F_Small->FontSize + Sc(3));     // mark icon size
        if (S.markIcons && g.beatenAt) { right -= md; DrawMarkIcon(dl, ImVec2(right, p.y + (rowH - md) * 0.5f), md, true); right -= Sc(4); }
        if (S.markIcons && g.archivedAt && S.oneList) { right -= md; DrawMarkIcon(dl, ImVec2(right, p.y + (rowH - md) * 0.5f), md, false); right -= Sc(4); }
        if (!S.markIcons && g.beatenAt) {                   // the BEATEN mark
            float th = F_Small->FontSize * 0.92f + Sc(3);
            float tw = DrawBeatenTag(nullptr, ImVec2(0, 0), true);   // measure
            right -= tw;
            DrawBeatenTag(dl, ImVec2(right, p.y + (rowH - th) * 0.5f), true);
            right -= Sc(6);
        }
        if (!S.markIcons && g.archivedAt && S.oneList) {    // the ARCHIVED mark
            float th = F_Small->FontSize * 0.92f + Sc(3);
            float tw = DrawArchivedTag(nullptr, ImVec2(0, 0), true);
            right -= tw;
            DrawArchivedTag(dl, ImVec2(right, p.y + (rowH - th) * 0.5f), true);
            right -= Sc(6);
        }
        if (g.rating) {
            right -= DrawRatingBadge(dl, g.rating, right, p.y + rowH * 0.5f);
            right -= Sc(6);
        }
        ImVec4 tc = V4(S.text);
        if (slim && g.running) tc = GreenCol();                    // like Steam: a running game's name turns green
        if (oneLine) {
            float ty = p.y + (rowH - F_Body->FontSize) * 0.5f;
            ImGui::PushClipRect(ImVec2(x, p.y), ImVec2(right, p.y + rowH), true);
            dl->AddText(F_Body, F_Body->FontSize, ImVec2(x, ty), U32(tc), g.name.c_str());
            ImGui::PopClipRect();
        } else {
            float ty = p.y + rowH * 0.5f - F_Bold->FontSize + Sc(1);
            ImGui::PushClipRect(ImVec2(x, p.y), ImVec2(right, p.y + rowH), true);
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(x, ty), U32(tc), g.name.c_str());
            std::string sub;
            ImVec4 sc = V4(S.dim);
            if (g.running) { sub = ICON_DOT " Playing  " + FmtClock(g.sessionSecs); sc = GreenCol(); }
            else if (g.archivedAt && !S.oneList) sub = FmtDuration(g.totalSeconds) + "  \xC2\xB7  archived " + FmtDate(g.archivedAt);
            else sub = FmtDuration(g.totalSeconds) + "  \xC2\xB7  " + (g.lastPlayed ? FmtAgo(g.lastPlayed) : std::string("Not played yet"));
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(x, p.y + rowH * 0.5f + Sc(2)), U32(sc), sub.c_str());
            ImGui::PopClipRect();
        }
        if (S.compactList && !slim && g.running) {
            dl->AddCircleFilled(ImVec2(p.x + Sc(10) + iconSz - Sc(1), p.y + (rowH + iconSz) * 0.5f - Sc(1)), Sc(4.5f), U32(GreenCol()));
        }
        if (slim && hovered) {                                      // the playtime line doesn't fit: show it on hover
            std::string marks = std::string(g.beatenAt ? "\nBeaten " + FmtDate(g.beatenAt, "%d %B %Y") : "") +
                                (g.archivedAt && S.oneList ? "\nArchived " + FmtDate(g.archivedAt, "%d %B %Y") : "");
            if (g.running) ImGui::SetTooltip("Playing now  %s%s", FmtClock(g.sessionSecs).c_str(), marks.c_str());
            else ImGui::SetTooltip("%s  \xC2\xB7  %s%s", FmtDuration(g.totalSeconds).c_str(), g.lastPlayed ? FmtAgo(g.lastPlayed).c_str() : "Not played yet", marks.c_str());
        }
        (void)hovered;
        ImGui::PopID(); ImGui::PopID();
    }
    ImGui::PopStyleVar();
    if (list.empty()) {
        ImGui::Dummy(ImVec2(0, Sc(20)));
        ImGui::PushStyleColor(ImGuiCol_Text, V4(S.dim));
        if (g_view == 2 && CountView(2) == 0)
            ImGui::TextWrapped("No archived games yet.\n\nDeleted a game, or don't have it installed any more? Right-click it (or use "
                               "Archive on its page). It leaves your library, but its playtime, notes, recordings and saves stay here.");
        else ImGui::TextWrapped(CountView(0) == 0 && g_view == 0 ? "Your library is empty.\nAdd a game below, or drag an .exe onto this window."
                                                                 : "No games match your search.");
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();

    // Footer
    ImGui::Dummy(ImVec2(0, Sc(2)));
    if (S.cloudMove) {        // videos stay here until you move them
        int local = CountLocalVideos();
        bool moving = !CloudIdle() || g_driveWaitUntil;
        if (local > 0 || moving) {
            ImGui::PushFont(F_Small);
            int pct = g_cloudPct; size_t left; std::string cst;
            { std::lock_guard<std::mutex> lk(g_cloudMx); left = g_cloudJobs.size(); cst = g_cloudStatus; }
            bool paused = moving && S.cloudUpload && S.gdPauseInGame && g_gameRunning;
            std::string lbl = !moving ? Fmt("MOVE ALL LOCAL VIDEOS TO GOOGLE DRIVE (%d)", local)
                            : g_driveWaitUntil ? std::string("STARTING GOOGLE DRIVE...")
                            : std::string(paused ? "PAUSED WHILE YOU PLAY" : S.cloudUpload ? "UPLOADING" : "MOVING TO GOOGLE DRIVE") + (pct >= 0 ? Fmt("  %d%%", pct) : std::string()) +
                              (left ? Fmt("  -  %d MORE", (int)left) : std::string());
            if (ImGui::Button((lbl + "###moveall").c_str(), ImVec2(-FLT_MIN, 0))) { if (moving) ImGui::OpenPopup("##movepop"); else StartMoveToDrive(""); }
            if (moving && pct >= 0) {                     // a thin progress line along the bottom of the button
                ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x, b.y - Sc(3)), ImVec2(a.x + (b.x - a.x) * pct / 100.0f, b.y), U32(V4(S.accent)));
            }
            HelpTip(moving ? "Click for the details, or to stop" : "Every game's videos that are still on this PC go to its Google Drive folder. Starts Google Drive if it isn't running.");
            if (ImGui::BeginPopup("##movepop")) {
                ImGui::PushTextWrapPos(Sc(420)); ImGui::TextUnformatted(cst.c_str()); ImGui::PopTextWrapPos();
                ImGui::BeginDisabled(CloudIdle());
                if (ImGui::Button("Stop - the rest stays on this PC")) { g_cloudCancel = true; ImGui::CloseCurrentPopup(); }
                ImGui::EndDisabled();
                if (S.cloudUpload) HelpTip("The next upload goes on from where this one stopped");
                ImGui::EndPopup();
            }
            ImGui::PopFont();
        }
    }
    if (Ink() ? ImGui::Button("+  Add game", ImVec2(-FLT_MIN, 0)) : AccentButton("+  Add Game", ImVec2(-FLT_MIN, 0))) ImGui::OpenPopup("##addmenu");
    AddGameMenu("##addmenu");
    {
        float third = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2) / 3.0f;
        if (ImGui::Button("Your week", ImVec2(third, 0))) g_openWeekly = true;
        HelpTip("How much you played per game, this week and last week - and all-time stats");
        ImGui::SameLine();
        if (ImGui::Button("Random", ImVec2(third, 0))) g_openRandom = true;
        HelpTip("Can't decide? Picks a game for you");
        ImGui::SameLine();
        if (ImGui::Button("Settings", ImVec2(-FLT_MIN, 0))) g_openSettings = true;
    }

    ImGui::EndChild();
    ImGui::PopStyleColor();
}

// ------------------------------------------------------------- recordings
struct RecFile { std::wstring path; std::string name; int64_t mtime; uint64_t size; bool cloud = false; };
static std::string          g_recFor;
static std::vector<RecFile> g_recFiles;
static double               g_recScanTime = -100.0;
static bool                 g_recMissing = false;

static std::string FmtSize(uint64_t b) {
    if (b >= (1ull << 30)) return Fmt("%.2f GB", b / 1073741824.0);
    if (b >= (1ull << 20)) return Fmt("%.1f MB", b / 1048576.0);
    if (b >= 1024) return Fmt("%.0f KB", b / 1024.0);
    return Fmt("%llu B", (unsigned long long)b);
}

static void ScanRecordings(const Game& g) {
    g_recFiles.clear();
    g_recFor = g.id;
    g_recScanTime = ImGui::GetTime();
    std::error_code ec;
    std::vector<std::pair<fs::path, std::wstring>> roots;   // folder, prefix shown before the name
    fs::path lp = RecordingsPath(g);
    if (!g.recordingsDir.empty() && fs::is_directory(lp, ec)) roots.push_back({lp, L""});
    if (S.cloudMove) {
        std::wstring cd = CloudDirFor(g);
        if (!cd.empty() && fs::is_directory(cd, ec) && !SamePath(W2U(cd), W2U(lp.wstring()))) roots.push_back({fs::path(cd), L"Google Drive\\"});
    }
    g_recMissing = roots.empty();
    if (g_recMissing) return;
    static const wchar_t* exts[] = { L".mp4", L".mkv", L".mov", L".avi", L".webm", L".flv", L".wmv", L".m4v", L".ts",
                                     L".gif", L".png", L".jpg", L".jpeg", L".bmp", L".webp" };
    for (auto& [rp, prefix] : roots)
    for (auto it = fs::recursive_directory_iterator(rp, fs::directory_options::skip_permission_denied, ec);
         it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::wstring ext = LowerW(it->path().extension().wstring());
        bool media = false;
        for (auto* e : exts) if (ext == e) { media = true; break; }
        if (!media) continue;
        WIN32_FILE_ATTRIBUTE_DATA fad{};
        if (!GetFileAttributesExW(it->path().c_str(), GetFileExInfoStandard, &fad)) continue;
        uint64_t ft = ((uint64_t)fad.ftLastWriteTime.dwHighDateTime << 32) | fad.ftLastWriteTime.dwLowDateTime;
        RecFile f;
        f.path = it->path().wstring();
        f.name = W2U(prefix + fs::relative(it->path(), rp, ec).wstring());
        f.cloud = !prefix.empty();
        f.mtime = (int64_t)(ft / 10000000ULL) - 11644473600LL;
        f.size = ((uint64_t)fad.nFileSizeHigh << 32) | fad.nFileSizeLow;
        g_recFiles.push_back(std::move(f));
        if (g_recFiles.size() >= 5000) break;
    }
    std::sort(g_recFiles.begin(), g_recFiles.end(), [](const RecFile& a, const RecFile& b) { return a.mtime > b.mtime; });
}

// ------------------------------------------------ re-sort videos by date (troubleshoot)
// When was a video recorded? OBS names its files by date ("2026-11-01 22-41-40.mp4", older ANTI OCD
// versions "Game - 2026-11-01 23-41 (1h).mp4") - that's the most reliable. Otherwise the file's own
// times: the earlier of created / last written (a copy to Google Drive gets a new "created" time).
static int64_t VideoDate(const fs::path& p, const std::map<std::string, int64_t>* known) {
    if (known) { auto it = known->find(VideoKey(p)); if (it != known->end() && it->second > 0) return it->second; }
    if (int64_t d = DateInName(p.stem().wstring())) return d;
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &fa)) return 0;
    auto toUnix = [](FILETIME ft) { ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime; return (int64_t)(u.QuadPart / 10000000ULL) - 11644473600LL; };
    int64_t c = toUnix(fa.ftCreationTime), w = toUnix(fa.ftLastWriteTime);
    return (c > 0 && c < w) ? c : w;
}

// Renames every video of one game (its local folder + its Google Drive folder) to
// "<Game> - Part N", oldest = Part 1, newest = the highest part.
//
// Google Drive must see these as plain renames. If a video lands on a name another video had a
// moment ago, Drive takes it for "a program saving a new version of that file" and uploads the whole
// video again (that happened to 6 videos / ~50 GB). So it's done in two steps:
//   1. every video that changes gets a brand-new name nobody has ever used ("... - re-sorting 1764...")
//   2. after a pause - so Drive has synced step 1 - each one gets its final "Part N" name.
struct ResortPlan { std::vector<std::pair<fs::path, fs::path>> moves; bool touchesCloud = false; int total = 0;
                    std::vector<std::pair<std::string, int64_t>> dates; };   // final name -> recording date

static bool PlanResort(const std::wstring& base, const std::wstring& local, const std::wstring& cloud, ResortPlan& plan, std::string& err,
                       const std::map<std::string, int64_t>* known = nullptr) {
    std::vector<fs::path> vids, a, b;
    if (!ListVideos(local, a) || !ListVideos(cloud, b)) { err = "couldn't read the folder - is Google Drive busy? Try again in a minute"; return false; }
    vids = a; vids.insert(vids.end(), b.begin(), b.end());
    std::vector<std::pair<int64_t, fs::path>> dated;
    for (auto& v : vids) dated.push_back({VideoDate(v, known), v});
    std::stable_sort(dated.begin(), dated.end(), [&](const auto& x, const auto& y) {
        if (x.first != y.first) return x.first < y.first;
        return PartNumberOf(x.second.stem().wstring(), base) < PartNumberOf(y.second.stem().wstring(), base);
    });
    plan.total = (int)dated.size();
    std::set<std::wstring> usedNames;
    for (size_t i = 0; i < dated.size(); i++) {
        const fs::path& v = dated[i].second;
        if (DateInName(v.stem().wstring()) && v.stem().wstring().find(L" - re-sorting ") == std::wstring::npos
            && LowerW(v.stem().wstring()).rfind(LowerW(base + L" - "), 0) == 0) {          // already "<Game> - <date>": leave it
            plan.dates.push_back({VideoKey(v), dated[i].first}); usedNames.insert(LowerW(v.filename().wstring())); continue;
        }
        fs::path want = DateName(v, base, dated[i].first, {local, cloud}, &usedNames);
        usedNames.insert(LowerW(want.filename().wstring()));
        plan.dates.push_back({VideoKey(want), dated[i].first});
        if (_wcsicmp(want.c_str(), v.c_str()) == 0) continue;           // already right: not touched at all
        plan.moves.push_back({v, want});
        if (!cloud.empty() && _wcsicmp(v.parent_path().c_str(), fs::path(cloud).c_str()) == 0) plan.touchesCloud = true;
    }
    return true;
}

static void ResortStep1(std::vector<std::pair<fs::path, fs::path>>& moves, const std::wstring& base, int& failed) {
    std::wstring stamp = std::to_wstring(NowUnix());
    for (size_t i = 0; i < moves.size(); i++) {
        auto& m = moves[i];
        fs::path fresh = m.first.parent_path() / (base + L" - re-sorting " + stamp + L"-" + std::to_wstring(i + 1) + m.first.extension().wstring());
        if (MoveFileExW(m.first.c_str(), fresh.c_str(), 0)) m.first = fresh;
        else { failed++; m.second.clear(); }                           // leave it where it is
    }
}

static void ResortStep2(std::vector<std::pair<fs::path, fs::path>>& moves, int& renamed, int& failed) {
    for (auto& m : moves) {
        if (m.second.empty()) continue;
        std::error_code ec;
        if (fs::exists(m.second, ec)) { failed++; continue; }            // someone else has that name - keep the temporary one
        if (MoveFileExW(m.first.c_str(), m.second.c_str(), 0)) renamed++; else failed++;
    }
}

static std::atomic<bool> g_recRescan{false};

// Troubleshoot -> "Re-sort videos by date" for one game, or (gameId empty) for every game.
static void StartResort(const std::string& gameId) {
    { std::lock_guard<std::mutex> lk(g_cloudMx);
      if (g_cloudBusy || !g_cloudJobs.empty()) { PushToast("Videos are still being moved to Google Drive - try again when that's done", 2); return; } }
    for (auto& g : G) if (g.running && (gameId.empty() || g.id == gameId)) { PushToast("Close " + g.name + " first - its recording might still be running", 2); return; }
    if (g_renumbering.exchange(true)) return;
    struct Job { std::string id; std::wstring base, local, cloud; std::map<std::string, int64_t> dates; };
    std::vector<Job> jobs;
    std::string label = "your games";
    for (auto& g : G) {
        if (g.recordingsDir.empty() || (!gameId.empty() && g.id != gameId)) continue;
        jobs.push_back({g.id, U2W(SanitizeFileName(g.name)), fs::path(ExpandEnv(U2W(g.recordingsDir))).wstring(), S.cloudMove && !S.cloudUpload ? CloudDirFor(g) : std::wstring(), g.videoDates});
        if (!gameId.empty()) label = g.name;
    }
    std::thread([jobs, label] {
        int renamed = 0, failed = 0, total = 0, unchanged = 0;
        std::vector<ResortPlan> plans(jobs.size());
        bool cloud = false;
        for (size_t i = 0; i < jobs.size(); i++) {
            std::string err;
            if (!PlanResort(jobs[i].base, jobs[i].local, jobs[i].cloud, plans[i], err, &jobs[i].dates)) {
                PushToast("Renaming stopped, nothing was renamed: " + err, 2);
                g_renumbering = false; return;
            }
            total += plans[i].total;
            unchanged += plans[i].total - (int)plans[i].moves.size();
            cloud |= plans[i].touchesCloud;
        }
        if (total == unchanged) {
            { std::lock_guard<std::mutex> lk(g_partMx);
              for (size_t i = 0; i < jobs.size(); i++) for (auto& [n, d] : plans[i].dates) g_dateUpdates.push_back({jobs[i].id, n, d}); }
            PushToast(total ? "All " + std::to_string(total) + " videos of " + label + " already have date names" : "No videos found for " + label, 1);
            g_renumbering = false; return;
        }
        for (size_t i = 0; i < jobs.size(); i++) ResortStep1(plans[i].moves, jobs[i].base, failed);
        if (cloud) {
            PushToast("Renaming... 2-minute pause so Google Drive only renames the videos (no re-uploads)", 0);
            Sleep(120000);
        }
        for (size_t i = 0; i < jobs.size(); i++) {
            ResortStep2(plans[i].moves, renamed, failed);
            std::lock_guard<std::mutex> lk(g_partMx);
            for (auto& [n, d] : plans[i].dates) g_dateUpdates.push_back({jobs[i].id, n, d});
        }
        if (failed) PushToast(Fmt("Renamed videos of %s: %d renamed, %d couldn't be (open in another program?)", label.c_str(), renamed, failed), 2);
        else PushToast(Fmt("%d video%s of %s now named by date - %d renamed", total, total == 1 ? "" : "s", label.c_str(), renamed), 1);
        g_recRescan = true;
        g_renumbering = false;
    }).detach();
}

// ---- deleting one video / screenshot from the list
static RecFile g_recDel; static bool g_openRecDel = false;
static bool HasRecycleBin(const std::wstring& path) {
    wchar_t root[MAX_PATH]; if (!GetVolumePathNameW(path.c_str(), root, MAX_PATH)) return false;
    SHQUERYRBINFO qi{}; qi.cbSize = sizeof(qi);
    return SUCCEEDED(SHQueryRecycleBinW(root, &qi)) && GetDriveTypeW(root) == DRIVE_FIXED;
}
static void DeleteRecFile(const RecFile& f) {
    std::thread([f]() {
        bool recycle = HasRecycleBin(f.path), ok;
        if (recycle) {
            std::wstring from = f.path; from.push_back(L'\0');                 // double-null terminated
            SHFILEOPSTRUCTW op{}; op.wFunc = FO_DELETE; op.pFrom = from.c_str();
            op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
            ok = SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted && GetFileAttributesW(f.path.c_str()) == INVALID_FILE_ATTRIBUTES;
        } else ok = DeleteFileW(f.path.c_str()) != 0;
        std::string nm = W2U(fs::path(f.path).filename().wstring());
        if (ok) PushToast(recycle ? "Moved " + nm + " to the Recycle Bin" : "Deleted " + nm, 0);
        else PushToast("Couldn't delete " + nm + " - is it still being recorded, or open in a player?", 2);
        g_recRescan = true;
    }).detach();
}
static void AskDeleteRec(const RecFile& f) { g_recDel = f; g_openRecDel = true; }
static void DrawDeleteRec() {
    if (g_openRecDel) { ImGui::OpenPopup("Delete this file?"); g_openRecDel = false; }
    BeginModalCentered(Sc(520));
    if (!ImGui::BeginPopupModal("Delete this file?", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) return;
    ImGui::PushTextWrapPos(Sc(480));
    ImGui::TextWrapped("%s", g_recDel.name.c_str());
    ImGui::PushFont(F_Small); ImGui::TextDisabled("%s  -  %s", FmtSize(g_recDel.size).c_str(), FmtAgo(g_recDel.mtime).c_str()); ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    static std::wstring rbFor; static bool rb = false;
    if (rbFor != g_recDel.path) { rbFor = g_recDel.path; rb = HasRecycleBin(g_recDel.path); }
    if (rb) ImGui::TextWrapped(g_recDel.cloud ? "It goes to the Recycle Bin, and Google Drive removes it from Drive too."
                                              : S.cloudMove ? "It goes to the Recycle Bin, so you can still get it back. It won't be moved to Google Drive."
                                                            : "It goes to the Recycle Bin, so you can still get it back.");
    else if (g_recDel.cloud) ImGui::TextWrapped("It's deleted from Google Drive. Drive keeps deleted files in its Trash for 30 days.");
    else ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "This drive has no Recycle Bin - the file is deleted for good.");
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    if (AccentButton("Delete")) { DeleteRecFile(g_recDel); ImGui::CloseCurrentPopup(); }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

static void DrawRecordingsTab(Game& g) {
    if (g.recordingsDir.empty()) {
        ImGui::TextDisabled("No recordings folder set for this game yet.");
        ImGui::Dummy(ImVec2(0, Sc(4)));
        std::string def = DefaultRecordingsDir(g.name);
        if (AccentButton("Use default folder")) { g.recordingsDir = def; SaveLibrary(); OpenRecordings(g); g_recScanTime = -100; }
        HelpTip(def.c_str());
        ImGui::SameLine();
        if (ImGui::Button("Choose folder...")) {
            std::string r = PickFolder(g_hwnd, def, L"Choose the folder for your recordings of this game");
            if (!r.empty()) { g.recordingsDir = r; SaveLibrary(); g_recScanTime = -100; }
        }
        return;
    }
    if (g_recFor != g.id || ImGui::GetTime() - g_recScanTime > 5.0 || g_recRescan.exchange(false)) ScanRecordings(g);

    ImGui::PushFont(F_Small);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("%s", g.recordingsDir.c_str());
    ImGui::PopFont();
    ImGui::SameLine();
    float bw1 = ImGui::CalcTextSize("Open folder").x + ImGui::GetStyle().FramePadding.x * 2;
    float bw2 = ImGui::CalcTextSize("Refresh").x + ImGui::GetStyle().FramePadding.x * 2;
    float bw3 = ImGui::CalcTextSize("Troubleshoot").x + ImGui::GetStyle().FramePadding.x * 2;
    float bw0 = ImGui::CalcTextSize("Move to Google Drive").x + ImGui::GetStyle().FramePadding.x * 2 + ImGui::GetStyle().ItemSpacing.x;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ContentRightLocal() - bw0 - bw1 - bw2 - bw3 - ImGui::GetStyle().ItemSpacing.x * 2));
    {   // manual "send what's on this PC to Drive now"
        std::wstring cdir = CloudDirFor(g);
        bool busy = !CloudIdle();
        bool renaming = g_renumbering.load();
        ImGui::BeginDisabled(!S.cloudMove || busy || renaming || g_driveWaitUntil);
        if (ImGui::Button(busy ? "Moving to Drive..." : renaming ? "Wait - renaming..." : "Move to Google Drive")) StartMoveToDrive(g.id);
        ImGui::EndDisabled();
        if (!S.cloudMove) HelpTip("Turn on \"Use Google Drive for recordings\" in Settings > Recording");
        else if (cdir.empty() && !busy) HelpTip("Moves this game's videos that are on this PC to Google Drive - starts Google Drive first if it isn't running");
        else if (busy) HelpTip("Already moving videos to Drive, one at a time - see Settings > Recording > Google Drive for progress");
        else if (renaming) HelpTip("Videos are being renamed (2-minute pause so Drive doesn't upload them again) - the button works again right after");
        else HelpTip("Moves every video of this game that's still on this PC into its Google Drive folder");
        ImGui::SameLine();
    }
    static bool askResort = false;
    if (ImGui::Button("Troubleshoot")) ImGui::OpenPopup("##rectrouble");
    if (ImGui::BeginPopup("##rectrouble")) {
        ImGui::BeginDisabled(g_renumbering.load());
        if (ImGui::MenuItem("Rename videos to their date")) askResort = true;
        ImGui::EndDisabled();
        ImGui::PushFont(F_Small);
        ImGui::TextDisabled("Renames old \"Part N\" videos to \"%s - <date> <time>\"", SanitizeFileName(g.name).c_str());
        ImGui::PopFont();
        ImGui::EndPopup();
    }
    HelpTip("Give older videos date names too");
    if (askResort) { ImGui::OpenPopup("Rename videos?"); askResort = false; }
    if (ImGui::BeginPopupModal("Rename videos?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::PushTextWrapPos(Sc(460));
            ImGui::TextWrapped("Videos of %s - in its recordings folder%s - get named by the date they were recorded:", g.name.c_str(),
                               S.cloudMove ? " and in Google Drive" : "");
            ImGui::TextDisabled("%s - 2026-12-03 22-14.mp4", SanitizeFileName(g.name).c_str());
            if (S.cloudMove) ImGui::TextDisabled("Videos already in the right place aren't touched. Takes about 2 minutes, so Google Drive\nonly renames the videos and doesn't upload them again.");
            ImGui::PopTextWrapPos();
            ImGui::Dummy(ImVec2(0, Sc(6)));
            if (AccentButton("Rename")) { StartResort(g.id); ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
            if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }

    ImGui::SameLine();
    if (ImGui::Button("Open folder")) OpenRecordings(g);
    ImGui::SameLine();
    if (ImGui::Button("Refresh")) ScanRecordings(g);

    if (g_recMissing) {
        ImGui::TextDisabled("This folder doesn't exist yet - it's created when you click Open folder.");
        return;
    }
    if (g_recFiles.empty()) {
        ImGui::PushTextWrapPos(0);
        ImGui::TextDisabled("No videos or screenshots here yet. Point your recorder (OBS, NVIDIA ShadowPlay, Xbox Game Bar...) "
                            "to this folder, or move your clips here - they'll show up automatically.");
        ImGui::PopTextWrapPos();
        return;
    }
    uint64_t total = 0;
    for (auto& f : g_recFiles) total += f.size;
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("%d file%s  -  %s   (double-click to open, right-click to delete)", (int)g_recFiles.size(), g_recFiles.size() == 1 ? "" : "s", FmtSize(total).c_str());
    ImGui::PopFont();

    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_PadOuterX;
    if (ImGui::BeginTable("##recs", 3, tf, ImVec2(0, std::max(Sc(140), ImGui::GetContentRegionAvail().y - Sc(6))))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_WidthStretch, 1.4f);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthStretch, 0.8f);
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin((int)g_recFiles.size());
        while (clip.Step()) {
            for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
                RecFile& f = g_recFiles[i];
                ImGui::PushID(i);
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Selectable(f.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick);
                if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) OpenInExplorer(f.path);
                bool moving = !f.cloud && !CloudIdle();          // the mover may be on this one right now
                if (ImGui::IsItemHovered() && !moving && ImGui::IsKeyPressed(ImGuiKey_Delete)) AskDeleteRec(f);
                if (ImGui::BeginPopupContextItem("##recctx")) {
                    if (ImGui::MenuItem("Open")) OpenInExplorer(f.path);
                    if (ImGui::MenuItem("Show in folder")) SelectInExplorer(f.path);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete...", "Del", false, !moving)) AskDeleteRec(f);
                    if (moving && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("Wait until moving to Google Drive has finished");
                    ImGui::EndPopup();
                }
                ImGui::TableNextColumn(); ImGui::TextDisabled("%s", FmtAgo(f.mtime).c_str());
                ImGui::TableNextColumn(); ImGui::TextDisabled("%s", FmtSize(f.size).c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
}

// --------------------------------------------------------------- main panel
static void StatCard(const char* label, const std::string& value, float w, float h, const char* sub = nullptr) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    if (Ink()) {      // no card: a big number, its label underneath, a hairline on the left
        dl->AddLine(ImVec2(p.x, p.y + Sc(4)), ImVec2(p.x, p.y + h - Sc(4)), U32(Mix(V4(S.bg), V4(S.text), 0.16f)), 1.0f);
        ImGui::PushClipRect(p, ImVec2(p.x + w - Sc(6), p.y + h), true);
        dl->AddText(F_Num, F_Num->FontSize, ImVec2(p.x + Sc(14), p.y + Sc(2)), U32(V4(S.text)), value.c_str());
        std::string lab = Titled(label);
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(14), p.y + Sc(6) + F_Num->FontSize), U32(V4(S.dim)), lab.c_str());
        if (sub) dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(14), p.y + Sc(8) + F_Num->FontSize + F_Small->FontSize), U32(Mix(V4(S.dim), V4(S.bg), 0.3f)), sub);
        ImGui::PopClipRect();
        ImGui::Dummy(ImVec2(w, h));
        return;
    }
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(V4(S.panel)), S.rounding);
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(14), p.y + Sc(12)), U32(V4(S.dim)), label);
    ImGui::PushClipRect(p, ImVec2(p.x + w - Sc(8), p.y + h), true);
    dl->AddText(F_Title, F_Title->FontSize, ImVec2(p.x + Sc(14), p.y + Sc(12) + F_Small->FontSize + Sc(4)), U32(V4(S.text)), value.c_str());
    if (sub) dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(14), p.y + h - F_Small->FontSize - Sc(10)), U32(V4(S.dim)), sub);
    ImGui::PopClipRect();
    ImGui::Dummy(ImVec2(w, h));
}

static int64_t MonthStart(int y, int m) {   // m 0..11, y = years since 1900
    std::tm tm{}; tm.tm_year = y + m / 12 - (m < 0 && m % 12 ? 1 : 0); tm.tm_mon = ((m % 12) + 12) % 12; tm.tm_mday = 1; tm.tm_hour = 12; tm.tm_isdst = -1;
    return (int64_t)mktime(&tm);
}

static bool RangeButton(const char* label, bool selected) {
    ImGui::PushFont(F_Small);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(9), Sc(3)));
    if (selected) {
        ImVec4 ac = V4(S.accent);
        ImGui::PushStyleColor(ImGuiCol_Button, ac);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ac);
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ac);
        ImGui::PushStyleColor(ImGuiCol_Text, OnAccent());
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, V4(S.panel));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(V4(S.panel), V4(S.accent), 0.25f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, Mix(V4(S.panel), V4(S.accent), 0.45f));
        ImGui::PushStyleColor(ImGuiCol_Text, V4(S.dim));
    }
    bool r = ImGui::Button(label);
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar();
    ImGui::PopFont();
    return r;
}


static int64_t WeekStart(int64_t t);
static int64_t AddDays(int64_t t, int days);
// Ink tabs have no background: the open one gets a thick underline in the accent colour
static void TabMark() {
    if (!Ink()) return;
    ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(a.x + Sc(6), b.y - Sc(3)), ImVec2(b.x - Sc(6), b.y), U32(V4(S.accent)));
}

// A year-style calendar of the last 26 weeks (one square per day) + "at your pace" line.
static void DrawPlayCalendar(Game& g) {
    int64_t now = NowUnix();
    int64_t today = LocalMidnight(now);
    std::map<int64_t, int64_t> perDay;
    for (auto& x : g.sessions) perDay[LocalMidnight(x.start)] += x.seconds;
    if (g.running) perDay[LocalMidnight(g.sessionStart)] += g.sessionSecs;
    const int weeks = 26;
    int64_t thisMonday = WeekStart(today);
    int64_t firstMonday = AddDays(thisMonday, -7 * (weeks - 1));
    int64_t mx = 1; for (auto& [d, v] : perDay) if (d >= firstMonday) mx = std::max(mx, v);
    float avail = ImGui::GetContentRegionAvail().x;
    float labelW = Sc(30), gap = Sc(3);
    float cell = std::clamp((avail - labelW) / weeks - gap, Sc(8), Sc(16));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float top = p.y + F_Small->FontSize + Sc(4);
    static const char* dn[] = {"Mon", "", "Wed", "", "Fri", "", ""};
    for (int r = 0; r < 7; r++) if (*dn[r]) dl->AddText(F_Small, F_Small->FontSize * 0.9f, ImVec2(p.x, top + r * (cell + gap) + (cell - F_Small->FontSize * 0.9f) * 0.5f), U32(V4(S.dim)), dn[r]);
    ImVec4 empty = Mix(V4(S.bg), V4(S.text), 0.07f), ac = V4(S.accent);
    int lastMonth = -1;
    std::string tip;
    for (int wk = 0; wk < weeks; wk++) {
        int64_t monday = AddDays(firstMonday, 7 * wk);
        float x = p.x + labelW + wk * (cell + gap);
        std::tm mt = LocalTm(monday);
        if (mt.tm_mon != lastMonth) {
            if (lastMonth != -1 || wk == 0) dl->AddText(F_Small, F_Small->FontSize * 0.9f, ImVec2(x, p.y), U32(V4(S.dim)), FmtDate(monday, "%b").c_str());
            lastMonth = mt.tm_mon;
        }
        for (int r = 0; r < 7; r++) {
            int64_t day = AddDays(monday, r);
            if (day > today) continue;
            auto it = perDay.find(day);
            int64_t v = it == perDay.end() ? 0 : it->second;
            ImVec4 c = empty;
            if (v > 0) { float t = std::clamp((float)std::sqrt((double)v / mx), 0.0f, 1.0f); c = Mix(Mix(empty, ac, 0.35f), ac, t); }
            ImVec2 a(x, top + r * (cell + gap)), b(a.x + cell, a.y + cell);
            dl->AddRectFilled(a, b, U32(c), Ink() ? 0.0f : Sc(2));
            if (day == today) dl->AddRect(a, b, U32(V4(S.text, 0.6f)), Ink() ? 0.0f : Sc(2));
            if (ImGui::IsMouseHoveringRect(a, b)) tip = FmtDate(day, "%A %d %b %Y") + (v ? "  -  " + FmtDuration(v) : std::string("  -  not played"));
        }
    }
    ImGui::Dummy(ImVec2(avail, (top - p.y) + 7 * (cell + gap) + Sc(4)));
    if (!tip.empty()) ImGui::SetTooltip("%s", tip.c_str());

    // pace over the last 4 weeks vs. how long the game takes
    int64_t recent = 0;
    for (auto& [d, v] : perDay) if (d > AddDays(today, -28)) recent += v;
    double perWeek = recent / 4.0;
    std::string line = recent ? "Last 4 weeks: " + FmtDuration((int64_t)perWeek) + " a week." : "Not played in the last 4 weeks.";
    if (g.meta.is_object() && g.meta.contains("ttb") && g.meta["ttb"].is_object()) {
        auto& t = g.meta["ttb"];
        int64_t main = t.value("hastily", (int64_t)0), normal = t.value("normally", (int64_t)0), full = t.value("completely", (int64_t)0);
        int64_t goal = normal ? normal : main;
        const char* goalName = normal ? "main story + extras" : "the main story";
        if (goal > 0) {
            if (g.totalSeconds >= goal) {
                if (full > g.totalSeconds) line += Fmt(" You're past the usual %s time (%s) - 100%% usually takes %s.", goalName, FmtDuration(goal).c_str(), FmtDuration(full).c_str());
                else line += Fmt(" You're past the usual %s time (%s).", goalName, FmtDuration(goal).c_str());
            } else if (perWeek > 60) {
                double wks = (goal - g.totalSeconds) / perWeek;
                std::string when = wks < 1.0 ? "within a week" : wks < 1.5 ? "in about a week" : Fmt("in about %.0f weeks", wks);
                line += Fmt(" At that pace you'd finish %s (%s) %s.", goalName, FmtDuration(goal).c_str(), when.c_str());
            } else line += Fmt(" %s left until the usual %s time.", FmtDuration(goal - g.totalSeconds).c_str(), goalName);
        }
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + avail);
    ImGui::TextDisabled("%s", line.c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
}

static void DrawActivity(Game& g) {
    int64_t now = NowUnix();
    int64_t today = LocalMidnight(now);

    // ---- summary: first played, days played, longest session, untracked time
    int64_t first = g.firstPlayed;
    if (g.running && (!first || g.sessionStart < first)) first = g.sessionStart;
    int64_t tracked = 0, longest = 0;
    std::vector<int64_t> dayKeys;
    for (auto& x : g.sessions) {
        tracked += x.seconds; longest = std::max(longest, x.seconds);
        dayKeys.push_back(LocalMidnight(x.start));
    }
    if (g.running) { tracked += g.sessionSecs; longest = std::max(longest, g.sessionSecs); dayKeys.push_back(LocalMidnight(g.sessionStart)); }
    std::sort(dayKeys.begin(), dayKeys.end());
    int daysPlayed = (int)(std::unique(dayKeys.begin(), dayKeys.end()) - dayKeys.begin());
    int64_t untracked = g.totalSeconds - tracked;

    {
        float sp = ImGui::GetStyle().ItemSpacing.x;
        float w = (ImGui::GetContentRegionAvail().x - sp * 2) / 3.0f, h = Sc(70);
        std::string fp = first ? FmtDate(first, "%d %b %Y") : std::string("-");
        std::string fpSub;
        if (first) {
            int64_t ago = (today - LocalMidnight(first)) / 86400;
            fpSub = ago <= 0 ? "today" : ago == 1 ? "yesterday" : (ago < 365 ? Fmt("%lld days ago", (long long)ago)
                                                                     : Fmt("%.1f years ago", ago / 365.25));
        } else fpSub = "not played yet";
        ImDrawList* dl = ImGui::GetWindowDrawList();
        auto chip = [&](const char* label, const std::string& value, const std::string& sub) {
            if (Ink()) { StatCard(label, value, w, h + Sc(6), sub.c_str()); return; }
            ImVec2 p = ImGui::GetCursorScreenPos();
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(V4(S.panel)), S.rounding);
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(14), p.y + Sc(10)), U32(V4(S.dim)), label);
            ImGui::PushClipRect(p, ImVec2(p.x + w - Sc(6), p.y + h), true);
            dl->AddText(F_Bold, F_Bold->FontSize * 1.15f, ImVec2(p.x + Sc(14), p.y + Sc(12) + F_Small->FontSize), U32(V4(S.text)), value.c_str());
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(14), p.y + h - F_Small->FontSize - Sc(9)), U32(V4(S.dim)), sub.c_str());
            ImGui::PopClipRect();
            ImGui::Dummy(ImVec2(w, h));
        };
        chip("FIRST PLAYED", fp, fpSub);
        if (ImGui::IsItemHovered() && first)
            ImGui::SetTooltip("%s\nYou can change this in Edit > Advanced\n(e.g. for games you played before ANTI OCD).", FmtDate(first, "%A, %d %B %Y, %H:%M").c_str());
        ImGui::SameLine();
        chip("DAYS PLAYED", Fmt("%d", daysPlayed), daysPlayed ? ("since " + FmtDate(dayKeys[0] + 3600, "%d %b %Y")) : std::string("-"));
        ImGui::SameLine();
        chip("LONGEST SESSION", longest ? FmtDuration(longest) : std::string("-"),
             untracked > 60 ? FmtDuration(untracked) + " added manually" : std::string("tracked sessions"));
    }
    ImGui::Dummy(ImVec2(0, Sc(4)));

    // ---- range selector
    static const char* ranges[] = {"2 weeks", "30 days", "12 months", "All time"};
    SectionLabel("PLAYTIME");
    ImGui::SameLine();
    {
        float total = 0;
        ImGui::PushFont(F_Small);
        for (auto* r : ranges) total += ImGui::CalcTextSize(r).x + Sc(18) + ImGui::GetStyle().ItemSpacing.x;
        ImGui::PopFont();
        ImGui::SetCursorPosX(ContentRightLocal() - total + ImGui::GetStyle().ItemSpacing.x);
        for (int i = 0; i < 4; i++) {
            if (i) ImGui::SameLine();
            if (RangeButton(ranges[i], S.activityRange == i)) { S.activityRange = i; SaveSettings(); }
        }
    }

    // ---- buckets
    // unit: 0 = day, 1 = month, 2 = year
    int unit = 0;
    std::vector<int64_t> keys;      // day: local midnight; month: y*12+m; year: y
    auto monthKey = [](int64_t t) { std::tm tm = LocalTm(t); return (int64_t)tm.tm_year * 12 + tm.tm_mon; };
    auto yearKey  = [](int64_t t) { return (int64_t)LocalTm(t).tm_year; };
    auto addDays = [&](int n) { for (int i = n - 1; i >= 0; i--) keys.push_back(LocalMidnight(today - (int64_t)i * 86400 + 7200)); };

    int range = S.activityRange;
    if (range == 3 && !first) range = 0;
    if (range == 0) addDays(14);
    else if (range == 1) addDays(30);
    else if (range == 2) { unit = 1; int64_t cur = monthKey(now); for (int64_t k = cur - 11; k <= cur; k++) keys.push_back(k); }
    else {
        int64_t spanDays = (today - LocalMidnight(first)) / 86400 + 1;
        if (spanDays <= 31) addDays((int)std::max<int64_t>(7, spanDays));
        else {
            int64_t m0 = monthKey(first), m1 = monthKey(now);
            if (m1 - m0 + 1 <= 36) { unit = 1; for (int64_t k = m0; k <= m1; k++) keys.push_back(k); }
            else { unit = 2; for (int64_t k = yearKey(first); k <= yearKey(now); k++) keys.push_back(k); }
        }
    }
    const int N = (int)keys.size();
    std::vector<double> vals(N, 0.0);
    auto keyOf = [&](int64_t t) -> int64_t { return unit == 0 ? LocalMidnight(t) : unit == 1 ? monthKey(t) : yearKey(t); };
    auto addTo = [&](int64_t start, int64_t secs) {
        int64_t k = keyOf(start);
        auto it = std::lower_bound(keys.begin(), keys.end(), k);
        if (it != keys.end() && *it == k) vals[it - keys.begin()] += (double)secs;
    };
    for (auto& x : g.sessions) addTo(x.start, x.seconds);
    if (g.running) addTo(g.sessionStart, g.sessionSecs);
    double mx = 0, sum = 0;
    for (double v : vals) { mx = std::max(mx, v); sum += v; }

    auto bucketTime = [&](int i) -> int64_t {
        if (unit == 0) return keys[i] + 3600;
        if (unit == 1) return MonthStart((int)(keys[i] / 12), (int)(keys[i] % 12));
        return MonthStart((int)keys[i], 0);
    };

    // ---- chart
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x, h = Sc(160);
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), U32(V4(S.panel)), S.rounding);
    std::string tot = FmtDuration((int64_t)sum) + " in this period";
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + w - F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, tot.c_str()).x - Sc(14), p.y + Sc(8)),
                U32(V4(S.dim)), tot.c_str());
    float padX = Sc(14), padTop = Sc(28), labelH = F_Small->FontSize + Sc(10);
    float chartH = h - padTop - labelH;
    float slot = (w - padX * 2) / std::max(1, N), bw = std::max(Sc(2), slot * (N > 40 ? 0.7f : 0.58f));
    int labelEvery = std::max(1, (int)std::ceil(Sc(unit == 0 ? 30.0f : 40.0f) / slot));
    ImVec2 mouse = ImGui::GetIO().MousePos;
    int hoverIdx = -1;
    for (int i = 0; i < N; i++) {
        float x0 = p.x + padX + slot * i + (slot - bw) * 0.5f;
        float frac = mx > 0 ? (float)(vals[i] / mx) : 0.0f;
        float bh = std::max(Sc(3), chartH * frac);
        float yb = p.y + padTop + chartH;
        bool hov = mouse.x >= p.x + padX + slot * i && mouse.x < p.x + padX + slot * (i + 1) && mouse.y >= p.y && mouse.y < p.y + h;
        if (hov) hoverIdx = i;
        ImVec4 col = vals[i] > 0 ? V4(S.accent, hov ? 1.0f : 0.85f) : Mix(V4(S.panel), V4(S.text), 0.10f);
        dl->AddRectFilled(ImVec2(x0, yb - bh), ImVec2(x0 + bw, yb), U32(col), std::min(Sc(5), bw * 0.5f));

        bool last = i == N - 1;
        if (!last && (N - 1 - i) % labelEvery != 0) continue;
        if (!last && (N - 1 - i) < labelEvery) continue;   // keep room for the last label
        int64_t t = bucketTime(i);
        std::string lbl;
        if (unit == 0) lbl = (last && keys[i] == today) ? "Today" : FmtDate(t, "%d");
        else if (unit == 1) lbl = (LocalTm(t).tm_mon == 0 || i == 0) ? FmtDate(t, "%b %y") : FmtDate(t, "%b");
        else lbl = FmtDate(t, "%Y");
        ImVec2 ls = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, lbl.c_str());
        float lx = std::clamp(x0 + bw * 0.5f - ls.x * 0.5f, p.x + Sc(4), p.x + w - ls.x - Sc(4));
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(lx, yb + Sc(5)), U32(last ? V4(S.text) : V4(S.dim)), lbl.c_str());
    }
    ImGui::Dummy(ImVec2(w, h));
    if (hoverIdx >= 0 && ImGui::IsItemHovered()) {
        int64_t t = bucketTime(hoverIdx);
        const char* f = unit == 0 ? "%A, %d %b %Y" : unit == 1 ? "%B %Y" : "%Y";
        ImGui::SetTooltip("%s\n%s played", FmtDate(t, f).c_str(), FmtDuration((int64_t)vals[hoverIdx]).c_str());
    }

    ImGui::Dummy(ImVec2(0, Sc(6)));
    SectionLabel("SESSIONS");
    if (g.sessions.empty() && !g.running) {
        ImGui::TextDisabled("No sessions yet. Play the game and they'll show up here.");
        return;
    }
    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_PadOuterX;
    const bool perf = false;          // performance has its own tab now
    if (ImGui::BeginTable("##sessions", perf ? 6 : 3, tf, ImVec2(0, std::max(Sc(140), ImGui::GetContentRegionAvail().y - Sc(6))))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_WidthStretch, 2.0f);
        ImGui::TableSetupColumn("Started", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        ImGui::TableSetupColumn("Duration", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        if (perf) {
            ImGui::TableSetupColumn("CPU", ImGuiTableColumnFlags_WidthStretch, 0.7f);
            ImGui::TableSetupColumn("GPU", ImGuiTableColumnFlags_WidthStretch, 0.7f);
            ImGui::TableSetupColumn("Memory", ImGuiTableColumnFlags_WidthStretch, 0.9f);
        }
        ImGui::TableHeadersRow();
        if (g.running) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextColored(GreenCol(), ICON_DOT " Now playing");
            ImGui::TableNextColumn(); ImGui::TextUnformatted(FmtDate(g.sessionStart, "%H:%M").c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(FmtClock(g.sessionSecs).c_str());
        }
        for (int i = (int)g.sessions.size() - 1; i >= 0; i--) {
            auto& s = g.sessions[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn(); ImGui::TextUnformatted(FmtDate(s.start, "%a, %d %b %Y").c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(FmtDate(s.start, "%H:%M").c_str());
            ImGui::TableNextColumn(); ImGui::TextUnformatted(FmtDuration(s.seconds).c_str());
        }
        ImGui::EndTable();
    }
}

static void DetailRow(const char* label, const std::string& value, const char* empty = "-") {
    ImGui::TableNextRow();
    ImGui::TableNextColumn(); ImGui::TextDisabled("%s", label);
    ImGui::TableNextColumn();
    if (value.empty()) ImGui::TextDisabled("%s", empty);
    else {
        ImGui::TextWrapped("%s", value.c_str());
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to copy");
        if (ImGui::IsItemClicked()) { ImGui::SetClipboardText(value.c_str()); PushToast("Copied to clipboard", 0); }
    }
}

static void DrawWelcome() {
    ImVec2 avail = ImGui::GetContentRegionAvail();
    float w = std::min(avail.x, Sc(460));
    ImGui::SetCursorPos(ImVec2((avail.x - w) * 0.5f + ImGui::GetStyle().WindowPadding.x, avail.y * 0.30f));
    ImGui::BeginGroup();
    ImGui::PushFont(F_Huge);
    ImGui::TextUnformatted("Welcome to ANTI OCD");
    ImGui::PopFont();
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ImGui::PushStyleColor(ImGuiCol_Text, V4(S.dim));
    ImGui::TextWrapped("Your personal launcher. Add any game .exe and ANTI OCD will track how long you play it, "
                       "whether you start it from here or from the exe itself. Keep notes, and back up save folders in one click.");
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(10)));
    if (AccentButton("+  Add your first game", ImVec2(Sc(220), Sc(42)))) ImGui::OpenPopup("##addmenu1");
    AddGameMenu("##addmenu1");
    ImGui::SameLine();
    ImGui::TextDisabled("or drag & drop .exe files here");
    ImGui::EndGroup();
}

// ------------------------------------------------------------ Steam achievements (read from Steam's own files)
// Steam keeps, for every game you've launched through it:
//   <Steam>\appcache\stats\UserGameStatsSchema_<appid>.bin   - the achievement list (names, descriptions, icons)
//   <Steam>\appcache\stats\UserGameStats_<account>_<appid>.bin - your unlocks (bit fields) and unlock times
// Both are Valve "binary KeyValues". The format isn't documented, so everything here is defensive:
// a file that doesn't look right is ignored (shows nothing) instead of showing wrong numbers.
struct KV {
    std::string name, str;
    int type = 0;                // 0 section, 1 string, 2 int, 3 float, 7/10 64-bit
    int64_t i = 0; double f = 0;
    std::vector<KV> kids;
    const KV* get(const char* n) const { for (auto& k : kids) if (_stricmp(k.name.c_str(), n) == 0) return &k; return nullptr; }
    std::string s() const { return type == 1 ? str : type == 3 ? std::to_string(f) : type == 0 ? std::string() : std::to_string(i); }
    int64_t n() const { return type == 1 ? _atoi64(str.c_str()) : type == 3 ? (int64_t)f : i; }
};

static bool KVParse(const std::string& b, size_t& p, KV& into, int depth) {
    if (depth > 40) return false;
    auto cstr = [&](std::string& out) -> bool {
        size_t e = b.find('\0', p);
        if (e == std::string::npos) return false;
        out.assign(b, p, e - p); p = e + 1; return true;
    };
    auto rd = [&](void* dst, size_t n) -> bool { if (p + n > b.size()) return false; memcpy(dst, b.data() + p, n); p += n; return true; };
    while (p < b.size()) {
        uint8_t t = (uint8_t)b[p++];
        if (t == 8 || t == 11) return true;                       // end of section
        KV k; k.type = t;
        if (!cstr(k.name)) return false;
        switch (t) {
            case 0: if (!KVParse(b, p, k, depth + 1)) return false; break;
            case 1: if (!cstr(k.str)) return false; break;
            case 2: case 4: case 6: { int32_t v; if (!rd(&v, 4)) return false; k.i = v; k.type = 2; break; }
            case 3: { float v; if (!rd(&v, 4)) return false; k.f = v; break; }
            case 7: case 10: { int64_t v; if (!rd(&v, 8)) return false; k.i = v; k.type = 7; break; }
            case 5: {                                              // wide string: UTF-16 up to a 0 char
                std::wstring w; uint16_t c;
                for (;;) { if (!rd(&c, 2)) return false; if (!c) break; w += (wchar_t)c; if (w.size() > 4096) return false; }
                k.str = W2U(w); k.type = 1; break;
            }
            default: return false;                                // unknown type: don't guess
        }
        into.kids.push_back(std::move(k));
        if (into.kids.size() > 200000) return false;
    }
    return depth == 0;
}
static bool KVLoad(const fs::path& f, KV& root) {
    std::string b;
    std::error_code ec;
    if (fs::file_size(f, ec) > 64u * 1024 * 1024 || ec) return false;
    if (!ReadFileAll(f, b) || b.empty()) return false;
    size_t p = 0;
    root = KV();
    return KVParse(b, p, root, 0);
}
static const KV* KVFind(const KV& n, const char* name, int maxDepth) {   // first node with that name, breadth-ish
    if (const KV* k = n.get(name)) return k;
    if (maxDepth <= 0) return nullptr;
    for (auto& c : n.kids) if (c.type == 0) if (const KV* k = KVFind(c, name, maxDepth - 1)) return k;
    return nullptr;
}

// --- text VDF (libraryfolders.vdf, appmanifest_*.acf): we only need "key" "value" pairs
static std::vector<std::pair<std::string, std::string>> VdfPairs(const std::string& t) {
    std::vector<std::string> tok;
    for (size_t i = 0; i < t.size(); i++) {
        if (t[i] != '"') continue;
        std::string s;
        for (i++; i < t.size() && t[i] != '"'; i++) { if (t[i] == '\\' && i + 1 < t.size()) { i++; s += t[i]; } else s += t[i]; }
        tok.push_back(s);
    }
    std::vector<std::pair<std::string, std::string>> out;
    for (size_t i = 0; i + 1 < tok.size(); i++) out.push_back({tok[i], tok[i + 1]});   // includes some section/key pairs - harmless
    return out;
}

static fs::path SteamRoot() {
    static fs::path cached; static bool done = false;
    if (done) return cached;
    done = true;
    wchar_t buf[MAX_PATH]; DWORD sz = sizeof(buf);
    std::error_code ec;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, buf, &sz) == ERROR_SUCCESS) {
        fs::path p(buf); if (fs::is_directory(p / L"steamapps", ec)) { cached = p.make_preferred(); return cached; }
    }
    sz = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Valve\\Steam", L"InstallPath", RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, nullptr, buf, &sz) == ERROR_SUCCESS) {
        fs::path p(buf); if (fs::is_directory(p / L"steamapps", ec)) { cached = p; return cached; }
    }
    for (const wchar_t* c : {L"C:\\Program Files (x86)\\Steam", L"C:\\Program Files\\Steam"}) if (fs::is_directory(fs::path(c) / L"steamapps", ec)) { cached = c; break; }
    return cached;
}

struct SteamApp { int appid = 0; std::string name; fs::path dir; };
static const std::vector<SteamApp>& SteamApps(bool refresh = false) {      // every installed Steam game
    static std::vector<SteamApp> apps; static ULONGLONG at = 0;
    if (!refresh && at && GetTickCount64() - at < 10 * 60 * 1000ULL) return apps;
    at = GetTickCount64();
    apps.clear();
    fs::path root = SteamRoot();
    if (root.empty()) return apps;
    std::vector<fs::path> libs = {root};
    std::string vdf;
    if (ReadFileAll(root / L"steamapps" / L"libraryfolders.vdf", vdf))
        for (auto& [k, v] : VdfPairs(vdf)) if (k == "path") { fs::path lp(U2W(v)); bool dup = false; for (auto& l : libs) dup |= SamePath(W2U(l.wstring()), W2U(lp.wstring())); if (!dup) libs.push_back(lp); }
    std::error_code ec;
    for (auto& lib : libs) {
        fs::path sa = lib / L"steamapps";
        for (auto& e : fs::directory_iterator(sa, fs::directory_options::skip_permission_denied, ec)) {
            std::wstring fn = LowerW(e.path().filename().wstring());
            if (fn.rfind(L"appmanifest_", 0) != 0 || e.path().extension() != L".acf") continue;
            std::string t; if (!ReadFileAll(e.path(), t)) continue;
            SteamApp a;
            for (auto& [k, v] : VdfPairs(t)) {
                if (k == "appid" && !a.appid) a.appid = atoi(v.c_str());
                else if (k == "name" && a.name.empty()) a.name = v;
                else if (k == "installdir" && a.dir.empty()) a.dir = sa / L"common" / U2W(v);
            }
            if (a.appid > 0) apps.push_back(a);
        }
    }
    return apps;
}

// Which Steam app is this game? Its .exe inside a Steam game folder, else the same name.
static int DetectSteamAppId(const Game& g) {
    std::wstring exe = LowerW(fs::path(ExpandEnv(U2W(g.exe))).make_preferred().wstring());
    for (auto& a : SteamApps()) {
        std::wstring d = LowerW(a.dir.wstring());
        if (!d.empty() && exe.size() > d.size() && exe.compare(0, d.size(), d) == 0 && (exe[d.size()] == L'\\' || exe[d.size()] == L'/')) return a.appid;
    }
    std::string want = NormWords(g.name);
    for (auto& a : SteamApps()) if (!want.empty() && NormWords(a.name) == want) return a.appid;
    return 0;
}

struct AchDef {
    std::string api, name, desc, icon, iconGray;
    bool hidden = false, unlocked = false;
    int stat = 0, bit = 0;
    int64_t unlockedAt = 0;
    float rarity = -1;           // % of players who have it (-1 = unknown)
    ID3D11ShaderResourceView* tex = nullptr; int texW = 0, texH = 0; bool texTried = false; bool texGray = false;
};
struct AchState {
    int appid = 0;
    std::vector<AchDef> list;
    int unlocked = 0;
    int64_t schemaMt = 0, statsMt = 0;
    std::string why;             // shown when there's nothing to show
    ULONGLONG nextCheck = 0;
    bool netAsked = false;
    fs::path statsPath; ULONGLONG statsPathAt = 0;   // newest UserGameStats file (looked up once a minute)
    int source = 0;              // 0 Steam, 1 the game's own achievement record (RUNE / CODEX / GSE / Goldberg)
    std::string sourceLabel; std::wstring sourcePath;
};
static std::map<std::string, AchState> g_ach;          // by game id

static fs::path StatsDir() { fs::path r = SteamRoot(); return r.empty() ? r : r / L"appcache" / L"stats"; }
static fs::path NewestUserStats(int appid) {
    fs::path best; int64_t bt = 0; std::error_code ec;
    std::wstring suf = L"_" + std::to_wstring(appid) + L".bin";
    for (auto& e : fs::directory_iterator(StatsDir(), fs::directory_options::skip_permission_denied, ec)) {
        std::wstring fn = e.path().filename().wstring();
        if (fn.rfind(L"UserGameStats_", 0) != 0 || fn.size() <= suf.size() || fn.compare(fn.size() - suf.size(), suf.size(), suf) != 0) continue;
        if (fn.rfind(L"UserGameStatsSchema_", 0) == 0) continue;
        int64_t t = FileWriteUnix(e.path());
        if (t >= bt) { bt = t; best = e.path(); }
    }
    return best;
}
static std::string KVText(const KV* n) {          // display text: the english one, else the first one
    if (!n) return "";
    if (n->type != 0) return n->s();
    if (const KV* e = n->get("english")) return e->s();
    for (auto& k : n->kids) if (k.type == 1 && _stricmp(k.name.c_str(), "token") != 0) return k.str;
    return "";
}

// (Re)read both files when they changed. Returns the achievements that became unlocked just now.
static std::vector<AchDef> RefreshAch(Game& g, AchState& st, bool force) {
    std::vector<AchDef> fresh;
    if (st.appid != g.steamAppId) { st = AchState(); st.appid = g.steamAppId; force = true; }
    if (!st.appid) { st.why = SteamRoot().empty() ? "Steam isn't installed on this PC." : "Not matched to a Steam game."; return fresh; }
    fs::path schema = StatsDir() / (L"UserGameStatsSchema_" + std::to_wstring(st.appid) + L".bin");
    std::error_code ec;
    if (!fs::exists(schema, ec)) { st.list.clear(); st.unlocked = 0; st.why = "Steam hasn't downloaded this game's achievement list yet - start the game once through Steam."; return fresh; }
    int64_t smt = FileWriteUnix(schema);
    if (st.statsPath.empty() || GetTickCount64() - st.statsPathAt > 60000) { st.statsPath = NewestUserStats(st.appid); st.statsPathAt = GetTickCount64(); }
    fs::path stats = st.statsPath;
    int64_t umt = stats.empty() ? 0 : FileWriteUnix(stats);
    if (!force && smt == st.schemaMt && umt == st.statsMt) return fresh;
    // schema
    std::vector<AchDef> list;
    if (smt != st.schemaMt || force || st.list.empty()) {
        KV root;
        if (!KVLoad(schema, root)) { st.why = "Couldn't read Steam's achievement list for this game."; st.list.clear(); return fresh; }
        const KV* statsNode = KVFind(root, "stats", 2);
        if (statsNode) for (auto& s : statsNode->kids) {
            if (s.type != 0) continue;
            const KV* ty = s.get("type");
            std::string tys = ty ? ty->s() : std::string();
            bool isAch = ty && (ty->n() == 4 || ty->n() == 5 || tys.find("ACHIEVEMENTS") != std::string::npos);
            const KV* bits = s.get("bits");
            if (!isAch || !bits) continue;
            int statId = s.get("id") ? (int)s.get("id")->n() : atoi(s.name.c_str());
            for (auto& b : bits->kids) {
                if (b.type != 0) continue;
                AchDef a;
                a.stat = statId;
                a.bit = b.get("bit") ? (int)b.get("bit")->n() : atoi(b.name.c_str());
                if (a.bit < 0 || a.bit > 31) continue;
                a.api = b.get("name") ? b.get("name")->s() : std::string();
                const KV* d = b.get("display");
                if (d) {
                    a.name = KVText(d->get("name")); a.desc = KVText(d->get("desc"));
                    a.hidden = d->get("hidden") && d->get("hidden")->n() != 0;
                    a.icon = d->get("icon") ? d->get("icon")->s() : std::string();
                    a.iconGray = d->get("icon_gray") ? d->get("icon_gray")->s() : std::string();
                }
                if (a.name.empty()) a.name = a.api;
                if (!a.name.empty()) list.push_back(a);
            }
        }
        if (list.empty()) { st.why = "This game has no Steam achievements."; st.list.clear(); st.schemaMt = smt; return fresh; }
        // keep icons / rarity already loaded
        for (auto& a : list) for (auto& o : st.list) if (o.stat == a.stat && o.bit == a.bit) { a.tex = o.tex; a.texW = o.texW; a.texH = o.texH; a.texTried = o.texTried; a.texGray = o.texGray; a.rarity = o.rarity; a.unlocked = o.unlocked; o.tex = nullptr; }   // (a game update rewrites the list - old unlocks aren't "new")
        for (auto& o : st.list) if (o.tex) TrashTexture(o.tex);
    } else list = st.list;
    // your unlocks
    std::map<std::pair<int, int>, int64_t> unlockedAt;
    std::set<std::pair<int, int>> unlockedSet;
    if (!stats.empty()) {
        KV root;
        if (KVLoad(stats, root)) {
            std::set<int> statIds; for (auto& a : list) statIds.insert(a.stat);
            std::function<void(const KV&, int)> walk = [&](const KV& n, int depth) {
                for (auto& c : n.kids) {
                    if (c.type != 0) continue;
                    const KV* data = c.get("data");
                    int sid = atoi(c.name.c_str());
                    if (data && statIds.count(sid) && !c.name.empty() && isdigit((unsigned char)c.name[0])) {
                        uint32_t bits = (uint32_t)data->n();
                        for (int bt = 0; bt < 32; bt++) if (bits & (1u << bt)) unlockedSet.insert({sid, bt});
                        if (const KV* times = c.get("AchievementTimes"))
                            for (auto& t : times->kids) unlockedAt[{sid, atoi(t.name.c_str())}] = t.n();
                    } else if (depth < 3) walk(c, depth + 1);
                }
            };
            walk(root, 0);
        }
    }
    int count = 0;
    for (auto& a : list) {
        bool was = a.unlocked;
        a.unlocked = unlockedSet.count({a.stat, a.bit}) > 0;
        auto it = unlockedAt.find({a.stat, a.bit});
        a.unlockedAt = a.unlocked && it != unlockedAt.end() ? it->second : 0;
        if (a.unlocked) count++;
        if (a.unlocked && !was && st.statsMt) fresh.push_back(a);    // st.statsMt == 0: first read, not "new"
    }
    st.list = std::move(list);
    st.unlocked = count;
    st.schemaMt = smt; st.statsMt = umt;
    st.why.clear();
    g.achUnlocked = count; g.achTotal = (int)st.list.size();
    return fresh;
}

// --- icons + how rare each one is: fetched in the background, saved under the art folder
struct AchNetResult { int appid; std::map<std::string, float> rarity; };
static std::mutex g_achNetMx;
static std::vector<AchNetResult> g_achNetResults;
static fs::path AchIconDir(int appid) { return ArtDir() / L"achievements" / std::to_wstring(appid); }
static std::string AchIconFile(const std::string& icon) {
    std::string f = icon;
    for (auto& ch : f) if (!isalnum((unsigned char)ch) && ch != '.' && ch != '_' && ch != '-') ch = '_';
    if (f.find('.') == std::string::npos) f += ".jpg";
    return f;
}
static void AchFetch(int appid, std::vector<std::string> icons, std::string testBase) {
    std::thread([appid, icons, testBase]() {
        AchNetResult r; r.appid = appid;
        fs::path dir = AchIconDir(appid);
        std::error_code ec; fs::create_directories(dir, ec);
        // rarity (public, no key) - cached for a day
        fs::path rf = dir / L"global.json";
        std::string body;
        bool fresh = fs::exists(rf, ec) && NowUnix() - FileWriteUnix(rf) < 86400 && ReadFileAll(rf, body);
        if (!fresh) {
            std::string url = testBase.empty() ? "https://api.steampowered.com/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v0002/?format=json&gameid=" + std::to_string(appid)
                                               : testBase + "/steamapi/ISteamUserStats/GetGlobalAchievementPercentagesForApp/v0002/?format=json&gameid=" + std::to_string(appid);
            auto h = HttpDo(L"GET", url, {}, "");
            if (h.status == 200) { body = h.body; WriteFileAtomic(rf, body); }
        }
        try {
            auto j = nlohmann::json::parse(body);
            for (auto& a : j["achievementpercentages"]["achievements"]) {
                auto& pv = a["percent"];
                float pct = pv.is_number() ? pv.get<float>() : (float)atof(pv.get<std::string>().c_str());
                r.rarity[a.value("name", std::string())] = pct;
            }
        } catch (...) {}
        // icons
        for (auto& ic : icons) {
            if (ic.empty()) continue;
            fs::path f = dir / U2W(AchIconFile(ic));
            if (fs::exists(f, ec)) continue;
            std::string url = (testBase.empty() ? std::string("https://cdn.cloudflare.steamstatic.com") : testBase + "/steamcdn")
                              + "/steamcommunity/public/images/apps/" + std::to_string(appid) + "/" + ic + (ic.find('.') == std::string::npos ? ".jpg" : "");
            DownloadTo(url, f);
        }
        std::lock_guard<std::mutex> lk(g_achNetMx);
        g_achNetResults.push_back(std::move(r));
    }).detach();
}
static void EnsureAchIcon(int appid, AchDef& a) {
    bool wantGray = !a.unlocked && !a.iconGray.empty();
    if (a.texTried && a.texGray == wantGray) return;
    if (a.tex) { TrashTexture(a.tex); a.tex = nullptr; }
    a.texTried = true; a.texGray = wantGray;
    const std::string& ic = wantGray ? a.iconGray : a.icon;
    if (ic.empty()) return;
    fs::path f = AchIconDir(appid) / U2W(AchIconFile(ic));
    std::error_code ec;
    if (fs::exists(f, ec)) a.tex = LoadImageTexture(f, a.texW, a.texH, 128);
    else a.texTried = false;                       // not downloaded yet - try again later
}

static void AchSouvenir(Game& g, const std::string& title);   // extras.inc
#include "overlay.inc"
#include "recbadge.inc"
static bool EmuPoll(Game& g, bool hot);
static void EmuTickSchemas();
static int AppIdFromPath(const std::wstring& path);
static int AppIdFromGameFolder(const Game& g);
static bool EmuActive(const Game& g);

// Main thread, every few seconds: match games to Steam, read changes, pop "Achievement unlocked".
static void TickAchievements() {
    {
        std::vector<AchNetResult> res;
        { std::lock_guard<std::mutex> lk(g_achNetMx); res.swap(g_achNetResults); }
        for (auto& r : res) for (auto& [gid, st] : g_ach) if (st.appid == r.appid) {
            for (auto& a : st.list) { auto it = r.rarity.find(a.api); if (it != r.rarity.end()) a.rarity = it->second; a.texTried = false; }
        }
    }
    EmuTickSchemas();
    // Only games that run through a Steam emulator (RUNE, CODEX, GSE, Goldberg) and have their save folder set.
    // Steam's own achievement files are never read - real Steam games show their achievements in Steam.
    {
        static bool idPass = false;
        for (auto& g : G) {
            if (g.saveDir.empty()) continue;
            if (!idPass && !g.steamAppIdManual && !g.steamAppId) {
                int id = AppIdFromPath(ExpandEnv(U2W(g.saveDir)));
                if (!id) id = AppIdFromGameFolder(g);
                if (id) { g.steamAppId = id; SaveLibrary(); }
            }
            EmuPoll(g, g.running || g.id == g_selectedId);
        }
        idPass = true;
    }
}


// ------------------------------------------------------------ save-file achievements
// Your own achievements for any game: a rule on a value the game writes into its save file ("Bosses.#true >= 5").
// Save files only - no Steam (or any other service) involved. While the game runs (and for 2 minutes after) the save files are checked
// every second; a changed file is read on a background thread once it has stopped changing (the game finished
// writing), from a copy in memory, so the game's file is never locked. See savefmt.h for the formats.
static const char* kSteamStats = "steam:stats";
struct SaveRead {
    std::shared_ptr<sf::Flat> cur, prev;    // the last two reads (prev: for "what changed")
    int64_t mt = 0; uint64_t size = 0;      // of the read in `cur`
    int64_t seenMt = 0; uint64_t seenSize = 0; int stable = 0;   // last poll (a change must hold for one poll)
    bool queued = false;
    int64_t readAt = 0;
};
static std::map<std::string, std::map<std::wstring, SaveRead>> g_saveReads;   // game id -> file -> reads (main thread)
struct SaveJob { std::string gameId; std::wstring path; int64_t mt; uint64_t size; int steamAppId; };
struct SaveResult { std::string gameId; std::wstring path; int64_t mt; uint64_t size; std::shared_ptr<sf::Flat> flat; };
static std::mutex g_saMx;
static std::condition_variable g_saCv;
static std::deque<SaveJob> g_saJobs;
static std::vector<SaveResult> g_saResults;
static bool g_saThreadUp = false;
static std::string g_inspectGameId;     // the save inspector is open for this game
static std::string g_inspectFile;       // which file it shows ("" = newest, kSteamStats, or a relative path)

static bool ReadWholeShared(const fs::path& p, std::string& out, uint64_t maxBytes = 256ull << 20) {
    for (int attempt = 0; attempt < 3; attempt++) {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) { Sleep(150); continue; }
        LARGE_INTEGER sz{}; GetFileSizeEx(h, &sz);
        if ((uint64_t)sz.QuadPart > maxBytes) { CloseHandle(h); return false; }
        out.resize((size_t)sz.QuadPart);
        DWORD got = 0; size_t off = 0; bool ok = true;
        while (off < out.size()) {
            DWORD want = (DWORD)std::min<size_t>(out.size() - off, 1 << 24);
            if (!ReadFile(h, &out[off], want, &got, nullptr) || got == 0) { ok = false; break; }
            off += got;
        }
        CloseHandle(h);
        if (ok) return true;
        Sleep(150);
    }
    return false;
}
#include "emu_ach.inc"
#include "savefind.inc"
#include "extras.inc"
#include "extras2.inc"
#include "perf.inc"
#include "gdrive.inc"

static void SaveAchWorker() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        SaveJob j;
        {
            std::unique_lock<std::mutex> lk(g_saMx);
            g_saCv.wait(lk, [] { return !g_saJobs.empty(); });
            j = g_saJobs.front(); g_saJobs.pop_front();
        }
        auto flat = std::make_shared<sf::Flat>();
        std::string bytes;
        {   // a save under Steam\userdata\<account id>\ is encrypted for that account
            std::wstring lp = LowerW(j.path); size_t u = lp.find(L"\\userdata\\");
            uint32_t id = 0;
            if (u != std::wstring::npos) for (size_t i = u + 10; i < lp.size() && iswdigit(lp[i]); i++) id = id * 10 + (lp[i] - L'0');
            sf::g_limeAccountForFile = id;
        }
        if (ReadWholeShared(fs::path(j.path), bytes)) *flat = sf::Parse(bytes);
        else { flat->error = "Couldn't read the file (in use, too big or gone)."; }
        std::lock_guard<std::mutex> lk(g_saMx);
        g_saResults.push_back({j.gameId, j.path, j.mt, j.size, flat});
    }
}
static void QueueSaveRead(const std::string& gameId, const std::wstring& path, int64_t mt, uint64_t size, int appid) {
    std::lock_guard<std::mutex> lk(g_saMx);
    if (!g_saThreadUp) { std::thread(SaveAchWorker).detach(); g_saThreadUp = true; }
    g_saJobs.push_back({gameId, path, mt, size, appid});
    g_saCv.notify_one();
}

// The game's save files, newest first (up to 3 folders deep)
struct SaveFileInfo { fs::path path; std::string rel; int64_t mt = 0; uint64_t size = 0; };
static std::vector<SaveFileInfo> ListSaveFiles(const Game& g) {
    std::vector<SaveFileInfo> out;
    fs::path dir;
    if (!ResolveSaveDir(g, dir)) return out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(dir, fs::directory_options::skip_permission_denied, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it.depth() > 3) { it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        std::wstring fn = LowerW(it->path().filename().wstring());
        if (fn == L"desktop.ini" || fn == L"steam_autocloud.vdf" || fn == L"remotecache.vdf" || fn == L"thumbs.db") continue;
        SaveFileInfo s; s.path = it->path(); s.rel = W2U(fs::relative(it->path(), dir, ec).wstring());
        s.mt = FileWriteUnix(it->path()); s.size = it->file_size(ec);
        out.push_back(s);
        if (out.size() > 2000) break;
    }
    std::stable_sort(out.begin(), out.end(), [](const SaveFileInfo& a, const SaveFileInfo& b) { return a.mt > b.mt; });
    return out;
}
// What a rule's "file" means right now: a full path, or kSteamStats
static std::wstring ResolveSaveSpec(const Game& g, const std::string& spec, const std::vector<SaveFileInfo>* listed = nullptr) {
    if (spec == kSteamStats) return L"";            // (Steam isn't used - save files only)
    fs::path dir;
    if (!ResolveSaveDir(g, dir)) return L"";
    bool wild = spec.find_first_of("*?") != std::string::npos;
    if (!spec.empty() && !wild) return (dir / U2W(spec)).wstring();
    std::vector<SaveFileInfo> own;
    const std::vector<SaveFileInfo>& files = listed ? *listed : (own = ListSaveFiles(g));
    for (auto& f : files) {
        if (spec.empty()) return f.path.wstring();
        std::wstring pat = U2W(spec);
        if (PathMatchSpecW(U2W(f.rel).c_str(), pat.c_str()) || PathMatchSpecW(f.path.filename().c_str(), pat.c_str())) return f.path.wstring();
    }
    return L"";
}

static std::string NewAchId() { static std::mt19937_64 r{std::random_device{}()}; return Fmt("%016llx", (unsigned long long)r()); }

static void AnnounceSaveAch(Game& g, const Game::SaveAch& a, bool quiet) {
    PushToast((quiet ? "Already done - " : "Achievement unlocked - ") + g.name + ": " + a.title, 1);
    if (quiet) return;
    std::wstring icon; fs::path dir;
    if (!a.icon.empty() && ResolveSaveDir(g, dir)) icon = (dir / U2W(a.icon)).wstring();
    AchSouvenir(g, a.title);
    AchPopup(g.name, a.title, a.desc, icon);
    bool visible = IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
    if (!S.popupOn && (!visible || g.running)) ShowTrayBalloon(U2W("Achievement unlocked"), U2W(a.title + " (" + g.name + ")" + (a.desc.empty() ? std::string() : "\n" + a.desc)));
}

// Check every locked achievement of `g` that reads `path`
static void EvalSaveAchs(Game& g, const std::wstring& path, const sf::Flat& flat, bool quiet) {
    if (!flat.error.empty() && !flat.binary) return;
    bool any = false;
    std::vector<SaveFileInfo> files;
    bool listed = false;
    for (auto& a : g.saveAchs) {
        if (a.unlockedAt || a.key.empty()) continue;
        if (!listed && a.file != kSteamStats) { files = ListSaveFiles(g); listed = true; }
        if (ResolveSaveSpec(g, a.file, &files) != path) continue;
        if (sf::Check(flat, a.key, a.op, a.target)) {
            a.unlockedAt = NowUnix();
            sf::Value v;   // trophy lists carry the real unlock time
            if (a.key.rfind("trophy.", 0) == 0 && sf::Get(flat, a.key, v) && v.kind == sf::K_NUM && v.num > 1e9 && v.num <= (double)NowUnix() + 86400) a.unlockedAt = (int64_t)v.num;
            // achievements.ini (Steam emulator files): "<id>.Achieved" sits next to "<id>.UnlockTime"
            const std::string achSuf = ".Achieved";
            if (a.key.size() > achSuf.size() && a.key.compare(a.key.size() - achSuf.size(), achSuf.size(), achSuf) == 0
                && sf::Get(flat, a.key.substr(0, a.key.size() - achSuf.size()) + ".UnlockTime", v) && v.kind == sf::K_NUM && v.num > 1e9 && v.num <= (double)NowUnix() + 86400) a.unlockedAt = (int64_t)v.num;
            AnnounceSaveAch(g, a, quiet || NowUnix() - a.unlockedAt > 600); any = true;
        }
    }
    if (any) SaveLibrary();
}

static const sf::Flat* CachedFlat(const std::string& gameId, const std::wstring& path) {
    auto gi = g_saveReads.find(gameId); if (gi == g_saveReads.end()) return nullptr;
    auto fi = gi->second.find(path); if (fi == gi->second.end() || !fi->second.cur) return nullptr;
    return fi->second.cur.get();
}

// Main thread, every second
static void TickSaveAchs() {
    {
        std::vector<SaveResult> res;
        { std::lock_guard<std::mutex> lk(g_saMx); res.swap(g_saResults); }
        for (auto& r : res) {
            SaveRead& sr = g_saveReads[r.gameId][r.path];
            sr.queued = false;
            bool first = !sr.cur;
            if (sr.cur) sr.prev = sr.cur;
            sr.cur = r.flat; sr.mt = r.mt; sr.size = r.size; sr.readAt = NowUnix();
            if (Game* g = FindGame(r.gameId)) EvalSaveAchs(*g, r.path, *r.flat, first && !g->running);   // first read after start: no fanfare
        }
    }
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 1000;
    static bool firstPass = true;
    int64_t nowU = NowUnix();
    for (auto& g : G) {
        bool inspecting = g_inspectGameId == g.id;
        bool hasLocked = false;
        for (auto& a : g.saveAchs) if (!a.unlockedAt) { hasLocked = true; break; }
        if (!hasLocked && !inspecting) continue;
        bool hot = g.running || inspecting || (g.lastPlayed && nowU - g.lastPlayed < 120) || firstPass;
        if (!hot) continue;
        std::set<std::string> specs;
        for (auto& a : g.saveAchs) if (!a.unlockedAt) specs.insert(a.file);
        if (inspecting) specs.insert(g_inspectFile);
        std::vector<SaveFileInfo> files;
        bool listed = false;
        for (auto& spec : specs) {
            if (spec != kSteamStats && !listed) { files = ListSaveFiles(g); listed = true; }
            std::wstring path = ResolveSaveSpec(g, spec, &files);
            if (path.empty()) continue;
            int64_t mt = 0; uint64_t size = 0;
            WIN32_FILE_ATTRIBUTE_DATA fa;
            if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fa)) continue;
            mt = ((int64_t)fa.ftLastWriteTime.dwHighDateTime << 32 | fa.ftLastWriteTime.dwLowDateTime);
            size = ((uint64_t)fa.nFileSizeHigh << 32) | fa.nFileSizeLow;
            SaveRead& sr = g_saveReads[g.id][path];
            if (sr.queued) continue;
            if (sr.cur && sr.mt == mt && sr.size == size) { sr.stable = 0; continue; }
            // changed: wait until it stops changing (the game finished writing) - one unchanged poll
            if (sr.seenMt == mt && sr.seenSize == size) sr.stable++; else { sr.stable = 0; sr.seenMt = mt; sr.seenSize = size; }
            if (sr.stable >= 1 || !sr.cur) { sr.queued = true; sr.stable = 0; QueueSaveRead(g.id, path, mt, size, g.steamAppId); }
        }
    }
    firstPass = false;
}

// ---- UI: the achievement editor and the save inspector
static Game::SaveAch g_saDraft;
static std::string g_saDraftGame;
static bool g_saOpenEditor = false;
static int g_saEditIndex = -1;          // -1 = new

static void OpenSaveAchEditor(const Game& g, int index, const Game::SaveAch* prefill) {
    g_saDraftGame = g.id; g_saEditIndex = index;
    if (index >= 0 && index < (int)g.saveAchs.size()) g_saDraft = g.saveAchs[index];
    else { g_saDraft = prefill ? *prefill : Game::SaveAch(); g_saDraft.id = NewAchId(); g_saDraft.unlockedAt = 0; }
    g_saOpenEditor = true;
}

static std::string RuleText(const Game::SaveAch& a) {
    if (a.op == "exists") return a.key + " exists";
    return a.key + " " + a.op + " " + a.target;
}

static void DrawSaveAchEditor() {
    if (g_saOpenEditor) { ImGui::OpenPopup("Achievement###saach"); g_saOpenEditor = false; }
    ImGui::SetNextWindowSize(ImVec2(Sc(640), 0), ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("Achievement###saach", nullptr, ImGuiWindowFlags_AlwaysAutoResize & 0)) return;
    Game* g = FindGame(g_saDraftGame);
    if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    auto& d = g_saDraft;
    ImGui::PushItemWidth(-FLT_MIN);
    ImGui::TextDisabled("Name");
    ImGui::InputTextWithHint("##sat", "e.g. Gorgon slayer", &d.title);
    ImGui::TextDisabled("Description (optional)");
    ImGui::InputTextWithHint("##sad", "e.g. Defeat the Gorgon", &d.desc);
    ImGui::PopItemWidth();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    SectionLabel("UNLOCKS WHEN");
    // file
    std::vector<SaveFileInfo> files = ListSaveFiles(*g);
    std::string fileLbl = d.file.empty() ? "Newest save file" : d.file;
    ImGui::SetNextItemWidth(Sc(420));
    if (ImGui::BeginCombo("File##safile", fileLbl.c_str())) {
        if (ImGui::Selectable("Newest save file (whichever the game wrote last)", d.file.empty())) d.file.clear();
        for (size_t i = 0; i < files.size() && i < 200; i++) if (ImGui::Selectable(files[i].rel.c_str(), d.file == files[i].rel)) d.file = files[i].rel;
        ImGui::EndCombo();
    }
    HelpTip("Pick a fixed file, or keep \"Newest\" for games that rotate between save slots. You can also type a pattern like *.sav below.");
    ImGui::SetNextItemWidth(Sc(420));
    ImGui::InputTextWithHint("##saspec", "or a pattern, e.g. 1RealTime\\*.sav", &d.file);
    ImGui::SetNextItemWidth(Sc(420));
    ImGui::InputTextWithHint("Value##sakey", "e.g. Bosses.#true   or   @0x1A:u32", &d.key);
    HelpTip("The value's name as the save inspector shows it. \".#count\" = how many entries a list has, \".#true\" = how many are true. "
            "For files ANTI OCD can't read, @<byte offset>:<type> reads a number (u8 u16 u32 u64 i8 i16 i32 i64 f32 f64).");
    const char* ops[] = {">=", ">", "==", "!=", "<=", "<", "contains", "exists"};
    int oi = 0; for (int i = 0; i < 8; i++) if (d.op == ops[i]) oi = i;
    ImGui::SetNextItemWidth(Sc(110));
    if (ImGui::Combo("##saop", &oi, ops, 8)) d.op = ops[oi];
    if (d.op != "exists") { ImGui::SameLine(); ImGui::SetNextItemWidth(Sc(300)); ImGui::InputTextWithHint("##satarget", "e.g. 5   true   Chapter 7", &d.target); }
    // live preview
    std::wstring path = ResolveSaveSpec(*g, d.file, &files);
    const sf::Flat* flat = path.empty() ? nullptr : CachedFlat(g->id, path);
    if (!path.empty() && !flat) {
        SaveRead& sr = g_saveReads[g->id][path];
        if (!sr.queued) { sr.queued = true; QueueSaveRead(g->id, path, 0, 0, g->steamAppId); }
    }
    ImGui::Dummy(ImVec2(0, Sc(2)));
    ImGui::PushFont(F_Small);
    if (path.empty()) ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "No such file in the save folder right now.");
    else if (!flat) ImGui::TextDisabled("Reading the file...");
    else if (!d.key.empty()) {
        sf::Value v;
        bool has = sf::Get(*flat, d.key, v);
        bool ok = sf::Check(*flat, d.key, d.op, d.target);
        if (!has) ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "Right now: there's no value called that in the file.");
        else ImGui::TextColored(ok ? GreenCol() : V4(S.dim), "Right now: %s  ->  %s", v.text.c_str(), ok ? "would unlock immediately" : "not yet");
    }
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    bool valid = !d.title.empty() && !d.key.empty() && (d.op == "exists" || !d.target.empty());
    ImGui::BeginDisabled(!valid);
    if (AccentButton(g_saEditIndex >= 0 ? "Save" : "Add achievement")) {
        if (g_saEditIndex >= 0 && g_saEditIndex < (int)g->saveAchs.size()) {
            Game::SaveAch& old = g->saveAchs[g_saEditIndex];
            bool ruleChanged = old.file != d.file || old.key != d.key || old.op != d.op || old.target != d.target;
            int64_t keep = ruleChanged ? 0 : old.unlockedAt;
            old = d; old.unlockedAt = keep;
        } else g->saveAchs.push_back(d);
        SaveLibrary();
        if (flat) EvalSaveAchs(*g, path, *flat, true);
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

static void DrawSaveInspector() {
    if (g_inspectGameId.empty()) return;
    Game* g = FindGame(g_inspectGameId);
    if (!g) { g_inspectGameId.clear(); return; }
    bool open = true;
    ImGui::SetNextWindowSize(ImVec2(Sc(900), Sc(640)), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin(("Save inspector - " + g->name + "###sainsp").c_str(), &open, ImGuiWindowFlags_NoCollapse)) { ImGui::End(); if (!open) g_inspectGameId.clear(); return; }
    fs::path dir;
    bool hasDir = ResolveSaveDir(*g, dir);
    ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x);
    if (!hasDir) {
        ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "Set this game's save folder first: Edit > \"This game has save files I want to manage\" > choose the folder.");
        ImGui::PopTextWrapPos(); ImGui::End(); if (!open) g_inspectGameId.clear(); return;
    }
    ImGui::TextDisabled("Save folder: %s", hasDir ? W2U(dir.wstring()).c_str() : "(not set)");
    ImGui::PopTextWrapPos();
    std::vector<SaveFileInfo> files = ListSaveFiles(*g);
    std::string lbl = g_inspectFile.empty() ? "Newest save file" : g_inspectFile;
    ImGui::SetNextItemWidth(Sc(520));
    if (ImGui::BeginCombo("File##inspfile", lbl.c_str())) {
        if (ImGui::Selectable("Newest save file", g_inspectFile.empty())) g_inspectFile.clear();
        for (size_t i = 0; i < files.size() && i < 300; i++) {
            std::string l = files[i].rel + "   (" + FmtDate(files[i].mt, "%d %b %H:%M") + ", " + Fmt("%.1f KB", files[i].size / 1024.0) + ")";
            if (ImGui::Selectable((l + "##f" + std::to_string(i)).c_str(), g_inspectFile == files[i].rel)) g_inspectFile = files[i].rel;
        }
        ImGui::EndCombo();
    }
    std::wstring path = ResolveSaveSpec(*g, g_inspectFile, &files);
    SaveRead* sr = nullptr;
    if (!path.empty()) {
        sr = &g_saveReads[g->id][path];
        if (!sr->cur && !sr->queued) { sr->queued = true; QueueSaveRead(g->id, path, 0, 0, g->steamAppId); }
    }
    ImGui::SameLine();
    if (ImGui::Button("Read again") && sr && !sr->queued) { sr->queued = true; QueueSaveRead(g->id, path, sr->mt, sr->size, g->steamAppId); }
    if (!sr || !sr->cur) { ImGui::TextDisabled(path.empty() ? "No save file found." : "Reading..."); ImGui::End(); if (!open) g_inspectGameId.clear(); return; }
    const sf::Flat& f = *sr->cur;
    ImGui::TextDisabled("%s  -  %d values  -  read %s", f.format.c_str(), (int)f.items.size(), FmtDate(sr->readAt, "%H:%M:%S").c_str());
    if (!f.error.empty()) { ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x); ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "%s", f.error.c_str()); ImGui::PopTextWrapPos(); }
    static std::string search; static bool onlyChanged = false;
    ImGui::SetNextItemWidth(Sc(320));
    ImGui::InputTextWithHint("##inspsearch", "Search, e.g. boss  level  chapter", &search);
    ImGui::SameLine();
    ImGui::Checkbox("Only what changed in the last save", &onlyChanged);
    HelpTip("Play a bit, let the game save, and tick this: you see exactly which values the game changed - that's how you "
            "find the one that means \"boss defeated\" or \"chapter\". ANTI OCD keeps reading while the game runs.");
    std::string q = search; for (auto& c : q) c = (char)tolower((unsigned char)c);
    auto match = [&](const std::string& k, const std::string& v) {
        if (q.empty()) return true;
        std::string a = k + " " + v; for (auto& c : a) c = (char)tolower((unsigned char)c);
        return a.find(q) != std::string::npos;
    };
    auto makeFrom = [&](const std::string& key, const sf::Value& v) {
        Game::SaveAch pre;
        pre.file = g_inspectFile; pre.key = key;
        if (v.kind == sf::K_BOOL) { pre.op = "=="; pre.target = "true"; }
        else if (v.kind == sf::K_NUM) { pre.op = ">="; pre.target = v.text; }
        else { pre.op = "=="; pre.target = v.text; }
        pre.title = key;                        // a starting point - you'll usually rename it
        OpenSaveAchEditor(*g, -1, &pre);
    };
    ImGui::BeginChild("##insplist", ImVec2(0, 0), ImGuiChildFlags_Borders);
    if (onlyChanged) {
        if (!sr->prev) ImGui::TextDisabled("Nothing to compare yet - this updates the next time the game saves.");
        else {
            auto ch = sf::Diff(*sr->prev, f);
            if (ch.empty()) ImGui::TextDisabled("Nothing changed between the last two reads.");
            if (ImGui::BeginTable("##chg", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY)) {
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 3.0f);
                ImGui::TableSetupColumn("Before", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthStretch, 1.2f);
                ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Sc(110));
                ImGui::TableHeadersRow();
                int i = 0;
                for (auto& c : ch) {
                    if (!match(c.key, c.after)) continue;
                    ImGui::PushID(i++);
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(c.key.c_str());
                    ImGui::TableSetColumnIndex(1); ImGui::TextDisabled("%s", c.before.c_str());
                    ImGui::TableSetColumnIndex(2); ImGui::TextUnformatted(c.after.c_str());
                    ImGui::TableSetColumnIndex(3);
                    if (ImGui::SmallButton("+ Achievement")) { sf::Value v; if (sf::Get(f, c.key, v)) makeFrom(c.key, v); }
                    ImGui::PopID();
                }
                ImGui::EndTable();
            }
        }
    } else if (ImGui::BeginTable("##vals", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_ScrollY)) {
        ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 3.0f);
        ImGui::TableSetupColumn("Now", ImGuiTableColumnFlags_WidthStretch, 1.6f);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Sc(110));
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();
        std::vector<int> rows;
        for (int i = 0; i < (int)f.items.size(); i++) if (match(f.items[i].first, f.items[i].second.text)) rows.push_back(i);
        ImGuiListClipper clip; clip.Begin((int)rows.size());
        while (clip.Step()) for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
            auto& kv = f.items[rows[r]];
            ImGui::PushID(rows[r]);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0); ImGui::TextUnformatted(kv.first.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kv.first.c_str());
            ImGui::TableSetColumnIndex(1); ImGui::TextUnformatted(kv.second.text.c_str());
            ImGui::TableSetColumnIndex(2);
            if (ImGui::SmallButton("+ Achievement")) makeFrom(kv.first, kv.second);
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();
    ImGui::End();
    if (!open) g_inspectGameId.clear();
}

static void ExportSaveAchs(const Game& g) {
    std::string f = PickFileSave(g_hwnd, L"Achievements (*.json)\0*.json\0", U2W(SanitizeFileName(g.name) + " achievements.json").c_str(), L"json", L"Export achievements");
    if (f.empty()) return;
    json j; j["game"] = g.name; j["achievements"] = json::array();
    for (auto& a : g.saveAchs) j["achievements"].push_back({{"title", a.title}, {"desc", a.desc}, {"file", a.file}, {"key", a.key}, {"op", a.op}, {"target", a.target}});
    std::ofstream o(fs::path(U2W(f)), std::ios::binary); o << j.dump(2);
    PushToast("Exported " + std::to_string(g.saveAchs.size()) + " achievements", 1);
}
static void ImportSaveAchs(Game& g) {
    std::string f = PickFileOpen(g_hwnd, L"Achievements (*.json)\0*.json\0", L"Import achievements");
    if (f.empty()) return;
    std::ifstream in(fs::path(U2W(f)), std::ios::binary);
    json j = json::parse(in, nullptr, false);
    if (j.is_discarded() || !j.contains("achievements") || !j["achievements"].is_array()) { PushToast("That isn't an ANTI OCD achievements file", 2); return; }
    int n = 0;
    for (auto& x : j["achievements"]) {
        Game::SaveAch a; a.id = NewAchId();
        a.title = x.value("title", std::string()); a.desc = x.value("desc", std::string()); a.file = x.value("file", std::string());
        a.key = x.value("key", std::string()); a.op = x.value("op", std::string(">=")); a.target = x.value("target", std::string());
        if (a.title.empty() || a.key.empty()) continue;
        bool dup = false; for (auto& o : g.saveAchs) if (o.title == a.title && o.key == a.key) dup = true;
        if (!dup) { g.saveAchs.push_back(a); n++; }
    }
    SaveLibrary();
    PushToast("Imported " + std::to_string(n) + " achievements", 1);
    for (auto& [path, sr] : g_saveReads[g.id]) if (sr.cur) EvalSaveAchs(g, path, *sr.cur, true);
}


// ---- ready-made sets (built in) for games whose saves ANTI OCD can read
struct ReadyAch { const char* title; const char* desc; const char* key; const char* op; const char* target; const char* icon; };
struct ReadySet { const char* match; const char* label; const char* file; std::vector<ReadyAch> list; };
static const std::vector<ReadySet>& ReadySets() {
    static std::vector<ReadySet> sets;
    if (!sets.empty()) return sets;
    // Bloodborne (PC port): the port writes trophies.txt (id + unlock time) and the trophy pictures
    {
        ReadySet s{"bloodborne", "Bloodborne trophies (40)", "trophies.txt", {}};
        struct T { const char* n; const char* g; const char* d; };
        static const T t[] = {
            {"Bloodborne", "Platinum", "All trophies acquired."},
            {"Yharnam Sunrise", "Gold", "Live through the hunt and see another day."},
            {"Honoring Wishes", "Gold", "Pledge to watch over the Hunter's Dream."},
            {"Childhood's Beginning", "Gold", "Become an infant Great One."},
            {"Yharnam, Pthumerian Queen", "Gold", "Defeat Yharnam, Blood Queen of the Old Labyrinth."},
            {"Hunter's Essence", "Gold", "Acquire all hunter weapons."},
            {"Hunter's Craft", "Gold", "Acquire all special hunter tools."},
            {"Weapon Master", "Silver", "Acquire a weapon of the highest level."},
            {"Blood Gem Master", "Silver", "Acquire an extremely precious blood gem."},
            {"Rune Master", "Silver", "Acquire an extremely precious Caryll Rune."},
            {"Cainhurst", "Silver", "Gain entry to Cainhurst, the lost and ruined castle."},
            {"The Choir", "Silver", "Gain entry to the realm of the Choir."},
            {"The Source of the Dream", "Silver", "Discover the abandoned old workshop."},
            {"Nightmare Lecture Building", "Silver", "Enter the Byrgenwerth lecture building in the nightmare."},
            {"Father Gascoigne", "Bronze", "Defeat the beast that once was Father Gascoigne."},
            {"Vicar Amelia", "Bronze", "Defeat the beast that once was Vicar Amelia."},
            {"Shadow of Yharnam", "Bronze", "Defeat the Shadow of Yharnam."},
            {"Rom, the Vacuous Spider", "Bronze", "Defeat Great One: Rom, the Vacuous Spider."},
            {"The One Reborn", "Bronze", "Defeat the One Reborn."},
            {"Micolash, Host of the Nightmare", "Bronze", "Defeat Micolash, Host of the Nightmare."},
            {"Mergo's Wet Nurse", "Bronze", "Defeat Great One: Mergo's Wet Nurse."},
            {"Cleric Beast", "Bronze", "Defeat Cleric Beast."},
            {"Blood-starved Beast", "Bronze", "Defeat Blood-starved Beast."},
            {"The Witch of Hemwick", "Bronze", "Defeat the Witch of Hemwick."},
            {"Darkbeast Paarl", "Bronze", "Defeat Darkbeast Paarl."},
            {"Amygdala", "Bronze", "Defeat Great One: Amygdala."},
            {"Martyr Logarius", "Bronze", "Defeat Martyr Logarius."},
            {"Celestial Emissary", "Bronze", "Defeat Great One: Celestial Emissary."},
            {"Ebrietas, Daughter of the Cosmos", "Bronze", "Defeat Great One: Ebrietas, Daughter of the Cosmos."},
            {"Blood Gem Contact", "Bronze", "Acquire a blood gem that imbues hunter weapons with special strength."},
            {"Rune Contact", "Bronze", "Acquire a Caryll Rune that endows hunters with special strength."},
            {"Chalice of Pthumeru", "Bronze", "Acquire the chalice that seals the catacombs beneath Yharnam."},
            {"Chalice of Ailing Loran", "Bronze", "Acquire the chalice that seals the land lost to the sands."},
            {"Chalice of Isz", "Bronze", "Acquire the Great Chalice of Isz."},
            {"Old Hunter's Essence", "The Old Hunters", "Acquire all old hunter weapons."},
            {"Orphan of Kos", "The Old Hunters", "Defeat Great One: Orphan of Kos."},
            {"Ludwig, the Holy Blade", "The Old Hunters", "Defeat the beast that was once Ludwig, the Holy Blade."},
            {"Lady Maria of the Astral Clocktower", "The Old Hunters", "Defeat Lady Maria of the Astral Clocktower."},
            {"Living Failures", "The Old Hunters", "Defeat the failed attempts to become Great Ones."},
            {"Laurence, the First Vicar", "The Old Hunters", "Defeat the beast that was once Laurence, the First Vicar."},
        };
        static std::vector<std::string> keep;      // backing store for the strings
        keep.reserve(200);
        for (int i = 0; i < 40; i++) {
            keep.push_back(std::string(t[i].g) + "  -  " + t[i].d);
            const char* desc = keep.back().c_str();
            keep.push_back("trophy." + std::to_string(i));
            const char* key = keep.back().c_str();
            keep.push_back(Fmt("trophy_cache\\icons\\TROP%03d.PNG", i));
            s.list.push_back({t[i].n, desc, key, "exists", "", keep.back().c_str()});
        }
        sets.push_back(std::move(s));
    }
    // Elden Ring: what its save shows per character (level, attributes, runes) - progress milestones
    sets.push_back({"elden ring", "Elden Ring milestones (14)", "*.sl2", {
        {"Rise, Tarnished", "Reach level 10.", "highestLevel", ">=", "10", ""},
        {"Seasoned", "Reach level 25.", "highestLevel", ">=", "25", ""},
        {"Proven", "Reach level 50.", "highestLevel", ">=", "50", ""},
        {"Champion", "Reach level 80.", "highestLevel", ">=", "80", ""},
        {"Elden Lord Material", "Reach level 100.", "highestLevel", ">=", "100", ""},
        {"Overflowing Grace", "Reach level 150.", "highestLevel", ">=", "150", ""},
        {"Hardy", "Raise Vigor to 40.", "highestVigor", ">=", "40", ""},
        {"Unbreakable", "Raise Vigor to 60.", "highestVigor", ">=", "60", ""},
        {"Specialist", "Raise any attribute to 60.", "highestAttribute", ">=", "60", ""},
        {"Perfected", "Raise any attribute to 99.", "highestAttribute", ">=", "99", ""},
        {"Rune Collector", "Earn 100,000 runes in total.", "mostRunesEarned", ">=", "100000", ""},
        {"Rune Hoarder", "Earn 1,000,000 runes in total.", "mostRunesEarned", ">=", "1000000", ""},
        {"Rune Baron", "Earn 10,000,000 runes in total.", "mostRunesEarned", ">=", "10000000", ""},
        {"Another Tarnished", "Make a second character.", "characters", ">=", "2", ""},
    }});
    sets.push_back({"red dead redemption 2", "Red Dead Redemption 2 story milestones (6)", "SRDR3????", {
        {"Saddle Up", "Reach 10% story completion.", "completion", ">=", "10", ""},
        {"Outlaw for Life", "Reach 25% story completion.", "completion", ">=", "25", ""},
        {"Halfway Home", "Reach 50% story completion.", "completion", ">=", "50", ""},
        {"Seasoned Gunslinger", "Reach 75% story completion.", "completion", ">=", "75", ""},
        {"Almost Done", "Reach 90% story completion.", "completion", ">=", "90", ""},
        {"Every Last Thing", "Reach 100% story completion.", "completion", ">=", "100", ""},
    }});
    return sets;
}
static const ReadySet* ReadySetFor(const Game& g) {
    std::string n = g.name; for (auto& c : n) c = (char)tolower((unsigned char)c);
    for (auto& s : ReadySets()) if (n.find(s.match) != std::string::npos) return &s;
    return nullptr;
}
static void AddReadySet(Game& g, const ReadySet& rs) {
    int n = 0;
    for (auto& r : rs.list) {
        bool dup = false; for (auto& o : g.saveAchs) if (o.key == r.key && o.target == r.target && o.op == r.op) dup = true;
        if (dup) continue;
        Game::SaveAch a; a.id = NewAchId(); a.title = r.title; a.desc = r.desc; a.file = rs.file; a.key = r.key; a.op = r.op; a.target = r.target; a.icon = r.icon;
        g.saveAchs.push_back(a); n++;
    }
    SaveLibrary();
    PushToast("Added " + std::to_string(n) + " achievements", 1);
    // check right away against what's in the save now (already-earned ones unlock quietly)
    std::wstring path = ResolveSaveSpec(g, rs.file);
    if (!path.empty()) { SaveRead& sr = g_saveReads[g.id][path]; if (sr.cur) EvalSaveAchs(g, path, *sr.cur, true); else if (!sr.queued) { sr.queued = true; QueueSaveRead(g.id, path, 0, 0, 0); } }
}

// Achievement pictures (from the save folder), loaded once
static std::map<std::wstring, ID3D11ShaderResourceView*> g_saIcons;
static ID3D11ShaderResourceView* SaveAchIcon(const Game& g, const std::string& rel) {
    if (rel.empty()) return nullptr;
    fs::path dir; if (!ResolveSaveDir(g, dir)) return nullptr;
    std::wstring p = (dir / U2W(rel)).wstring();
    auto it = g_saIcons.find(p);
    if (it != g_saIcons.end()) return it->second;
    int w = 0, h = 0;
    ID3D11ShaderResourceView* t = nullptr;
    std::error_code ec;
    if (fs::exists(p, ec)) t = LoadImageTexture(p, w, h, 96);
    g_saIcons[p] = t;
    return t;
}

static void DrawSaveAchSection(Game& g) {
    SectionLabel("YOUR ACHIEVEMENTS");
    if (EmuActive(g)) {      // the old hand-made RE7 / 007 sets read the same record - now shown above, with pictures
        AchState& st = g_ach[g.id];
        std::set<std::string> apis; for (auto& a : st.list) apis.insert(a.api);
        int dup = 0;
        for (auto& a : g.saveAchs) {
            const std::string suf = ".Achieved";
            if (a.key.size() > suf.size() && a.key.compare(a.key.size() - suf.size(), suf.size(), suf) == 0 && apis.count(a.key.substr(0, a.key.size() - suf.size()))) dup++;
        }
        if (dup > 0) {
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - Sc(8));
            ImGui::TextDisabled("%d of these are copies of the achievements above (from the older ready-made set). The list above has their real pictures and every DLC one too.", dup);
            ImGui::PopTextWrapPos();
            if (ImGui::Button(Fmt("Remove the %d old copies", dup).c_str())) {
                const std::string suf = ".Achieved";
                g.saveAchs.erase(std::remove_if(g.saveAchs.begin(), g.saveAchs.end(), [&](const Game::SaveAch& a) {
                    return a.key.size() > suf.size() && a.key.compare(a.key.size() - suf.size(), suf.size(), suf) == 0 && apis.count(a.key.substr(0, a.key.size() - suf.size()));
                }), g.saveAchs.end());
                SaveLibrary(); PushToast("Removed the old copies", 1);
            }
            ImGui::Dummy(ImVec2(0, Sc(6)));
        }
    }
    if (g.saveAchs.empty()) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - Sc(8));
        ImGui::TextDisabled("Make your own achievements from what the game writes into its save file - a boss flag, a level, a chapter, "
                            "how many items you've found. ANTI OCD checks the save while you play and pops them up when they're done.");
        ImGui::PopTextWrapPos();
    } else {
        int got = 0; for (auto& a : g.saveAchs) got += a.unlockedAt != 0;
        ImGui::PushFont(F_Num); ImGui::Text("%d / %d", got, (int)g.saveAchs.size()); ImGui::PopFont();
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, got == (int)g.saveAchs.size() ? GreenCol() : V4(S.accent));
        ImGui::ProgressBar((float)got / g.saveAchs.size(), ImVec2(-FLT_MIN, Sc(6)), "");
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        int del = -1, edit = -1, relock = -1;
        std::vector<SaveFileInfo> files = ListSaveFiles(g);
        std::vector<size_t> order(g.saveAchs.size());
        for (size_t i = 0; i < order.size(); i++) order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) {     // unlocked first (newest on top), then the rest in order
            const auto &a = g.saveAchs[x], &b = g.saveAchs[y];
            if ((a.unlockedAt != 0) != (b.unlockedAt != 0)) return a.unlockedAt != 0;
            return a.unlockedAt > b.unlockedAt;
        });
        for (size_t i : order) {
            auto& a = g.saveAchs[i];
            ImGui::PushID((int)i + 7000);
            float rowRight = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float box = Sc(34);
            ImVec4 col = a.unlockedAt ? V4(S.accent) : Mix(V4(S.panel2), V4(S.text), 0.08f);
            if (ID3D11ShaderResourceView* ic = SaveAchIcon(g, a.icon)) {
                dl->AddImageRounded((ImTextureID)(intptr_t)ic, p, ImVec2(p.x + box, p.y + box), ImVec2(0, 0), ImVec2(1, 1),
                                    a.unlockedAt ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 70), Ink() ? 0.0f : Sc(6));
            } else {
                dl->AddRectFilled(p, ImVec2(p.x + box, p.y + box), U32(col), Ink() ? 0.0f : Sc(6));
                dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + box * 0.5f - F_Bold->FontSize * 0.3f, p.y + box * 0.5f - F_Bold->FontSize * 0.5f),
                            a.unlockedAt ? U32(OnAccent()) : U32(V4(S.dim)), a.unlockedAt ? ICON_STAR : "?");
            }
            ImGui::Dummy(ImVec2(box + Sc(10), box)); ImGui::SameLine(0, 0);
            ImGui::BeginGroup();
            if (a.unlockedAt) ImGui::TextUnformatted(a.title.c_str()); else ImGui::TextDisabled("%s", a.title.c_str());
            ImGui::PushFont(F_Small);
            std::string line = a.desc.empty() ? RuleText(a) : a.desc;
            if (a.unlockedAt) line += "  -  " + FmtDate(a.unlockedAt, "%d %b %Y");
            else {
                std::wstring path = ResolveSaveSpec(g, a.file, &files);
                const sf::Flat* fl = path.empty() ? nullptr : CachedFlat(g.id, path);
                sf::Value v;
                if (fl && sf::Get(*fl, a.key, v) && a.op != "exists") line += "  -  now " + v.text + " / " + a.target;
            }
            ImGui::TextDisabled("%s", line.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", RuleText(a).c_str());
            ImGui::PopFont();
            ImGui::EndGroup();
            ImGui::PushFont(F_Small);
            ImGui::SameLine();
            ImGui::SetCursorPosX(std::max(rowRight - Sc(a.unlockedAt ? 178 : 128), ImGui::GetCursorPosX()));
            if (ImGui::SmallButton("Edit")) edit = (int)i;
            ImGui::SameLine();
            if (a.unlockedAt) { if (ImGui::SmallButton("Lock")) relock = (int)i; HelpTip("Lock it again (it unlocks again when the rule is met)"); ImGui::SameLine(); }
            if (ImGui::SmallButton("Remove")) del = (int)i;
            ImGui::PopFont();
            ImGui::PopID();
        }
        if (edit >= 0) OpenSaveAchEditor(g, edit, nullptr);
        if (relock >= 0) { g.saveAchs[relock].unlockedAt = 0; SaveLibrary(); }
        if (del >= 0) { g.saveAchs.erase(g.saveAchs.begin() + del); SaveLibrary(); }
    }
    ImGui::Dummy(ImVec2(0, Sc(2)));
    if (const ReadySet* rs = ReadySetFor(g)) {
        int have = 0;
        for (auto& r : rs->list) for (auto& o : g.saveAchs) if (o.key == r.key && o.target == r.target && o.op == r.op) { have++; break; }
        if (have < (int)rs->list.size()) {
            if (AccentButton(("Add " + std::string(rs->label)).c_str())) AddReadySet(g, *rs);
            HelpTip("A ready-made set ANTI OCD reads from this game's save files. Ones you've already earned unlock right away (quietly).");
            ImGui::SameLine();
        }
    }
    if (ImGui::Button("Open save inspector")) { g_inspectGameId = g.id; }
    HelpTip("Shows everything ANTI OCD can read from this game's save - and what changed when the game last saved");
    ImGui::SameLine();
    if (ImGui::Button("+ New achievement")) OpenSaveAchEditor(g, -1, nullptr);
    ImGui::SameLine();
    if (ImGui::Button("Import...")) ImportSaveAchs(g);
    if (!g.saveAchs.empty()) { ImGui::SameLine(); if (ImGui::Button("Export...")) ExportSaveAchs(g); HelpTip("A .json file you can share or import into another PC's ANTI OCD"); }
}

// ------------------------------------------------------------ goals: milestones for every game + your own
struct Milestone { std::string name, detail; int64_t when = 0; float progress = 0; };
static std::vector<Milestone> ComputeMilestones(const Game& g) {
    std::vector<Milestone> m;
    std::vector<std::pair<int64_t, int64_t>> ss;
    for (auto& x : g.sessions) ss.push_back({x.start, x.seconds});
    std::sort(ss.begin(), ss.end());
    m.push_back({"First session", "Played it for the first time", ss.empty() ? 0 : ss[0].first, ss.empty() ? 0.0f : 1.0f});
    static const int hours[] = {1, 10, 25, 50, 100, 250, 500};
    int64_t cum = 0; size_t k = 0;
    std::vector<int64_t> crossed(IM_ARRAYSIZE(hours), 0);
    for (auto& [st, sec] : ss) {
        cum += sec;
        while (k < IM_ARRAYSIZE(hours) && cum >= (int64_t)hours[k] * 3600) crossed[k++] = st + sec;
    }
    int64_t total = g.totalSeconds;
    for (int i = 0; i < IM_ARRAYSIZE(hours); i++) {
        Milestone x; x.name = Fmt("%d hour%s", hours[i], hours[i] == 1 ? "" : "s");
        x.detail = Fmt("%d hour%s of playtime", hours[i], hours[i] == 1 ? "" : "s");
        x.when = crossed[i] ? crossed[i] : (total >= (int64_t)hours[i] * 3600 ? (g.lastPlayed ? g.lastPlayed : 1) : 0);
        x.progress = std::min(1.0f, (float)total / (hours[i] * 3600.0f));
        m.push_back(x);
    }
    Milestone mar{"Marathon", "4 hours in one sitting"};
    int64_t longest = 0;
    for (auto& [st, sec] : ss) { longest = std::max(longest, sec); if (sec >= 4 * 3600 && !mar.when) mar.when = st + sec; }
    mar.progress = std::min(1.0f, longest / (4 * 3600.0f));
    m.push_back(mar);
    Milestone streak{"Week streak", "Played 7 days in a row"};
    {
        std::vector<int64_t> days; for (auto& [st, sec] : ss) days.push_back(LocalMidnight(st));
        std::sort(days.begin(), days.end()); days.erase(std::unique(days.begin(), days.end()), days.end());
        int run = 0, best = 0; int64_t prev = 0;
        for (auto d : days) {
            run = (prev && d - prev <= 90000 && d - prev >= 82800) ? run + 1 : 1;   // next calendar day (DST-safe)
            prev = d; best = std::max(best, run);
            if (run >= 7 && !streak.when) streak.when = d + 86399;
        }
        streak.progress = std::min(1.0f, best / 7.0f);
    }
    m.push_back(streak);
    {   // beaten: the Beaten date - or, for games archived before Beaten existed, the day they were archived
        int64_t b = g.beatenAt ? g.beatenAt : g.archivedAt;
        m.push_back({"Beaten", g.beatenAt ? "Marked as beaten" : "Archived", b, b ? 1.0f : 0.0f});
    }
    return m;
}

static int g_selectTab = -1;   // open a tab on the next frame (e.g. the achievements line in the header)

static void AchRow(int appid, AchDef& a, bool reveal) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p = ImGui::GetCursorScreenPos();
    float avail = ImGui::GetContentRegionAvail().x, icon = Sc(48), rowH = Sc(60);
    bool secret = a.hidden && !a.unlocked && !reveal;
    EnsureAchIcon(appid, a);
    ImVec2 i0(p.x, p.y + (rowH - icon) * 0.5f), i1(i0.x + icon, i0.y + icon);
    if (a.tex && !secret) dl->AddImage((ImTextureID)(intptr_t)a.tex, i0, i1, ImVec2(0, 0), ImVec2(1, 1), a.unlocked ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 140));
    else {
        dl->AddRectFilled(i0, i1, U32(Mix(V4(S.bg), V4(S.text), 0.08f)), S.rounding);
        const char* q = secret ? "?" : (a.unlocked ? "+" : "-");
        ImVec2 ts = F_Title->CalcTextSizeA(F_Title->FontSize, FLT_MAX, 0, q);
        dl->AddText(F_Title, F_Title->FontSize, ImVec2(i0.x + (icon - ts.x) * 0.5f, i0.y + (icon - ts.y) * 0.5f), U32(V4(S.dim)), q);
    }
    if (a.unlocked) dl->AddRect(i0, i1, U32(V4(S.accent)), S.rounding, 0, Sc(2));
    float x = i1.x + Sc(14), right = p.x + avail;
    std::string when = a.unlocked ? (a.unlockedAt ? FmtDate(a.unlockedAt, "%d %b %Y") : std::string("Unlocked")) : std::string("Locked");
    std::string rare = a.rarity >= 0 ? Fmt("%.1f%% of players", a.rarity) : std::string();
    float rw = std::max(F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, when.c_str()).x, F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, rare.c_str()).x);
    float textW = right - x - rw - Sc(20);
    std::string nm = secret ? "Hidden achievement" : a.name;
    std::string ds = secret ? "Its details show once you unlock it." : a.desc;
    ImGui::PushClipRect(ImVec2(x, p.y), ImVec2(x + textW, p.y + rowH), true);
    dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(x, p.y + Sc(9)), U32(a.unlocked ? V4(S.text) : V4(S.text, 0.7f)), nm.c_str());
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(x, p.y + Sc(13) + F_Bold->FontSize), U32(V4(S.dim)), ds.c_str(), nullptr);
    ImGui::PopClipRect();
    ImVec2 ws = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, when.c_str());
    dl->AddText(F_Small, F_Small->FontSize, ImVec2(right - ws.x, p.y + Sc(11)), U32(a.unlocked ? V4(S.text) : V4(S.dim)), when.c_str());
    if (!rare.empty()) {
        ImVec2 rs = F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, rare.c_str());
        dl->AddText(F_Small, F_Small->FontSize, ImVec2(right - rs.x, p.y + Sc(15) + F_Small->FontSize), U32(a.rarity < 10 ? V4(S.accent) : V4(S.dim)), rare.c_str());
    }
    ImGui::Dummy(ImVec2(avail, rowH));
    if (ImGui::IsItemHovered() && !ds.empty() && F_Small->CalcTextSizeA(F_Small->FontSize, FLT_MAX, 0, ds.c_str()).x > textW) ImGui::SetTooltip("%s", ds.c_str());
    dl->AddLine(ImVec2(p.x, p.y + rowH), ImVec2(right, p.y + rowH), U32(Mix(V4(S.bg), V4(S.text), 0.07f)));
}

static void DrawEmuConfigOffer(Game& g);   // emu_ach.inc
static void DrawAchievementsTab(Game& g) {
    ImGui::BeginChild("##achscroll", ImVec2(0, 0));
    ImGui::Dummy(ImVec2(0, Sc(4)));
    AchState* st = nullptr;
    if (EmuActive(g)) st = &g_ach[g.id];      // (Steam's own achievement files are never read)
    if (!st) DrawEmuConfigOffer(g);           // GSE / Goldberg without an achievement list: offer to make it
    bool steamHas = st && !st->list.empty();
    bool fromRecord = st && st->source == 1;
    if (steamHas || fromRecord) SectionLabel(fromRecord ? "ACHIEVEMENTS" : "STEAM ACHIEVEMENTS");
    if (fromRecord) {      // where they come from + whether the names/pictures are here yet
        const SchemaEntry* se = EmuSchema(st->appid);
        ImGui::PushFont(F_Small);
        std::string where = "Read from your " + st->sourceLabel + " achievement record while you play";
        if (se && se->state == 1) where += "  -  getting names and pictures from Steam...";
        else if (se && se->state == 3) where += "  -  couldn't reach Steam's achievement page (" + se->err + "), showing the names the record uses";
        ImGui::TextDisabled("%s", where.c_str());
        HelpTip(W2U(st->sourcePath).c_str());
        ImGui::PopFont();
        if (!steamHas) { ImGui::Dummy(ImVec2(0, Sc(4))); ImGui::TextDisabled("%s", st->why.c_str()); }
        ImGui::Dummy(ImVec2(0, Sc(2)));
    }
    if (steamHas) {
        int total = (int)st->list.size(), got = st->unlocked;
        ImGui::PushFont(F_Num);
        ImGui::Text("%d / %d", got, total);
        ImGui::PopFont();
        ImGui::SameLine(0, Sc(14));
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + F_Num->FontSize - F_Body->FontSize - Sc(2));
        const AchDef* rarest = nullptr;
        for (auto& a : st->list) if (a.unlocked && a.rarity >= 0 && (!rarest || a.rarity < rarest->rarity)) rarest = &a;
        std::string extra = Fmt("%d%%", (int)std::round(100.0 * got / total));
        if (rarest) extra += "   -   rarest: " + rarest->name + Fmt(" (%.1f%%)", rarest->rarity);
        ImGui::TextDisabled("%s", extra.c_str());
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, got == total ? GreenCol() : V4(S.accent));
        ImGui::ProgressBar((float)got / total, ImVec2(-FLT_MIN, Sc(6)), "");
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        static int show = 0, order = 0; static bool reveal = false;
        static const char* shows[] = {"All", "Unlocked", "Locked"};
        for (int i = 0; i < 3; i++) {
            if (i) ImGui::SameLine(0, Sc(4));
            bool on = show == i;
            if (on) { ImGui::PushStyleColor(ImGuiCol_Button, V4(S.text)); ImGui::PushStyleColor(ImGuiCol_Text, V4(S.bg)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, V4(S.text)); }
            if (ImGui::Button(shows[i])) show = i;
            if (on) ImGui::PopStyleColor(3);
        }
        ImGui::SameLine(0, Sc(16));
        static const char* orders[] = {"Game's order", "Recently unlocked", "Rarest first"};
        ImGui::SetNextItemWidth(Sc(180));
        ImGui::Combo("##achorder", &order, orders, 3);
        ImGui::SameLine(0, Sc(16));
        ImGui::Checkbox("Show hidden ones", &reveal);
        ImGui::Dummy(ImVec2(0, Sc(2)));
        std::vector<AchDef*> rows;
        for (auto& a : st->list) if (show == 0 || (show == 1) == a.unlocked) rows.push_back(&a);
        if (order == 1) std::stable_sort(rows.begin(), rows.end(), [](AchDef* a, AchDef* b) { if (a->unlocked != b->unlocked) return a->unlocked; return a->unlockedAt > b->unlockedAt; });
        if (order == 2) std::stable_sort(rows.begin(), rows.end(), [](AchDef* a, AchDef* b) { float x = a->rarity < 0 ? 101 : a->rarity, y = b->rarity < 0 ? 101 : b->rarity; return x < y; });
        ImGuiListClipper clip;
        clip.Begin((int)rows.size(), Sc(60) + ImGui::GetStyle().ItemSpacing.y);
        while (clip.Step()) for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) { ImGui::PushID(i); AchRow(st->appid, *rows[i], reveal); ImGui::PopID(); }
        if (rows.empty()) ImGui::TextDisabled(show == 1 ? "None unlocked yet." : "All unlocked - well done.");
    }

    if (steamHas) ImGui::Dummy(ImVec2(0, Sc(12)));
    DrawSaveAchSection(g);

    // goals
    ImGui::Dummy(ImVec2(0, Sc(12)));
    SectionLabel("MILESTONES");
    {
        auto ms = ComputeMilestones(g);
        int shownLocked = 0;
        for (auto& m : ms) {
            if (!m.when && shownLocked >= 2) continue;          // next two to aim for
            if (!m.when) shownLocked++;
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();
            float box = Sc(14), h = F_Body->FontSize + Sc(6);
            ImVec2 b0(p.x, p.y + (h - box) * 0.5f), b1(b0.x + box, b0.y + box);
            if (m.when) {
                dl->AddRectFilled(b0, b1, U32(V4(S.accent)), Ink() ? 0.0f : Sc(3));
                dl->AddLine(ImVec2(b0.x + box * 0.22f, b0.y + box * 0.52f), ImVec2(b0.x + box * 0.43f, b0.y + box * 0.72f), U32(OnAccent()), Sc(2));
                dl->AddLine(ImVec2(b0.x + box * 0.43f, b0.y + box * 0.72f), ImVec2(b0.x + box * 0.80f, b0.y + box * 0.28f), U32(OnAccent()), Sc(2));
            } else dl->AddRect(b0, b1, U32(V4(S.text, 0.3f)), Ink() ? 0.0f : Sc(3));
            ImGui::Dummy(ImVec2(box + Sc(8), h)); ImGui::SameLine(0, 0);
            ImGui::SetCursorPosY(ImGui::GetCursorPosY() + Sc(3));
            if (m.when) ImGui::Text("%s", m.name.c_str()); else ImGui::TextDisabled("%s", m.name.c_str());
            ImGui::SameLine(0, Sc(10));
            if (m.when) ImGui::TextDisabled("%s%s", m.detail.c_str(), m.when > 1 ? ("  -  " + FmtDate(m.when, "%d %b %Y")).c_str() : "");
            else {
                ImGui::TextDisabled("%s", m.detail.c_str());
                ImGui::SameLine(0, Sc(10));
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + F_Body->FontSize * 0.35f);
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, V4(S.accent));
                ImGui::ProgressBar(m.progress, ImVec2(Sc(140), Sc(5)), "");
                ImGui::PopStyleColor();
            }
        }
    }
    ImGui::Dummy(ImVec2(0, Sc(12)));
    SectionLabel("YOUR GOALS");
    {
        int del = -1; bool dirty = false;
        for (size_t i = 0; i < g.goals.size(); i++) {
            auto& gl = g.goals[i];
            ImGui::PushID((int)i + 9000);
            bool done = gl.doneAt != 0;
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(3), Sc(3)));
            bool clickedDone = ImGui::Checkbox("##done", &done);
            ImGui::PopStyleVar();
            if (clickedDone) { gl.doneAt = done ? NowUnix() : 0; dirty = true; if (done) PushToast("Goal done: " + gl.text, 1); }
            ImGui::SameLine();
            if (done) ImGui::TextDisabled("%s", gl.text.c_str()); else ImGui::TextUnformatted(gl.text.c_str());
            if (done) { ImGui::SameLine(0, Sc(10)); ImGui::PushFont(F_Small); ImGui::TextDisabled("%s", FmtDate(gl.doneAt, "%d %b %Y").c_str()); ImGui::PopFont(); }
            ImGui::SameLine(0, Sc(10));
            ImGui::PushFont(F_Small);
            if (ImGui::SmallButton("Remove")) del = (int)i;
            ImGui::PopFont();
            ImGui::PopID();
        }
        if (del >= 0) { g.goals.erase(g.goals.begin() + del); dirty = true; }
        static std::string fresh; static bool refocus = false;
        ImGui::SetNextItemWidth(Sc(420));
        if (refocus) { ImGui::SetKeyboardFocusHere(); refocus = false; }
        bool go = ImGui::InputTextWithHint("##newgoal", "Add a goal, e.g. Beat the second boss without healing", &fresh, ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::SameLine();
        if ((ImGui::Button("Add goal") || go) && !fresh.empty()) { g.goals.push_back({fresh, 0}); fresh.clear(); dirty = true; refocus = true; }
        if (!g.goals.empty()) {
            int d = 0; for (auto& gl : g.goals) d += gl.doneAt != 0;
            ImGui::PushFont(F_Small); ImGui::TextDisabled("%d of %d done", d, (int)g.goals.size()); ImGui::PopFont();
        }
        if (dirty) SaveLibrary();
    }
    ImGui::Dummy(ImVec2(0, Sc(20)));
    ImGui::EndChild();
}

// ---------------------------------------------------- game info: Info tab + "find the game" window
static bool g_settingsGoMeta = false;          // open Settings on the "Game info" tab

// ------------------------------------------------------------ HowLongToBeat: what to type into its "Submit" form
// HLTB has no way for apps to write to your account, so ANTI OCD shows the exact values (from your real
// sessions) with copy buttons and opens the game on the site - you submit, it takes ~20 seconds.
static std::string HltbSearchUrl(const std::string& name) { return "https://howlongtobeat.com/?q=" + UrlEnc(name); }
static void DrawHltbPanel(Game& g) {
    ImGui::Dummy(ImVec2(0, Sc(12)));
    SectionLabel("HOWLONGTOBEAT");
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - Sc(8));
    ImGui::TextDisabled("Copy these into the game's \"Submit\" form on HowLongToBeat (Platform: PC):");
    ImGui::PopTextWrapPos();
    int64_t secs = g.totalSeconds;
    int h = (int)(secs / 3600), mi = (int)(secs % 3600 / 60), se = (int)(secs % 60);
    auto copyBtn = [&](const char* id, const std::string& v) {
        ImGui::SameLine(0, Sc(6));
        ImGui::PushFont(F_Small);
        if (ImGui::SmallButton(id)) { ImGui::SetClipboardText(v.c_str()); PushToast("Copied: " + v, 0); }
        ImGui::PopFont();
    };
    if (ImGui::BeginTable("##hltb", 2, ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, Sc(130));
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch, 1.0f);   // a weight of its own: right from the very first frame
        auto row = [&](const char* k) { ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s", k); ImGui::TableSetColumnIndex(1); ImGui::AlignTextToFramePadding(); };
        row("Playtime");
        ImGui::PushFont(F_Bold);
        ImGui::Text("%d h  %02d min  %02d s", h, mi, se);
        ImGui::PopFont();
        copyBtn("Copy hours", std::to_string(h)); copyBtn("Copy minutes", std::to_string(mi));
        row("Start date");
        if (g.firstPlayed) { ImGui::TextUnformatted(FmtDate(g.firstPlayed, "%d %B %Y").c_str()); }
        else ImGui::TextDisabled("not played yet");
        row("Finish date");
        if (g.beatenAt) ImGui::TextUnformatted((FmtDate(g.beatenAt, "%d %B %Y") + "   (the day you marked it beaten)").c_str());
        else if (g.archivedAt) ImGui::TextUnformatted((FmtDate(g.archivedAt, "%d %B %Y") + "   (the day you archived it)").c_str());
        else if (g.lastPlayed) ImGui::TextDisabled("%s", ("not finished - last played " + FmtDate(g.lastPlayed, "%d %B %Y")).c_str());
        else ImGui::TextDisabled("-");
        row("Sessions");
        ImGui::Text("%d", (int)g.sessions.size());
        if (g.rating) { row("Your rating"); ImGui::Text("%d / 10   (HLTB: %d%%)", g.rating, g.rating * 10); }
        ImGui::EndTable();
    }
    if (ImGui::Button("Open on HowLongToBeat")) OpenInExplorer(U2W(HltbSearchUrl(g.meta.is_object() && !g.meta.value("name", std::string()).empty() ? g.meta.value("name", std::string()) : g.name)));
    HelpTip("Searches the game on howlongtobeat.com - open it, then \"Submit\" (or \"Edit\" if it's already on your list)");
    ImGui::SameLine(0, Sc(16));
    bool sub = g.hltbSubmittedAt != 0;
    if (ImGui::Checkbox("Submitted", &sub)) { g.hltbSubmittedAt = sub ? NowUnix() : 0; SaveLibrary(); }
    if (sub) { ImGui::SameLine(); ImGui::PushFont(F_Small); ImGui::TextDisabled("on %s", FmtDate(g.hltbSubmittedAt, "%d %b %Y").c_str()); ImGui::PopFont(); }
    if (sub && g.lastPlayed > g.hltbSubmittedAt) {
        ImGui::PushFont(F_Small);
        ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.20f, 1), "You've played since you submitted - your time on HLTB is out of date.");
        ImGui::PopFont();
    }
}

// Export for the community "HLTB Bulk Import" browser script: list,rating,DD.MM.YYYY,name (no header).
// Plus a full list with start dates and exact playtimes, for your records.
static void ExportHltb() {
    std::string f = PickFileSave(g_hwnd, L"CSV (*.csv)\0*.csv\0", L"HowLongToBeat import.csv", L"csv", L"Export for HowLongToBeat");
    if (f.empty()) return;
    std::string imp, full = "Game,List,Rating (1-10),Start date,Finish date,Playtime (h:mm:ss),Hours,Minutes,Sessions\r\n";
    auto csvq = [](const std::string& x) { std::string o = "\""; for (char c : x) { if (c == '"') o += '"'; o += c; } return o + "\""; };
    int n = 0;
    for (auto& g : G) {
        // completed = archived; playing = your "Playing" category or played in the last 30 days;
        // backlog = your "Backlog" category or never played; anything else goes to HLTB's custom tab
        int64_t done = g.beatenAt ? g.beatenAt : g.archivedAt;      // archived before Beaten existed = beaten back then
        std::string list = done ? "completed"
                         : HasShelf(g, "Playing") || (g.lastPlayed && NowUnix() - g.lastPlayed < 30 * 86400) ? "playing"
                         : HasShelf(g, "Backlog") || g.totalSeconds == 0 ? "backlog" : "custom";
        std::string fin = done ? FmtDate(done, "%d.%m.%Y") : std::string("00.00.0000");
        std::string name = g.meta.is_object() && !g.meta.value("name", std::string()).empty() ? g.meta.value("name", std::string()) : g.name;
        for (auto& ch : name) if (ch == '\r' || ch == '\n') ch = ' ';
        imp += list + "," + std::to_string(g.rating) + "," + fin + "," + name + "\r\n";
        int64_t t = g.totalSeconds;
        full += csvq(g.name) + "," + list + "," + (g.rating ? std::to_string(g.rating) : "") + "," + (g.firstPlayed ? FmtDate(g.firstPlayed, "%Y-%m-%d") : "") + "," +
                (done ? FmtDate(done, "%Y-%m-%d") : "") + "," + Fmt("%lld:%02lld:%02lld", (long long)(t / 3600), (long long)(t % 3600 / 60), (long long)(t % 60)) + "," +
                std::to_string(t / 3600) + "," + std::to_string(t % 3600 / 60) + "," + std::to_string(g.sessions.size()) + "\r\n";
        n++;
    }
    fs::path p(U2W(f));
    fs::path detail = p.parent_path() / (p.stem().wstring() + L" - details (all playtimes).csv");
    bool ok = WriteFileAtomic(p, imp) && WriteFileAtomic(detail, "\xEF\xBB\xBF" + full);      // BOM: Excel shows accents right
    PushToast(ok ? Fmt("Exported %d games - plus a details file with every playtime", n) : std::string("Couldn't write the export"), ok ? 1 : 2);
    if (ok) OpenInExplorer(p.parent_path().wstring());
}

static void DrawGameInfoTab(Game& g) {
    nlohmann::json& m = g.meta;
    bool has = m.is_object() && m.value("igdbId", (int64_t)0) > 0;
    ImGui::BeginChild("##info", ImVec2(0, 0));
    ImGui::PushTextWrapPos(ImGui::GetContentRegionAvail().x - Sc(8));
    if (!has) {
        ImGui::Dummy(ImVec2(0, Sc(6)));
        if (!MetaReady()) {
            ImGui::TextWrapped("ANTI OCD can fill this page with the game's cover art, a banner, release date, developer, genres, "
                               "ratings, description and how long it takes to beat - from IGDB, a free online game database "
                               "(it knows brand-new games too). It needs a free key, about 2 minutes to set up.");
            ImGui::Dummy(ImVec2(0, Sc(6)));
            if (AccentButton("Set up game info...")) { g_openSettings = true; g_settingsGoMeta = true; }
        } else if (g.metaQueued) {
            ImGui::TextDisabled("Looking up \"%s\" on IGDB...", g.name.c_str());
        } else {
            if (m.is_object() && m.value("igdbId", (int64_t)0) == -1) ImGui::TextWrapped("\"%s\" wasn't found on IGDB.", m.value("query", g.name).c_str());
            else {
                ImGui::TextDisabled("No game info yet.");
                if (!g_metaStatus.empty()) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "Last error: %s", g_metaStatus.c_str());
            }
            ImGui::Dummy(ImVec2(0, Sc(6)));
            if (AccentButton("Search IGDB...")) OpenMetaSearch(g);
        }
        ImGui::PopTextWrapPos();
        DrawHltbPanel(g);
        ImGui::EndChild();
        return;
    }
    if (m.value("unsure", false)) {
        ImGui::Dummy(ImVec2(0, Sc(4)));
        std::string yr = m.contains("released") ? " (" + FmtDate(m["released"].get<int64_t>(), "%Y") + ")" : "";
        ImGui::TextColored(ImVec4(0.98f, 0.78f, 0.20f, 1), "Found \"%s\"%s - is this the right game?", m.value("name", std::string()).c_str(), yr.c_str());
        if (ImGui::Button("Yes, that's it")) { m.erase("unsure"); SaveLibrary(); }
        ImGui::SameLine();
        if (ImGui::Button("No - search...")) OpenMetaSearch(g);
        ImGui::Dummy(ImVec2(0, Sc(6)));
    }
    ImGui::Dummy(ImVec2(0, Sc(4)));
    float avail = ImGui::GetContentRegionAvail().x;
    bool twoCol = avail > Sc(700);
    float leftW = twoCol ? avail * 0.52f : avail;

    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(0.0f);                  // wrap inside the table column
    if (ImGui::BeginTable("##facts", 2, ImGuiTableFlags_SizingStretchProp, ImVec2(leftW, 0))) {
        ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, Sc(120));
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch, 1.0f);   // a weight of its own: right from the very first frame
        DetailRow("Title", m.value("name", std::string()));
        DetailRow("Released", m.contains("released") ? FmtDate(m["released"].get<int64_t>(), "%d %B %Y") : std::string(), "(not out yet / unknown)");
        DetailRow("Developer", m.value("developer", std::string()));
        DetailRow("Publisher", m.value("publisher", std::string()));
        DetailRow("Genres", m.value("genres", std::string()));
        if (m.contains("total_rating"))
            DetailRow("Rating", Fmt("%.0f / 100   (%lld ratings)", m["total_rating"].get<double>(), (long long)m.value("total_rating_count", (int64_t)0)));
        if (m.contains("aggregated_rating"))
            DetailRow("Critics", Fmt("%.0f / 100   (%lld reviews)", m["aggregated_rating"].get<double>(), (long long)m.value("aggregated_rating_count", (int64_t)0)));
        ImGui::EndTable();
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();

    if (twoCol) ImGui::SameLine(0, Sc(28)); else ImGui::Dummy(ImVec2(0, Sc(10)));
    ImGui::BeginGroup();
    ImGui::PushTextWrapPos(-1.0f);
    {
        float w = twoCol ? avail - leftW - Sc(28) : avail - Sc(8);
        SectionLabel("TIME TO BEAT");
        const nlohmann::json* t = m.contains("ttb") && m["ttb"].is_object() ? &m["ttb"] : nullptr;
        int64_t mine = g.totalSeconds;
        if (!t || (!t->contains("hastily") && !t->contains("normally") && !t->contains("completely"))) {
            ImGui::TextDisabled("IGDB has no time-to-beat for this game yet.");
            ImGui::TextDisabled("You've played %s.", FmtDuration(mine).c_str());
        } else {
            struct Row { const char* key; const char* label; } rows[] = {{"hastily", "Main story (rushed)"}, {"normally", "Main story + extras"}, {"completely", "Completionist (100%)"}};
            for (auto& r : rows) {
                if (!t->contains(r.key)) continue;
                int64_t v = (*t)[r.key].get<int64_t>();
                if (v <= 0) continue;
                float frac = (float)std::min(1.0, (double)mine / (double)v);
                ImGui::Text("%s", r.label);
                ImGui::SameLine(w - ImGui::CalcTextSize(FmtDuration(v).c_str()).x);
                ImGui::TextDisabled("%s", FmtDuration(v).c_str());
                ImGui::PushStyleColor(ImGuiCol_PlotHistogram, mine >= v ? GreenCol() : V4(S.accent));
                ImGui::ProgressBar(frac, ImVec2(w, Sc(7)), "");
                ImGui::PopStyleColor();
                ImGui::Dummy(ImVec2(0, Sc(2)));
            }
            ImGui::PushFont(F_Small);
            int64_t n = t->value("count", (int64_t)0);
            ImGui::TextDisabled("You: %s%s", FmtDuration(mine).c_str(), n > 0 ? Fmt("   -   based on %lld players", (long long)n).c_str() : "");
            ImGui::PopFont();
        }
    }
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();

    std::string sum = m.value("summary", std::string());
    if (!sum.empty()) {
        ImGui::Dummy(ImVec2(0, Sc(10)));
        SectionLabel("ABOUT");
        ImGui::TextWrapped("%s", sum.c_str());
    }
    ImGui::Dummy(ImVec2(0, Sc(10)));
    if (ImGui::Button("Wrong game? Search...")) OpenMetaSearch(g);
    ImGui::SameLine();
    ImGui::BeginDisabled(g.metaQueued || !MetaReady());
    if (ImGui::Button(g.metaQueued ? "Refreshing..." : "Refresh")) { g.metaQueued = true; QueueMeta({META_APPLY, g.id, m.value("query", g.name), m.value("igdbId", (int64_t)0)}); }
    ImGui::EndDisabled();
    std::string url = m.value("url", std::string());
    if (!url.empty()) { ImGui::SameLine(); if (ImGui::Button("Open on IGDB")) OpenInExplorer(U2W(url)); }
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("Info from IGDB.com%s  -  updated %s", m.contains("sgdbId") ? ", art from SteamGridDB" : "", FmtDate(m.value("fetched", (int64_t)0)).c_str());
    if (m.contains("pickedEdition")) ImGui::TextDisabled("You picked \"%s\" - showing the main game's info and art (editions have almost none of their own).", m.value("pickedEdition", std::string()).c_str());
    ImGui::PopFont();
    ImGui::PopTextWrapPos();
    DrawHltbPanel(g);
    ImGui::EndChild();
}

static void DrawMetaPick() {
    if (g_openMetaPick) { ImGui::OpenPopup("Find the game"); g_openMetaPick = false; }
    BeginModalCentered(Sc(580));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (ImGui::BeginPopupModal("Find the game", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        Game* g = FindGame(g_metaPickFor);
        if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
        ImGui::TextDisabled("Pick the right game for \"%s\"", g->name.c_str());
        ImGui::SetNextItemWidth(Sc(440));
        bool enter = ImGui::InputText("##q", &g_metaPickQuery, ImGuiInputTextFlags_EnterReturnsTrue);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere(-1);
        ImGui::SameLine();
        if ((ImGui::Button("Search", ImVec2(Sc(90), 0)) || enter) && !g_metaPickQuery.empty()) {
            g_metaPick.clear(); g_metaPickErr.clear(); g_metaPickBusy = true;
            QueueMeta({META_SEARCH, g->id, g_metaPickQuery, 0});
        }
        ImGui::BeginChild("##res", ImVec2(Sc(536), Sc(330)), ImGuiChildFlags_Borders);
        if (g_metaPickBusy) ImGui::TextDisabled("Searching...");
        else if (!g_metaPickErr.empty()) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "%s", g_metaPickErr.c_str());
        for (size_t i = 0; i < g_metaPick.size() && !g_metaPickBusy; i++) {
            auto& c = g_metaPick[i];
            ImGui::PushID((int)i);
            std::string label = c.name + (c.year.empty() ? "" : "  (" + c.year + ")");
            float right = ImGui::GetContentRegionAvail().x;
            if (ImGui::Selectable(label.c_str(), false, 0, ImVec2(0, ImGui::GetTextLineHeight() + Sc(6)))) {
                g->metaQueued = true;
                QueueMeta({META_APPLY, g->id, g->name, c.id});
                PushToast("Getting info for " + c.name + "...", 0);
                ImGui::CloseCurrentPopup();
            }
            std::string side = (c.edition ? "edition  " : "") + c.platforms;
            if (side.size() > 40) side = side.substr(0, 38) + "..";
            if (!side.empty()) {
                ImGui::SameLine(std::max(Sc(200), right - ImGui::CalcTextSize(side.c_str()).x));
                ImGui::TextDisabled("%s", side.c_str());
            }
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        if (ImGui::Button("It's not on IGDB")) {
            DeleteArtFiles(g->meta);
            g->meta = {{"igdbId", -1}, {"query", g->name}, {"auto", false}, {"fetched", NowUnix()}};
            ReleaseArt(*g); SaveLibrary();
            ImGui::CloseCurrentPopup();
        }
        HelpTip("Stop looking this game up (Search again any time from its Info tab)");
        ImGui::SameLine();
        ImGui::SetCursorPosX(ContentRightLocal() - Sc(100));
        if (ImGui::Button("Cancel", ImVec2(Sc(100), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleVar();
    }
}

static float g_mainW = 0;     // width of the page when the sidebar sits on the right
#include "looks.inc"

static void DrawMainInner() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, Ink() ? ImVec2(Sc(36), Sc(28)) : ImVec2(Sc(28), Sc(24)));
    ImGui::BeginChild("##main", ImVec2(g_mainW, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();

    Game* gp = FindGame(g_selectedId);
    if (gp && !InView(*gp)) gp = nullptr;      // belongs to another view
    if (!gp && !G.empty()) { auto v = SortedFiltered(); if (!v.empty()) { gp = v[0]; g_selectedId = gp->id; } }
    if (!gp && g_view) {
        ImGui::Dummy(ImVec2(0, Sc(40)));
        ImGui::PushFont(F_Title); ImGui::TextUnformatted("Archived games"); ImGui::PopFont();
        ImGui::PushStyleColor(ImGuiCol_Text, V4(S.dim));
        ImGui::PushTextWrapPos(Sc(560));
        ImGui::TextWrapped("Nothing here yet. When you've deleted a game from your PC (or don't have it installed any more), right-click it "
                           "and choose Archive, or press Archive on its page. It leaves the main list, but its playtime, "
                           "sessions, notes, rating, recordings and save backups all stay here.");
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, Sc(10)));
        if (ImGui::Button("Back to library")) ShowView(0);
        ImGui::EndChild(); return;
    }
    if (g_showHome && !G.empty()) { DrawLookHome(); ImGui::EndChild(); return; }
    if (!gp) { DrawWelcome(); ImGui::EndChild(); return; }
    Game& g = *gp;
    static std::string lastShown;                  // open each game on the tab you chose in Settings
    bool freshPage = lastShown != g.id;
    lastShown = g.id;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (S.look == LOOK_STEAM) SteamPageHeader(g);
    else if (S.look == LOOK_EPIC) EpicPageHeader(g);
    else {
    // header: the game's banner art (if it has game info), else an accent glow
    EnsureArt(g);
    {
        ImVec2 wp = ImGui::GetWindowPos(), ws = ImGui::GetWindowSize();
        if (S.showCovers && g.bannerTex && g.bannerW > 0 && g.bannerH > 0 && !(g_bgActive && S.bgMode == 2)) {
            float bh = Ink() ? Sc(330) : Sc(270);
            float ar = (float)g.bannerW / g.bannerH, boxAr = ws.x / bh;
            ImVec2 uv0(0, 0), uv1(1, 1);
            if (ar > boxAr) { float u = boxAr / ar; uv0.x = (1 - u) * 0.5f; uv1.x = uv0.x + u; }
            else { float v = ar / boxAr; uv0.y = (1 - v) * 0.30f; uv1.y = uv0.y + v; }
            ImVec2 b1(wp.x + ws.x, wp.y + bh);
            dl->AddImage((ImTextureID)(intptr_t)g.bannerTex, wp, b1, uv0, uv1);
            ImU32 c0 = U32(V4(S.bg, IsLight() ? 0.55f : 0.45f)), c1 = U32(V4(S.bg, g_bgActive ? S.bgDim : 1.0f));
            dl->AddRectFilledMultiColor(wp, b1, c0, c0, c1, c1);                                  // fade into the page
            ImU32 l0 = U32(V4(S.bg, 0.65f)), l1 = U32(V4(S.bg, 0.0f));
            dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x * 0.65f, b1.y), l0, l1, l1, l0);   // keeps the title readable
        } else if (!Ink()) {
            ImVec4 ac = V4(S.accent, IsLight() ? 0.16f : 0.22f), tr = V4(S.accent, 0.0f);
            dl->AddRectFilledMultiColor(wp, ImVec2(wp.x + ws.x, wp.y + Sc(210)), U32(ac), U32(V4(S.accent, 0.05f)), U32(tr), U32(tr));
        }
    }

    if (S.gridView || S.look != LOOK_ORIGINAL) {          // came from the cover wall / shelf / home
        ImGui::PushFont(F_Small);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
        const char* back = S.look == LOOK_CONSOLE ? "<  Home" : S.look == LOOK_LEDGER ? "<  Ledger" : "<  All games";
        if (ImGui::Button(back)) g_showHome = true;
        ImGui::PopStyleColor(2);
        ImGui::PopFont();
    }
    // Header: icon (or portrait cover) + title
    float iconSz = Ink() ? Sc(96) : Sc(84);
    bool portrait = S.showCovers && g.coverTex && g.coverH > g.coverW;
    float iconH = portrait ? iconSz * 1.42f : iconSz;
    ImVec2 hp = ImGui::GetCursorScreenPos();
    if (portrait) {
        ImVec2 q(hp.x + iconSz, hp.y + iconH);
        dl->AddRectFilled(ImVec2(hp.x + Sc(2), hp.y + Sc(4)), ImVec2(q.x + Sc(2), q.y + Sc(4)), IM_COL32(0, 0, 0, 90), S.rounding);   // shadow
        dl->AddImageRounded((ImTextureID)(intptr_t)g.coverTex, hp, q, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE, S.rounding * 0.8f);
        if (Ink()) dl->AddRect(hp, q, U32(V4(S.text, 0.18f)), S.rounding * 0.8f);
    } else DrawGameIcon(dl, g, hp, iconSz, S.rounding * 1.2f);
    ImGui::Dummy(ImVec2(iconSz, iconH));
    ImGui::SameLine(0, Sc(18));
    ImGui::BeginGroup();
    ImGui::Dummy(ImVec2(0, Sc(4) + (iconH - iconSz) * 0.5f));
    if (Ink()) {              // the title is the hero: big, upper case, display face
        std::string up = g.name; for (auto& ch : up) ch = (char)toupper((unsigned char)ch);
        ImFont* tf = F_Display;
        float room = ImGui::GetContentRegionAvail().x - Sc(60);
        if (tf->CalcTextSizeA(tf->FontSize, FLT_MAX, 0, up.c_str()).x > room) tf = F_Huge;      // long names step down
        ImGui::PushFont(tf);
        ImGui::TextUnformatted(up.c_str());
        ImGui::PopFont();
    } else {
    ImGui::PushFont(F_Huge);
    ImGui::TextUnformatted(g.name.c_str());
    ImGui::PopFont();
    }
    ImGui::PushFont(F_Small);
    bool obsRec;
    { std::lock_guard<std::mutex> lk(g_obsMx); obsRec = g.running && g_obsRecordingId == g.id; }
    if (g.running && obsRec) {
        ImGui::TextColored(GreenCol(), ICON_DOT "  Playing now  -  %s this session", FmtClock(g.sessionSecs).c_str());
        ImGui::SameLine(0, Sc(14));
        ImGui::TextColored(ImVec4(0.92f, 0.25f, 0.28f, 1), S.recBackend == 1 ? ICON_DOT " REC" : ICON_DOT " REC (OBS)");
        ImGui::SameLine(0, Sc(10));
        if (ImGui::SmallButton("Stop recording##pgstop")) RecStopNow();
        bool black; { std::lock_guard<std::mutex> lk(g_obsMx); black = g_obsBlack && S.recBackend == 0; }
        if (black) {
            ImGui::SameLine(0, Sc(10));
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "BLACK SCREEN - check Display Capture in OBS");
        }
    }
    else if (g.running) {
        ImGui::TextColored(GreenCol(), ICON_DOT "  Playing now  -  %s this session", FmtClock(g.sessionSecs).c_str());
        if (UsesObs(g) && !g.obsPauseSent && !g.missingSince) {
            std::string problem; { std::lock_guard<std::mutex> lk(g_obsMx); problem = g_obsProblem; }
            RecNow rn = RecState();
            ImGui::SameLine(0, Sc(14));
            if (rn.state == 1 && rn.gameId == g.id) ImGui::TextDisabled("Waiting for the game's window to record...");
            else if (problem.empty()) ImGui::TextDisabled(S.recBackend == 1 ? "Starting recording..." : "Starting OBS recording...");
            else ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "NOT RECORDING - %s (retrying)", problem.c_str());
            ImGui::SameLine(0, Sc(10));
            if (ImGui::SmallButton("Cancel##pgcancel")) { g.recUserStopped = true; g.recManual = false; EnqueueObs(OBSJ_STOP, &g); }
        } else if (!g.missingSince) {
            ImGui::SameLine(0, Sc(14));
            if (g.recUserStopped) { ImGui::TextDisabled("Recording stopped"); ImGui::SameLine(0, Sc(10)); }
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.35f, 0.33f, 1));
            if (ImGui::SmallButton(ICON_DOT " Record##pgrec")) RecStartNow(g);
            ImGui::PopStyleColor();
            if (S.recHotkey && g_hotkeyOk) HelpTip(("Or press " + RecHk() + " in the game").c_str());
        }
    }
    else {
        std::error_code ec;
        bool ok = fs::exists(ExpandEnv(U2W(g.exe)), ec);
        if (g.archivedAt) ImGui::TextDisabled("Archived %s%s", FmtDate(g.archivedAt).c_str(), ok ? "" : "  -  game files deleted");
        else if (!ok) ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "Executable not found: %s", g.exe.c_str());
        else ImGui::TextDisabled("%s", g.exe.c_str());
    }
    if (g.meta.is_object() && g.meta.value("igdbId", (int64_t)0) > 0) {        // "2025  -  S-GAME  -  Action, Adventure"
        std::string line;
        auto add = [&](const std::string& x) { if (x.empty()) return; if (!line.empty()) line += "  -  "; line += x; };
        if (g.meta.contains("released")) add(FmtDate(g.meta["released"].get<int64_t>(), "%Y"));
        add(g.meta.value("developer", std::string()));
        add(g.meta.value("genres", std::string()));
        if (line.size() > 110) line = line.substr(0, 108) + "..";
        ImGui::TextDisabled("%s", line.c_str());
    }
    if (!g.genres.empty()) {            // Horror  RPG  Souls-like  - click one to see all games of that kind
        for (size_t i = 0; i < g.genres.size(); i++) {
            if (i) ImGui::SameLine(0, Sc(10));
            ImGui::PushID((int)i + 4000);
            ImGui::PushStyleColor(ImGuiCol_Text, V4(S.text, 0.75f));
            if (ImGui::SmallButton(g.genres[i].c_str())) { g_genreFilter = g.genres[i]; g_showHome = true; }
            ImGui::PopStyleColor();
            HelpTip("Show every game of this kind");
            ImGui::PopID();
        }
    }
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(2)));
    DrawRatingBar(g);
    if (g.achTotal > 0) {     // "Achievements 23 / 41" - click to open the tab
        ImGui::PushFont(F_Small);
        ImVec2 p = ImGui::GetCursorScreenPos();
        std::string t = Fmt("Achievements  %d / %d", g.achUnlocked, g.achTotal);
        float tw = ImGui::CalcTextSize(t.c_str()).x, bw = Sc(120), h = ImGui::GetTextLineHeight();
        if (ImGui::InvisibleButton("##achline", ImVec2(tw + Sc(12) + bw, h))) g_selectTab = 5;
        HelpTip("Open the achievements");
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddText(ImVec2(p.x, p.y), U32(ImGui::IsItemHovered() ? V4(S.text) : V4(S.dim)), t.c_str());
        float fr = (float)g.achUnlocked / g.achTotal, y = p.y + h * 0.5f;
        dl->AddRectFilled(ImVec2(p.x + tw + Sc(12), y - Sc(2)), ImVec2(p.x + tw + Sc(12) + bw, y + Sc(2)), U32(V4(S.text, 0.12f)));
        dl->AddRectFilled(ImVec2(p.x + tw + Sc(12), y - Sc(2)), ImVec2(p.x + tw + Sc(12) + bw * fr, y + Sc(2)), U32(fr >= 1 ? GreenCol() : V4(S.accent)));
        ImGui::PopFont();
    }
    if (g.beatenAt) {        // the BEATEN mark, with the day
        ImVec2 at = ImGui::GetCursorScreenPos();
        float tw = DrawBeatenTag(ImGui::GetWindowDrawList(), at, false, true);
        ImGui::Dummy(ImVec2(tw, F_Small->FontSize * 1.02f + Sc(6)));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Marked as beaten on %s", FmtDate(g.beatenAt, "%d %B %Y").c_str());
        ImGui::SameLine(0, Sc(8));
        ImGui::AlignTextToFramePadding();
    }
    if (g.archivedAt && S.oneList) {        // the ARCHIVED mark, with the day
        ImVec2 at = ImGui::GetCursorScreenPos();
        float tw = DrawArchivedTag(ImGui::GetWindowDrawList(), at, false, true);
        ImGui::Dummy(ImVec2(tw, F_Small->FontSize * 1.02f + Sc(6)));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Marked as archived on %s", FmtDate(g.archivedAt, "%d %B %Y").c_str());
        ImGui::SameLine(0, Sc(8));
        ImGui::AlignTextToFramePadding();
    }
    {                         // categories this game is in (kept when it's archived and when it comes back)
        ImGui::PushFont(F_Small);
        for (auto& sh : g.shelves) {
            if (StatusIndex(sh) >= 0) continue;          // that name comes from the marks now
            ImGui::PushID(sh.c_str());
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(7), Sc(2)));
            ImGui::PushStyleColor(ImGuiCol_Button, V4(S.text, 0.10f));
            if (ImGui::Button(sh.c_str())) { g_shelfFilter = sh; g_showHome = true; }
            HelpTip("Show this category");
            ImGui::PopStyleColor(); ImGui::PopStyleVar();
            ImGui::SameLine(0, Sc(4));
            ImGui::PopID();
        }
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(7), Sc(2)));
        if (ImGui::Button(g.shelves.empty() ? "+ Category" : "+")) ImGui::OpenPopup("##pageshelf");
        ImGui::PopStyleVar();
        if (ImGui::BeginPopup("##pageshelf")) { ShelfMenuItems(g); ImGui::EndPopup(); }
        ImGui::PopFont();
    }
    ImGui::EndGroup();

    // favourite toggle top-right
    {
        ImVec2 cur = ImGui::GetCursorPos();
        float bw = ImGui::GetFrameHeight() + Sc(6);
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - bw, hp.y));
        // drawn star (font glyphs sit off-centre in the box)
        ImVec2 bp = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##fav", ImVec2(bw, bw))) { g.favorite = !g.favorite; SaveLibrary(); }
        bool fh = ImGui::IsItemHovered();
        {
            ImDrawList* fdl = ImGui::GetWindowDrawList();
            ImVec2 b1(bp.x + bw, bp.y + bw), c((bp.x + b1.x) * 0.5f, (bp.y + b1.y) * 0.5f);
            if (fh) fdl->AddRectFilled(bp, b1, U32(Mix(V4(S.bg), V4(S.text), 0.10f)), S.rounding);
            if (Ink()) fdl->AddRect(bp, b1, U32(Mix(V4(S.bg), V4(S.text), 0.16f)), S.rounding);
            float R = bw * 0.30f, r = R * 0.45f;
            ImVec2 pts[10];
            for (int i = 0; i < 10; i++) {
                float ang = -IM_PI / 2 + i * IM_PI / 5, rad = (i % 2) ? r : R;
                pts[i] = ImVec2(c.x + cosf(ang) * rad, c.y + sinf(ang) * rad + R * 0.08f);   // nudge: a star's visual centre sits low
            }
            ImU32 col = U32(g.favorite ? ImVec4(0.98f, 0.78f, 0.20f, 1) : (fh ? V4(S.text) : V4(S.dim)));
            if (g.favorite) {
                for (int i = 0; i < 10; i += 2) fdl->AddTriangleFilled(c, pts[i], pts[(i + 1) % 10], col), fdl->AddTriangleFilled(c, pts[i], pts[(i + 9) % 10], col);
            } else fdl->AddPolyline(pts, 10, col, ImDrawFlags_Closed, Sc(1.5f));
        }
        HelpTip(g.favorite ? "Remove from favorites" : "Add to favorites (pinned to the top)");
        ImGui::SetCursorPos(cur);
    }

    ImGui::Dummy(ImVec2(0, Sc(10)));

    // Action row
    {
        float h = Ink() ? Sc(50) : Sc(44);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float pw = Ink() ? Sc(220) : Sc(150);
        if (g.running) {
            ImVec4 green(0.18f, 0.62f, 0.34f, 1);
            ImGui::PushStyleColor(ImGuiCol_Button, green);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, green);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, green);
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
            ImGui::PushFont(F_Bold);
            ImGui::Button("RUNNING", ImVec2(pw, h));
            ImGui::PopFont();
            ImGui::PopStyleColor(4);
            HelpTip("The game is running - playtime is being tracked.");
        } else {
            if (ExeGone(g)) {
                // the .exe is gone: a red DELETED button - clicking it opens Edit to point at the new .exe
                ImVec4 red = DeletedRed();
                ImGui::PushStyleColor(ImGuiCol_Button, red);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, Mix(red, ImVec4(1, 1, 1, 1), 0.12f));
                ImGui::PushStyleColor(ImGuiCol_ButtonActive, Mix(red, ImVec4(0, 0, 0, 1), 0.15f));
                ImGui::PushStyleColor(ImGuiCol_Border, red);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
                ImGui::PushFont(F_Bold);
                if (ImGui::Button("DELETED##play", ImVec2(pw, h))) { g_draft = g; g_editorIsNew = false; g_openEditor = true; }
                ImGui::PopFont();
                ImGui::PopStyleColor(5);
                HelpTip(("The game's .exe isn't there any more:\n" + g.exe + "\n\nClick to choose where it is now (Edit).").c_str());
            } else {
            ImGui::PushFont(F_Bold);
            if (AccentButton("##play", ImVec2(pw, h))) RequestLaunch(g);
            ImGui::PopFont();
            // custom label with a drawn play triangle
            ImU32 tc = U32(OnAccent());
            const char* lbl = "PLAY";
            ImVec2 ts = F_Bold->CalcTextSizeA(F_Bold->FontSize, FLT_MAX, 0, lbl);
            float tri = Sc(10), gap = Sc(10);
            float total = tri + gap + ts.x;
            float x0 = p.x + (pw - total) * 0.5f, cy = p.y + h * 0.5f;
            dl->AddTriangleFilled(ImVec2(x0, cy - tri * 0.6f), ImVec2(x0, cy + tri * 0.6f), ImVec2(x0 + tri, cy), tc);
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(x0 + tri + gap, cy - ts.y * 0.5f), tc, lbl);
            }
        }
        ImGui::SameLine(0, Sc(10));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(14), (h - ImGui::GetFontSize()) * 0.5f));
        {
            std::error_code fec;
            ImGui::BeginDisabled(g.archivedAt && !fs::exists(ExpandEnv(U2W(g.exe)), fec));
            if (ImGui::Button("Game Folder")) SelectInExplorer(ExpandEnv(U2W(g.exe)));
            ImGui::EndDisabled();
            HelpTip("Open the folder containing the game's .exe");
        }
        if (g.hasSaves) {
            bool hasSave = !g.saveDir.empty();
            ImGui::SameLine();
            if (ImGui::Button(hasSave ? "Save Folder" : "Set Save Folder...")) {
                fs::path sp;
                if (!hasSave) AskSaveFolder(g);
                else if (ResolveSaveDir(g, sp)) OpenInExplorer(sp.wstring());
                else PushToast("Save folder not found: " + g.saveDir, 2);
            }
            HelpTip(hasSave ? g.saveDir.c_str() : "Tell ANTI OCD where this game stores its save files");
            ImGui::SameLine();
            ImGui::BeginDisabled(!hasSave && g.saveReg.empty());
            if (ImGui::Button(g_backupsRunning > 0 ? "Zipping..." : "Backup Saves")) BackupSaves(g);
            ImGui::EndDisabled();
            HelpTip(("Zip the save folder to \"Save File Of - " + g.name + ".zip\"").c_str());
            ImGui::SameLine(0, Sc(2));
            if (g_design ? ImGui::Button("\xE2\x96\xBC##bkmore") : ImGui::ArrowButton("##bkmore", ImGuiDir_Down)) ImGui::OpenPopup("##bkpop");
        }
        if (g.hasRecordings) {
            ImGui::SameLine();
            if (g.recordingsDir.empty()) {
                if (ImGui::Button("Set Recordings...")) {
                    std::string r = PickFolder(g_hwnd, DefaultRecordingsDir(g.name), L"Choose the folder for your recordings of this game");
                    if (!r.empty()) { g.recordingsDir = r; SaveLibrary(); PushToast("Recordings folder set", 1); }
                }
                HelpTip("Choose where your videos/screenshots of this game go");
            } else {
                if (ImGui::Button("Recordings")) OpenRecordings(g);
                HelpTip(g.recordingsDir.c_str());
            }
        }
        ImGui::SameLine();
        if (g.beatenAt) {
            if (ImGui::Button("Unmark beaten")) SetBeaten(g, false);
            HelpTip(("Marked as beaten on " + FmtDate(g.beatenAt, "%d %B %Y") + ". Click to remove the mark").c_str());
        } else {
            if (ImGui::Button("Mark as beaten")) SetBeaten(g, true);
            HelpTip("Finished it? Puts a BEATEN mark on it - it stays right where it is");
        }
        ImGui::SameLine();
        if (g.archivedAt) {
            if (ImGui::Button(S.oneList ? "Unarchive" : "Move to Library")) SetArchived(g, false);
            HelpTip(S.oneList ? "Remove the ARCHIVED mark" : "Put this game back on the main list");
        } else {
            if (ImGui::Button("Archive")) RequestArchive(g);
            HelpTip("Deleted it from your PC, or don't have it installed any more? Moves it to Archived - playtime, notes, recordings and saves are all kept");
        }
        ImGui::PopStyleVar();
        if (ImGui::BeginPopup("##bkpop")) {
            if (ImGui::MenuItem("Restore saves from a backup...")) AskRestore(g);
            if (ImGui::MenuItem("Open backups folder")) OpenInExplorer(BackupDir().wstring());
            if (ImGui::MenuItem("Add date & time to backup names", nullptr, &S.backupTimestamp)) SaveSettings();
            ImGui::EndPopup();
        }
        ImGui::SameLine();
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(14), (h - ImGui::GetFontSize()) * 0.5f));
        if (ImGui::Button("Edit")) { g_draft = g; g_editorIsNew = false; g_openEditor = true; }
        ImGui::PopStyleVar();
    }

    ImGui::Dummy(ImVec2(0, Sc(8)));

    // Stat cards
    {
        float sp = ImGui::GetStyle().ItemSpacing.x;
        int nShow = 0; for (bool b : S.showStat) nShow += b;
        float w = nShow ? (ImGui::GetContentRegionAvail().x - sp * (nShow - 1)) / nShow : 0, h = Ink() ? Sc(78) : Sc(92);
        if (Ink() && nShow) w = std::min(w, Sc(240));
        bool firstCard = true;
        auto next = [&]() { if (!firstCard) ImGui::SameLine(); firstCard = false; };
        int64_t nSess = (int64_t)g.sessions.size();
        int64_t avg = nSess ? (g.totalSeconds - (g.running ? g.sessionSecs : 0)) / std::max<int64_t>(1, nSess) : 0;
        std::string totalSub = g.totalSeconds >= 3600 ? Fmt("%.1f hours", g.totalSeconds / 3600.0) : "";
        if (S.showStat[0]) { next(); StatCard("TOTAL PLAYTIME", FmtDuration(g.totalSeconds), w, h, totalSub.empty() ? nullptr : totalSub.c_str()); }
        std::string lp = g.running ? "Now" : (g.lastPlayed ? FmtAgo(g.lastPlayed) : "Never");
        std::string firstSub = g.firstPlayed ? "First: " + FmtDate(g.firstPlayed, "%d %b %Y") : std::string();
        if (S.showStat[1]) { next(); StatCard("LAST PLAYED", lp, w, h, firstSub.empty() ? nullptr : firstSub.c_str()); }
        if (S.showStat[2]) { next(); StatCard("SESSIONS", Fmt("%lld", (long long)(nSess + (g.running ? 1 : 0))), w, h); }
        if (S.showStat[3]) { next(); StatCard("AVERAGE SESSION", nSess ? FmtDuration(avg) : "-", w, h); }
    }
    }   // end of the Original page header
    DrawSaveHint(g);

    ImGui::Dummy(ImVec2(0, Sc(6)));

    // Tabs
    auto tabFlag = [&](int i) { return (freshPage && S.defaultTab == i) || g_selectTab == i ? ImGuiTabItemFlags_SetSelected : 0; };
    if (ImGui::BeginTabBar("##tabs")) {
        if (!(S.hiddenTabs & 1) && ImGui::BeginTabItem("  Info  ", nullptr, tabFlag(1))) { TabMark();
            DrawGameInfoTab(g);
            ImGui::EndTabItem();
        }
        if (!(S.hiddenTabs & 2) && ImGui::BeginTabItem("  Activity  ", nullptr, tabFlag(2))) { TabMark();
            ImGui::Dummy(ImVec2(0, Sc(2)));
            ImGui::BeginChild("##actscroll", ImVec2(0, 0));
            SectionLabel("PLAY CALENDAR");
            DrawPlayCalendar(g);
            DrawActivity(g);
            ImGui::EndChild();
            ImGui::EndTabItem();
        }
        if (g.hasRecordings && !(S.hiddenTabs & 4) && ImGui::BeginTabItem("  Recordings  ", nullptr, tabFlag(3))) { TabMark();
            ImGui::Dummy(ImVec2(0, Sc(2)));
            DrawRecordingsTab(g);
            ImGui::EndTabItem();
        }
        if (!(S.hiddenTabs & 32) && ImGui::BeginTabItem("  Performance  ", nullptr, tabFlag(6))) { TabMark();
            DrawPerformanceTab(g);
            ImGui::EndTabItem();
        }
        if (!(S.hiddenTabs & 16) && ImGui::BeginTabItem("  Achievements  ", nullptr, tabFlag(5))) { TabMark();
            DrawAchievementsTab(g);
            ImGui::EndTabItem();
        }
        if (!(S.hiddenTabs & 8) && ImGui::BeginTabItem("  Details  ", nullptr, tabFlag(4))) { TabMark();
            ImGui::Dummy(ImVec2(0, Sc(2)));
            if (ImGui::BeginTable("##details", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_PadOuterX)) {
                ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed, Sc(150));
                ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch, 1.0f);   // a weight of its own: right from the very first frame
                DetailRow("Executable", g.exe);
                DetailRow("Launch arguments", g.args, "(none)");
                DetailRow("Save folder", g.hasSaves ? g.saveDir : std::string(), g.hasSaves ? "(not set)" : "(save management off)");
                fs::path sp;
                if (!g.saveDir.empty() && g.saveDir.find('%') != std::string::npos && ResolveSaveDir(g, sp)) DetailRow("  resolves to", W2U(sp.wstring()));
                DetailRow("Tracked process", g.trackProc, "(same as executable)");
                if (g.hasSaves) DetailRow("Backup file", "Save File Of - " + SanitizeFileName(g.name) + ".zip");
                DetailRow("Recordings folder", g.hasRecordings ? g.recordingsDir : std::string(), g.hasRecordings ? "(not set)" : "(off)");
                DetailRow("Added", g.added ? FmtDate(g.added, "%d %b %Y, %H:%M") : "");
                DetailRow("Rating", g.rating ? Fmt("%d / 10", g.rating) : "", "(not rated)");
                DetailRow("First played", g.firstPlayed ? FmtDate(g.firstPlayed, "%d %b %Y, %H:%M") : "", "(not played yet)");
                DetailRow("Total seconds", Fmt("%lld", (long long)g.totalSeconds));
                ImGui::EndTable();
            }
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("  Notes  ", nullptr, tabFlag(0))) { TabMark();
            ImGui::Dummy(ImVec2(0, Sc(2)));
            ImGui::PushStyleColor(ImGuiCol_FrameBg, V4(S.panel));
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(Sc(14), Sc(12)));
            ImVec2 sz(-FLT_MIN, std::max(Sc(160), ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() - Sc(4)));
            if (ImGui::InputTextMultiline("##notes", &g.notes, sz, ImGuiInputTextFlags_AllowTabInput)) {
                g.notesDirty = true; g.notesEditTime = ImGui::GetTime();
            }
            bool editing = ImGui::IsItemActive();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::PushFont(F_Small);
            if (g.notes.empty() && !editing) ImGui::TextDisabled("Click above to write notes - routes, codes, where you left off, anything.");
            else ImGui::TextDisabled(g.notesDirty ? "Saving..." : "Saved automatically");
            ImGui::PopFont();
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
        g_selectTab = -1;
    }

    ImGui::EndChild();
}

// ----------------------------------------------------------------- modals
static void BeginModalCentered(float w) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));   // stays centred as it grows
    ImGui::SetNextWindowSize(ImVec2(w, 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(FLT_MAX, vp->Size.y * 0.94f)); // never taller than the window (scrolls instead)
}

static void DrawEditor() {
    if (g_openEditor) { ImGui::OpenPopup("###editor"); g_openEditor = false; }
    BeginModalCentered(Sc(620));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    std::string title = (g_editorIsNew ? "Add Game" : "Edit Game") + std::string("###editor");
    if (ImGui::BeginPopupModal(title.c_str(), nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        ImGui::PushItemWidth(-FLT_MIN);
        Game& d = g_draft;

        SectionLabel("NAME");
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::InputTextWithHint("##name", "Game name", &d.name);

        static std::string genresText, genresWas; static std::string genresFor;
        if (ImGui::IsWindowAppearing() || genresFor != d.id) {
            genresText.clear();
            for (auto& ge : d.genres) { if (!genresText.empty()) genresText += ", "; genresText += ge; }
            genresWas = genresText; genresFor = d.id;
        }
        ImGui::Dummy(ImVec2(0, Sc(4)));
        SectionLabel("GENRES (what kind of game)");
        {
            float bw = ImGui::CalcTextSize("Detect again").x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SetNextItemWidth(-bw - ImGui::GetStyle().ItemSpacing.x);
            if (ImGui::InputTextWithHint("##genres", "e.g. Horror, Souls-like, RPG  (found automatically)", &genresText)) {
                d.genres.clear();
                size_t a = 0;
                while (a <= genresText.size()) {
                    size_t b = genresText.find(',', a); if (b == std::string::npos) b = genresText.size();
                    std::string t = genresText.substr(a, b - a);
                    while (!t.empty() && isspace((unsigned char)t.front())) t.erase(t.begin());
                    while (!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
                    if (!t.empty()) { t[0] = (char)toupper((unsigned char)t[0]); if (std::find(d.genres.begin(), d.genres.end(), t) == d.genres.end()) d.genres.push_back(t); }
                    a = b + 1;
                }
                d.genresManual = genresText != genresWas || d.genresManual;
            }
            ImGui::SameLine();
            if (ImGui::Button("Detect again")) { d.genres.clear(); d.genresManual = false; d.genresChecked = 0; genresText.clear(); }
            HelpTip("Forget these and look the genres up again (game info / Steam)");
        }

        ImGui::Dummy(ImVec2(0, Sc(4)));
        SectionLabel("EXECUTABLE (.exe)");
        if (PathField("##exe", "C:\\Games\\MyGame\\Game.exe", &d.exe, false, nullptr)) d.iconTried = false;

        ImGui::Dummy(ImVec2(0, Sc(6)));
        SectionLabel("COVER & BANNER (your own pictures)");
        {
            auto pick = [&](std::string& field, const wchar_t* what) {
                std::string f = PickFileOpen(g_hwnd, kImageFilter, what);
                if (f.empty()) return;
                fs::path src(U2W(f));
                std::string ext = LowerU(W2U(src.extension().wstring()));
                if (ext != ".png" && ext != ".webp" && ext != ".bmp" && ext != ".jpeg") ext = ".jpg";
                std::string name = "custom-" + std::to_string(NowUnix()) + "-" + std::to_string(GetTickCount64() % 100000) + ext;
                std::error_code ec; fs::create_directories(ArtDir(), ec);
                if (CopyFileW(src.c_str(), (ArtDir() / U2W(name)).c_str(), FALSE)) field = name;
                else PushToast("Couldn't copy that picture", 2);
            };
            if (ImGui::Button(d.customCover.empty() ? "Choose cover..." : "Change cover...")) pick(d.customCover, L"Choose a cover picture (portrait works best)");
            HelpTip("Shown in the list, the cover wall and on the game page - wins over downloaded art");
            if (!d.customCover.empty()) { ImGui::SameLine(); if (ImGui::SmallButton("Remove##cv")) d.customCover.clear(); }
            ImGui::SameLine(0, Sc(18));
            if (ImGui::Button(d.customBanner.empty() ? "Choose banner..." : "Change banner...")) pick(d.customBanner, L"Choose a banner picture (wide works best)");
            HelpTip("The wide picture behind the top of the game page");
            if (!d.customBanner.empty()) { ImGui::SameLine(); if (ImGui::SmallButton("Remove##bn")) d.customBanner.clear(); }
            ImGui::BeginDisabled(S.sgdbKey.empty());
            if (ImGui::Button("Pick from SteamGridDB...")) { g_sgKind = 0; g_openSg = true; }
            ImGui::EndDisabled();
            HelpTip(S.sgdbKey.empty() ? "Needs a free SteamGridDB API key - Settings > Game info" : "Browse community covers and banners for this game and pick one");
            DrawSgPicker(d);
        }

        ImGui::Dummy(ImVec2(0, Sc(6)));
        SectionLabel("STEAM (achievements)");
        {
            int id = d.steamAppId;
            ImGui::SetNextItemWidth(Sc(160));
            if (ImGui::InputInt("Steam App ID", &id, 0, 0)) { d.steamAppId = std::max(0, id); d.steamAppIdManual = d.steamAppId != 0; }
            HelpTip("Found automatically for games installed through Steam. Otherwise: the number in the game's Steam store address (store.steampowered.com/app/<number>). 0 = automatic.");
            if (d.steamAppIdManual) { ImGui::SameLine(); if (ImGui::SmallButton("Automatic")) { d.steamAppId = 0; d.steamAppIdManual = false; } }
        }

        ImGui::Dummy(ImVec2(0, Sc(6)));
        SectionLabel("OPTIONAL");
        // a new game: look for its saves straight away (fills the folder in if it's still empty)
        static std::string searchedFor, filledFor;
        if (ImGui::IsWindowAppearing()) { searchedFor.clear(); filledFor.clear(); }
        if (g_editorIsNew && !d.exe.empty() && searchedFor != d.id + d.exe) {
            std::error_code fec;
            if (fs::is_regular_file(ExpandEnv(U2W(d.exe)), fec)) { searchedFor = d.id + d.exe; if (d.saveDir.empty()) StartSaveSearch(d); }
        }
        const SaveSearch* ss = nullptr;
        { auto it = g_saveSearch.find(d.id); if (it != g_saveSearch.end()) ss = &it->second; }
        if (ss && ss->state == 2 && !ss->found.empty() && d.saveDir.empty() && filledFor != d.id) {
            d.saveDir = PortablePath(ss->found[0].path); d.hasSaves = true; filledFor = d.id;
        }
        ImGui::Checkbox("This game has save files I want to manage", &d.hasSaves);
        HelpTip("Adds a Save Folder button and one-click backups (\"Save File Of - <name>.zip\")");
        if (d.hasSaves) {
            ImGui::Indent(Sc(28));
            std::string startDir = d.saveDir.empty() ? W2U(fs::path(ExpandEnv(U2W(d.exe))).parent_path().wstring()) : d.saveDir;
            float bw = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SetNextItemWidth(-bw - ImGui::GetStyle().ItemSpacing.x);
            ImGui::InputTextWithHint("##save", "Save folder, e.g. %APPDATA%\\MyGame\\Saves", &d.saveDir);
            ImGui::SameLine();
            if (ImGui::Button("Browse...##sv")) {
                std::string r = PickFolder(g_hwnd, startDir, L"Choose the folder where this game keeps its saves");
                if (!r.empty()) d.saveDir = r;
            }
            ImGui::PushFont(F_Small);
            if (ss && ss->state == 1) ImGui::TextColored(V4(S.accent), "Looking for this game's saves...");
            else if (ss && ss->state == 2 && !ss->found.empty()) {
                bool isFirst = LowerW(ExpandEnv(U2W(d.saveDir))) == LowerW(ss->found[0].path);
                ImGui::TextDisabled("%s %s", isFirst ? "Found by ANTI OCD:" : "ANTI OCD found:", ss->found[0].why.c_str());
                if (!ss->note.empty()) { ImGui::SameLine(); HelpTip(ss->note.c_str()); }
                if (ss->found.size() > 1) {
                    ImGui::TextDisabled("Other places it could be:");
                    for (size_t i = 0; i < ss->found.size() && i < 5; i++) {
                        if (LowerW(ExpandEnv(U2W(d.saveDir))) == LowerW(ss->found[i].path)) continue;
                        ImGui::PushID((int)i);
                        if (ImGui::SmallButton(W2U(ss->found[i].path).c_str())) d.saveDir = PortablePath(ss->found[i].path);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ss->found[i].why.c_str());
                        ImGui::PopID();
                    }
                }
            } else if (ss && ss->state == 2) {
                ImGui::TextDisabled("Couldn't find its saves (%s). Browse for them - or just play: ANTI OCD then suggests the folder the game saved to.",
                                    ss->note.empty() ? "nothing matched" : ss->note.c_str());
            }
            if (!ss || ss->state != 1) {
                if (ImGui::SmallButton("Find it for me")) StartSaveSearch(d);
                HelpTip("Looks the game up in PCGamingWiki's list of save locations (via Ludusavi), checks Steam-emulator folders, and folders named like the game");
            }
            ImGui::TextDisabled("You can use %%APPDATA%%, %%LOCALAPPDATA%%, %%USERPROFILE%% etc. Can be set later too.");
            ImGui::PopFont();
            static std::string regFilledFor; if (ImGui::IsWindowAppearing()) regFilledFor.clear();
            if (ss && ss->state == 2 && !ss->reg.empty() && d.saveReg.empty() && regFilledFor != d.id) { d.saveReg = ss->reg; regFilledFor = d.id; }
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##savereg", "Registry key, only for games that save there (found automatically)", &d.saveReg);
            HelpTip("Some games keep their saves in the Windows registry. That key is exported into every backup and put back on restore.");
            bool autoBk = !d.noAutoBackup;
            if (ImGui::Checkbox("Back up automatically after playing, and check for newer backups before playing", &autoBk)) d.noAutoBackup = !autoBk;
            HelpTip("Settings > Backups has the switches for all games");
            ImGui::Unindent(Sc(28));
        }

        ImGui::Dummy(ImVec2(0, Sc(2)));
        if (ImGui::Checkbox("Keep a recordings folder for this game", &d.hasRecordings)) {
            if (d.hasRecordings && d.recordingsDir.empty()) d.recordingsDir = DefaultRecordingsDir(d.name.empty() ? std::string("Game") : d.name);
        }
        HelpTip("A folder for your videos / screenshots of this game, with a Recordings button and tab");
        if (ImGui::Checkbox("Record automatically", &d.autoRecord) && d.autoRecord) {
            d.hasRecordings = true;
            if (d.recordingsDir.empty()) d.recordingsDir = DefaultRecordingsDir(d.name.empty() ? std::string("Game") : d.name);
        }
        HelpTip("Recording starts when the game starts and stops when it closes (with OBS or the built-in recorder - Settings > Recording); videos go to this game's recordings folder");
        if (d.autoRecord && !S.obsEnabled) {
            ImGui::PushFont(F_Small);
            ImGui::Indent(Sc(28));
            ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.2f, 1), "Turn on \"Record games automatically\" in Settings > Recording first.");
            ImGui::Unindent(Sc(28));
            ImGui::PopFont();
        }
        ImGui::BeginDisabled(d.autoRecord && S.obsEnabled);
        ImGui::Checkbox("Remind me to start recording before this game launches", &d.remindRecord);
        ImGui::EndDisabled();
        HelpTip("Shows a \"Ready to record?\" prompt when you press Play (turn reminders off for all games in Settings > Behavior)");
        if (d.hasRecordings) {
            ImGui::Indent(Sc(28));
            float bw = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2;
            ImGui::SetNextItemWidth(-bw - ImGui::GetStyle().ItemSpacing.x);
            ImGui::InputTextWithHint("##recdir", "Recordings folder", &d.recordingsDir);
            ImGui::SameLine();
            if (ImGui::Button("Browse...##rec")) {
                std::string r = PickFolder(g_hwnd, d.recordingsDir.empty() ? DefaultRecordingsDir(d.name) : d.recordingsDir,
                                           L"Choose the folder for your recordings of this game");
                if (!r.empty()) d.recordingsDir = r;
            }
            ImGui::PushFont(F_Small);
            ImGui::TextDisabled("Created automatically if it doesn't exist. Point OBS / ShadowPlay / Game Bar here.");
            ImGui::PopFont();
            ImGui::Unindent(Sc(28));
        }

        ImGui::Dummy(ImVec2(0, Sc(4)));
        if (ImGui::CollapsingHeader("While it runs: screen, HDR, scripts")) DrawGameRunOptions(d);
        if (ImGui::CollapsingHeader("Advanced")) {
            SectionLabel("LAUNCH ARGUMENTS (optional)");
            ImGui::InputTextWithHint("##args", "e.g. -windowed", &d.args);
            SectionLabel("PROCESS TO TRACK (optional)");
            ImGui::InputTextWithHint("##track", "e.g. Game-Win64-Shipping.exe", &d.trackProc);
            ImGui::PushFont(F_Small);
            ImGui::TextDisabled("Use this if the .exe you launch starts a different program that is the actual game.");
            ImGui::PopFont();
            if (!g_editorIsNew) {
                SectionLabel("PLAYTIME CORRECTION");
                int hrs = (int)(d.totalSeconds / 3600), mins = (int)((d.totalSeconds % 3600) / 60);
                ImGui::PushItemWidth(Sc(120));
                bool ch = ImGui::InputInt("hours##h", &hrs, 1, 10);
                ImGui::SameLine();
                ch |= ImGui::InputInt("minutes##m", &mins, 1, 10);
                ImGui::PopItemWidth();
                if (ch) d.totalSeconds = std::max(0, hrs) * 3600LL + std::clamp(mins, 0, 59) * 60LL + (d.totalSeconds % 60);

                SectionLabel("FIRST PLAYED");
                static std::string fpText; static std::string fpFor;
                if (fpFor != d.id || ImGui::IsWindowAppearing()) { fpFor = d.id; fpText = d.firstPlayed ? FmtDate(d.firstPlayed, "%Y-%m-%d") : ""; }
                ImGui::SetNextItemWidth(Sc(160));
                if (ImGui::InputTextWithHint("##firstplayed", "YYYY-MM-DD", &fpText)) {
                    int y = 0, mo = 0, da = 0;
                    if (fpText.empty()) d.firstPlayed = -1;   // -1 = recompute from sessions on save
                    else if (sscanf(fpText.c_str(), "%d-%d-%d", &y, &mo, &da) == 3 && y >= 1980 && mo >= 1 && mo <= 12 && da >= 1 && da <= 31) {
                        std::tm tm{}; tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = da; tm.tm_hour = 12; tm.tm_isdst = -1;
                        int64_t t = (int64_t)mktime(&tm);
                        if (t > 0 && t <= NowUnix() + 86400) d.firstPlayed = t;
                    }
                }
                ImGui::SameLine();
                ImGui::PushFont(F_Small);
                ImGui::TextDisabled("For games you played before ANTI OCD. Empty = first tracked session.");
                ImGui::PopFont();
            }
        }
        ImGui::PopItemWidth();

        ImGui::Dummy(ImVec2(0, Sc(10)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, Sc(4)));

        bool valid = !d.name.empty() && !d.exe.empty();
        if (!g_editorIsNew) {
            if (DangerButton("Remove")) { g_removeId = d.id; g_openRemove = true; ImGui::CloseCurrentPopup(); }
            ImGui::SameLine();
        }
        float bw = Sc(110);
        ImGui::SetCursorPosX(ContentRightLocal() - bw * 2 - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        ImGui::BeginDisabled(!valid);
        if (AccentButton(g_editorIsNew ? "Add" : "Save", ImVec2(bw, 0)) || (valid && ImGui::IsKeyPressed(ImGuiKey_Enter) && !ImGui::GetIO().WantTextInput)) {
            if (d.hasRecordings && !d.recordingsDir.empty()) {
                std::error_code ec; fs::create_directories(fs::path(ExpandEnv(U2W(d.recordingsDir))), ec);
            }
            std::string offerFor;            // a save folder was set: maybe a backup of it is waiting
            if (g_editorIsNew) {
                d.iconTried = false; d.icon = nullptr;
                G.push_back(d);
                g_selectedId = d.id;
                PushToast("Added " + d.name, 1);
                if (d.hasSaves) offerFor = d.id;
            } else if (Game* g = FindGame(d.id)) {
                bool exeChanged = g->exe != d.exe;
                if (d.hasSaves && (g->saveDir != d.saveDir || g->saveReg != d.saveReg)) offerFor = d.id;
                g->name = d.name; g->exe = d.exe; g->saveDir = d.saveDir; g->args = d.args;
                g->hasSaves = d.hasSaves; g->hasRecordings = d.hasRecordings; g->recordingsDir = d.recordingsDir;
                g->remindRecord = d.remindRecord;
                g->autoRecord = d.autoRecord;
                g->noAutoBackup = d.noAutoBackup;
                g->saveReg = d.saveReg;
                g->scriptBefore = d.scriptBefore; g->scriptAfter = d.scriptAfter; g->scriptWait = d.scriptWait;
                g->hdrMode = d.hdrMode; g->resW = d.resW; g->resH = d.resH; g->resHz = d.resHz;
                g_recScanTime = -100;
                g->trackProc = d.trackProc; g->totalSeconds = d.totalSeconds;
                if (d.firstPlayed == -1) {
                    g->firstPlayed = 0;
                    for (auto& x : g->sessions)
                        if (x.start > 0 && (!g->firstPlayed || x.start < g->firstPlayed)) g->firstPlayed = x.start;
                } else g->firstPlayed = d.firstPlayed;
                if (exeChanged) ReleaseIcon(*g);
                if (g->customCover != d.customCover || g->customBanner != d.customBanner) {
                    if (!g->customCover.empty() && g->customCover != d.customCover) DeleteFileW((ArtDir() / U2W(g->customCover)).c_str());
                    if (!g->customBanner.empty() && g->customBanner != d.customBanner) DeleteFileW((ArtDir() / U2W(g->customBanner)).c_str());
                    g->customCover = d.customCover; g->customBanner = d.customBanner;
                    ReleaseArt(*g); g->hasCoverAccent = false;
                }
                g->genres = d.genres; g->genresManual = d.genresManual; g->genresChecked = d.genresChecked;
                g->steamAppId = d.steamAppId; g->steamAppIdManual = d.steamAppIdManual; g->goals = d.goals;
            }
            SaveLibrary();
            g_nextPoll = 0;
            ImGui::CloseCurrentPopup();
            if (!offerFor.empty()) g_offerRestoreId = offerFor;     // asked once the editor has closed
        }
        ImGui::EndDisabled();
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleVar();
    }
}

static void DrawRemoveConfirm() {
    if (g_openRemove) { ImGui::OpenPopup("Remove game?"); g_openRemove = false; }
    BeginModalCentered(Sc(440));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (ImGui::BeginPopupModal("Remove game?", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        Game* g = FindGame(g_removeId);
        if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
        ImGui::PushTextWrapPos(Sc(400));
        ImGui::Text("Remove \"%s\" from your library?", g->name.c_str());
        ImGui::TextDisabled("It moves to Settings > Removed games, where you can restore it any time with all its playtime, "
                            "sessions and notes. Adding the same .exe again (even from another folder) also offers to restore it. "
                            "The game files and saves on disk are NOT touched.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, Sc(8)));
        float bw = Sc(110);
        ImGui::SetCursorPosX(ContentRightLocal() - bw * 2 - ImGui::GetStyle().ItemSpacing.x);
        if (ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (DangerButton("Remove", ImVec2(bw, 0))) {
            std::string name = g->name;
            if (g->running) EndSession(*g);
            ReleaseIcon(*g);
            Game binned = *g;
            binned.icon = nullptr; binned.iconTried = false; binned.running = false;
            binned.coverTex = binned.bannerTex = nullptr; binned.artTried = false; binned.metaQueued = false;
            binned.removedAt = NowUnix();
            R.insert(R.begin(), std::move(binned));
            G.erase(std::remove_if(G.begin(), G.end(), [&](const Game& x) { return x.id == g_removeId; }), G.end());
            if (g_selectedId == g_removeId) g_selectedId.clear();
            SaveLibrary();
            PushToast("Removed " + name + " - restore it from Settings > Removed games", 0);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleVar();
    }
}

static void DrawRestorePrompt() {
    if (g_openRestore) { ImGui::OpenPopup("Restore playtime?"); g_openRestore = false; }
    BeginModalCentered(Sc(560));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    if (ImGui::BeginPopupModal("Restore playtime?", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        ImGui::PushTextWrapPos(Sc(516));
        ImGui::TextWrapped("This .exe looks like a game you had before:");
        ImGui::TextDisabled("%s", g_restoreExe.c_str());
        ImGui::Dummy(ImVec2(0, Sc(4)));
        ImGui::TextWrapped("Pick it to keep its playtime, sessions and notes (it will use the new path):");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0, Sc(4)));

        bool done = false;
        for (size_t i = 0; i < g_restoreCands.size() && !done; i++) {
            const RestoreCand& c = g_restoreCands[i];
            Game* g = c.fromBin ? FindRemoved(c.id) : FindGame(c.id);
            if (!g) continue;
            ImGui::PushID((int)i);
            std::string label = g->name + "   -   " + FmtDuration(g->totalSeconds) + " played";
            std::string sub = c.fromBin ? ("removed " + FmtAgo(g->removedAt))
                            : g->archivedAt ? ("archived " + FmtDate(g->archivedAt) + ", exe not found")
                                            : std::string("in your library, exe not found");
            float w = ImGui::GetContentRegionAvail().x;
            ImVec2 p = ImGui::GetCursorScreenPos();
            float rowH = Sc(50);
            if (ImGui::Selectable("##cand", false, 0, ImVec2(w, rowH))) {
                RestoreGame(c.fromBin, c.id, g_restoreExe);
                done = true;
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Old path: %s", g->exe.c_str());
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRect(p, ImVec2(p.x + w, p.y + rowH), U32(Mix(V4(S.panel), V4(S.accent), 0.55f)), S.rounding * 0.8f, 0, Sc(1.5f));
            const char* act = "Restore  >";
            ImVec2 asz = F_Bold->CalcTextSizeA(F_Bold->FontSize, FLT_MAX, 0, act);
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + w - asz.x - Sc(14), p.y + (rowH - asz.y) * 0.5f), U32(V4(S.accent)), act);
            dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + Sc(10), p.y + Sc(7)), U32(V4(S.text)), label.c_str());
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(10), p.y + Sc(9) + F_Bold->FontSize), U32(V4(S.dim)), sub.c_str());
            ImGui::PopID();
        }

        ImGui::Dummy(ImVec2(0, Sc(8)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        if (!done) {
            if (ImGui::Button("Add as a new game")) {
                AddNewGame(g_restoreExe, g_restoreEditor, g_restoreNameHint);
                done = true;
            }
            ImGui::SameLine();
            float bw = Sc(110);
            ImGui::SetCursorPosX(ContentRightLocal() - bw);
            if (ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) done = true;
        }
        if (done) { g_restoreCands.clear(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleVar();
    }
}

static void DrawRemovedTab() {
    static std::string confirmDelete;
    static bool confirmEmpty = false;
    ImGui::Dummy(ImVec2(0, Sc(4)));
    if (R.empty()) {
        ImGui::PushTextWrapPos(Sc(580));
        ImGui::TextDisabled("Nothing here. When you remove a game it lands here, so you can bring it back later "
                            "with all of its playtime, sessions and notes.");
        ImGui::PopTextWrapPos();
        return;
    }
    ImGui::PushTextWrapPos(Sc(580));
    ImGui::TextDisabled("Restore puts a game back in your library with everything it had. Tip: adding the same .exe again "
                        "(even from a different folder) also offers to restore it.");
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(4)));

    std::string restoreId, deleteId;
    float listH = std::min(Sc(300), (float)R.size() * Sc(48) + Sc(40));
    ImGuiTableFlags tf = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_ScrollY | ImGuiTableFlags_PadOuterX;
    if (ImGui::BeginTable("##removed", 4, tf, ImVec2(Sc(590), listH))) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Game", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Playtime", ImGuiTableColumnFlags_WidthFixed, Sc(80));
        ImGui::TableSetupColumn("Removed", ImGuiTableColumnFlags_WidthFixed, Sc(110));
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, Sc(170));
        ImGui::TableHeadersRow();
        for (auto& g : R) {
            ImGui::PushID(g.id.c_str());
            ImGui::TableNextRow(0, Sc(36));
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(g.name.c_str());
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", g.exe.c_str());
            ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(FmtDuration(g.totalSeconds).c_str());
            ImGui::TableNextColumn(); ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("%s", FmtAgo(g.removedAt).c_str());
            ImGui::TableNextColumn();
            if (AccentButton("Restore")) restoreId = g.id;
            ImGui::SameLine();
            if (confirmDelete == g.id) {
                if (DangerButton("Sure? Delete")) deleteId = g.id;
            } else if (ImGui::Button("Delete")) confirmDelete = g.id;
            ImGui::PopID();
        }
        ImGui::EndTable();
    }

    if (!restoreId.empty()) {
        Game* g = FindRemoved(restoreId);
        if (g) RestoreGame(true, restoreId, g->exe);
        confirmDelete.clear();
    }
    if (!deleteId.empty()) {
        std::string name;
        auto it = std::find_if(R.begin(), R.end(), [&](const Game& x) { return x.id == deleteId; });
        if (it != R.end()) { name = it->name; R.erase(it); }
        SaveLibrary();
        PushToast("Deleted " + name + " for good", 0);
        confirmDelete.clear();
    }

    ImGui::Dummy(ImVec2(0, Sc(4)));
    if (!confirmEmpty) {
        if (ImGui::Button("Delete all permanently...")) confirmEmpty = true;
    } else {
        ImGui::TextDisabled("This deletes the playtime of all %d removed game%s forever.", (int)R.size(), R.size() == 1 ? "" : "s");
        if (DangerButton("Yes, delete all")) { R.clear(); SaveLibrary(); PushToast("Removed games emptied", 0); confirmEmpty = false; }
        ImGui::SameLine();
        if (ImGui::Button("Cancel##empty")) confirmEmpty = false;
    }
}

static void DrawRecordReminder() {
    static bool skipThis = false, skipAll = false;
    if (g_openReminder) { ImGui::OpenPopup("Ready to record?"); g_openReminder = false; skipThis = skipAll = false; }
    BeginModalCentered(Sc(520));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(24), Sc(22)));
    if (ImGui::BeginPopupModal("Ready to record?", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::PopStyleVar();
        Game* g = FindGame(g_reminderId);
        if (!g) { ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }

        // red "REC" dot + title
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float r = Sc(9);
        dl->AddCircleFilled(ImVec2(p.x + r, p.y + F_Title->FontSize * 0.5f + Sc(2)), r, IM_COL32(230, 57, 70, 255));
        ImGui::Dummy(ImVec2(r * 2, 0)); ImGui::SameLine(0, Sc(12));
        ImGui::PushFont(F_Title);
        ImGui::TextUnformatted("Start recording?");
        ImGui::PopFont();
        ImGui::PushTextWrapPos(Sc(472));
        ImGui::Text("You're about to launch %s.", g->name.c_str());
        ImGui::TextDisabled("Start your recorder now, before the game opens - e.g. OBS (your record hotkey), "
                            "NVIDIA ShadowPlay (Alt+F9), AMD (Ctrl+Shift+E) or Xbox Game Bar (Win+Alt+R).");
        ImGui::PopTextWrapPos();

        if (g->hasRecordings && !g->recordingsDir.empty()) {
            ImGui::Dummy(ImVec2(0, Sc(4)));
            ImGui::PushFont(F_Small);
            ImGui::TextDisabled("Save your clips to:");
            ImGui::TextWrapped("%s", g->recordingsDir.c_str());
            ImGui::PopFont();
            if (ImGui::Button("Open recordings folder")) OpenRecordings(*g);
            ImGui::SameLine();
            if (ImGui::Button("Copy path")) { ImGui::SetClipboardText(g->recordingsDir.c_str()); PushToast("Recordings path copied", 0); }
        }

        ImGui::Dummy(ImVec2(0, Sc(6)));
        ImGui::Checkbox("Don't remind me for this game", &skipThis);
        ImGui::Checkbox("Turn off record reminders for all games", &skipAll);

        ImGui::Dummy(ImVec2(0, Sc(6)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, Sc(4)));
        float bw = Sc(130);
        ImGui::SetCursorPosX(ContentRightLocal() - bw * 2 - ImGui::GetStyle().ItemSpacing.x);
        bool cancel = ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape);
        ImGui::SameLine();
        bool launch = AccentButton("Launch game", ImVec2(bw, 0)) ||
                      ((ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)) && !ImGui::GetIO().WantTextInput);
        if (launch || cancel) {
            if (skipThis) g->remindRecord = false;
            if (skipAll) S.recordReminder = false;
            if (skipThis) SaveLibrary();
            if (skipAll) SaveSettings();
            if (skipThis || skipAll) PushToast("Record reminder turned off - turn it back on in Edit or Settings > Behavior", 0);
            ImGui::CloseCurrentPopup();
            if (launch) LaunchGame(*g);
        }
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleVar();
    }
}

static void ColorRow(const char* label, float* col) {
    if (ImGui::ColorEdit3(label, col, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel)) { S.theme = -1; g_styleDirty = true; }
}

// "Number my existing videos": every game's videos (local + Google Drive), oldest first -> Part 1, 2, 3...
static void RenumberAllRecordings() { StartResort(""); }

// ------------------------------------------------ backing up ANTI OCD's own data
// One .zip with library.json (every game, playtime, sessions, notes, ratings, archive, removed bin)
// and settings.json. To Google Drive (by hand, and automatically once a day), or anywhere you like.
static const wchar_t* kDataBackupFolder = L"ANTI OCD data backups";

static bool MakeDataBackup(const fs::path& dst, std::string& err) {
    SaveLibrary(); SaveSettings();                 // what's on disk = what you see right now
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    fs::path tmp = dst; tmp += L".part";
    mz_zip_archive zip{};
    std::string tmpU8 = W2U(tmp.wstring());
    if (!mz_zip_writer_init_file(&zip, tmpU8.c_str(), 0)) { err = "can't write " + W2U(dst.parent_path().wstring()); return false; }
    bool ok = true; int files = 0;
    for (const wchar_t* n : {L"library.json", L"settings.json"}) {
        std::string data;
        if (!ReadFileAll(DataDir() / n, data)) continue;
        if (mz_zip_writer_add_mem(&zip, W2U(n).c_str(), data.data(), data.size(), MZ_BEST_COMPRESSION)) files++; else ok = false;
    }
    std::string info = "ANTI OCD backup made " + FmtDate(NowUnix(), "%Y-%m-%d %H:%M") + "\r\n"
                       "Restore it in ANTI OCD: Settings > Data > Restore from backup.\r\n";
    mz_zip_writer_add_mem(&zip, "README.txt", info.data(), info.size(), MZ_BEST_COMPRESSION);
    ok = ok && files > 0 && mz_zip_writer_finalize_archive(&zip);
    mz_zip_writer_end(&zip);
    if (ok) ok = MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED) != 0;
    if (!ok) { DeleteFileW(tmp.c_str()); if (err.empty()) err = "couldn't write the backup file"; }
    return ok;
}

static fs::path DriveBackupDir() {
    if (!S.dataBackupDir.empty()) {                  // a folder you picked (made if it's missing)
        fs::path p(ExpandEnv(U2W(S.dataBackupDir)));
        std::error_code ec; fs::create_directories(p, ec);
        return fs::is_directory(p, ec) ? p : fs::path();
    }
    std::wstring base = CloudBase();
    return base.empty() ? fs::path() : fs::path(base) / kDataBackupFolder;
}

static void BackupDataToDrive(bool automatic) {
    fs::path dir = DriveBackupDir();
    if (dir.empty()) { if (!automatic) PushToast(S.dataBackupDir.empty() ? "Google Drive folder not found - is Google Drive for desktop running? (or pick a backup folder)"
                                                                           : "The backup folder isn't reachable: " + S.dataBackupDir, 2); return; }
    fs::path dst = dir / U2W(automatic ? "ANTI OCD auto backup - " + FmtDate(NowUnix(), "%Y-%m-%d") + ".zip"
                                       : "ANTI OCD backup - " + FmtDate(NowUnix(), "%Y-%m-%d %H-%M") + ".zip");
    std::string err;
    if (!MakeDataBackup(dst, err)) { PushToast("Backup to Google Drive failed: " + err, 2); return; }
    if (automatic) {
        S.lastDataBackup = FmtDate(NowUnix(), "%Y-%m-%d"); SaveSettings();
        // keep the newest 30 daily backups
        std::vector<fs::path> autos; std::error_code ec;
        for (auto& e : fs::directory_iterator(dir, ec))
            if (e.is_regular_file(ec) && e.path().filename().wstring().rfind(L"ANTI OCD auto backup - ", 0) == 0) autos.push_back(e.path());
        std::sort(autos.begin(), autos.end());     // names are dated, so this is oldest first
        for (size_t i = 0; i + 30 < autos.size(); i++) DeleteFileW(autos[i].c_str());
    } else PushToast("Backed up to Google Drive: " + W2U(dst.filename().wstring()), 1);
}

// Once a day, as soon as Google Drive is there
static void TickDataAutoBackup() {
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 60000;
    if (!S.dataAutoBackup || S.lastDataBackup == FmtDate(NowUnix(), "%Y-%m-%d") || DriveBackupDir().empty()) return;
    // a fresh install (or one still in the first-start guide) has nothing to back up - and today's backup may be
    // exactly what someone reinstalling wants to restore, so it must not be replaced by an empty one
    if (!S.setupDone || (G.empty() && R.empty())) return;
    BackupDataToDrive(true);
}

static void SaveDataBackupAs() {
    std::wstring name = U2W("ANTI OCD backup - " + FmtDate(NowUnix(), "%Y-%m-%d %H-%M") + ".zip");
    wchar_t file[MAX_PATH * 4] = L"";
    wcsncpy_s(file, name.c_str(), _TRUNCATE);
    std::wstring startDir;
    PWSTR dl = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Downloads, 0, nullptr, &dl))) { startDir = dl; CoTaskMemFree(dl); }
    OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"ANTI OCD backup (*.zip)\0*.zip\0";
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrInitialDir = startDir.empty() ? nullptr : startDir.c_str();
    ofn.lpstrDefExt = L"zip";
    ofn.lpstrTitle = L"Save ANTI OCD backup";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetSaveFileNameW(&ofn)) return;
    std::string err;
    if (MakeDataBackup(fs::path(file), err)) PushToast("Backup saved: " + W2U(fs::path(file).filename().wstring()), 1);
    else PushToast("Backup failed: " + err, 2);
}

// ---- restore: read a backup, show what's in it, then swap it in when ANTI OCD restarts
struct PendingRestore { bool armed = false; std::string library, settings, from; int games = 0; int64_t seconds = 0; std::wstring artDir; };
static PendingRestore g_restore;          // chosen backup (shown in the confirm box)
static bool           g_restoreNow = false;   // confirmed: write it during shutdown, then restart

static bool ReadDataBackup(const fs::path& zipPath, PendingRestore& pr, std::string& err) {
    mz_zip_archive zip{};
    std::string zp = W2U(zipPath.wstring());
    if (!mz_zip_reader_init_file(&zip, zp.c_str(), 0)) { err = "that isn't a readable .zip"; return false; }
    auto grab = [&](const char* n, std::string& out) {
        size_t sz = 0;
        void* p = mz_zip_reader_extract_file_to_heap(&zip, n, &sz, 0);
        if (!p) return false;
        out.assign((const char*)p, sz); mz_free(p); return true;
    };
    bool haveLib = grab("library.json", pr.library);
    grab("settings.json", pr.settings);
    mz_zip_reader_end(&zip);
    if (!haveLib) { err = "it has no library.json - not an ANTI OCD backup"; return false; }
    try {
        auto j = nlohmann::json::parse(pr.library);
        if (!j.contains("games") || !j["games"].is_array()) { err = "its library.json is damaged"; return false; }
        pr.games = (int)j["games"].size();
        pr.seconds = 0;
        for (auto& g : j["games"]) pr.seconds += g.value("totalSeconds", (int64_t)0);
        if (!pr.settings.empty()) { auto chk = nlohmann::json::parse(pr.settings); (void)chk; }
    } catch (...) { err = "its data is damaged"; return false; }
    pr.from = W2U(zipPath.filename().wstring());
    pr.armed = true;
    return true;
}

static void PickRestoreBackup() {
    for (auto& g : G) if (g.running) { PushToast("Close " + g.name + " first - restoring restarts ANTI OCD", 2); return; }
    wchar_t file[MAX_PATH * 4] = L"";
    std::wstring startDir = DriveBackupDir().wstring();
    OPENFILENAMEW ofn{}; ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_hwnd;
    ofn.lpstrFilter = L"ANTI OCD backup (*.zip)\0*.zip\0";
    ofn.lpstrFile = file; ofn.nMaxFile = MAX_PATH * 4;
    ofn.lpstrInitialDir = startDir.empty() ? nullptr : startDir.c_str();
    ofn.lpstrTitle = L"Choose an ANTI OCD backup to restore";
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    if (!GetOpenFileNameW(&ofn)) return;
    PendingRestore pr; std::string err;
    if (!ReadDataBackup(fs::path(file), pr, err)) { PushToast("Can't restore " + W2U(fs::path(file).filename().wstring()) + ": " + err, 2); return; }
    g_restore = pr;
}

// Called at the very end of shutdown - after ANTI OCD's own final save, so nothing overwrites the backup.
static void ApplyPendingRestore() {
    if (!g_restoreNow || !g_restore.armed) return;
    std::string err;
    MakeDataBackup(DataDir() / L"Before restore" / U2W("ANTI OCD data before restore - " + FmtDate(NowUnix(), "%Y-%m-%d %H-%M-%S") + ".zip"), err);
    WriteFileAtomic(DataDir() / L"library.json", g_restore.library);
    if (!g_restore.settings.empty()) WriteFileAtomic(DataDir() / L"settings.json", g_restore.settings);
    if (!g_restore.artDir.empty()) {         // an old data folder: its cover art and icons too
        std::error_code ec;
        fs::copy(g_restore.artDir, DataDir() / L"art", fs::copy_options::recursive | fs::copy_options::skip_existing, ec);
    }
}

static void RestartSelf() {
    wchar_t exe[MAX_PATH * 4];
    if (!GetModuleFileNameW(nullptr, exe, MAX_PATH * 4)) return;
    std::wstring cmd = L"\"" + std::wstring(exe) + L"\"";
    STARTUPINFOW si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) { CloseHandle(pi.hThread); CloseHandle(pi.hProcess); }
}

#include "setup.inc"

// ---- Settings: a list of pages on the left (with a search), the page on the right
enum { PG_GENERAL, PG_LOOKS, PG_LAYOUT, PG_ACH, PG_REC, PG_DRIVE, PG_INFO, PG_BACKUP, PG_REMOVED, PG_COUNT };
static int g_setPage = PG_GENERAL;
static char g_setSearch[96] = "";
struct SetIndexEntry { int page; const char* section; const char* label; const char* words; };
#include "settings_index.inc"      // made from this file by tools/gen_settings_index.py (build.sh runs it)
static std::string SettingsPageName(int p) {
    static const char* n[PG_COUNT] = {"General", "Looks & colours", "Layout", "Achievements & emulators", "Recording", "Google Drive",
                                      "Game info", "Backups & data", "Removed games"};
    std::string s = p >= 0 && p < PG_COUNT ? n[p] : "";
    if (p == PG_REMOVED && !R.empty()) s += " (" + std::to_string(R.size()) + ")";
    return s;
}
static bool SetPage(int p) { return g_setPage == p; }
static void EndPage() { ImGui::Dummy(ImVec2(0, Sc(10))); }
// The long grey explanations: shown under the setting, or (default) only when you point at the setting above
static void Explain(const char* t) {
    if (S.setExplain) { ImGui::TextDisabled("%s", t); return; }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
        ImGui::BeginTooltip(); ImGui::PushTextWrapPos(Sc(440)); ImGui::TextUnformatted(t); ImGui::PopTextWrapPos(); ImGui::EndTooltip();
    }
}
static bool DrawSettingsNav() {
    bool changed = false;
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    ImGui::InputTextWithHint("##setsearch", "Search settings...", g_setSearch, sizeof(g_setSearch));
    ImGui::Dummy(ImVec2(0, Sc(4)));
    std::string q = LowerU(g_setSearch);
    while (!q.empty() && q.back() == ' ') q.pop_back();
    while (!q.empty() && q[0] == ' ') q.erase(0, 1);
    if (!q.empty()) {
        int shown = 0;
        std::set<std::string> seen;
        for (auto& e : kSetIndex) {
            std::string hay = LowerU(std::string(e.label) + " " + e.section + " " + SettingsPageName(e.page) + " " + e.words);
            bool all = true;                              // every word has to be in there
            for (size_t i = 0; i < q.size();) {
                size_t sp = q.find(' ', i); if (sp == std::string::npos) sp = q.size();
                if (sp > i && hay.find(q.substr(i, sp - i)) == std::string::npos) { all = false; break; }
                i = sp + 1;
            }
            if (!all || !seen.insert(std::to_string(e.page) + e.section + e.label).second) continue;
            if (++shown > 80) break;
            ImGui::PushID(shown);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            float w = ImGui::GetContentRegionAvail().x;
            ImGui::PushTextWrapPos(p0.x + w - Sc(4) - ImGui::GetWindowPos().x);
            float h1 = ImGui::CalcTextSize(e.label, nullptr, false, w - Sc(8)).y;
            ImGui::PopTextWrapPos();
            float h = h1 + F_Small->FontSize + Sc(10);
            if (ImGui::Selectable("##hit", false, 0, ImVec2(w, h))) {
                g_setPage = e.page; g_setJump = e.section; g_setSearch[0] = 0;
            }
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddText(nullptr, 0, ImVec2(p0.x + Sc(4), p0.y + Sc(3)), U32(V4(S.text)), e.label, nullptr, w - Sc(8));
            std::string where = SettingsPageName(e.page);
            if (e.section[0] && LowerU(e.section) != LowerU(where)) where += "  >  " + Titled(e.section);
            dl->AddText(F_Small, F_Small->FontSize, ImVec2(p0.x + Sc(4), p0.y + Sc(5) + h1), U32(V4(S.dim)), where.c_str());
            ImGui::PopID();
        }
        if (!shown) ImGui::TextDisabled("Nothing found");
        return changed;
    }
    for (int p = 0; p < PG_COUNT; p++) {
        ImGui::PushID(p);
        bool on = g_setPage == p;
        float h = ImGui::GetFontSize() + Sc(14);
        ImVec2 p0 = ImGui::GetCursorScreenPos();
        if (ImGui::Selectable("##pg", on, 0, ImVec2(0, h))) g_setPage = p;
        if (on) ImGui::GetWindowDrawList()->AddRectFilled(p0, ImVec2(p0.x + Sc(3), p0.y + h), U32(V4(S.accent)));
        std::string nm = SettingsPageName(p);
        ImGui::GetWindowDrawList()->AddText(ImVec2(p0.x + Sc(12), p0.y + (h - ImGui::GetFontSize()) * 0.5f), U32(on ? V4(S.text) : Mix(V4(S.dim), V4(S.text), 0.35f)), nm.c_str());
        ImGui::PopID();
    }
    ImGui::Dummy(ImVec2(0, Sc(10)));
    ImGui::PushFont(F_Small);
    if (ImGui::Checkbox("Show the explanations", &S.setExplain)) changed = true;
    HelpTip("Off: the longer explanations show when you point at a setting");
    ImGui::PopFont();
    return changed;
}

static void DrawSettings() {
    if (g_openSettings) { ImGui::OpenPopup("Settings"); g_openSettings = false; }
    {   // one fixed size: the pages on the left, the chosen page on the right (scrolls by itself)
        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowSize(ImVec2(std::min(Sc(1080), vp->Size.x * 0.95f), std::min(Sc(780), vp->Size.y * 0.92f)), ImGuiCond_Always);
        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(22), Sc(20)));
    g_settingsVisible = false;
    if (ImGui::BeginPopupModal("Settings", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        g_settingsVisible = true;
        ImGui::PopStyleVar();
        bool changed = false;
        if (g_settingsGoMeta) { g_setPage = PG_INFO; g_settingsGoMeta = false; g_setSearch[0] = 0; }
        float footer = ImGui::GetFrameHeight() + Sc(38);
        ImGui::BeginChild("##setnav", ImVec2(Sc(220), -footer));
        changed |= DrawSettingsNav();
        ImGui::EndChild();
        ImGui::SameLine(0, Sc(10));
        {   // a hairline between the list and the page
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(ImVec2(p.x, p.y), ImVec2(p.x, p.y + ImGui::GetContentRegionAvail().y - footer), U32(Mix(V4(S.bg), V4(S.text), 0.10f)));
            ImGui::Dummy(ImVec2(Sc(1), 1)); ImGui::SameLine(0, Sc(18));
        }
        ImGui::BeginChild(ImGui::GetID((void*)(intptr_t)(9100 + g_setPage)), ImVec2(0, -footer));
        {
            ImGui::PushFont(F_Bold);
            ImGui::TextUnformatted(SettingsPageName(g_setPage).c_str());
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(0, Sc(2)));
        }
        if (true) {
            if (SetPage(PG_LOOKS)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("PICK A LOOK");
                ImGui::PushFont(F_Small);
                ImGui::TextDisabled("Each look changes the whole app - the library, the game pages, even the achievement popup.");
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(0, Sc(4)));
                float cw = Sc(190), ch = Sc(118);
                for (int i = 0, shown = 0; i < LOOK_COUNT; i++) {
                    if (!LookExists(i)) continue;
                    ImGui::PushID(1700 + i);
                    if (shown++ % 3) ImGui::SameLine(0, Sc(12));
                    ImGui::BeginGroup();
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    if (ImGui::InvisibleButton("##look", ImVec2(cw, ch))) { ApplyLook(i); changed = true; }
                    bool hov = ImGui::IsItemHovered(), on = S.look == i;
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    LookPreview(dl, i, p, ImVec2(p.x + cw, p.y + ch));
                    dl->AddRect(p, ImVec2(p.x + cw, p.y + ch), on ? U32(V4(S.accent)) : U32(Mix(V4(S.bg), V4(S.text), hov ? 0.45f : 0.15f)), Sc(4), 0, on ? Sc(2.5f) : Sc(1));
                    ImGui::PushFont(F_Bold); ImGui::TextUnformatted(kLooks[i].name); ImGui::PopFont();
                    ImGui::PushFont(F_Small); ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + cw);
                    ImGui::TextDisabled("%s", kLooks[i].blurb);
                    ImGui::PopTextWrapPos(); ImGui::PopFont();
                    ImGui::EndGroup();
                    ImGui::PopID();
                }
                ImGui::Dummy(ImVec2(0, Sc(6)));
                if (S.look == LOOK_CONSOLE) {
                    SectionLabel("CONSOLE");
                    if (ImGui::Checkbox("Show the clock", &S.consoleClock)) changed = true;
                }
                if (S.look != LOOK_ORIGINAL) {
                    ImGui::PushFont(F_Small);
                    ImGui::TextDisabled("Your own colours and fonts are kept - pick Original look to get them back.");
                    ImGui::PopFont();
                }
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("GAME THEMES (BETA)");
                if (ImGui::Checkbox("Each game's page takes on that game - its colours, from its art", &S.gameThemes)) changed = true;
                Explain("Open a game and the whole app - sidebar, buttons, menus - turns into that game's colours, worked out from "
                        "its art on its own. Back in the library, your own colours return. Settings always shows yours.");
                ImGui::BeginDisabled(!S.gameThemes);
                ImGui::Indent();
                if (ImGui::Checkbox("...and its whole design: typefaces, buttons that act like its menus, a background", &S.gameThemeShapes)) changed = true;
                HelpTip("Resident Evil, Elden Ring / Bloodborne, Spider-Man, Fortnite, Valorant, Counter-Strike, DOOM, Marvel, Red Dead, "
                        "Minecraft, Final Fantasy, Factorio, pixel-art games, 007, Phantom Blade... each get a design of their own. "
                        "Other games get one from what kind of game they are, in their own colours. Off: just the colours.");
                ImGui::Unindent();
                ImGui::EndDisabled();
                ImGui::PushFont(F_Small);
                ImGui::TextDisabled("For one game: right-click it > Game theme - turn it off, or give it any of the designs.");
                ImGui::PopFont();
                EndPage();
            }
            if (SetPage(PG_ACH)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("POPUP WHILE YOU PLAY");
                if (ImGui::Checkbox("Show a popup in the corner of the screen when you unlock an achievement", &S.popupOn)) changed = true;
                ImGui::BeginDisabled(!S.popupOn);
                {
                    static const char* corners[] = {"Bottom right", "Bottom left", "Top right", "Top left"};
                    ImGui::SetNextItemWidth(Sc(180)); if (ImGui::Combo("Corner", &S.popupCorner, corners, IM_ARRAYSIZE(corners))) changed = true;
                    ImGui::SetNextItemWidth(Sc(180)); if (ImGui::SliderInt("Seconds on screen", &S.popupSecs, 2, 15)) changed = true;
                    static const char* styles[] = {"Card", "Card with a character", "Sticker", "Manga panel", "Dreamy pastel", "Maid cafe"};
                    ImGui::SetNextItemWidth(Sc(240)); if (ImGui::Combo("Style", &S.popupStyle, styles, 6)) changed = true;
                    HelpTip("Card: the plain one, in your look's colours.\nCard with a character: your picture in the corner with a speech bubble.\n"
                            "Sticker, Manga panel, Dreamy pastel, Maid cafe: decorated popups with your picture as a die-cut sticker. "
                            "Press \"Show a test popup\" to see each one.");
                    if (S.popupStyle >= 1) {
                        ImGui::Indent(Sc(28));
                        ImGui::TextUnformatted("Picture (a PNG with a see-through background works best)");
                        std::string defPic = "(mascot.png in ANTI OCD's data folder)";
                        if (PathField("##mascotpic", defPic.c_str(), &S.mascotImage, false, L"Choose the character's picture", Sc(420), L"Pictures (*.png;*.webp;*.jpg)\0*.png;*.webp;*.jpg;*.jpeg\0")) changed = true;
                        if (!MascotImage()) { ImGui::PushFont(F_Small); ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.35f, 1), S.popupStyle == 1 ? "No picture yet - without one, the usual card shows." : "No picture yet - the popup shows without a character."); ImGui::PopFont(); }
                        ImGui::TextUnformatted("She says"); ImGui::SameLine(); ImGui::SetNextItemWidth(Sc(220));
                        if (ImGui::InputText("##mascotsay", &S.mascotText)) changed = true;
                        if (S.popupStyle >= 2) { ImGui::SameLine(); ImGui::TextDisabled("(\"Good job!\" = each style's own wording)"); }
                        ImGui::TextUnformatted("Her sound (.wav or .mp3)");
                        if (PathField("##mascotsnd", "(mascot.wav / .mp3 in the data folder, else the usual sound)", &S.mascotSound, false, L"Choose her sound", Sc(420), L"Sounds (*.wav;*.mp3;*.m4a;*.wma)\0*.wav;*.mp3;*.m4a;*.wma\0")) changed = true;
                        ImGui::SameLine(); if (ImGui::Button("Hear it##m")) { if (!PlaySoundFile(MascotSoundPath())) PushToast("No sound for her yet - pick a .wav or .mp3", 0); }
                        if (ImGui::Checkbox("In a left corner, mirror her so she faces the screen", &S.mascotFlip)) changed = true;
                        if (ImGui::Button("Open the data folder")) OpenInExplorer(DataDir().wstring());
                        ImGui::Unindent(Sc(28));
                    }
                }
                ImGui::EndDisabled();
                if (ImGui::Checkbox("Play a sound", &S.achSound)) changed = true;
                ImGui::BeginDisabled(!S.achSound);
                ImGui::Indent();
                if (PathField("##achsnd", "(the built-in chime)", &S.achSoundFile, false, L"Choose a sound", Sc(420), L"Sounds (*.wav;*.mp3;*.m4a;*.wma)\0*.wav;*.mp3;*.m4a;*.wma\0")) changed = true;
                ImGui::SameLine();
                if (ImGui::Button("Hear it")) { bool was = S.achSound; S.achSound = true; PlayChime(); S.achSound = was; }
                if (!S.achSoundFile.empty()) { ImGui::SameLine(); if (ImGui::Button("Use the chime")) { S.achSoundFile.clear(); changed = true; } }
                ImGui::PushFont(F_Small); ImGui::TextDisabled("Your own sound can be a .wav or .mp3 file."); ImGui::PopFont();
                ImGui::Unindent();
                ImGui::EndDisabled();
                if (ImGui::Checkbox("Save a screenshot the moment an achievement unlocks (a souvenir)", &S.achShot)) changed = true;
                HelpTip("Saved next to your other screenshots - see Settings > Behavior > While you play");
                ImGui::Dummy(ImVec2(0, Sc(4)));
                if (ImGui::Button("Show a test popup")) {
                    Game* tg = FindGame(g_selectedId);
                    std::wstring icon;
                    if (tg) { auto it = g_ach.find(tg->id); if (it != g_ach.end()) for (auto& a : it->second.list) if (a.unlocked && !a.icon.empty()) { icon = (AchIconDir(it->second.appid) / U2W(AchIconFile(a.icon))).wstring(); break; } }
                    bool was = S.popupOn; S.popupOn = true;
                    AchPopup(tg ? tg->name : "ANTI OCD", "This is what an unlock looks like", "", icon, 12.3f);
                    S.popupOn = was;
                }
                ImGui::PushFont(F_Small); ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + Sc(560));
                Explain("The popup shows over games in windowed or borderless mode - how almost every modern game runs. "
                                    "Games in old-style exclusive fullscreen draw over everything, so there you get the tray notification instead.");
                ImGui::PopTextWrapPos(); ImGui::PopFont();
                ImGui::Dummy(ImVec2(0, Sc(8)));
                SectionLabel("WHERE THEY COME FROM");
                ImGui::PushFont(F_Small); ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + Sc(560));
                Explain("ANTI OCD never reads Steam's achievement files - real Steam games show theirs in Steam. "
                                    "For a game running through RUNE, CODEX, GSE or Goldberg, once you've set its save folder, ANTI OCD reads "
                                    "the achievement record the emulator keeps, every second while you play. Names, pictures and how rare each "
                                    "one is come from Steam's public achievement page (no account involved), saved once so it works offline. "
                                    "Other games: your own save-file achievements.");
                ImGui::PopTextWrapPos(); ImGui::PopFont();
                EndPage();
            }
            if (SetPage(PG_LOOKS)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                if (S.look != LOOK_ORIGINAL) {
                    ImGui::TextColored(V4(S.accent), "You're using the %s look.", kLooks[S.look].name);
                    ImGui::TextDisabled("These settings belong to the Original look.");
                    if (ImGui::Button("Switch to the Original look")) { ApplyLook(LOOK_ORIGINAL); changed = true; }
                    ImGui::Dummy(ImVec2(0, Sc(6)));
                }
                ImGui::BeginDisabled(S.look != LOOK_ORIGINAL);
                SectionLabel("STYLE");
                {
                    static const char* names[] = {"Ink", "Classic"};
                    static const char* desc[] = {"Flat and sharp: big titles, plain numbers, hairlines", "The original look: rounded cards and soft glows"};
                    for (int i = 0; i < 2; i++) {
                        ImGui::PushID(900 + i);
                        if (i) ImGui::SameLine(0, Sc(10));
                        ImVec2 p = ImGui::GetCursorScreenPos();
                        float bw = Sc(286), bh = Sc(58);
                        if (ImGui::InvisibleButton("##style", ImVec2(bw, bh)) && S.uiStyle != i) {
                            S.uiStyle = i;
                            if (i == 0) { if (S.theme < kInkThemeFirst) ApplyTheme(kInkThemeFirst); S.rounding = 2.0f; }
                            else {
                                if (S.legacyTheme >= 0 && S.legacyTheme < kInkThemeFirst) ApplyTheme(S.legacyTheme);
                                else if (S.legacyTheme == -1) {
                                    S.theme = -1;
                                    memcpy(S.accent, g_legacyCols, 12); memcpy(S.bg, g_legacyCols + 3, 12); memcpy(S.panel, g_legacyCols + 6, 12);
                                    memcpy(S.panel2, g_legacyCols + 9, 12); memcpy(S.text, g_legacyCols + 12, 12); memcpy(S.dim, g_legacyCols + 15, 12);
                                } else ApplyTheme(0);
                                S.rounding = S.legacyRounding > 0 ? S.legacyRounding : 10.0f;
                            }
                            g_styleDirty = true; changed = true;
                        }
                        bool on = S.uiStyle == i, hov = ImGui::IsItemHovered();
                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        dl->AddRect(p, ImVec2(p.x + bw, p.y + bh), U32(on ? V4(S.accent) : Mix(V4(S.bg), V4(S.text), hov ? 0.35f : 0.15f)), S.rounding, 0, on ? Sc(2) : 1.0f);
                        dl->AddText(F_Bold, F_Bold->FontSize, ImVec2(p.x + Sc(12), p.y + Sc(9)), U32(V4(S.text)), names[i]);
                        dl->AddText(F_Small, F_Small->FontSize, ImVec2(p.x + Sc(12), p.y + Sc(13) + F_Bold->FontSize), U32(V4(S.dim)), Ellipsize(F_Small, F_Small->FontSize, desc[i], bw - Sc(24)).c_str());
                        ImGui::PopID();
                    }
                }
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("FONT");
                {
                    static const char* fonts[] = {"Bahnschrift titles + Segoe UI text", "Segoe UI everywhere", "Consolas (terminal)", "Bahnschrift everywhere"};
                    ImGui::SetNextItemWidth(Sc(320));
                    if (S.fontChoice < 0 || S.fontChoice >= IM_ARRAYSIZE(fonts)) { S.fontChoice = 0; g_fontsDirty = true; }
                    if (ImGui::Combo("##font", &S.fontChoice, fonts, IM_ARRAYSIZE(fonts))) { g_fontsDirty = true; g_styleDirty = true; changed = true; }
                }
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("THEME");
                // swatches: the Ink set first, then the classic ones
                float sw = Sc(72), sh = Sc(50);
                static const int order[] = {7, 8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6};
                for (int oi = 0; oi < kThemeCount && oi < IM_ARRAYSIZE(order); oi++) {
                    int i = order[oi];
                    const ThemePreset& t = kThemes[i];
                    ImGui::PushID(i);
                    if (oi == 5) ImGui::Dummy(ImVec2(0, Sc(2)));
                    else if (oi > 0) ImGui::SameLine(0, Sc(8));
                    ImGui::BeginGroup();
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    if (ImGui::InvisibleButton("##sw", ImVec2(sw, sh))) { ApplyTheme(i); changed = true; }
                    bool hov = ImGui::IsItemHovered();
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    float r = std::max(4.0f, S.rounding * 0.8f);
                    dl->AddRectFilled(p, ImVec2(p.x + sw, p.y + sh), U32(V4(t.bg)), r);
                    dl->AddRectFilled(ImVec2(p.x + Sc(6), p.y + Sc(6)), ImVec2(p.x + sw * 0.38f, p.y + sh - Sc(6)), U32(V4(t.panel)), r * 0.6f);
                    dl->AddRectFilled(ImVec2(p.x + sw * 0.46f, p.y + Sc(10)), ImVec2(p.x + sw - Sc(8), p.y + Sc(18)), U32(V4(t.text, 0.8f)), Sc(2));
                    dl->AddRectFilled(ImVec2(p.x + sw * 0.46f, p.y + sh - Sc(20)), ImVec2(p.x + sw * 0.8f, p.y + sh - Sc(10)), U32(V4(t.accent)), Sc(3));
                    bool cur = S.theme == i;
                    dl->AddRect(p, ImVec2(p.x + sw, p.y + sh), cur ? U32(V4(S.accent)) : U32(Mix(V4(S.bg), V4(S.text), hov ? 0.4f : 0.15f)), r, 0, cur ? Sc(2.5f) : Sc(1));
                    ImGui::PushFont(F_Small);
                    float tw = ImGui::CalcTextSize(t.name).x;
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (sw - tw) * 0.5f);
                    ImGui::TextUnformatted(t.name);
                    ImGui::PopFont();
                    ImGui::EndGroup();
                    ImGui::PopID();
                }
                ImGui::Dummy(ImVec2(0, Sc(4)));

                SectionLabel("ACCENT COLOR");
                static const float quick[][3] = {
                    RGBF(255,90,31), RGBF(198,244,50), RGBF(240,240,236), RGBF(255,46,136), RGBF(0,200,255),
                    RGBF(124,92,255), RGBF(34,197,94), RGBF(250,204,21), RGBF(244,63,94)};
                for (int i = 0; i < IM_ARRAYSIZE(quick); i++) {
                    ImGui::PushID(100 + i);
                    ImVec2 p = ImGui::GetCursorScreenPos();
                    float d = Sc(26);
                    if (ImGui::InvisibleButton("##q", ImVec2(d, d))) { memcpy(S.accent, quick[i], sizeof(S.accent)); g_styleDirty = true; changed = true; }
                    ImDrawList* dl = ImGui::GetWindowDrawList();
                    dl->AddCircleFilled(ImVec2(p.x + d * 0.5f, p.y + d * 0.5f), d * 0.5f, U32(V4(quick[i])));
                    if (fabsf(quick[i][0] - S.accent[0]) + fabsf(quick[i][1] - S.accent[1]) + fabsf(quick[i][2] - S.accent[2]) < 0.01f)
                        dl->AddCircle(ImVec2(p.x + d * 0.5f, p.y + d * 0.5f), d * 0.5f + Sc(3), U32(V4(S.text)), 0, Sc(2));
                    ImGui::SameLine(0, Sc(10));
                    ImGui::PopID();
                }
                if (ImGui::ColorEdit3("Custom##accent", S.accent, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel)) { g_styleDirty = true; changed = true; }
                changed |= ImGui::Checkbox("Each game page takes its colour from its cover art", &S.autoAccent);
                HelpTip("Needs cover art (Settings > Game info, or your own picture in Edit). Your own accent stays for everything else.");
                if (ImGui::Checkbox("Show cover art (library, grid, game pages)", &S.showCovers)) changed = true;

                ImGui::Dummy(ImVec2(0, Sc(6)));
                if (ImGui::TreeNode("Custom colors")) {
                    ColorRow("Background", S.bg); ImGui::SameLine(Sc(200));
                    ColorRow("Sidebar / cards", S.panel);
                    ColorRow("Buttons / inputs", S.panel2); ImGui::SameLine(Sc(200));
                    ColorRow("Text", S.text);
                    ColorRow("Secondary text", S.dim);
                    ImGui::TreePop();
                    changed = true;
                }

                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("LAYOUT");
                ImGui::SetNextItemWidth(Sc(260));
                static float pendingScale = -1;
                if (pendingScale < 0) pendingScale = S.uiScale;
                ImGui::SliderFloat("UI size", &pendingScale, 0.8f, 1.6f, "%.2fx");
                if (ImGui::IsItemDeactivatedAfterEdit()) { S.uiScale = pendingScale; g_fontsDirty = true; g_styleDirty = true; changed = true; }
                if (!ImGui::IsItemActive()) pendingScale = S.uiScale;
                ImGui::SetNextItemWidth(Sc(260));
                if (ImGui::SliderFloat("Corner roundness", &S.rounding, 0.0f, 18.0f, "%.0f")) { g_styleDirty = true; changed = true; }
                changed |= ImGui::Checkbox("Slim game list like Steam - more games fit", &S.slimList);
                changed |= ImGui::Checkbox("Beaten / archived as small icons in the list (a tick, a bin)", &S.markIcons);
                ImGui::TextDisabled("Show in the list (also under the \"14 games\" button above the list):");
                ImGui::SameLine(); changed |= ImGui::Checkbox("Beaten games##sb", &S.showBeaten);
                ImGui::SameLine(); ImGui::BeginDisabled(!S.oneList); changed |= ImGui::Checkbox("Archived games##sa", &S.showArchived); ImGui::EndDisabled();
                HelpTip("Off: the BEATEN and ARCHIVED words, like on the covers");
                HelpTip("Thin rows: a small icon, the name and the marks. Hover a game for its playtime. Off: the bigger rows");
                ImGui::BeginDisabled(S.slimList);
                changed |= ImGui::Checkbox("Compact game list", &S.compactList);
                ImGui::EndDisabled();
                if (ImGui::Checkbox("Show game icons", &S.showIcons)) { changed = true; for (auto& g : G) g.iconTried = false; }
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("THEME FILE");
                if (ImGui::Button("Export theme...")) {
                    std::string f = PickFileSave(g_hwnd, L"ANTI OCD theme (*.aocdtheme)\0*.aocdtheme\0", L"My theme.aocdtheme", L"aocdtheme", L"Save theme");
                    if (!f.empty()) {
                        json t = {{"anti_ocd_theme", 1}, {"uiStyle", S.uiStyle}, {"fontChoice", S.fontChoice}, {"rounding", S.rounding},
                                  {"accent", Arr3(UserAccent())}, {"bg", Arr3(S.bg)}, {"panel", Arr3(S.panel)}, {"panel2", Arr3(S.panel2)},
                                  {"text", Arr3(S.text)}, {"dim", Arr3(S.dim)}, {"autoAccent", S.autoAccent}};
                        if (WriteFileAtomic(U2W(f), t.dump(2))) PushToast("Theme saved", 1); else PushToast("Couldn't save the theme", 2);
                    }
                }
                HelpTip("Colours, style, font and roundness in one small file - share it or keep it");
                ImGui::SameLine();
                if (ImGui::Button("Import theme...")) {
                    std::string f = PickFileOpen(g_hwnd, L"ANTI OCD theme (*.aocdtheme)\0*.aocdtheme\0All files\0*.*\0", L"Load a theme");
                    std::string data;
                    if (!f.empty() && ReadFileAll(U2W(f), data)) {
                        try {
                            json t = json::parse(data);
                            if (!t.contains("anti_ocd_theme")) throw 1;
                            if (g_accentOverridden) { memcpy(S.accent, g_userAccent, 12); g_accentOverridden = false; }
                            S.uiStyle = std::clamp(t.value("uiStyle", S.uiStyle), 0, 1);
                            int fc = std::clamp(t.value("fontChoice", S.fontChoice), 0, 3); if (fc != S.fontChoice) { S.fontChoice = fc; g_fontsDirty = true; }
                            S.rounding = std::clamp(t.value("rounding", S.rounding), 0.0f, 18.0f);
                            Get3(t, "accent", S.accent); Get3(t, "bg", S.bg); Get3(t, "panel", S.panel);
                            Get3(t, "panel2", S.panel2); Get3(t, "text", S.text); Get3(t, "dim", S.dim);
                            S.autoAccent = t.value("autoAccent", S.autoAccent);
                            S.theme = -1; g_styleDirty = true; changed = true;
                            PushToast("Theme loaded", 1);
                        } catch (...) { PushToast("That file isn't an ANTI OCD theme", 2); }
                    }
                }
                ImGui::EndDisabled();
                EndPage();
            }
            if (SetPage(PG_LAYOUT)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("LIBRARY");
                if (ImGui::Checkbox("Open on the cover wall (instead of the last game's page)", &S.gridView)) { g_showHome = S.gridView; changed = true; }
                ImGui::SetNextItemWidth(Sc(260));
                if (ImGui::SliderFloat("Cover size", &S.gridCardW, 110.0f, 300.0f, "%.0f")) {}
                if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("SIDEBAR");
                if (ImGui::Checkbox("One list - archived games stay in it, with an ARCHIVED mark", &S.oneList)) { g_view = 0; changed = true; }
                HelpTip("Off: separate Library and Archived lists, like before");
                changed |= ImGui::Checkbox("Sort the list like Steam (A-Z)", &S.steamList);
                HelpTip("Off: pick the order yourself (last played, most played...) - running games and favourites go first");
                ImGui::BeginDisabled(!S.steamList); ImGui::Indent();
                changed |= ImGui::Checkbox(S.statusCats ? "In groups you can fold: FAVORITES, PLAYING, your categories, ALL GAMES"
                                                        : "In groups you can fold: FAVORITES, your categories, UNCATEGORIZED", &S.steamGroups);
                HelpTip("Like Steam's left list: click a group's name to fold it. A game in two groups shows in both");
                ImGui::Unindent(); ImGui::EndDisabled();
                changed |= ImGui::Checkbox("A Playing category, from the marks - and ALL GAMES: beaten first, then archived", &S.statusCats);
                HelpTip("A game without the BEATEN or ARCHIVED mark is Playing. Beaten and archived stay just marks on the game.\n"
                        "Your own categories called Playing, Beaten or Archived are hidden while this is on - they come back when you turn it off");
                ImGui::Dummy(ImVec2(0, Sc(4)));
                {
                    bool autoW = S.sidebarW <= 0;
                    if (ImGui::Checkbox("Automatic width", &autoW)) { S.sidebarW = autoW ? 0.0f : 300.0f; changed = true; }
                    if (!autoW) {
                        ImGui::SameLine();
                        ImGui::SetNextItemWidth(Sc(200));
                        ImGui::SliderFloat("##sbw", &S.sidebarW, 220.0f, 520.0f, "%.0f px");
                        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
                    }
                    int side = S.sidebarRight ? 1 : 0;
                    if (ImGui::RadioButton("Left", &side, 0)) { S.sidebarRight = false; changed = true; }
                    ImGui::SameLine();
                    if (ImGui::RadioButton("Right", &side, 1)) { S.sidebarRight = true; changed = true; }
                }
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("GAME PAGE");
                ImGui::TextDisabled("Numbers at the top:");
                changed |= ImGui::Checkbox("Total playtime", &S.showStat[0]); ImGui::SameLine();
                changed |= ImGui::Checkbox("Last played", &S.showStat[1]); ImGui::SameLine();
                changed |= ImGui::Checkbox("Sessions", &S.showStat[2]); ImGui::SameLine();
                changed |= ImGui::Checkbox("Average session", &S.showStat[3]);
                ImGui::TextDisabled("Tabs (Notes, the last one, always stays):");
                {
                    static const char* tn[] = {"Info", "Activity", "Recordings", "Details", "Achievements", "Performance"};
                    for (int i = 0; i < 6; i++) {
                        bool show = !(S.hiddenTabs & (1 << i));
                        if (i) ImGui::SameLine();
                        if (ImGui::Checkbox(tn[i], &show)) { S.hiddenTabs = show ? (S.hiddenTabs & ~(1 << i)) : (S.hiddenTabs | (1 << i)); changed = true; }
                    }
                    static const char* dt[] = {"Notes", "Info", "Activity", "Recordings", "Details", "Achievements", "Performance"};
                    ImGui::SetNextItemWidth(Sc(200));
                    changed |= ImGui::Combo("Open games on this tab", &S.defaultTab, dt, IM_ARRAYSIZE(dt));
                }
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("BACKGROUND");
                {
                    int m = S.bgMode;
                    if (ImGui::RadioButton("Plain", &m, 0)) { S.bgMode = 0; changed = true; }
                    ImGui::SameLine();
                    if (ImGui::RadioButton("Your picture", &m, 1)) { S.bgMode = 1; changed = true; if (S.bgImage.empty()) { std::string f = PickFileOpen(g_hwnd, kImageFilter, L"Choose a background picture"); if (!f.empty()) S.bgImage = f; } }
                    ImGui::SameLine();
                    if (ImGui::RadioButton("The selected game's art", &m, 2)) { S.bgMode = 2; changed = true; }
                    if (S.bgMode == 1) {
                        ImGui::SetNextItemWidth(Sc(380));
                        ImGui::InputTextWithHint("##bgimg", "Picture file", &S.bgImage);
                        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
                        ImGui::SameLine();
                        if (ImGui::Button("Browse...##bg")) { std::string f = PickFileOpen(g_hwnd, kImageFilter, L"Choose a background picture"); if (!f.empty()) { S.bgImage = f; changed = true; } }
                    }
                    if (S.bgMode) {
                        ImGui::SetNextItemWidth(Sc(260));
                        ImGui::SliderFloat("Darken", &S.bgDim, 0.3f, 0.95f, "%.2f");
                        if (ImGui::IsItemDeactivatedAfterEdit()) changed = true;
                    }
                }
                EndPage();
            }
            if (SetPage(PG_GENERAL)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                if (ImGui::Button("Show the first-start guide again")) { ImGui::CloseCurrentPopup(); g_openSetup = true; }
                HelpTip("The short setup from the first start: used ANTI OCD before?, look, recording, everyday options, your first game");
                ImGui::Dummy(ImVec2(0, Sc(6)));
                ImGui::Dummy(ImVec2(0, Sc(4)));
                changed |= ImGui::Checkbox("Before archiving a game, remind me to set its save folder / back up its saves", &S.archiveSaveReminder);
                changed |= ImGui::Checkbox("Weekly summary: every Monday, a notification with last week's playtime per game", &S.weeklySummary);
                ImGui::SameLine();
                if (ImGui::SmallButton("Show now")) g_openWeekly = true;
                ImGui::Dummy(ImVec2(0, Sc(4)));
                changed |= ImGui::Checkbox("Closing the window keeps ANTI OCD running in the tray", &S.closeToTray);
                ImGui::PushFont(F_Small);
                ImGui::Indent();
                ImGui::PushTextWrapPos(Sc(580));
                Explain("Playtime for games you open directly from their .exe is only counted while ANTI OCD is running. "
                                    "Keeping it in the tray means nothing is missed.");
                ImGui::PopTextWrapPos();
                ImGui::Unindent();
                ImGui::PopFont();
                if (ImGui::Checkbox("Start with Windows", &S.startWithWindows)) { SetStartWithWindows(S.startWithWindows); if (S.startLnk) { SetStartupShortcut(false); S.startLnk = false; } changed = true; }
                if (S.startWithWindows) {
                    ImGui::Indent(Sc(28));
                    {
                        static StartState st = START_ON; static ULONGLONG at = 0;
                        if (GetTickCount64() - at > 3000) { st = StartWithWindowsState(); at = GetTickCount64(); }
                        ImGui::PushFont(F_Small);
                        if (st == START_ON) ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.55f, 1), "Windows has it in its startup list, switched on.");
                        else if (st == START_DISABLED_BY_WINDOWS) ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.35f, 1), "Windows has it switched OFF (Task Manager > Startup apps) - so it doesn't start.");
                        else ImGui::TextColored(ImVec4(0.95f, 0.6f, 0.35f, 1), st == START_WRONG_PATH ? "The startup entry points at another copy of ANTI OCD." : "The startup entry is missing.");
                        ImGui::PopFont();
                        if (ImGui::Button("Fix start with Windows")) {
                            bool ok = RepairStartWithWindows(); at = 0;
                            PushToast(ok ? "Start with Windows is set again - ANTI OCD starts next time you sign in" : "Couldn't set it - Windows may be blocking startup apps here", ok ? 1 : 2);
                        }
                        HelpTip("Writes ANTI OCD's startup entry again, pointing at this exe,\nand switches it back on if Windows or Task Manager had switched it off.\n"
                                "Each start from Windows is noted in startup.log in the data folder.");
                    }
                    changed |= ImGui::Checkbox("Open the window too (otherwise it waits in the tray, by the clock)", &S.startShow);
                    ImGui::PushFont(F_Small); Explain("Windows can switch startup apps off in Task Manager > Startup apps - if it doesn't start, look there."); ImGui::PopFont();
                    ImGui::Unindent(Sc(28));
                }
                changed |= ImGui::Checkbox("Use less graphics power when you're not touching ANTI OCD", &S.idleSaver);
                HelpTip("After a second and a half without mouse, keyboard or controller it redraws about 25 times a second\ninstead of at your monitor's full speed. It's back at full speed the moment you move");
                changed |= ImGui::Checkbox("Hide launcher when a game starts", &S.minimizeOnLaunch);
                changed |= ImGui::Checkbox("Remind me to start recording before a game launches", &S.recordReminder);
                ImGui::PushFont(F_Small);
                ImGui::Indent();
                ImGui::PushTextWrapPos(Sc(580));
                Explain("Shown when you press Play. Games opened straight from their .exe can't be paused, so you get a "
                                    "notification instead - or right-click a game > Create desktop shortcut to always get the reminder first. "
                                    "You can also turn it off per game in Edit.");
                ImGui::PopTextWrapPos();
                ImGui::Unindent();
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("WHILE YOU PLAY");
                if (ImGui::Checkbox("Pause hotkey - freezes the game and stops its playtime:", &S.pauseHotkey)) { changed = true; RegisterRecHotkey(g_hwnd); }
                ImGui::SameLine(); ImGui::BeginDisabled(!S.pauseHotkey);
                if (HotkeyField("pausehk", &S.pauseHkMods, &S.pauseHkVk)) { changed = true; RegisterRecHotkey(g_hwnd); }
                ImGui::EndDisabled();
                HotkeyTaken(S.pauseHotkey, g_pauseHkOk, S.pauseHkMods, S.pauseHkVk);
                ImGui::PushFont(F_Small); ImGui::Indent(); ImGui::PushTextWrapPos(Sc(580));
                Explain("For games without a pause button. Press it again to carry on. Online games and games with anti-cheat may "
                                    "disconnect or not like it - use it for single-player.");
                ImGui::PopTextWrapPos(); ImGui::Unindent(); ImGui::PopFont();
                if (ImGui::Checkbox("Screenshot hotkey:", &S.shotHotkey)) { changed = true; RegisterRecHotkey(g_hwnd); }
                ImGui::SameLine(); ImGui::BeginDisabled(!S.shotHotkey);
                if (HotkeyField("shothk", &S.shotHkMods, &S.shotHkVk)) { changed = true; RegisterRecHotkey(g_hwnd); }
                ImGui::EndDisabled();
                HotkeyTaken(S.shotHotkey, g_shotHkOk, S.shotHkMods, S.shotHkVk);
                {
                    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Screenshots go to"); ImGui::SameLine();
                    if (PathField("##shotdir", "(each game's recordings folder, or Pictures\\ANTI OCD)", &S.shotDir, true, L"Choose where screenshots go", Sc(420))) changed = true;
                    if (!S.shotDir.empty()) { ImGui::SameLine(); if (ImGui::SmallButton("Default##shot")) { S.shotDir.clear(); changed = true; } }
                    static const char* fmts[] = {"PNG (best quality)", "JPG (smaller files)"};
                    ImGui::SetNextItemWidth(Sc(200)); if (ImGui::Combo("Screenshot format", &S.shotFormat, fmts, 2)) changed = true;
                    Game* sg = FindGame(g_selectedId);
                    if (ImGui::SmallButton("Open screenshots folder")) { fs::path d = ShotFolder(sg); std::error_code ec; fs::create_directories(d, ec); OpenInExplorer(d.wstring()); }
                    if (sg) { ImGui::SameLine(); ImGui::TextDisabled("(%s)", sg->name.c_str()); }
                }
                {
                    static const char* aw[] = {"Off", "Keep the PC awake", "Keep the PC and the screen awake"};
                    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("While a game runs:"); ImGui::SameLine();
                    ImGui::SetNextItemWidth(Sc(260)); if (ImGui::Combo("##awake", &S.keepAwake, aw, 3)) changed = true;
                    HelpTip("Stops Windows from going to sleep or turning the screen off in the middle of a cutscene or a long load");
                }
                changed |= ImGui::Checkbox("Use a controller to move around ANTI OCD (D-pad, A to choose, B to go back)", &S.controller);
                ImGui::BeginDisabled(!S.controller); ImGui::Indent();
                changed |= ImGui::Checkbox("Back + Start on the controller brings ANTI OCD to the front", &S.controllerFront);
                ImGui::PushFont(F_Small); Explain("Pick the Console look (Settings > Looks) for a TV / couch layout: A plays, Y opens the page, X picks a random game, LB/RB jump."); ImGui::PopFont();
                ImGui::Unindent(); ImGui::EndDisabled();
                changed |= ImGui::Checkbox("Switch screen mode / HDR for games that ask for it (in their Edit window)", &S.displayOn);
                changed |= ImGui::Checkbox("Measure performance while you play (each game's Performance tab)", &S.perfTrack);
                ImGui::BeginDisabled(!S.perfTrack); ImGui::Indent();
                changed |= ImGui::Checkbox("Including FPS and frame times", &S.fpsTrack);
                ImGui::BeginDisabled(!S.fpsTrack); ImGui::Indent();
                changed |= ImGui::Checkbox("Only while the game is in front", &S.perfFgOnly);
                HelpTip("Many games drop to ~10 FPS when you alt-tab, and launchers draw slowly in the background - counting those\n"
                        "makes the averages and lows look much worse than your actual play. With this on, only frames from the game's\n"
                        "window while it's in front are counted.");
                ImGui::Unindent(); ImGui::EndDisabled();
                PerfStatusLine();
                changed |= ImGui::Checkbox("Show an FPS counter in a corner while playing", &S.fpsOverlay);
                if (S.fpsOverlay) {
                    ImGui::Indent();
                    static const char* corners[] = {"Top left", "Top right", "Bottom left", "Bottom right"};
                    ImGui::SetNextItemWidth(Sc(150)); changed |= ImGui::Combo("##fpscorner", &S.fpsOverlayCorner, corners, 4);
                    ImGui::SameLine(); changed |= ImGui::Checkbox("with frame time and GPU", &S.fpsOverlayDetail);
                    ImGui::PushFont(F_Small); Explain("Shows over windowed and borderless games (not exclusive fullscreen). Never shows up in recordings or screenshots."); ImGui::PopFont();
                    ImGui::Unindent();
                }
                ImGui::Unindent(); ImGui::EndDisabled();
                changed |= ImGui::Checkbox("When you stop playing, show a summary (time, FPS, GPU temperature)", &S.sessionSummary);
                changed |= ImGui::Checkbox("Run before / after scripts", &S.scriptsOn);
                ImGui::BeginDisabled(!S.scriptsOn);
                ImGui::Indent();
                ImGui::SetNextItemWidth(Sc(480)); changed |= ImGui::InputTextWithHint("##sball", "Before every game, e.g. taskkill /im Discord.exe", &S.scriptBeforeAll);
                ImGui::SetNextItemWidth(Sc(480)); changed |= ImGui::InputTextWithHint("##saall", "After every game, e.g. start \"\" \"C:\\Program Files\\Discord\\Update.exe\"", &S.scriptAfterAll);
                ImGui::PushFont(F_Small); ImGui::PushTextWrapPos(Sc(580));
                ImGui::TextDisabled("Commands run hidden with cmd /c - a .bat file, a program, anything. They get %%AOCD_GAME%%, %%AOCD_EXE%%, "
                                    "%%AOCD_SAVEDIR%% and %%AOCD_PLAYED_SECONDS%%. Each game can have its own too (Edit > While it runs).");
                ImGui::PopTextWrapPos(); ImGui::PopFont();
                ImGui::Unindent();
                ImGui::EndDisabled();
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("SESSIONS");
                {
                    static const int opts[] = {0, 5, 10, 15, 30, 60, 120, 300, 600};
                    static const char* labels[] = {"Off", "5 seconds", "10 seconds", "15 seconds", "30 seconds", "1 minute", "2 minutes", "5 minutes", "10 minutes"};
                    const int nOpts = 9;
                    int cur = 6;
                    for (int i = 0; i < nOpts; i++) if (opts[i] == S.mergeGapSec) cur = i;
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted("Join restarts into one session within");
                    ImGui::SameLine();
                    ImGui::SetNextItemWidth(Sc(140));
                    if (ImGui::Combo("##mergegap", &cur, labels, nOpts)) {
                        S.mergeGapSec = opts[cur];
                        changed = true;
                        bool merged = false;
                        for (auto& g : G) merged |= MergeSplitSessions(g, S.mergeGapSec);
                        if (merged) { SaveLibrary(); PushToast("Joined split sessions", 1); }
                    }
                    ImGui::PushFont(F_Small);
                    ImGui::PushTextWrapPos(Sc(580));
                    Explain("Some games close and reopen themselves (launchers, shader compiling, applying settings, crashes). "
                                        "If a game is back within this time it stays one session; the gap isn't counted as playtime.");
                    ImGui::PopTextWrapPos();
                    ImGui::PopFont();
                }
                EndPage();
            }
            if (SetPage(PG_REC)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                changed |= ImGui::Checkbox("Record games automatically", &S.obsEnabled);
                ImGui::PushFont(F_Small);
                ImGui::PushTextWrapPos(Sc(590));
                Explain("When a game with \"Record automatically\" starts, recording starts into that game's recordings "
                                    "folder; when the game closes it stops (short restarts are paused, not split).");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("RECORDER");
                changed |= ImGui::RadioButton("Built-in (beta)", &S.recBackend, 1);
                ImGui::SameLine(0, Sc(24));
                changed |= ImGui::RadioButton("OBS", &S.recBackend, 0);
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("WHILE RECORDING");
                changed |= ImGui::Checkbox("Show a REC badge over the game (click it to stop)", &S.recBadge);
                HelpTip("A small red REC with the time in a corner of the game's screen. It's never in the video - Windows keeps it out "
                        "of every recording, also OBS's. Games in old exclusive fullscreen draw over it; use the hotkey there.");
                if (S.recBadge) {
                    ImGui::SameLine(0, Sc(16));
                    const char* bc[] = {"Top left", "Top right", "Bottom left", "Bottom right"};
                    ImGui::SetNextItemWidth(Sc(150));
                    changed |= ImGui::Combo("##recbadgecorner", &S.recBadgeCorner, bc, 4);
                }
                if (ImGui::Checkbox("Hotkey stops the recording (and records the game you're playing when nothing is):", &S.recHotkey)) { changed = true; RegisterRecHotkey(g_hwnd); }
                ImGui::SameLine();
                ImGui::BeginDisabled(!S.recHotkey);
                if (HotkeyField("rechk", &S.recHkMods, &S.recHkVk)) { changed = true; RegisterRecHotkey(g_hwnd); }
                ImGui::EndDisabled();
                if (S.recHotkey && !g_hotkeyOk) {
                    ImGui::PushFont(F_Small);
                    ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.40f, 1), "Another program already uses %s - pick other keys. The badge, the tray icon and the red bar here still stop it.", RecHk().c_str());
                    ImGui::PopFont();
                }
                ImGui::PushFont(F_Small);
                ImGui::PushTextWrapPos(Sc(590));
                Explain("While recording, the tray icon turns into a red dot (right-click it to stop) and a red bar with a Stop button "
                                    "sits at the top of ANTI OCD. A stopped recording stays stopped until the game closes or you record again.");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(0, Sc(4)));
                if (S.recBackend == 1) {
                    ImGui::PushFont(F_Small);
                    ImGui::PushTextWrapPos(Sc(590));
                    Explain("ANTI OCD records by itself - no OBS needed. It records the game's own window (on any monitor, "
                                        "even behind other windows; nothing else on your screen gets in), with only the game's own sound "
                                        "(Discord, music and notifications stay out) plus your microphone, using your graphics card's "
                                        "video encoder. Needs Windows 10 (2004) or newer.");
                    ImGui::PopTextWrapPos();
                    ImGui::PopFont();
                    ImGui::Dummy(ImVec2(0, Sc(4)));
                    SectionLabel("VIDEO");
                    {
                        const int hs[] = {0, 2160, 1440, 1080, 720};
                        const char* hl[] = {"Monitor's own", "2160p (4K)", "1440p", "1080p", "720p"};
                        int cur = 3; for (int i = 0; i < 5; i++) if (hs[i] == S.recHeight) cur = i;
                        ImGui::SetNextItemWidth(Sc(170));
                        if (ImGui::Combo("Resolution##recres", &cur, hl, 5)) { S.recHeight = hs[cur]; changed = true; }
                        HelpTip("Never bigger than the monitor - a 1080p monitor records at 1080p even if 1440p is picked. Lower = smaller files.");
                        ImGui::SameLine(0, Sc(24));
                        int fi = S.recFps == 30 ? 0 : 1; const char* fl[] = {"30 fps", "60 fps"};
                        ImGui::SetNextItemWidth(Sc(110));
                        if (ImGui::Combo("##recfps", &fi, fl, 2)) { S.recFps = fi ? 60 : 30; changed = true; }
                        HelpTip("30 fps makes files roughly a third smaller; 60 fps is smoother");
                    }
                    ImGui::Dummy(ImVec2(0, Sc(4)));
                    changed |= ImGui::Checkbox("Show achievement popups in recordings", &S.recPopups);
                    HelpTip("The recording only has the game's window in it, so ANTI OCD's popup (on top of the game) wouldn't be in it - "
                            "this draws it into the video, in the same corner, the moment you unlock something. Only achievements, "
                            "and only when the on-screen popup is on (Settings > Achievements).");
                    ImGui::Dummy(ImVec2(0, Sc(4)));
                    SectionLabel("FILE SIZE & QUALITY");
                    {
                        static rec::HwInfo hw; static bool hwDone = false;
                        if (!hwDone) { hw = rec::DetectHwEncoders(); hwDone = true; }
                        int best = (hw.mask & 4) ? 2 : (hw.mask & 2) ? 1 : 0;
                        const char* names[] = {"H.264", "HEVC (H.265)", "AV1"};
                        std::string autoLbl = "Auto - H.264, plays everywhere (recommended)";
                        auto label = [&](int c) -> std::string {
                            if (c < 0) return autoLbl;
                            std::string l = names[c];
                            if (c == 0) l += " - plays everywhere, biggest files";
                            if (c == 1) l += " - about half the size of H.264";
                            if (c == 2) l += " - smallest, newest graphics cards only";
                            if (!(hw.mask & (1 << c))) l += "  (not supported by this graphics card)";
                            return l;
                        };
                        ImGui::SetNextItemWidth(Sc(470));
                        if (ImGui::BeginCombo("Codec##reccodec", label(S.recCodec).c_str())) {
                            for (int c = -1; c <= 2; c++) {
                                bool dis = c >= 0 && !(hw.mask & (1 << c));
                                ImGui::BeginDisabled(dis);
                                if (ImGui::Selectable(label(c).c_str(), S.recCodec == c)) { S.recCodec = c; changed = true; }
                                ImGui::EndDisabled();
                            }
                            ImGui::EndCombo();
                        }
                        HelpTip("HEVC and AV1 look the same as H.264 at about half the size or less. They play in VLC and modern players; "
                                "Windows' own player needs the HEVC / AV1 extension from the Microsoft Store, and Google Drive's "
                                "web preview may not play them (download to watch).");
                        const char* rcl[] = {"Constant quality - smaller files, but some cards ignore it", "Variable bitrate (recommended)", "Constant bitrate - predictable size"};
                        ImGui::SetNextItemWidth(Sc(470));
                        if (ImGui::Combo("Mode##recrc", &S.recRc, rcl, 3)) changed = true;
                        HelpTip("Variable bitrate: the encoder gets this much space per second and every graphics card sticks to it. "
                                "Constant quality lets the encoder decide - some (AMD's AV1) then make almost empty, unwatchable video; "
                                "ANTI OCD notices that after 4 seconds and switches to a bitrate.");
                        if (S.recRc == 0) {
                            ImGui::SetNextItemWidth(Sc(300));
                            if (ImGui::SliderInt("Quality##recq", &S.recQuality, 30, 95, "%d")) changed = true;
                            ImGui::SameLine();
                            ImGui::AlignTextToFramePadding();
                            const char* qd = S.recQuality >= 85 ? "near perfect, big files" : S.recQuality >= 75 ? "excellent" :
                                             S.recQuality >= 65 ? "very good (recommended)" : S.recQuality >= 50 ? "good, small files" : "low, smallest files";
                            ImGui::TextDisabled("%s", qd);
                        } else {
                            ImGui::SetNextItemWidth(Sc(300));
                            if (ImGui::SliderInt("Bitrate##recmbps", &S.recMbps, 4, 80, "%d Mbit/s")) changed = true;
                            ImGui::SameLine();
                            ImGui::AlignTextToFramePadding();
                            ImGui::TextDisabled(S.recRc == 1 ? "at most about %.1f GB per hour" : "about %.1f GB per hour", S.recMbps * 0.45 + 0.07);
                            {
                                double mp = (S.recHeight > 0 ? S.recHeight * 16.0 / 9.0 * S.recHeight : 2560.0 * 1440.0) / 1e6;
                                int sug = (int)std::clamp(std::lround(mp * (S.recFps <= 30 ? 7.5 : 11.0) * (S.recCodec > 0 ? 0.65 : 1.0)), 4L, 80L);
                                HelpTip(Fmt("For %s at %d fps, %d Mbit/s looks clean. HEVC/AV1 need roughly two thirds of what H.264 needs.",
                                            S.recHeight > 0 ? Fmt("%dp", S.recHeight).c_str() : "your monitor", S.recFps, sug).c_str());
                            }
                        }
                        const char* spl[] = {"Speed", "Balanced", "Quality - smaller files for the same look"};
                        ImGui::SetNextItemWidth(Sc(470));
                        if (ImGui::Combo("Encoder preset##recsp", &S.recSpeed, spl, 3)) changed = true;
                        HelpTip("How hard the graphics card's video encoder works. It's a separate part of the chip, so \"Quality\" "
                                "normally doesn't cost game fps.");
                        const int gops[] = {1, 2, 5, 10};
                        const char* gopl[] = {"Keyframe every 1 s", "Keyframe every 2 s", "Keyframe every 5 s", "Keyframe every 10 s"};
                        int gi = 1; for (int i = 0; i < 4; i++) if (gops[i] == S.recGop) gi = i;
                        ImGui::SetNextItemWidth(Sc(230));
                        if (ImGui::Combo("##recgop", &gi, gopl, 4)) { S.recGop = gops[gi]; changed = true; }
                        HelpTip("Longer = slightly smaller files, but jumping around in the video lands less precisely. 2 s is a good middle.");
                        ImGui::SameLine(0, Sc(24));
                        const int aks[] = {96, 128, 160, 192};
                        const char* akl[] = {"Sound 96 kbit/s", "Sound 128 kbit/s", "Sound 160 kbit/s", "Sound 192 kbit/s"};
                        int ai = 2; for (int i = 0; i < 4; i++) if (aks[i] == S.recAudioKbps) ai = i;
                        ImGui::SetNextItemWidth(Sc(200));
                        if (ImGui::Combo("##recak", &ai, akl, 4)) { S.recAudioKbps = aks[ai]; changed = true; }
                        HelpTip("Sound is tiny next to video (160 kbit/s = 70 MB per hour)");
                        if (ImGui::SmallButton("Smaller files")) {
                            S.recCodec = best; S.recRc = 1; S.recMbps = 12; S.recSpeed = 2; S.recGop = 2; S.recAudioKbps = 160; changed = true;
                        }
                        HelpTip(Fmt("%s, variable bitrate 12 Mbit/s - about 40%% smaller than H.264 at the same look", names[best]).c_str());
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Plays everywhere")) {
                            S.recCodec = 0; S.recRc = 1; S.recMbps = 20; S.recSpeed = 2; S.recGop = 2; S.recAudioKbps = 160; changed = true;
                        }
                        HelpTip("H.264, variable bitrate up to 20 Mbit/s - bigger files, but plays in every player and in Google Drive's preview");
                        if (hw.mask) {
                            std::string found;
                            for (int c = 0; c < 3; c++) if (hw.mask & (1 << c)) found += std::string(found.empty() ? "" : ", ") + names[c];
                            ImGui::PushFont(F_Small);
                            ImGui::TextDisabled("Your graphics card can encode: %s", found.c_str());
                            ImGui::PopFont();
                        }
                    }
                    ImGui::Dummy(ImVec2(0, Sc(4)));
                    SectionLabel("SOUND");
                    changed |= ImGui::Checkbox("Game sound (only the game)", &S.recGameAudio);
                    ImGui::SameLine(Sc(300));
                    ImGui::BeginDisabled(!S.recGameAudio);
                    ImGui::SetNextItemWidth(Sc(200));
                    changed |= ImGui::SliderInt("##recgv", &S.recGameVol, 0, 200, "Volume %d%%");
                    ImGui::EndDisabled();
                    changed |= ImGui::Checkbox("Microphone", &S.recMic);
                    ImGui::SameLine(Sc(300));
                    ImGui::BeginDisabled(!S.recMic);
                    ImGui::SetNextItemWidth(Sc(200));
                    changed |= ImGui::SliderInt("##recmv", &S.recMicVol, 0, 300, "Volume %d%%");
                    {
                        static std::vector<rec::Device> mics; static bool micsLoaded = false;
                        if (!micsLoaded) { mics = rec::ListMics(); micsLoaded = true; }
                        std::string curName = "Default microphone (Windows)";
                        for (auto& m : mics) if (W2U(m.id) == S.recMicId) curName = W2U(m.name);
                        if (!S.recMicId.empty() && curName == "Default microphone (Windows)") curName = "(not connected) - default is used";
                        ImGui::SetNextItemWidth(Sc(490));
                        if (ImGui::BeginCombo("##recmic", curName.c_str())) {
                            if (ImGui::IsWindowAppearing()) mics = rec::ListMics();
                            if (ImGui::Selectable("Default microphone (Windows)", S.recMicId.empty())) { S.recMicId.clear(); changed = true; }
                            for (auto& m : mics) {
                                std::string id = W2U(m.id);
                                if (ImGui::Selectable((W2U(m.name) + "##" + id).c_str(), id == S.recMicId)) { S.recMicId = id; changed = true; }
                            }
                            ImGui::EndCombo();
                        }
                    }
                    ImGui::EndDisabled();
                    ImGui::Dummy(ImVec2(0, Sc(4)));
                    SectionLabel("TRY IT");
                    if (ImGui::Button("Test recorder (10 seconds)")) BuiltinRecTest();
                    ImGui::SameLine();
                    if (ImGui::Button("Open log")) {
                        fs::path lp = DataDir() / L"recorder.log";
                        std::error_code lec;
                        if (fs::exists(lp, lec)) ShellExecuteW(nullptr, L"open", lp.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                        else PushToast("Nothing recorded yet", 0);
                    }
                    std::string ts; { std::lock_guard<std::mutex> lk(g_obsMx); ts = g_brTestStatus; }
                    ImGui::PushFont(F_Small);
                    ImGui::PushTextWrapPos(Sc(590));
                    if (!ts.empty()) ImGui::TextWrapped("%s", ts.c_str());
                    Explain("The test records ANTI OCD's own window - captured exactly the way a game's window is - with every "
                                        "sound except ANTI OCD's own (there's no game to pick out), and shows the file when it's done. Move "
                                        "the window or open a menu while it runs to see it follow. Every recording writes what happened to recorder.log.");
                    ImGui::PopTextWrapPos();
                    ImGui::PopFont();
                } else {
                ImGui::PushFont(F_Small);
                ImGui::PushTextWrapPos(Sc(590));
                ImGui::TextDisabled("OBS's own recording folder is put back after each recording.");
                ImGui::Dummy(ImVec2(0, Sc(2)));
                Explain("Setup: in OBS open Tools > WebSocket Server Settings, tick \"Enable WebSocket server\", "
                                    "then click \"Show Connect Info\" and copy the port and password here.");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("CONNECTION");
                ImGui::SetNextItemWidth(Sc(200));
                changed |= ImGui::InputTextWithHint("Host##obshost", "127.0.0.1", &S.obsHost);
                ImGui::SameLine();
                ImGui::SetNextItemWidth(Sc(110));
                changed |= ImGui::InputInt("Port##obsport", &S.obsPort, 0, 0);
                S.obsPort = std::clamp(S.obsPort, 1, 65535);
                ImGui::SetNextItemWidth(Sc(330));
                changed |= ImGui::InputTextWithHint("Password##obspass", "(leave empty if authentication is off)", &S.obsPassword, ImGuiInputTextFlags_Password);
                if (ImGui::Button("Test connection")) { SetObsStatus("Testing..."); EnqueueObs(OBSJ_TEST, nullptr); }
                ImGui::SameLine();
                std::string st; { std::lock_guard<std::mutex> lk(g_obsMx); st = g_obsStatus; }
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", st.c_str());
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("STARTING OBS");
                changed |= ImGui::Checkbox("Start OBS automatically if it isn't running", &S.obsAutoLaunch);
                ImGui::PushItemWidth(-FLT_MIN);
                static std::wstring det = FindObsExe("");
                std::string hint = det.empty() ? std::string("Path to obs64.exe (not found automatically)") : "Auto-detected: " + W2U(det);
                changed |= PathField("##obspath", hint.c_str(), &S.obsPath, false, nullptr);
                ImGui::PopItemWidth();

                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("WHAT GETS RECORDED");
                changed |= ImGui::Checkbox("Record the game's own audio (Application Audio Capture)", &S.obsGameAudio);
                changed |= ImGui::Checkbox("Mute all other audio while recording (Desktop Audio, Mic...)", &S.obsMuteOthers);
                ImGui::PushFont(F_Small);
                ImGui::PushTextWrapPos(Sc(590));
                Explain("Your whole screen, with the game's sound only. Audio is put back the way it was when the recording "
                                    "stops. Before every recording ANTI OCD makes sure OBS's Display Capture shows a monitor that's "
                                    "actually connected and fills the video, and while you play it checks the picture isn't black.");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                }   // OBS
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("FILE NAMES");
                changed |= ImGui::Checkbox("Name recordings \"Game - date time\"", &S.renameRecordings);
                ImGui::PushFont(F_Small);
                Explain("Example: Phantom Blade Zero - 2026-12-03 22-14.mp4 (when the recording started) - every name is unique");
                ImGui::PopFont();
                if (ImGui::Button("Rename old videos to their date")) RenumberAllRecordings();
                HelpTip("Every game: older \"Part N\" videos get date names too - on this PC and in Google Drive");
                ImGui::Dummy(ImVec2(0, Sc(6)));
                EndPage();
            }
            if (SetPage(PG_DRIVE)) {
                changed |= ImGui::Checkbox("Use Google Drive for recordings", &S.cloudMove);
                ImGui::BeginDisabled(!S.cloudMove);
                ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("How they get there:"); ImGui::SameLine();
                { int how = S.cloudUpload ? 1 : 0;
                  bool hc = ImGui::RadioButton("Google Drive for desktop (its folder)", &how, 0); ImGui::SameLine();
                  hc |= ImGui::RadioButton("Upload straight to Drive", &how, 1);
                  HelpTip("Drive for desktop (stream mode) first copies each video into its cache on this PC - a second full write on your SSD.\n"
                          "Uploading straight to Drive only reads the video: no Drive app needed, no extra copy.");
                  if (hc) { S.cloudUpload = how == 1; changed = true; } }
                ImGui::EndDisabled();
                ImGui::PushFont(F_Small);
                ImGui::PushTextWrapPos(Sc(590));
                if (!S.cloudUpload)
                    Explain("Recordings always stay on this PC. Nothing goes to Drive until you press \"Move all local videos to "
                                        "Google Drive\" (here, or at the bottom of the game list) - then each video is moved to "
                                        "<Drive folder>\\<game>, Drive uploads it and frees the space here. If Google Drive for desktop isn't "
                                        "running, ANTI OCD starts it first. The Recordings tab also shows the videos already in Drive.");
                else
                    Explain("Recordings always stay on this PC until you press \"Move all local videos to Google Drive\" (here, or at the "
                                        "bottom of the game list). Then ANTI OCD uploads them one at a time to My Drive\\<folder>\\<game> - the video is only "
                                        "read, nothing is copied on this PC. A dropped connection continues where it stopped. Only when Drive's "
                                        "checksum matches this PC's does the video here go away.");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                if (!S.cloudUpload) {
                    ImGui::PushItemWidth(-FLT_MIN);
                    std::wstring cdet = DetectGoogleDriveCached();
                    std::string chint = cdet.empty() ? std::string("Google Drive not found - install Drive for desktop, or choose a folder")
                                                     : "Auto-detected: " + W2U(cdet);
                    changed |= PathField("##clouddir", chint.c_str(), &S.cloudDir, true, L"Choose the Google Drive folder for recordings");
                    ImGui::PopItemWidth();
                } else {
                    if (ImGui::Checkbox("Use my existing Drive folder (the one Drive for desktop used)", &S.gdFull)) changed = true;
                    HelpTip("On: uploads go into the same game folders as before, e.g. My Drive\\ANTI OCD\\<game>. Google then asks to let ANTI OCD see and\n"
                            "change your whole Drive (it only ever touches that folder).\n"
                            "Off: ANTI OCD may only see the files it made itself, so it uses a folder of its own (ANTI OCD Recordings).");
                    ImGui::PushItemWidth(Sc(380));
                    changed |= ImGui::InputTextWithHint("Client ID##gdid", "xxxx.apps.googleusercontent.com", &S.gdClientId);
                    changed |= ImGui::InputTextWithHint("Client secret##gdsec", "stored encrypted on this PC", &S.gdSecret, ImGuiInputTextFlags_Password);
                    ImGui::PopItemWidth();
                    if (g_gdSigningIn) {
                        ImGui::AlignTextToFramePadding(); ImGui::TextDisabled("Waiting for you to finish signing in, in the browser...");
                        ImGui::SameLine(); if (ImGui::Button("Cancel##gdcancel")) g_gdCancelSignIn = true;
                    } else if (!S.gdRefresh.empty() && S.gdFull && !S.gdSignedFull) {
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextColored(V4(S.accent), "Sign in again so ANTI OCD can use your existing folder");
                        ImGui::SameLine(); if (AccentButton("Sign in again##gdre")) GdStartSignIn();
                    } else if (GdSignedIn()) {
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextColored(GreenCol(), "Signed in%s%s", S.gdEmail.empty() ? "" : " as ", S.gdEmail.c_str());
                        ImGui::SameLine(); if (ImGui::Button("Sign out##gdout")) GdSignOut();
                        HelpTip("Forgets the sign-in on this PC and tells Google to remove it");
                    } else {
                        ImGui::BeginDisabled(S.gdClientId.empty() || S.gdSecret.empty());
                        if (AccentButton("Sign in with Google##gdin")) GdStartSignIn();
                        ImGui::EndDisabled();
                        if (S.gdClientId.empty() || S.gdSecret.empty()) HelpTip("Fill in the Client ID and secret first - see \"How to get them\" below");
                    }
                    ImGui::PushItemWidth(Sc(260));
                    if (S.gdFull) changed |= ImGui::InputTextWithHint("Folder in My Drive##gdfolderfull", W2U(GdFolderPath()).c_str(), &S.gdFolderFull);
                    else changed |= ImGui::InputTextWithHint("Folder in My Drive##gdfolder", "ANTI OCD Recordings", &S.gdFolder);
                    HelpTip("A folder inside another works too: Videos\\ANTI OCD");
                    static const char* afters[] = {"goes to the Recycle Bin", "is deleted (frees the space right away)"};
                    changed |= ImGui::Combo("After a checked upload, the video on this PC##gdafter", &S.gdAfter, afters, 2);
                    changed |= ImGui::Checkbox("Pause uploads while a game is running", &S.gdPauseInGame);
                    HelpTip("Keeps your connection free for the game. The upload goes on by itself when you close it");
                    ImGui::PopItemWidth();
                    std::string rootId; { std::lock_guard<std::mutex> lk(g_gdMx); rootId = g_gdRootId; }
                    if (!rootId.empty()) {
                        if (ImGui::SmallButton("Open the folder in Google Drive")) ShellExecuteW(nullptr, L"open", U2W("https://drive.google.com/drive/folders/" + rootId).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                    if (ImGui::TreeNode("How to get the Client ID and secret (once, about 5 minutes)")) {
                        ImGui::PushFont(F_Small);
                        ImGui::PushTextWrapPos(Sc(600));
                        ImGui::TextWrapped("1.  Open Google Cloud Console and sign in with the Google account whose Drive you want. "
                                           "Make a new project (project picker at the top > New project, any name, e.g. ANTI OCD).");
                        ImGui::TextWrapped("2.  APIs & Services > Library > search \"Google Drive API\" > Enable.");
                        ImGui::TextWrapped("3.  Google Auth Platform > Get started: app name ANTI OCD, your email, Audience: External, "
                                           "contact email, agree > Create.");
                        ImGui::TextWrapped("4.  Audience > Test users > Add users > your own Gmail address > Save.");
                        ImGui::TextWrapped("5.  Clients > Create client > Application type: Desktop app > Create. Copy the Client ID and "
                                           "Client secret into the boxes above.");
                        ImGui::TextWrapped("6.  Press \"Sign in with Google\". Google says it hasn't verified this app - it's your own app, "
                                           "so press Continue, then allow access to the files ANTI OCD makes.");
                        Explain("While the app is in \"Testing\", Google asks you to sign in again every 7 days. ANTI OCD opens the "
                                            "sign-in page by itself when that's needed (a click in the browser), then carries on uploading.");
                        ImGui::PopTextWrapPos();
                        ImGui::PopFont();
                        if (ImGui::SmallButton("Open Google Cloud Console"))
                            ShellExecuteW(nullptr, L"open", L"https://console.cloud.google.com/apis/library/drive.googleapis.com", nullptr, nullptr, SW_SHOWNORMAL);
                        ImGui::SameLine();
                        if (ImGui::SmallButton("Open Google Auth Platform"))
                            ShellExecuteW(nullptr, L"open", L"https://console.cloud.google.com/auth/overview", nullptr, nullptr, SW_SHOWNORMAL);
                        ImGui::TreePop();
                    }
                }
                std::wstring cbase = S.cloudUpload ? (GdSignedIn() ? L"My Drive\\" + GdFolderPath() : std::wstring()) : CloudBase();
                ImGui::BeginDisabled(cbase.empty());
                ImGui::EndDisabled();
                changed |= ImGui::Checkbox("If closing ANTI OCD cuts it off, go on at the next start", &S.cloudResume);
                HelpTip("Only with the videos that were already on their way. An upload goes on from where it stopped");
                ImGui::BeginDisabled(!S.cloudMove || !CloudIdle() || g_driveWaitUntil);
                if (ImGui::Button(Fmt("MOVE ALL LOCAL VIDEOS TO GOOGLE DRIVE (%d)###mvall", CountLocalVideos()).c_str())) StartMoveToDrive("");
                ImGui::EndDisabled();
                ImGui::SameLine();
                std::string cst; { std::lock_guard<std::mutex> lk(g_cloudMx); cst = g_cloudStatus; }
                ImGui::AlignTextToFramePadding();
                ImGui::TextDisabled("%s", cst.empty() ? (cbase.empty() ? (S.cloudUpload ? "Not signed in" : "No Drive folder") : ("-> " + W2U(cbase)).c_str()) : cst.c_str());
                EndPage();
            }
            if (SetPage(PG_INFO)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                ImGui::PushTextWrapPos(Sc(590));
                SectionLabel("IGDB - FREE GAME DATABASE");
                ImGui::PushFont(F_Small);
                Explain("Cover art, banners, release date, developer, genres, ratings, description and time-to-beat come "
                                    "from IGDB (run by Twitch). The key is free:");
                ImGui::TextDisabled("1. Open the Twitch developer console and log in (it may ask you to turn on two-factor).");
                Explain("2. Register Your Application: any name, OAuth Redirect URL  http://localhost , "
                                    "Category  Application Integration , Client Type  Confidential .");
                Explain("3. Open it with Manage: copy the Client ID, press New Secret and copy the secret into the boxes below.");
                ImGui::PopFont();
                if (ImGui::Button("Open Twitch developer console")) OpenInExplorer(L"https://dev.twitch.tv/console/apps");
                bool keys = false;
                ImGui::SetNextItemWidth(Sc(360));
                keys |= ImGui::InputTextWithHint("Client ID##igdbid", "from dev.twitch.tv", &S.igdbClientId);
                ImGui::SetNextItemWidth(Sc(360));
                keys |= ImGui::InputTextWithHint("Client Secret##igdbsec", "stored encrypted on this PC", &S.igdbSecret, ImGuiInputTextFlags_Password);
                ImGui::Dummy(ImVec2(0, Sc(8)));
                SectionLabel("STEAMGRIDDB - NICER ART (OPTIONAL)");
                ImGui::PushFont(F_Small);
                Explain("Community-made covers and banners, usually better looking than IGDB's. Log in at steamgriddb.com "
                                    "(with Steam), then Preferences > API > copy the key.");
                ImGui::PopFont();
                if (ImGui::Button("Open SteamGridDB API page")) OpenInExplorer(L"https://www.steamgriddb.com/profile/preferences/api");
                ImGui::SetNextItemWidth(Sc(360));
                keys |= ImGui::InputTextWithHint("API key##sgdb", "(optional)", &S.sgdbKey, ImGuiInputTextFlags_Password);
                if (keys) {
                    auto trim = [](std::string& x) { while (!x.empty() && isspace((unsigned char)x.back())) x.pop_back(); size_t i = 0; while (i < x.size() && isspace((unsigned char)x[i])) i++; x.erase(0, i); };
                    trim(S.igdbClientId); trim(S.igdbSecret); trim(S.sgdbKey);
                    g_metaRetryAt.clear(); g_metaStatus.clear(); changed = true;
                }
                ImGui::Dummy(ImVec2(0, Sc(8)));
                if (ImGui::Checkbox("Show cover art in the library and banners on game pages", &S.showCovers)) changed = true;
                ImGui::Dummy(ImVec2(0, Sc(6)));
                ImGui::BeginDisabled(!MetaReady());
                if (AccentButton("Test")) { SaveSettings(); QueueMeta({META_TEST, "", "", 0}); g_metaStatus = "Testing..."; }
                ImGui::SameLine();
                if (ImGui::Button("Look up missing games")) {
                    int n = 0;
                    for (auto& x : G) if (!x.metaQueued && (!x.meta.is_object() || (x.meta.value("igdbId", (int64_t)0) <= 0 && x.meta.value("auto", true)))) { x.meta = nullptr; n++; }
                    g_metaRetryAt.clear();
                    PushToast(n ? Fmt("Looking up %d game%s...", n, n == 1 ? "" : "s") : std::string("Every game already has info"), n ? 0 : 1);
                }
                HelpTip("Games that have no info yet, or weren't found before");
                ImGui::SameLine();
                if (ImGui::Button("Refresh all")) {
                    int n = 0;
                    for (auto& x : G) if (!x.metaQueued && x.meta.is_object() && x.meta.value("igdbId", (int64_t)0) > 0) {
                        x.metaQueued = true; n++;
                        QueueMeta({META_APPLY, x.id, x.meta.value("query", x.name), x.meta.value("igdbId", (int64_t)0)});
                    }
                    PushToast(Fmt("Refreshing %d game%s...", n, n == 1 ? "" : "s"), 0);
                }
                HelpTip("Download the latest info and art again (new ratings, time-to-beat, release dates)");
                ImGui::EndDisabled();
                int have = 0, queued = 0;
                for (auto& x : G) { if (x.meta.is_object() && x.meta.value("igdbId", (int64_t)0) > 0) have++; if (x.metaQueued) queued++; }
                ImGui::PushFont(F_Small);
                if (queued) ImGui::TextDisabled("Working... %d game%s left", queued, queued == 1 ? "" : "s");
                else if (!g_metaStatus.empty()) ImGui::TextDisabled("%s", g_metaStatus.c_str());
                ImGui::TextDisabled("%d of %d games have info. New games are looked up automatically when you add them.", have, (int)G.size());
                ImGui::PopFont();
                ImGui::PopTextWrapPos();
                EndPage();
            }
            if (SetPage(PG_ACH)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                DrawEmulatorsTab(changed);
                EndPage();
            }
            if (SetPage(PG_BACKUP)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                SectionLabel("WHERE BACKUP ZIPS ARE SAVED");
                ImGui::PushItemWidth(-FLT_MIN);
                if (PathField("##bkdir", W2U((DataDir() / L"Backups").wstring()).c_str(), &S.backupDir, true, L"Choose where save backups go")) changed = true;
                ImGui::PopItemWidth();
                if (ImGui::Button("Open backups folder")) OpenInExplorer(BackupDir().wstring());
                ImGui::SameLine();
                if (!S.backupDir.empty() && ImGui::Button("Reset to default")) { S.backupDir.clear(); changed = true; }
                ImGui::Dummy(ImVec2(0, Sc(6)));
                changed |= ImGui::Checkbox("Add date & time to backup names (keeps every backup)", &S.backupTimestamp);
                ImGui::PushFont(F_Small);
                ImGui::TextDisabled(S.backupTimestamp ? "Example: Save File Of - My Game (2026-10-29 21-05-00).zip"
                                                      : "Example: Save File Of - My Game.zip   (replaced each time)");
                ImGui::PopFont();
                ImGui::BeginDisabled(!S.backupTimestamp);
                {
                    ImGui::Indent();
                    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Keep"); ImGui::SameLine();
                    ImGui::SetNextItemWidth(Sc(120));
                    if (ImGui::InputInt("##keepn", &S.backupKeep, 1, 5)) { S.backupKeep = std::clamp(S.backupKeep, 0, 999); changed = true; }
                    ImGui::SameLine(); ImGui::TextUnformatted(S.backupKeep ? "newest backups per game (older ones are deleted)" : "= keep every backup");
                    ImGui::Unindent();
                }
                ImGui::EndDisabled();
                ImGui::Dummy(ImVec2(0, Sc(6)));
                SectionLabel("AUTOMATIC");
                changed |= ImGui::Checkbox("Back up a game's saves when you stop playing it", &S.autoBackupOnExit);
                ImGui::BeginDisabled(!S.autoBackupOnExit);
                ImGui::Indent();
                ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Skip save folders bigger than"); ImGui::SameLine();
                ImGui::SetNextItemWidth(Sc(130));
                if (ImGui::InputInt("MB##abmax", &S.autoBackupMaxMB, 100, 1000)) { S.autoBackupMaxMB = std::clamp(S.autoBackupMaxMB, 10, 1000000); changed = true; }
                ImGui::PushFont(F_Small); ImGui::TextDisabled("Only games with a save folder. Turn it off for one game in its Edit window."); ImGui::PopFont();
                ImGui::Unindent();
                ImGui::EndDisabled();
                changed |= ImGui::Checkbox("Test every backup after making it", &S.backupVerify);
                {
                    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Restoring a backup, its achievements:"); ImGui::SameLine();
                    ImGui::SetNextItemWidth(Sc(330));
                    changed |= ImGui::Combo("##achrest", &S.achRestore, kAchRestoreModes, 3);
                    HelpTip("Saves go back to how they were in the backup, but achievements only ever add up.\n\n"
                            "Add: anything unlocked in either the backup or this PC stays unlocked (earliest unlock time kept), and progress "
                            "and stats keep the higher number - restoring an old save never takes an achievement away.\n"
                            "Replace: the backup's record and stats go back exactly as they were (to undo a cheated unlock, say).\n"
                            "Leave alone: achievements here aren't touched.\n\n"
                            "Each restore first zips what's here now, achievements included, so all three can be undone. You can also pick per restore.");
                }
                HelpTip("Opens the new zip and checks every file in it. A backup that fails the test never replaces the one you had.");
                changed |= ImGui::Checkbox("When a game comes back or is added, offer to put its backed-up saves back", &S.offerRestore);
                HelpTip("Restored from Archived or Removed games, reinstalled, or added on a new PC whose backups folder (e.g. Google Drive) has its saves. Only asks if the backup has saves this PC doesn't.");
                changed |= ImGui::Checkbox("Before playing, check whether the newest backup has newer saves than this PC", &S.conflictCheck);
                ImGui::PushFont(F_Small); ImGui::Indent(); ImGui::PushTextWrapPos(Sc(580));
                Explain("Useful when the backups folder is on Google Drive and you play on more than one PC: you're asked "
                                    "whether to restore the newer saves first.");
                ImGui::PopTextWrapPos(); ImGui::Unindent(); ImGui::PopFont();
                EndPage();
            }
            if (SetPage(PG_REMOVED)) {
                DrawRemovedTab();
                EndPage();
            }
            if (SetPage(PG_BACKUP)) {
                ImGui::Dummy(ImVec2(0, Sc(4)));
                ImGui::TextDisabled("Library, notes and settings are stored in:");
                std::string dd = W2U(DataDir().wstring());
                ImGui::TextWrapped("%s", dd.c_str());
                if (ImGui::Button("Open data folder")) OpenInExplorer(DataDir().wstring());
                ImGui::Dummy(ImVec2(0, Sc(10)));
                DrawUpdateAndReport(changed);
                ImGui::Dummy(ImVec2(0, Sc(10)));
                DrawExportExtras();
                ImGui::Dummy(ImVec2(0, Sc(10)));
                SectionLabel("HOWLONGTOBEAT");
                ImGui::PushFont(F_Small);
                ImGui::PushTextWrapPos(Sc(590));
                Explain("Each game's Info tab shows exactly what to submit (playtime, start and finish dates). To set up many games at once: "
                                    "export a list for the community \"HLTB Bulk Import\" browser script (sets lists - completed / playing / backlog - "
                                    "ratings and finish dates; it can't send playtimes). A second file lists every exact playtime.");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                if (ImGui::Button("Export for HowLongToBeat...")) ExportHltb();
                ImGui::SameLine();
                if (ImGui::Button("Get the import script")) OpenInExplorer(L"https://greasyfork.org/scripts/523066-hltb-bulk-import");
                HelpTip("A Tampermonkey/Violentmonkey script by a community member, not by HowLongToBeat - you run it on howlongtobeat.com while logged in");
                ImGui::Dummy(ImVec2(0, Sc(10)));
                SectionLabel("BACK UP ANTI OCD");
                ImGui::PushFont(F_Small);
                ImGui::PushTextWrapPos(Sc(590));
                Explain("Everything ANTI OCD knows - every game (archived and removed too), playtime, sessions, notes, "
                                    "ratings - plus your settings, in one small .zip.");
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                ImGui::TextDisabled("Backup folder:");
                ImGui::PushItemWidth(Sc(520));
                {
                    std::wstring b = CloudBase();
                    std::string hint = b.empty() ? std::string("Google Drive\\ANTI OCD data backups (Drive not found)") : W2U((fs::path(b) / kDataBackupFolder).wstring()) + "  (default)";
                    if (PathField("##databkdir", hint.c_str(), &S.dataBackupDir, true, L"Choose the folder for ANTI OCD's backups")) changed = true;
                }
                ImGui::PopItemWidth();
                ImGui::PushFont(F_Small);
                Explain("Leave empty for the default. Older backups stay where they are - move them over yourself if you like.");
                ImGui::PopFont();
                bool driveOk = !DriveBackupDir().empty();
                ImGui::BeginDisabled(!driveOk);
                if (AccentButton(S.dataBackupDir.empty() ? "Back up to Google Drive" : "Back up now")) BackupDataToDrive(false);
                ImGui::EndDisabled();
                HelpTip(driveOk ? W2U(DriveBackupDir().wstring()).c_str() : "Backup folder not found (Google Drive not running?)");
                ImGui::SameLine();
                if (ImGui::Button("Save backup as...")) SaveDataBackupAs();
                HelpTip("Save the backup anywhere - Downloads, a USB stick...");
                changed |= ImGui::Checkbox("Back up automatically once a day (keeps the last 30)", &S.dataAutoBackup);
                ImGui::PushFont(F_Small);
                if (!S.lastDataBackup.empty()) ImGui::TextDisabled("Last automatic backup: %s", S.lastDataBackup.c_str());
                else ImGui::TextDisabled(driveOk ? "First automatic backup: within a minute" : "Automatic backups start once Google Drive is found");
                ImGui::PopFont();
                ImGui::Dummy(ImVec2(0, Sc(8)));
                SectionLabel("RESTORE");
                if (ImGui::Button("Restore from backup...")) PickRestoreBackup();
                HelpTip("Bring back your library and settings from a backup .zip. Your current data is saved first.");
                if (g_restore.armed && !g_restoreNow) {
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, V4(S.panel2));
                    ImGui::BeginChild("##restoreconfirm", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
                    ImGui::PushTextWrapPos(Sc(560));
                    ImGui::TextWrapped("Restore %s?", g_restore.from.c_str());
                    ImGui::TextDisabled("It has %d game%s with %s of playtime. Your current library and settings are replaced "
                                        "(a copy of them is kept in the data folder under \"Before restore\"), then ANTI OCD restarts.",
                                        g_restore.games, g_restore.games == 1 ? "" : "s", FmtDuration(g_restore.seconds).c_str());
                    ImGui::PopTextWrapPos();
                    if (DangerButton("Restore and restart")) {
                        bool busy = false;
                        for (auto& g : G) if (g.running) { busy = true; PushToast("Close " + g.name + " first", 2); }
                        if (!busy) { g_restoreNow = true; g_quitRequested = true; PostMessageW(g_hwnd, WM_CLOSE, 0, 0); }
                    }
                    ImGui::SameLine();
                    if (ImGui::Button("Cancel##restore")) g_restore = PendingRestore();
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                }
                ImGui::Dummy(ImVec2(0, Sc(6)));
                ImGui::PushTextWrapPos(Sc(580));
                Explain("Tip: to make ANTI OCD portable (e.g. on a USB drive), create an empty file called portable.txt next to ANTI OCD.exe "
                                    "- data will then be kept in a \"data\" folder beside it.");
                ImGui::PopTextWrapPos();
                EndPage();
            }
        }
        ImGui::EndChild();
        if (changed) SaveSettings();
        ImGui::Dummy(ImVec2(0, Sc(8)));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, Sc(2)));
        float bw = Sc(110);
        ImGui::SetCursorPosX(ContentRightLocal() - bw);
        if (AccentButton("Done", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) { SaveSettings(); ImGui::CloseCurrentPopup(); }
        ImGui::EndPopup();
    } else {
        ImGui::PopStyleVar();
    }
}

// While recording: a red bar at the top of ANTI OCD (every look) with the time and a Stop button
static void DrawRecBar() {
    RecNow r = RecState();
    if (r.state == 0) return;
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + Sc(8)), ImGuiCond_Always, ImVec2(0.5f, 0));
    ImGui::SetNextWindowBgAlpha(0.96f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.11f, 0.06f, 0.06f, 1));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.92f, 0.25f, 0.22f, 0.85f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Sc(20));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, Sc(1.5f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(Sc(14), Sc(6)));
    ImGuiWindowFlags fl = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                          ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##recbar", nullptr, fl)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        float d = Sc(11);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float fh = ImGui::GetFrameHeight();
        bool on = fmod(ImGui::GetTime(), 1.4) < 0.7;
        ImU32 dc = r.state == 1 ? IM_COL32(160, 160, 160, on ? 255 : 120) : r.paused ? IM_COL32(245, 190, 60, 255) : IM_COL32(235, 64, 52, on ? 255 : 90);
        dl->AddCircleFilled(ImVec2(p.x + d * 0.5f, p.y + fh * 0.5f), d * 0.5f, dc);
        ImGui::Dummy(ImVec2(d, fh)); ImGui::SameLine(0, Sc(10));
        ImGui::AlignTextToFramePadding();
        ImGui::PushFont(F_Bold);
        if (r.state == 1) ImGui::TextColored(ImVec4(0.85f, 0.85f, 0.85f, 1), "Waiting for %s's window to record...", r.name.c_str());
        else ImGui::TextColored(ImVec4(1, 1, 1, 1), "%s  %s   %s", r.paused ? "PAUSED" : "REC", r.name.c_str(), FmtClock((int64_t)((GetTickCount64() - r.since) / 1000)).c_str());
        ImGui::PopFont();
        ImGui::SameLine(0, Sc(14));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.80f, 0.18f, 0.16f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.92f, 0.26f, 0.22f, 1));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.70f, 0.12f, 0.10f, 1));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, Sc(12));
        if (ImGui::Button("  Stop recording  ")) RecStopNow();
        ImGui::PopStyleVar(); ImGui::PopStyleColor(4);
        if (S.recHotkey && g_hotkeyOk) { ImGui::SameLine(0, Sc(10)); ImGui::AlignTextToFramePadding(); ImGui::PushFont(F_Small); ImGui::TextColored(ImVec4(0.75f, 0.70f, 0.70f, 1), "%s", RecHk().c_str()); ImGui::PopFont(); }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
}

static void DrawToasts() {
    std::lock_guard<std::mutex> lk(g_toastMx);
    double now = ImGui::GetTime();
    const double life = 4.0;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImGuiViewport* vp = ImGui::GetMainViewport();
    float y = vp->Pos.y + vp->Size.y - Sc(20);
    for (int i = (int)g_toasts.size() - 1; i >= 0; i--) {
        Toast& t = g_toasts[i];
        if (t.born < 0) t.born = now;
        double age = now - t.born;
        float a = (float)std::clamp(std::min(age / 0.15, (life - age) / 0.4), 0.0, 1.0);
        float maxW = Sc(420);
        ImVec2 ts = F_Body->CalcTextSizeA(F_Body->FontSize, FLT_MAX, maxW, t.text.c_str());
        float w = ts.x + Sc(40), h = ts.y + Sc(22);
        float x = vp->Pos.x + vp->Size.x - w - Sc(20);
        y -= h;
        ImVec4 bar = t.kind == 1 ? GreenCol() : t.kind == 2 ? ImVec4(0.95f, 0.40f, 0.40f, 1) : V4(S.accent);
        ImVec4 bgc = Mix(V4(S.panel2), V4(S.text), IsLight() ? 0.0f : 0.04f); bgc.w = 0.97f * a;
        float slide = (1.0f - std::min(1.0f, (float)(age / 0.18))) * Sc(24);
        x += slide;
        if (!Ink()) dl->AddRectFilled(ImVec2(x + Sc(2), y + Sc(4)), ImVec2(x + w + Sc(2), y + h + Sc(4)), IM_COL32(0, 0, 0, (int)(60 * a)), S.rounding);
        dl->AddRectFilled(ImVec2(x, y), ImVec2(x + w, y + h), U32(bgc), S.rounding);
        if (Ink()) dl->AddRect(ImVec2(x, y), ImVec2(x + w, y + h), U32(V4(S.text, 0.18f * a)), S.rounding);
        bar.w = a;
        dl->AddRectFilled(ImVec2(x + Sc(10), y + Sc(9)), ImVec2(x + Sc(14), y + h - Sc(9)), U32(bar), Sc(2));
        ImVec4 tc = V4(S.text, a);
        dl->AddText(F_Body, F_Body->FontSize, ImVec2(x + Sc(24), y + Sc(11)), U32(tc), t.text.c_str(), nullptr, maxW);
        y -= Sc(10);
        if (age > life) g_toasts.erase(g_toasts.begin() + i);
    }
}

// ------------------------------------------------------------- your week
// Playtime per game per calendar week (Monday-Sunday, your local time). Sessions that cross
// midnight on Sunday are split between the two weeks.
static int64_t WeekStart(int64_t t) {
    std::tm tm = LocalTm(t);
    int back = (tm.tm_wday + 6) % 7;                    // days since Monday
    tm.tm_mday -= back; tm.tm_hour = 0; tm.tm_min = 0; tm.tm_sec = 0; tm.tm_isdst = -1;
    return (int64_t)mktime(&tm);
}
static int64_t AddDays(int64_t t, int days) {
    std::tm tm = LocalTm(t); tm.tm_mday += days; tm.tm_isdst = -1; return (int64_t)mktime(&tm);
}

struct WeekGame { std::string name; int64_t secs = 0, prevSecs = 0; int sessions = 0; bool archived = false; };
struct WeekStats { int64_t from = 0, to = 0, total = 0, prevTotal = 0; int sessions = 0, days = 0; std::vector<WeekGame> games;
                   int64_t dayTotals[7] = {}; };

static WeekStats ComputeWeek(int64_t from) {
    WeekStats w; w.from = from; w.to = AddDays(from, 7);
    int64_t prevFrom = AddDays(from, -7), nowU = NowUnix();
    auto overlap = [](int64_t a, int64_t b, int64_t lo, int64_t hi) { return std::max<int64_t>(0, std::min(b, hi) - std::max(a, lo)); };
    for (auto& g : G) {
        WeekGame wg; wg.name = g.name; wg.archived = g.archivedAt != 0;
        auto add = [&](int64_t start, int64_t secs) {
            int64_t end = start + secs;
            int64_t in = overlap(start, end, w.from, w.to);
            if (in > 0) {
                wg.secs += in; wg.sessions++;
                for (int d = 0; d < 7; d++) w.dayTotals[d] += overlap(start, end, AddDays(w.from, d), AddDays(w.from, d + 1));
            }
            wg.prevSecs += overlap(start, end, prevFrom, w.from);
        };
        for (auto& s : g.sessions) add(s.start, s.seconds);
        if (g.running && g.sessionSecs > 0) add(nowU - g.sessionSecs, g.sessionSecs);   // the session going on right now
        w.total += wg.secs; w.prevTotal += wg.prevSecs; w.sessions += wg.sessions;
        if (wg.secs > 0 || wg.prevSecs > 0) w.games.push_back(wg);
    }
    for (int d = 0; d < 7; d++) if (w.dayTotals[d] > 0) w.days++;
    std::stable_sort(w.games.begin(), w.games.end(), [](const WeekGame& a, const WeekGame& b) {
        return a.secs != b.secs ? a.secs > b.secs : a.prevSecs > b.prevSecs; });
    return w;
}

static std::string ShortDur(int64_t s) {                  // "9h 40m", "45m", "0m"
    int64_t h = s / 3600, m = (s % 3600) / 60;
    return h ? Fmt("%lldh %02lldm", (long long)h, (long long)m) : Fmt("%lldm", (long long)m);
}
static std::string DeltaDur(int64_t now, int64_t before) {
    int64_t d = now - before;
    if (before == 0 && now == 0) return "";
    if (d == 0) return "same as the week before";
    return (d > 0 ? "+" : "-") + ShortDur(d > 0 ? d : -d) + " vs the week before";
}

static void ShowWeeklyNotification(const WeekStats& w) {
    std::string text = "You played " + ShortDur(w.total);
    std::string delta = DeltaDur(w.total, w.prevTotal);
    if (!delta.empty()) text += " (" + delta + ")";
    text += "\n";
    int n = 0;
    for (auto& g : w.games) {
        if (g.secs <= 0 || n == 3) continue;
        text += (n ? "  \xC2\xB7  " : "") + g.name + " " + ShortDur(g.secs);
        n++;
    }
    ShowTrayBalloon(L"ANTI OCD - your week", U2W(text));
    g_balloonIsWeekly = true;
}

// Once a week (first time ANTI OCD runs in a new week, when you're not in a game): last week's summary.
static void TickWeeklySummary() {
    static ULONGLONG next = 0;
    ULONGLONG now = GetTickCount64();
    if (now < next) return;
    next = now + 30000;
    if (!S.weeklySummary) return;
    int64_t thisWeek = WeekStart(NowUnix());
    std::string key = FmtDate(thisWeek, "%Y-%m-%d");
    if (S.lastWeeklySummary == key) return;
    for (auto& g : G) if (g.running) return;            // don't pop up over a game - wait until it's closed
    WeekStats w = ComputeWeek(AddDays(thisWeek, -7));
    if (w.total > 0) ShowWeeklyNotification(w);
    S.lastWeeklySummary = key;
    SaveSettings();
}

static void DrawWeekly() {
    static int which = 0;                                 // 0 = last week, 1 = this week so far
    if (g_openWeekly) { ImGui::OpenPopup("Your week"); g_openWeekly = false; which = g_weeklyAllTime ? 2 : 0; g_weeklyAllTime = false; }
    BeginModalCentered(Sc(620));
    if (!ImGui::BeginPopupModal("Your week", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) return;
    int64_t thisWeek = WeekStart(NowUnix());
    for (int i = 0; i < 3; i++) {
        if (i) ImGui::SameLine();
        bool on = which == i;
        if (on) ImGui::PushStyleColor(ImGuiCol_Button, V4(S.accent, 0.85f));
        if (ImGui::Button(i == 0 ? "Last week" : i == 1 ? "This week so far" : "All time")) which = i;
        if (on) ImGui::PopStyleColor();
    }
    if (which == 2) {
        ImGui::Dummy(ImVec2(0, Sc(6)));
        DrawAllTimeStats();
        if (AccentButton("Close", ImVec2(Sc(110), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
        return;
    }
    WeekStats w = ComputeWeek(which == 0 ? AddDays(thisWeek, -7) : thisWeek);
    ImGui::SameLine();
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("  %s - %s", FmtDate(w.from, "%d %b").c_str(), FmtDate(AddDays(w.to, -1), "%d %b").c_str());
    ImGui::Dummy(ImVec2(0, Sc(6)));

    ImGui::PushFont(F_Title);
    ImGui::TextUnformatted(ShortDur(w.total).c_str());
    ImGui::PopFont();
    ImGui::SameLine(0, Sc(12));
    ImGui::AlignTextToFramePadding();
    std::string delta = which == 1 ? "so far  (all of last week: " + ShortDur(w.prevTotal) + ")" : DeltaDur(w.total, w.prevTotal);
    if (which == 0 && w.total > w.prevTotal) ImGui::TextColored(ImVec4(0.95f, 0.70f, 0.35f, 1), "%s", delta.c_str());
    else ImGui::TextDisabled("%s", delta.c_str());
    ImGui::TextDisabled("%d session%s on %d day%s%s", w.sessions, w.sessions == 1 ? "" : "s", w.days, w.days == 1 ? "" : "s",
                        w.days ? Fmt("  -  about %s on each of those days", ShortDur(w.total / w.days).c_str()).c_str() : "");
    ImGui::Dummy(ImVec2(0, Sc(8)));

    // per game: name, bar, time, change
    float width = Sc(572), nameW = Sc(150), timeW = Sc(70), deltaW = Sc(which == 1 ? 130 : 110);
    for (auto& g : w.games) nameW = std::max(nameW, ImGui::CalcTextSize((g.name + (g.archived ? "  (archived)" : "")).c_str()).x + Sc(14));
    nameW = std::min(nameW, Sc(360));
    float barW = std::max(Sc(90), width - nameW - timeW - deltaW - Sc(24));
    width = nameW + barW + timeW + deltaW + Sc(24);
    int64_t maxS = 1;
    for (auto& g : w.games) maxS = std::max(maxS, std::max(g.secs, g.prevSecs));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (w.games.empty()) ImGui::TextDisabled(which == 0 ? "Nothing played last week." : "Nothing played yet this week.");
    for (auto& g : w.games) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float h = ImGui::GetTextLineHeight();
        std::string nm = g.name + (g.archived ? "  (archived)" : "");
        ImGui::PushClipRect(p, ImVec2(p.x + nameW - Sc(6), p.y + h + Sc(4)), true);
        dl->AddText(ImVec2(p.x, p.y), U32(V4(g.secs ? S.text : S.dim)), nm.c_str());
        ImGui::PopClipRect();
        float bx = p.x + nameW, by = p.y + h * 0.25f, bh = h * 0.6f;
        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + barW, by + bh), U32(V4(S.panel2)), bh * 0.5f);
        float prevX = bx + barW * (float)g.prevSecs / (float)maxS;
        if (g.secs > 0) dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + std::max(bh, barW * (float)g.secs / (float)maxS), by + bh), U32(V4(S.accent)), bh * 0.5f);
        if (g.prevSecs > 0) dl->AddLine(ImVec2(prevX, by - Sc(3)), ImVec2(prevX, by + bh + Sc(3)), U32(V4(S.dim)), Sc(2));   // tick: the week before
        dl->AddText(ImVec2(bx + barW + Sc(10), p.y), U32(V4(S.text)), ShortDur(g.secs).c_str());
        int64_t d = g.secs - g.prevSecs;
        std::string ds = which == 1 ? (g.prevSecs ? "last wk " + ShortDur(g.prevSecs) : std::string())
                       : g.prevSecs == 0 ? std::string("new") : d == 0 ? std::string("same") : (d > 0 ? "+" : "-") + ShortDur(d > 0 ? d : -d);
        dl->AddText(ImVec2(bx + barW + Sc(10) + timeW, p.y), U32(V4(S.dim)), ds.c_str());
        ImGui::Dummy(ImVec2(width, h + Sc(6)));
    }
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled(which == 1 ? "Bars: this week so far. Grey tick: all of last week." : "Bars: that week's time. Grey tick: the week before.");
    ImGui::PopFont();

    // which days
    ImGui::Dummy(ImVec2(0, Sc(6)));
    {
        static const char* dn[7] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
        int64_t maxD = 1; for (auto v : w.dayTotals) maxD = std::max(maxD, v);
        ImVec2 p = ImGui::GetCursorScreenPos();
        float colW = width / 7.0f, chartH = Sc(46);
        for (int d = 0; d < 7; d++) {
            float x0 = p.x + d * colW + colW * 0.25f, x1 = p.x + (d + 1) * colW - colW * 0.25f;
            float hh = chartH * (float)w.dayTotals[d] / (float)maxD;
            dl->AddRectFilled(ImVec2(x0, p.y + chartH - std::max(hh, Sc(2))), ImVec2(x1, p.y + chartH), U32(w.dayTotals[d] ? V4(S.accent, 0.8f) : V4(S.panel2)), Ink() ? 0.0f : Sc(3));
            ImVec2 ts = ImGui::CalcTextSize(dn[d]);
            dl->AddText(F_Small, F_Small->FontSize, ImVec2((x0 + x1 - ts.x * 0.85f) * 0.5f, p.y + chartH + Sc(4)), U32(V4(S.dim)), dn[d]);
            if (w.dayTotals[d]) {
                std::string t = ShortDur(w.dayTotals[d]);
                ImVec2 tsz = ImGui::CalcTextSize(t.c_str());
                dl->AddText(F_Small, F_Small->FontSize, ImVec2((x0 + x1 - tsz.x * 0.85f) * 0.5f, p.y + chartH - std::max(hh, Sc(2)) - Sc(15)), U32(V4(S.dim)), t.c_str());
            }
        }
        ImGui::Dummy(ImVec2(width, chartH + Sc(24)));
    }
    {   // achievements and goals done that week
        std::vector<std::pair<int64_t, std::string>> done;
        for (auto& g : G) {
            auto it = g_ach.find(g.id);
            if (it != g_ach.end()) for (auto& a : it->second.list) if (a.unlocked && a.unlockedAt >= w.from && a.unlockedAt < w.to) done.push_back({a.unlockedAt, g.name + ":  " + a.name});
            for (auto& gl : g.goals) if (gl.doneAt >= w.from && gl.doneAt < w.to) done.push_back({gl.doneAt, g.name + ":  " + gl.text + "  (your goal)"});
        }
        if (!done.empty()) {
            std::sort(done.rbegin(), done.rend());
            SectionLabel(Fmt("UNLOCKED  %d", (int)done.size()).c_str());
            ImGui::PushFont(F_Small);
            for (size_t i = 0; i < done.size() && i < 8; i++) ImGui::TextUnformatted(done[i].second.c_str());
            if (done.size() > 8) ImGui::TextDisabled("+ %d more", (int)done.size() - 8);
            ImGui::PopFont();
            ImGui::Dummy(ImVec2(0, Sc(6)));
        }
    }
    if (AccentButton("Close", ImVec2(Sc(110), 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

static void DrawReinstallPrompt() {
    if (g_openReinstall) { ImGui::OpenPopup("Reinstalled?"); g_openReinstall = false; }
    BeginModalCentered(Sc(540));
    if (!ImGui::BeginPopupModal("Reinstalled?", nullptr, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) return;
    Game* g = FindGame(g_reinstall.gameId);
    if (!g) { g_reinstall = ReinstallAsk(); ImGui::CloseCurrentPopup(); ImGui::EndPopup(); return; }
    ImGui::PushTextWrapPos(Sc(500));
    ImGui::PushFont(F_Bold);
    ImGui::TextWrapped("%s is running from a new place", g->name.c_str());
    ImGui::PopFont();
    ImGui::Dummy(ImVec2(0, Sc(4)));
    ImGui::TextWrapped(g->archivedAt ? "It's in your Archived games and its old files are gone - looks like you reinstalled it."
                                     : "Its old .exe can't be found anymore - looks like it was moved or reinstalled.");
    ImGui::TextDisabled("Now: %s", W2U(g_reinstall.path).c_str());
    ImGui::PopTextWrapPos();
    ImGui::Dummy(ImVec2(0, Sc(8)));
    if (AccentButton(g->archivedAt ? "Move back to library & track it" : "Track it there")) { ApplyReinstall(true, false); ImGui::CloseCurrentPopup(); }
    ImGui::SameLine();
    if (ImGui::Button("Not now")) { ApplyReinstall(false, false); ImGui::CloseCurrentPopup(); }
    ImGui::SameLine();
    if (ImGui::Button("Don't ask for this game")) { ApplyReinstall(false, true); ImGui::CloseCurrentPopup(); }
    ImGui::PushFont(F_Small);
    ImGui::TextDisabled("Its playtime, sessions, notes and recordings all stay with it.");
    ImGui::PopFont();
    ImGui::EndPopup();
}

// Game themes (beta): a game's page takes on that game - its colours from its art, and (from what kind of game it is)
// button shapes to match. Without a game theme, the page can still borrow the cover's colour (Settings > Looks).
// The colours glide over instead of jumping; yours are what gets saved, and Settings always shows yours.
// The game's colours glide in a palette of their own (g_pal); only the game page uses it (DrawMain),
// the list on the left and every window keep your own look.
static float g_pal[6][3];                 // accent, bg, panel, panel2, text, dim - what the game page shows now
static bool  g_palInit = false, g_palActive = false, g_palMoving = false;
static DesignFonts* g_dFonts = nullptr;   // the open game's typefaces, when they're ready
static void TickAccent() {
    static ULONGLONG last = GetTickCount64();
    ULONGLONG now = GetTickCount64();
    float dt = std::min(0.1f, (now - last) / 1000.0f); last = now;
    bool settingsOpen = g_settingsVisible || g_openSettings;
    float user[6][3]; memcpy(user[0], S.accent, 12); for (int i = 0; i < 5; i++) memcpy(user[i + 1], ColPtr(i), 12);
    if (!g_palInit) { memcpy(g_pal, user, sizeof(g_pal)); g_palInit = true; }
    auto setDesign = [](int d) {
        g_design = d;
        g_dFonts = GetDesignFonts(d);
    };
    Game* sg = (!settingsOpen && !g_showHome) ? FindGame(g_selectedId) : nullptr;
    bool themed = sg && S.gameThemes && sg->themeMode != 0;
    int want = 0; bool fromArt = true;
    if (themed && S.gameThemeShapes) {
        if (sg->themeMode > 0 && sg->themeMode < kDesignCount) { want = sg->themeMode; fromArt = !kDesigns[want].fixedPal; }
        else want = AutoDesign(*sg, &fromArt);
    }
    setDesign(want);
    float tgt[6][3]; memcpy(tgt, user, sizeof(tgt));
    const float (*pal)[3] = nullptr;
    if (themed) {
        if (want && kDesigns[want].fixedPal && (!fromArt || !sg->hasThPal)) pal = kDesigns[want].pal;
        else if (sg->hasThPal) pal = sg->thPal;
    }
    if (pal) memcpy(tgt, pal, sizeof(tgt));
    else if (sg && S.autoAccent && sg->hasCoverAccent) memcpy(tgt[0], sg->coverAccent, 12);
    if (settingsOpen) memcpy(g_pal, user, sizeof(g_pal));            // Settings: yours, straight away
    float k = std::min(1.0f, dt * 7.0f), d = 0, du = 0;
    for (int c = 0; c < 6; c++) for (int i = 0; i < 3; i++) {
        float diff = tgt[c][i] - g_pal[c][i];
        if (fabsf(diff) > 0.0007f) g_pal[c][i] += diff * k; else g_pal[c][i] = tgt[c][i];
        d += fabsf(tgt[c][i] - g_pal[c][i]); du += fabsf(g_pal[c][i] - user[c][i]);
    }
    g_palActive = du > 0.004f; g_palMoving = d > 0.004f;
}

// The game page in the game's own look - its colours, typefaces, buttons and backdrop - while the list on
// the left and every window around it keep yours. Your colours stay what gets saved.
static void DrawMain() {
    if (!g_palActive && !g_design) { DrawMainInner(); return; }
    float keep[6][3]; memcpy(keep[0], S.accent, 12); for (int i = 0; i < 5; i++) memcpy(keep[i + 1], ColPtr(i), 12);
    bool keepAO = g_accentOverridden, keepCO = g_colsOverridden;
    float keepUA[3]; memcpy(keepUA, g_userAccent, 12); float keepUC[5][3]; memcpy(keepUC, g_userCols, sizeof(keepUC));
    // anything saved meanwhile saves yours
    memcpy(g_userAccent, UserAccent(), 12); for (int i = 0; i < 5; i++) memcpy(g_userCols[i], UserCol(i), 12);
    g_accentOverridden = true; g_colsOverridden = true;
    ImGuiStyle userStyle = ImGui::GetStyle();
    memcpy(S.accent, g_pal[0], 12); for (int i = 0; i < 5; i++) memcpy(ColPtr(i), g_pal[i + 1], 12);
    g_buildDesignStyle = true; BuildStyle(); g_buildDesignStyle = false;
    ImFont* uf[7] = {F_Body, F_Small, F_Bold, F_Title, F_Huge, F_Display, F_Num};
    bool df = g_design && g_dFonts;
    ImFont** g_dFont = df ? g_dFonts->f : nullptr;
    if (df) { F_Body = g_dFont[0]; F_Small = g_dFont[1]; F_Bold = g_dFont[2]; F_Title = g_dFont[3]; F_Huge = g_dFont[4]; F_Display = g_dFont[5]; F_Num = g_dFont[6]; ImGui::PushFont(F_Body); }
    GImButtonFrameHook = g_design ? DesignButton : nullptr;
    GImButtonLabelHook = g_design ? DesignButtonLabel : nullptr;
    {   // the page's own background and effect
        ImVec2 a = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
        ImVec2 b(a.x + (g_mainW > 0 ? g_mainW : av.x), a.y + av.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(V4(S.bg, g_bgActive ? 0.80f : 1.0f)));
        dl->PushClipRect(a, b, true); DesignBackdrop(dl, a, b); dl->PopClipRect();
    }
    DrawMainInner();
    GImButtonFrameHook = nullptr; GImButtonLabelHook = nullptr;
    if (df) { ImGui::PopFont(); F_Body = uf[0]; F_Small = uf[1]; F_Bold = uf[2]; F_Title = uf[3]; F_Huge = uf[4]; F_Display = uf[5]; F_Num = uf[6]; }
    memcpy(S.accent, keep[0], 12); for (int i = 0; i < 5; i++) memcpy(ColPtr(i), keep[i + 1], 12);
    g_accentOverridden = keepAO; g_colsOverridden = keepCO; memcpy(g_userAccent, keepUA, 12); memcpy(g_userCols, keepUC, sizeof(keepUC));
    ImGui::GetStyle() = userStyle;
}

static void DrawUI() {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::Begin("##root", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                    ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar);
    ImGui::PopStyleVar(3);

    // wallpaper: your picture, or the selected game's banner, dimmed with the theme colour
    g_bgActive = false;
    if (S.bgMode && S.look == LOOK_ORIGINAL) {
        static std::string loadedPath; static ID3D11ShaderResourceView* wall = nullptr; static int ww = 0, wh = 0;
        ID3D11ShaderResourceView* tex = nullptr; int tw = 0, th = 0;
        if (S.bgMode == 1 && !S.bgImage.empty()) {
            if (loadedPath != S.bgImage) {
                if (wall) { TrashTexture(wall); wall = nullptr; }
                loadedPath = S.bgImage;
                std::error_code ec;
                if (fs::exists(U2W(S.bgImage), ec)) wall = LoadImageTexture(U2W(S.bgImage), ww, wh, 2560);
            }
            tex = wall; tw = ww; th = wh;
        } else if (S.bgMode == 2) {
            if (Game* sg = FindGame(g_selectedId)) { EnsureArt(*sg); tex = sg->bannerTex ? sg->bannerTex : sg->coverTex; tw = sg->bannerTex ? sg->bannerW : sg->coverW; th = sg->bannerTex ? sg->bannerH : sg->coverH; }
        }
        if (tex && tw > 0 && th > 0) {
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            float ar = (float)tw / th, box = vp->Size.x / vp->Size.y;
            ImVec2 uv0(0, 0), uv1(1, 1);
            if (ar > box) { float u = box / ar; uv0.x = (1 - u) * 0.5f; uv1.x = uv0.x + u; } else { float v = ar / box; uv0.y = (1 - v) * 0.5f; uv1.y = uv0.y + v; }
            ImVec2 a = vp->Pos, b(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);
            bdl->AddImage((ImTextureID)(intptr_t)tex, a, b, uv0, uv1);
            bdl->AddRectFilled(a, b, U32(V4(S.bg, S.bgDim)));
            g_bgActive = true;
        }
    }
    ImGuiIO& kio = ImGui::GetIO();
    if (kio.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K, false)) g_openPalette = true;
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && g_showHome == false && (S.gridView || S.look != LOOK_ORIGINAL) && !ImGui::IsAnyItemActive() && !ImGui::GetTopMostPopupModal()) g_showHome = true;

    float side = S.sidebarW > 0 ? Sc(S.sidebarW) : std::clamp(vp->Size.x * 0.27f, Sc(260), Sc(360));
    side = std::min(side, vp->Size.x * 0.6f);
    if (S.look == LOOK_STEAM) {
        LookTopBar(Sc(56));
        g_mainW = 0;
        DrawSidebar(std::min(side, Sc(300)));
        ImGui::SameLine(0, 0);
        DrawMain();
    } else if (S.look == LOOK_EPIC) {
        g_mainW = 0;
        EpicRail(Sc(224));
        ImGui::SameLine(0, 0);
        DrawMain();
    } else if (S.look == LOOK_LEDGER) {
        LookTopBar(Sc(58));
        g_mainW = 0;
        DrawMain();
    } else if (S.look == LOOK_CONSOLE) {
        g_mainW = 0;
        if (g_showHome) ConsoleScreen(); else DrawMain();
    } else if (S.sidebarRight) {
        g_mainW = vp->Size.x - side;
        DrawMain();
        ImGui::SameLine(0, 0);
        DrawSidebar(side);
    } else {
        g_mainW = 0;
        DrawSidebar(side);
        ImGui::SameLine(0, 0);
        DrawMain();
    }
    DrawPalette();

    ProcessAddQueue();
    DrawEditor();
    DrawSaveInspector();
    DrawSaveAchEditor();
    DrawRemoveConfirm();
    DrawRestorePrompt();
    DrawRunningPicker();
    DrawRecordReminder();
    DrawSettings();
    DrawFindSavePopup();
    DrawRestoreSaves();
    DrawConflict();
    DrawScan();
    DrawEmuConfigPopup();
    DrawSwitchEmuPopup();
    DrawDeleteRec();
    DrawRandom();
    DrawDupes();
    DrawSetup();
    DrawWeekly();
    DrawReinstallPrompt();
    DrawMetaPick();
    DrawArchiveAsk();

    ImGui::End();
    DrawRecBar();
    DrawToasts();
}

// ------------------------------------------------------------- D3D / Win32
static void CreateRenderTarget() {
    ID3D11Texture2D* back = nullptr;
    g_pSwapChain->GetBuffer(0, IID_PPV_ARGS(&back));
    if (back) { g_pd3dDevice->CreateRenderTargetView(back, nullptr, &g_mainRenderTargetView); back->Release(); }
}
static void CleanupRenderTarget() {
    if (g_mainRenderTargetView) { g_mainRenderTargetView->Release(); g_mainRenderTargetView = nullptr; }
}
static bool CreateDeviceD3D(HWND hWnd) {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60; sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    UINT flags = 0;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 2, D3D11_SDK_VERSION,
                                               &sd, &g_pSwapChain, &g_pd3dDevice, &fl, &g_pd3dDeviceContext);
    if (hr == DXGI_ERROR_UNSUPPORTED)
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, levels, 2, D3D11_SDK_VERSION,
                                           &sd, &g_pSwapChain, &g_pd3dDevice, &fl, &g_pd3dDeviceContext);
    if (FAILED(hr)) return false;
    CreateRenderTarget();
    return true;
}
static void CleanupDeviceD3D() {
    CleanupRenderTarget();
    if (g_pSwapChain) { g_pSwapChain->Release(); g_pSwapChain = nullptr; }
    if (g_pd3dDeviceContext) { g_pd3dDeviceContext->Release(); g_pd3dDeviceContext = nullptr; }
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
}

static void ApplyTitleBarTheme() {
    BOOL dark = IsLight() ? FALSE : TRUE;
    DwmSetWindowAttribute(g_hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof(dark));
    COLORREF cap = RGB((int)(S.panel[0] * 255), (int)(S.panel[1] * 255), (int)(S.panel[2] * 255));
    DwmSetWindowAttribute(g_hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &cap, sizeof(cap));   // Windows 11 only, ignored elsewhere
}

static void ShowMainWindow() {
    if (!IsWindowVisible(g_hwnd)) ShowWindow(g_hwnd, S.winMax ? SW_SHOWMAXIMIZED : SW_SHOW);
    if (IsIconic(g_hwnd)) ShowWindow(g_hwnd, SW_RESTORE);
    SetForegroundWindow(g_hwnd);
}

static bool g_trayOk = false; static UINT g_msgTaskbarCreated = 0;
static void AddTrayIcon(HINSTANCE hInst) {
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wcscpy_s(g_nid.szTip, L"ANTI OCD - tracking playtime");
    g_trayOk = Shell_NotifyIconW(NIM_ADD, &g_nid) != 0;
    // Explorer (re)starting sends this: at logon ANTI OCD can be up before the taskbar is, and the icon has to be added again
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    ChangeWindowMessageFilterEx(g_hwnd, g_msgTaskbarCreated, MSGFLT_ALLOW, nullptr);     // also reaches it when run as admin
}
// Called every 200 ms: no icon yet (the taskbar wasn't ready) - keep trying; after a minute without one, show the window
// so ANTI OCD is never running where you can't see or reach it
static void TrayRetryTick() {
    static int ticks = 0;
    if (g_trayOk) return;
    if (++ticks % 10 == 0) g_trayOk = Shell_NotifyIconW(NIM_ADD, &g_nid) != 0;
    if (!g_trayOk && ticks == 300 && !IsWindowVisible(g_hwnd)) ShowMainWindow();
}

static void RememberPlacement() {
    WINDOWPLACEMENT wp{}; wp.length = sizeof(wp);
    if (GetWindowPlacement(g_hwnd, &wp)) {
        S.winMax = wp.showCmd == SW_SHOWMAXIMIZED;
        RECT r = wp.rcNormalPosition;
        S.winX = r.left; S.winY = r.top; S.winW = r.right - r.left; S.winH = r.bottom - r.top;
    }
}

static LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam)) return true;
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) { g_trayOk = Shell_NotifyIconW(NIM_ADD, &g_nid) != 0; return 0; }
    switch (msg) {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) return 0;
        g_ResizeWidth = (UINT)LOWORD(lParam);
        g_ResizeHeight = (UINT)HIWORD(lParam);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* mm = (MINMAXINFO*)lParam;
        float s = g_dpiScale;
        mm->ptMinTrackSize.x = (LONG)(900 * s);
        mm->ptMinTrackSize.y = (LONG)(560 * s);
        return 0;
    }
    case WM_DPICHANGED: {
        g_dpiScale = HIWORD(wParam) / 96.0f;
        g_fontsDirty = g_styleDirty = true;
        RECT* r = (RECT*)lParam;
        SetWindowPos(hWnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        return 0;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wParam;
        UINT n = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        for (UINT i = 0; i < n; i++) {
            wchar_t buf[MAX_PATH * 4];
            if (DragQueryFileW(drop, i, buf, MAX_PATH * 4)) g_pendingDrops.push_back(buf);
        }
        DragFinish(drop);
        return 0;
    }
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) return 0;
        break;
    case WM_CLOSE:
        RememberPlacement();
        SaveSettings();
        if (S.closeToTray && !g_quitRequested) {
            ShowWindow(hWnd, SW_HIDE);
            static bool told = false;
            if (!told) {
                told = true;
                g_nid.uFlags = NIF_INFO;
                wcscpy_s(g_nid.szInfoTitle, L"ANTI OCD is still running");
                wcscpy_s(g_nid.szInfo, L"Playtime keeps being tracked. Right-click the tray icon to quit.");
                g_nid.dwInfoFlags = NIIF_INFO;
                Shell_NotifyIconW(NIM_MODIFY, &g_nid);
                g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
            }
            return 0;
        }
        DestroyWindow(hWnd);
        return 0;
    case WM_HOTKEY:
        if (wParam == 0xA0C) { RecHotkey(); BadgeTick(); TrayTick(); }
        else if (wParam == 0xA0D) PauseHotkey();
        else if (wParam == 0xA0E) ShotHotkey();
        return 0;
    case WM_TIMER:
        if (wParam == 0xBAD) { BadgeTick(); TrayTick(); TrayRetryTick(); return 0; }
        break;
    case WM_TRAY:
        if (LOWORD(lParam) == NIN_BALLOONUSERCLICK && g_balloonIsWeekly) { ShowMainWindow(); g_openWeekly = true; }
        else if (LOWORD(lParam) == NIN_BALLOONUSERCLICK && g_balloonOpensApp) ShowMainWindow();
        else if (LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_LBUTTONDBLCLK) ShowMainWindow();
        else if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
            POINT pt; GetCursorPos(&pt);
            HMENU m = CreatePopupMenu();
            // recording: stop it from here (or record the game you're playing)
            RecNow rn = RecState();
            Game* recOffer = nullptr;
            if (rn.state != 0) {
                std::wstring t = (rn.state == 1 ? L"\u25A0  Stop recording (waiting for " : L"\u25A0  Stop recording ") + U2W(rn.name) +
                                 (rn.state == 1 ? L")" : L"  (" + U2W(FmtClock((int64_t)((GetTickCount64() - rn.since) / 1000))) + L")") +
                                 (S.recHotkey && g_hotkeyOk ? L"\t" + U2W(RecHk()) : std::wstring());
                AppendMenuW(m, MF_STRING, 1900, t.c_str());
                AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            } else {
                for (auto& g : G) if (g.running && (!recOffer || g.sessionStart > recOffer->sessionStart)) recOffer = &g;
                if (recOffer) {
                    std::wstring t = L"\u25CF  Record " + U2W(recOffer->name) + (S.recHotkey && g_hotkeyOk ? L"\t" + U2W(RecHk()) : std::wstring());
                    AppendMenuW(m, MF_STRING, 1901, t.c_str());
                    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
                }
            }
            AppendMenuW(m, MF_STRING, ID_TRAY_SHOW, L"Open ANTI OCD");
            // running games
            for (auto& g : G) if (g.running) {
                std::wstring t = L"Playing: " + U2W(g.name) + L" (" + U2W(FmtClock(g.sessionSecs)) + L")";
                AppendMenuW(m, MF_STRING | MF_GRAYED, 0, t.c_str());
            }
            // last played games - launch straight from the tray
            static std::vector<std::string> trayIds;
            trayIds.clear();
            {
                std::vector<Game*> rec;
                for (auto& g : G) if (!g.archivedAt && g.lastPlayed && !g.running) rec.push_back(&g);
                std::sort(rec.begin(), rec.end(), [](Game* a, Game* b) { return a->lastPlayed > b->lastPlayed; });
                if (rec.size() > 6) rec.resize(6);
                if (!rec.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
                for (auto* g : rec) {
                    trayIds.push_back(g->id);
                    std::wstring t = L"Play  " + U2W(g->name);
                    AppendMenuW(m, MF_STRING, 2000 + (UINT)trayIds.size() - 1, t.c_str());
                }
            }
            AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(m, MF_STRING, ID_TRAY_QUIT, L"Quit");
            SetForegroundWindow(hWnd);
            UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hWnd, nullptr);
            DestroyMenu(m);
            std::string offerId = recOffer ? recOffer->id : std::string();
            if (cmd == 1900) RecStopNow();
            else if (cmd == 1901) { if (Game* og = FindGame(offerId)) RecStartNow(*og); }
            else if (cmd == ID_TRAY_SHOW) ShowMainWindow();
            else if (cmd >= 2000 && cmd < 2000 + trayIds.size()) { if (Game* tg = FindGame(trayIds[cmd - 2000])) RequestLaunch(*tg); }
            else if (cmd == ID_TRAY_QUIT) { g_quitRequested = true; PostMessageW(hWnd, WM_CLOSE, 0, 0); }
        }
        return 0;
    case WM_SHOW_APP:
        ShowMainWindow();
        return 0;
    case WM_COPYDATA: {
        auto* cds = (COPYDATASTRUCT*)lParam;
        if (cds && cds->dwData == 1 && cds->lpData && cds->cbData)
            g_pendingPlayId = W2U(std::wstring((const wchar_t*)cds->lpData, cds->cbData / sizeof(wchar_t)));
        return TRUE;
    }
    case WM_ENDSESSION:
        if (wParam) { ResumePausedGame(true); for (auto& g : G) EndSession(g); PerfShutdown(); SaveLibrary(); SaveSettings(); BuiltinRecShutdown(4000); StopObsWorker(5000); }
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

// ------------------------------------------------------------------- main
// ------------------------------------------------------------ crash recorder
// If ANTI OCD ever crashes, write what it was doing and exactly where to crash.log in the data folder, so the cause
// can be found from the build's map file. Nothing is sent anywhere.
static wchar_t g_crashLog[MAX_PATH * 2] = {};
static void CrashW(HANDLE f, const char* fmt, ...) {
    char b[1024]; va_list ap; va_start(ap, fmt); int n = vsnprintf(b, sizeof(b), fmt, ap); va_end(ap);
    if (n > 0) { DWORD w; WriteFile(f, b, (DWORD)std::min(n, (int)sizeof(b) - 1), &w, nullptr); FlushFileBuffers(f); }
}
static void CrashWhere(HANDLE f, DWORD64 pc) {
    HMODULE m = nullptr;
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)pc, &m) && m) {
        wchar_t nm[MAX_PATH] = {}; GetModuleFileNameW(m, nm, MAX_PATH);
        const wchar_t* sl = wcsrchr(nm, L'\\');
        char n8[MAX_PATH] = {}; WideCharToMultiByte(CP_UTF8, 0, sl ? sl + 1 : nm, -1, n8, MAX_PATH, nullptr, nullptr);
        CrashW(f, "  %s+0x%llX\r\n", n8, (unsigned long long)(pc - (DWORD64)m));
    } else CrashW(f, "  0x%llX\r\n", (unsigned long long)pc);
}
static LONG WINAPI CrashRecorder(EXCEPTION_POINTERS* ep) {
    static volatile LONG once = 0;
    if (InterlockedExchange(&once, 1) || !g_crashLog[0]) return EXCEPTION_CONTINUE_SEARCH;
    HANDLE f = CreateFileW(g_crashLog, FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return EXCEPTION_CONTINUE_SEARCH;
    SYSTEMTIME t; GetLocalTime(&t);
    const EXCEPTION_RECORD* er = ep->ExceptionRecord;
    CrashW(f, "==== ANTI OCD crashed %04d-%02d-%02d %02d:%02d:%02d\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    CrashW(f, "exception 0x%08lX", (unsigned long)er->ExceptionCode);
    if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2)
        CrashW(f, " (%s 0x%llX)", er->ExceptionInformation[0] == 1 ? "write to" : er->ExceptionInformation[0] == 8 ? "run at" : "read from", (unsigned long long)er->ExceptionInformation[1]);
    CrashW(f, "\r\nlook %d, settings %s, home %s, game page '%s'\r\nat:\r\n", S.look, g_settingsVisible ? "open" : "closed",
           g_showHome ? "yes" : "no", g_selectedId.size() < 200 ? g_selectedId.c_str() : "");
    CrashWhere(f, (DWORD64)er->ExceptionAddress);
    CrashW(f, "called from:\r\n");
    CONTEXT c = *ep->ContextRecord;
    for (int i = 0; i < 48; i++) {
        DWORD64 img = 0;
        PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(c.Rip, &img, nullptr);
        if (fe) { PVOID hd = nullptr; DWORD64 ef[2] = {}; RtlVirtualUnwind(UNW_FLAG_NHANDLER, img, c.Rip, fe, &c, &hd, ef, nullptr); }
        else {                         // leaf function: the return address is on top of the stack
            MEMORY_BASIC_INFORMATION mi{};
            if (!VirtualQuery((LPCVOID)c.Rsp, &mi, sizeof(mi)) || mi.State != MEM_COMMIT) break;
            c.Rip = *(DWORD64*)c.Rsp; c.Rsp += 8;
        }
        if (!c.Rip) break;
        CrashWhere(f, c.Rip);
    }
    CrashW(f, "\r\n");
    CloseHandle(f);
    return EXCEPTION_CONTINUE_SEARCH;
}

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int) {
    {
        std::wstring lp = (DataDir() / L"crash.log").wstring();
        if (lp.size() < MAX_PATH * 2) wcscpy(g_crashLog, lp.c_str());
        SetUnhandledExceptionFilter(CrashRecorder);
        if (cmdLine && wcsstr(cmdLine, L"--crash-test")) { volatile int* z = nullptr; *z = 1; }
    }
    // "--perf-allow DOMAIN\user": the elevated helper for "Allow FPS measuring" (perf.inc) - does that and exits
    if (cmdLine && wcsstr(cmdLine, L"--perf-allow")) {
        std::wstring c = wcsstr(cmdLine, L"--perf-allow") + 12;
        size_t a = c.find(L'"'), b = a == std::wstring::npos ? std::wstring::npos : c.find(L'"', a + 1);
        std::wstring acc = (a != std::wstring::npos && b != std::wstring::npos) ? c.substr(a + 1, b - a - 1) : std::wstring();
        return acc.empty() ? 1 : PerfAllowMain(acc);
    }
    // "--play <game id>" comes from desktop shortcuts made by ANTI OCD
    std::wstring playId;
    if (cmdLine) {
        std::wstring c = cmdLine;
        size_t pos = c.find(L"--play");
        if (pos != std::wstring::npos) {
            std::wstring rest = c.substr(pos + 6);
            size_t a = rest.find_first_not_of(L" \t\"");
            if (a != std::wstring::npos) {
                size_t b = rest.find_first_of(L" \t\"", a);
                playId = rest.substr(a, b == std::wstring::npos ? std::wstring::npos : b - a);
            }
        }
    }

    // single instance
    HANDLE mutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(kWndClass, nullptr);
        if (cmdLine && wcsstr(cmdLine, L"--tray")) return 0;      // started twice at sign-in: the first one is enough
        if (other) {
            DWORD pid = 0; GetWindowThreadProcessId(other, &pid);
            if (pid) AllowSetForegroundWindow(pid);   // let it bring the reminder to the front
            if (!playId.empty()) {
                COPYDATASTRUCT cds{1, (DWORD)((playId.size() + 1) * sizeof(wchar_t)), (PVOID)playId.c_str()};
                SendMessageW(other, WM_COPYDATA, 0, (LPARAM)&cds);
            } else PostMessageW(other, WM_SHOW_APP, 0, 0);
        }
        return 0;
    }
    bool fromStartup = cmdLine && wcsstr(cmdLine, L"--tray");
    if (!playId.empty()) g_pendingPlayId = W2U(playId);

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    ImGui_ImplWin32_EnableDpiAwareness();

    LoadSettings();
    bool startInTray = (fromStartup && !S.startShow) || !playId.empty();
    if (S.look == LOOK_REMOVED_3) ApplyLook(LOOK_ORIGINAL);      // the Bookshelf look is gone: back to your own colours
    if (S.look) { ApplyLookPalette(S.look); g_showHome = true; }
    g_showHome = S.gridView || S.look != 0;
    LoadLibrary();
    // first start (no data yet): the short setup guide; someone who already has games has clearly set things up
    if (!S.setupDone) { if (G.empty() && R.empty()) g_openSetup = true; else { S.setupDone = true; SaveSettings(); } }

    // Detect Steam Account ID for DSSS/Lime save decryption (RE4 Remake etc.)
    {
        fs::path sr = SteamRoot();
        if (!sr.empty()) {
            fs::path ud = sr / L"userdata";
            std::error_code ec;
            for (auto& e : fs::directory_iterator(ud, fs::directory_options::skip_permission_denied, ec)) {
                if (!e.is_directory(ec)) continue;
                std::string nm = W2U(e.path().filename().wstring());
                uint32_t id = 0;
                for (char c : nm) { if (c < '0' || c > '9') { id = 0; break; } id = id * 10 + (c - '0'); }
                if (id > 0) { sf::g_limeAccountId = id; break; }
            }
        }
    }

    WNDCLASSEXW wc{sizeof(wc)};
    wc.style = CS_CLASSDC; wc.lpfnWndProc = WndProc; wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = kWndClass;
    RegisterClassExW(&wc);

    // make sure the saved position is still on a monitor
    RECT wr{S.winX, S.winY, S.winX + S.winW, S.winY + S.winH};
    int x = S.winX, y = S.winY;
    if (S.winX == CW_USEDEFAULT || !MonitorFromRect(&wr, MONITOR_DEFAULTTONULL)) { x = CW_USEDEFAULT; y = CW_USEDEFAULT; }
    POINT probe{x == CW_USEDEFAULT ? 0 : x, y == CW_USEDEFAULT ? 0 : y};
    g_dpiScale = ImGui_ImplWin32_GetDpiScaleForMonitor(MonitorFromPoint(probe, MONITOR_DEFAULTTOPRIMARY));
    int w = S.winW, h = S.winH;
    if (S.winX == CW_USEDEFAULT) { w = (int)(S.winW * g_dpiScale); h = (int)(S.winH * g_dpiScale); }

    g_hwnd = CreateWindowExW(WS_EX_ACCEPTFILES, kWndClass, kAppName, WS_OVERLAPPEDWINDOW, x, y, w, h, nullptr, nullptr, hInst, nullptr);
    g_dpiScale = ImGui_ImplWin32_GetDpiScaleForHwnd(g_hwnd);
    ApplyTitleBarTheme();

    if (fromStartup) StartupLog("started by Windows");
    bool d3dOk = CreateDeviceD3D(g_hwnd);
    for (int tries = 0; !d3dOk && fromStartup && tries < 30; tries++) {      // at logon the graphics driver can be a little late
        CleanupDeviceD3D(); Sleep(2000); d3dOk = CreateDeviceD3D(g_hwnd);
    }
    if (!d3dOk) {
        CleanupDeviceD3D();
        if (fromStartup) StartupLog("gave up: DirectX 11 wasn't available");
        MessageBoxW(nullptr, L"Could not initialise DirectX 11.", kAppName, MB_ICONERROR);
        return 1;
    }
    AddTrayIcon(hInst);
    RegisterRecHotkey(g_hwnd);
    SetTimer(g_hwnd, 0xBAD, 200, nullptr);        // REC badge + tray while recording
    if (S.startWithWindows) { SetStartWithWindows(true); if (S.startLnk) SetStartupShortcut(true); }   // refresh path in case the exe moved
    CheckWindowsStartedUs(fromStartup);

    if (!startInTray) {
        ShowWindow(g_hwnd, S.winMax ? SW_SHOWMAXIMIZED : SW_SHOWDEFAULT);
        UpdateWindow(g_hwnd);
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    if (S.controller) io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_pd3dDevice, g_pd3dDeviceContext);

    int lastThemeHash = -1;

    ULONGLONG lastInput = GetTickCount64();
    bool done = false;
    while (!done) {
        { auto& io1 = ImGui::GetIO(); for (int k = ImGuiKey_GamepadStart; k <= ImGuiKey_GamepadRStickDown; k++) if (io1.KeysData[k - ImGuiKey_NamedKey_BEGIN].Down) { lastInput = GetTickCount64(); break; } }
        bool visible = IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
        if (!visible) MsgWaitForMultipleObjects(0, nullptr, FALSE, 500, QS_ALLINPUT);
        else if (GetForegroundWindow() != g_hwnd && [] { std::lock_guard<std::mutex> lk(g_toastMx); return g_toasts.empty(); }()) MsgWaitForMultipleObjects(0, nullptr, FALSE, 120, QS_ALLINPUT);

        else if (S.idleSaver && !g_palMoving && GetTickCount64() - lastInput > 1500 && [] { std::lock_guard<std::mutex> lk(g_toastMx); return g_toasts.empty(); }())
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 40, QS_ALLINPUT);      // in front, but nobody's touching it: ~25 pictures a second is plenty

        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if ((msg.message >= WM_MOUSEFIRST && msg.message <= WM_MOUSELAST) || (msg.message >= WM_KEYFIRST && msg.message <= WM_KEYLAST) ||
                (msg.message >= WM_NCMOUSEMOVE && msg.message <= WM_NCXBUTTONDBLCLK) || msg.message == WM_SIZE) lastInput = GetTickCount64();
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) done = true;
        }
        if (done) break;

        TickTracking();
        TickCloudRecovery();
        TickDataAutoBackup();
        TickWeeklySummary();
        TickProductNames();
        TickMeta();
        TickAchievements();
        TickSaveSearch();
        TickExtras();
        TickUpdate();
        TickController();
        TickSaveAchs();
        if (!g_pendingPlayId.empty()) {
            std::string id = g_pendingPlayId; g_pendingPlayId.clear();
            if (!id.empty() && id.back() == '\0') id.pop_back();
            if (Game* g = FindGame(id)) { g_selectedId = g->id; RequestLaunch(*g); }
            else { ShowMainWindow(); PushToast("That shortcut's game isn't in your library anymore", 2); }
        }
        if (!g_pendingDrops.empty()) {
            auto drops = std::move(g_pendingDrops); g_pendingDrops.clear();
            std::vector<std::wstring> exes;
            for (auto& d : drops) if (LowerW(fs::path(d).extension().wstring()) == L".exe") exes.push_back(d);
            if (exes.empty()) PushToast("Drop .exe files to add them as games", 2);
            else if (exes.size() == 1) AddGameFromExe(W2U(exes[0]), true);
            else for (auto& e : exes) AddGameFromExe(W2U(e), false);
        }

        visible = IsWindowVisible(g_hwnd) && !IsIconic(g_hwnd);
        if (!visible) continue;

        if (g_SwapChainOccluded && g_pSwapChain->Present(0, DXGI_PRESENT_TEST) == DXGI_STATUS_OCCLUDED) { Sleep(10); continue; }
        g_SwapChainOccluded = false;

        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            CleanupRenderTarget();
            g_pSwapChain->ResizeBuffers(0, g_ResizeWidth, g_ResizeHeight, DXGI_FORMAT_UNKNOWN, 0);
            g_ResizeWidth = g_ResizeHeight = 0;
            CreateRenderTarget();
        }
        TickAccent();
        if (g_fontsDirty) { BuildFonts(); g_fontsDirty = false; }
        if (g_styleDirty) {
            BuildStyle(); g_styleDirty = false;
            int hsh = (int)(S.panel[0] * 1000 + S.panel[1] * 100 + S.panel[2] * 10 + S.bg[0] * 7);
            if (hsh != lastThemeHash) { ApplyTitleBarTheme(); lastThemeHash = hsh; }
        }

        ImGui_ImplDX11_NewFrame();
        { ImGuiIO& io2 = ImGui::GetIO(); if (S.controller) io2.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad; else io2.ConfigFlags &= ~ImGuiConfigFlags_NavEnableGamepad; }
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();
        DrawUI();
        ImGui::Render();

        const float clear[4] = {S.bg[0], S.bg[1], S.bg[2], 1.0f};
        g_pd3dDeviceContext->OMSetRenderTargets(1, &g_mainRenderTargetView, nullptr);
        g_pd3dDeviceContext->ClearRenderTargetView(g_mainRenderTargetView, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        HRESULT hr = g_pSwapChain->Present(1, 0);
        EmptyTextureTrash();
        g_SwapChainOccluded = (hr == DXGI_STATUS_OCCLUDED);
    }

    // shutdown: close any open sessions so time isn't lost
    for (auto& g : G) { if (g.running) { PollProcesses(); break; } }
    ResumePausedGame(true);      // never leave a game frozen
    PerfShutdown();              // ends the frame-timing session
    for (auto& g : G) if (g.running) EndSession(g);
    SaveLibrary();
    SaveSettings();
    for (int i = 0; i < 50 && g_backupsRunning > 0; i++) Sleep(100);
    BuiltinRecShutdown(8000);   // close the built-in recorder's file properly
    StopObsWorker(8000);   // let a pending "stop recording" reach OBS
    ApplyPendingRestore();

    Shell_NotifyIconW(NIM_DELETE, &g_nid);
    for (auto& g : G) ReleaseIcon(g);
    ReleaseRunningIcons();
    EmptyTextureTrash();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    CleanupDeviceD3D();
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    CoUninitialize();
    if (mutex) { ReleaseMutex(mutex); CloseHandle(mutex); }
    if (g_restoreNow) RestartSelf();
    return 0;
}
