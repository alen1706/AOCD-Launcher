// =========================================================================== GOOGLE DRIVE UPLOAD
// "Upload straight to Google Drive": recordings go to Drive through the Drive API instead of being
// copied into Drive for desktop's folder. Drive for desktop (stream mode) first writes every video
// into its cache on this PC - a second full write of each recording. Uploading only READS the file.
//
// Sign-in: your own Google Cloud "Desktop app" client (Client ID + secret, made once - see Settings).
// The browser opens Google's sign-in page and hands the answer back to a one-time address on this PC
// (http://127.0.0.1:<port>), with PKCE. Only the "drive.file" permission is asked: ANTI OCD can see
// and change only the files and folders it made itself - nothing else in your Drive.
//
// Each video: resumable upload in 32 MB pieces (a dropped connection continues where it stopped),
// then Drive's MD5 of the file is compared with this PC's. Only when size and MD5 match does the
// video on this PC go to the Recycle Bin (or get deleted - your choice).

static const wchar_t* kGdPrefix = L"gdrive:";
static bool IsGdPath(const std::wstring& p) { return _wcsnicmp(p.c_str(), kGdPrefix, 7) == 0; }

struct GdCreds { std::string clientId, secret, refresh, folder; int after = 0; };
static std::mutex       g_gdMx;
static GdCreds          g_gdCreds;                       // copied from S every frame (the uploader runs on its own thread)
static std::string      g_gdAccess;  static ULONGLONG g_gdAccessUntil = 0;
static std::map<std::string, std::string> g_gdFolderIds; // "ANTI OCD Recordings/Game" -> Drive folder id
static std::atomic<bool> g_gdSigningIn{false}, g_gdCancelSignIn{false};
struct GdSignInResult { bool done = false, ok = false, full = false; std::string refresh, email, err; };
static GdSignInResult   g_gdResult;                      // handed to the UI thread (settings are saved there)
static std::string      g_gdRootId;                      // the Drive folder's id, for "Open in Google Drive"

// ---------------------------------------------------------------- small helpers
static std::string B64Url(const unsigned char* p, size_t n) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string o;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        o += t[v >> 18 & 63]; o += t[v >> 12 & 63];
        if (i + 1 < n) o += t[v >> 6 & 63];
        if (i + 2 < n) o += t[v & 63];
    }
    return o;
}
static std::string B64UrlDecode(std::string s) {
    for (auto& c : s) { if (c == '-') c = '+'; else if (c == '_') c = '/'; }
    while (s.size() % 4) s += '=';
    DWORD n = 0;
    if (!CryptStringToBinaryA(s.c_str(), (DWORD)s.size(), CRYPT_STRING_BASE64, nullptr, &n, nullptr, nullptr)) return "";
    std::string o(n, '\0');
    CryptStringToBinaryA(s.c_str(), (DWORD)s.size(), CRYPT_STRING_BASE64, (BYTE*)o.data(), &n, nullptr, nullptr);
    o.resize(n);
    return o;
}
struct Hasher {                                           // BCrypt MD5 / SHA-256, fed in pieces
    BCRYPT_ALG_HANDLE alg = nullptr; BCRYPT_HASH_HANDLE h = nullptr;
    explicit Hasher(LPCWSTR id) { if (BCryptOpenAlgorithmProvider(&alg, id, nullptr, 0) == 0) BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0); }
    ~Hasher() { if (h) BCryptDestroyHash(h); if (alg) BCryptCloseAlgorithmProvider(alg, 0); }
    void Add(const void* p, size_t n) { if (h) BCryptHashData(h, (PUCHAR)p, (ULONG)n, 0); }
    std::string Bytes() {
        DWORD len = 0, got = 0; BCryptGetProperty(alg, BCRYPT_HASH_LENGTH, (PUCHAR)&len, sizeof(len), &got, 0);
        std::string o(len, '\0'); if (h) BCryptFinishHash(h, (PUCHAR)o.data(), len, 0); return o;
    }
    std::string Hex() { std::string b = Bytes(), o; char x[3]; for (unsigned char c : b) { snprintf(x, 3, "%02x", c); o += x; } return o; }
};
static std::string RandomUrlSafe(int bytes) {
    std::vector<unsigned char> b(bytes);
    BCryptGenRandom(nullptr, b.data(), (ULONG)b.size(), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return B64Url(b.data(), b.size());
}
static std::string GdQ(const std::string& s) {           // a value inside a Drive search: 'it\'s'
    std::string o; for (char c : s) { if (c == '\'' || c == '\\') o += '\\'; o += c; } return o;
}
static GdCreds GdGetCreds() { std::lock_guard<std::mutex> lk(g_gdMx); return g_gdCreds; }
// Signed in, with enough access for the chosen folder (whole Drive for your existing folder)
static bool GdSignedIn() { return !S.gdRefresh.empty() && (!S.gdFull || S.gdSignedFull); }
// The Drive folder, inside My Drive. Your existing folder = where Drive for desktop put them (from that folder's path).
static std::wstring GdFolderPath() {
    std::string f;
    if (S.gdFull) {
        f = S.gdFolderFull;
        if (f.empty()) {
            std::wstring cd = !S.cloudDir.empty() ? ExpandEnv(U2W(S.cloudDir)) : DetectGoogleDriveCached();
            std::wstring low = LowerW(cd);
            for (const wchar_t* n : {L"\\my drive\\", L"\\meine ablage\\", L"\\mon drive\\", L"\\mi unidad\\", L"\\il mio drive\\"}) {
                size_t i = low.find(n);
                if (i != std::wstring::npos) { f = W2U(cd.substr(i + wcslen(n))); break; }
            }
            if (f.empty()) f = "ANTI OCD";
        }
    } else f = S.gdFolder.empty() ? std::string("ANTI OCD Recordings") : S.gdFolder;
    std::wstring out;                                    // each part made a valid name, "/" or "\" between parts
    for (auto& part : fs::path(U2W(f))) {
        std::wstring s = part.wstring();
        if (s.empty() || s == L"\\" || s == L"/") continue;
        if (!out.empty()) out += L"\\";
        out += U2W(SanitizeFileName(W2U(s)));
    }
    return out.empty() ? L"ANTI OCD" : out;
}

// Test hook: AOCD_GD_TEST=http://127.0.0.1:port sends every Google request to a stand-in server
static std::string GdUrl(std::string u) {
    static std::string base = [] { wchar_t b[256]; DWORD n = GetEnvironmentVariableW(L"AOCD_GD_TEST", b, 256); return n && n < 256 ? W2U(b) : std::string(); }();
    if (base.empty()) return u;
    for (const char* h : {"https://www.googleapis.com", "https://oauth2.googleapis.com", "https://accounts.google.com"})
        if (u.rfind(h, 0) == 0) return base + u.substr(strlen(h));
    return u;
}
// One HTTP request with a body taken from memory, returning the response headers too (WinHTTP).
struct GdResp { int status = 0; std::string body, err, location, range; };
static GdResp GdHttp(const wchar_t* method, const std::string& url, const std::vector<std::wstring>& headers,
                     const void* body, DWORD bodyLen, DWORD timeoutMs = 30000,
                     const std::function<bool(DWORD)>& onSent = nullptr) {       // onSent(bytes so far): false = stop
    GdResp r;
    std::wstring wurl = U2W(GdUrl(url));
    URL_COMPONENTS uc{}; uc.dwStructSize = sizeof(uc);
    std::vector<wchar_t> host(256), path(8192), extra(8192);
    uc.lpszHostName = host.data(); uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path.data(); uc.dwUrlPathLength = 8192;
    uc.lpszExtraInfo = extra.data(); uc.dwExtraInfoLength = 8192;
    if (!WinHttpCrackUrl(wurl.c_str(), 0, 0, &uc)) { r.err = "bad address"; return r; }
    HINTERNET ses = WinHttpOpen(L"ANTI OCD", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!ses) { r.err = "no internet access"; return r; }
    WinHttpSetTimeouts(ses, 15000, 15000, (int)timeoutMs, (int)timeoutMs);
    HINTERNET con = WinHttpConnect(ses, host.data(), uc.nPort, 0);
    std::wstring obj = std::wstring(path.data()) + extra.data();
    HINTERNET req = con ? WinHttpOpenRequest(con, method, obj.c_str(), nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                             uc.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0) : nullptr;
    if (!req) { r.err = "can't connect"; if (con) WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return r; }
    // Drive answers every piece of an upload with "308" and no address. Windows takes a 308 for a redirect, finds
    // nowhere to go and throws the answer away (error 12156) - so redirects are off: we want to see it ourselves.
    DWORD noRedir = WINHTTP_DISABLE_REDIRECTS;
    WinHttpSetOption(req, WINHTTP_OPTION_DISABLE_FEATURE, &noRedir, sizeof(noRedir));
    std::wstring hdr; for (auto& h : headers) hdr += h + L"\r\n";
    LPCWSTR hp = hdr.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : hdr.c_str(); DWORD hn = hdr.empty() ? 0 : (DWORD)-1L;
    bool ok;
    if (onSent && bodyLen) {                              // in slices, so the progress moves and "Stop" works right away
        ok = WinHttpSendRequest(req, hp, hn, WINHTTP_NO_REQUEST_DATA, 0, bodyLen, 0);
        for (DWORD at = 0; ok && at < bodyLen;) {
            DWORD n = std::min<DWORD>(512 * 1024, bodyLen - at), put = 0;
            ok = WinHttpWriteData(req, (const char*)body + at, n, &put) && put > 0;
            at += put;
            if (ok && !onSent(at)) { WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses); r.err = "stopped"; return r; }
        }
        ok = ok && WinHttpReceiveResponse(req, nullptr);
    } else ok = WinHttpSendRequest(req, hp, hn, bodyLen ? (LPVOID)body : WINHTTP_NO_REQUEST_DATA, bodyLen, bodyLen, 0)
                && WinHttpReceiveResponse(req, nullptr);
    if (!ok) { DWORD e = GetLastError(); r.err = e == ERROR_WINHTTP_TIMEOUT ? "timed out" : "no answer from Google (internet down?) - error " + std::to_string(e); }
    else {
        DWORD code = 0, sz = sizeof(code);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &code, &sz, WINHTTP_NO_HEADER_INDEX);
        r.status = (int)code;
        auto header = [&](const wchar_t* name) {
            DWORD n = 0;
            WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, name, WINHTTP_NO_OUTPUT_BUFFER, &n, WINHTTP_NO_HEADER_INDEX);
            if (!n) return std::string();
            std::wstring v(n / sizeof(wchar_t) + 1, L'\0');
            if (!WinHttpQueryHeaders(req, WINHTTP_QUERY_CUSTOM, name, v.data(), &n, WINHTTP_NO_HEADER_INDEX)) return std::string();
            v.resize(n / sizeof(wchar_t));
            return W2U(v);
        };
        r.location = header(L"Location"); r.range = header(L"Range");
        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(req, &avail) || avail == 0) break;
            size_t old = r.body.size(); r.body.resize(old + avail);
            DWORD got = 0;
            if (!WinHttpReadData(req, &r.body[old], avail, &got)) { r.body.resize(old); break; }
            r.body.resize(old + got);
            if (r.body.size() > 4u * 1024 * 1024) break;
        }
    }
    WinHttpCloseHandle(req); WinHttpCloseHandle(con); WinHttpCloseHandle(ses);
    return r;
}
// gdrive.log: every Google answer that wasn't a plain success (and each upload's start / end), to see why something failed
static void GdLog(const std::string& line) {
    static std::mutex mx; std::lock_guard<std::mutex> lk(mx);
    fs::path p = DataDir() / L"gdrive.log";
    std::error_code ec;
    if (fs::file_size(p, ec) > 2u * 1024 * 1024) fs::rename(p, DataDir() / L"gdrive.old.log", ec);
    SYSTEMTIME t; GetLocalTime(&t);
    char ts[32]; snprintf(ts, sizeof(ts), "%04d-%02d-%02d %02d:%02d:%02d  ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    FILE* f = _wfopen(p.c_str(), L"ab");
    if (f) { std::string l = ts + line + "\r\n"; fwrite(l.data(), 1, l.size(), f); fclose(f); }
}
static std::string GdBrief(const GdResp& r) {             // for the log: status + Google's message, one line
    std::string b = r.body.substr(0, 400);
    for (auto& c : b) if (c == '\r' || c == '\n') c = ' ';
    return "status " + std::to_string(r.status) + (r.err.empty() ? "" : " (" + r.err + ")") + (b.empty() ? "" : "  " + b);
}
static std::string GdErrText(const GdResp& r) {
    if (!r.err.empty()) return r.err;
    try { auto j = json::parse(r.body); if (j.contains("error")) {
        if (j["error"].is_object()) return j["error"].value("message", std::string("error ") + std::to_string(r.status));
        return j.value("error_description", j["error"].get<std::string>()); } } catch (...) {}
    return "Google answered " + std::to_string(r.status);
}

// ---------------------------------------------------------------- access token (from the saved sign-in)
static bool GdToken(std::string& tok, std::string& err, bool forceNew = false) {
    {
        std::lock_guard<std::mutex> lk(g_gdMx);
        if (!forceNew && !g_gdAccess.empty() && GetTickCount64() < g_gdAccessUntil) { tok = g_gdAccess; return true; }
    }
    GdCreds c = GdGetCreds();
    if (c.refresh.empty()) { err = "not signed in to Google"; g_gdNeedSignIn = true; return false; }
    std::string body = "client_id=" + UrlEnc(c.clientId) + "&client_secret=" + UrlEnc(c.secret) +
                       "&refresh_token=" + UrlEnc(c.refresh) + "&grant_type=refresh_token";
    GdResp r = GdHttp(L"POST", "https://oauth2.googleapis.com/token", {L"Content-Type: application/x-www-form-urlencoded"}, body.data(), (DWORD)body.size());
    if (r.status == 200) {
        try {
            auto j = json::parse(r.body);
            std::lock_guard<std::mutex> lk(g_gdMx);
            g_gdAccess = j.value("access_token", std::string());
            g_gdAccessUntil = GetTickCount64() + (ULONGLONG)std::max(60, j.value("expires_in", 3600) - 120) * 1000;
            tok = g_gdAccess;
            return !tok.empty();
        } catch (...) {}
    }
    if (r.status == 400 || r.status == 401) {           // invalid_grant: the sign-in ran out (7 days in "Testing") or was removed
        g_gdNeedSignIn = true;
        err = "Google wants you to sign in again";
        return false;
    }
    err = GdErrText(r);
    return false;
}
static std::wstring GdAuth(const std::string& tok) { return L"Authorization: Bearer " + U2W(tok); }

// ---------------------------------------------------------------- sign in (browser + one-time local address)
static void GdSignInThread(GdCreds c, bool full) {
    GdSignInResult res; res.full = full;
    auto finish = [&](bool ok, const std::string& err) {
        res.done = true; res.ok = ok; res.err = err;
        std::lock_guard<std::mutex> lk(g_gdMx); g_gdResult = res;
        g_gdSigningIn = false;
    };
    WSADATA wd; WSAStartup(MAKEWORD(2, 2), &wd);
    SOCKET ls = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{}; a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK); a.sin_port = 0;
    int alen = sizeof(a);
    if (ls == INVALID_SOCKET || bind(ls, (sockaddr*)&a, sizeof(a)) != 0 || listen(ls, 4) != 0 || getsockname(ls, (sockaddr*)&a, &alen) != 0) {
        if (ls != INVALID_SOCKET) closesocket(ls);
        WSACleanup(); finish(false, "couldn't open a local address for the sign-in"); return;
    }
    std::string redirect = "http://127.0.0.1:" + std::to_string(ntohs(a.sin_port));
    std::string verifier = RandomUrlSafe(48), state = RandomUrlSafe(16);
    Hasher sha(BCRYPT_SHA256_ALGORITHM); sha.Add(verifier.data(), verifier.size());
    std::string dig = sha.Bytes();
    std::string challenge = B64Url((const unsigned char*)dig.data(), dig.size());
    std::string url = "https://accounts.google.com/o/oauth2/v2/auth?client_id=" + UrlEnc(c.clientId) +
                      "&redirect_uri=" + UrlEnc(redirect) + "&response_type=code" +
                      "&scope=" + UrlEnc(std::string(full ? "https://www.googleapis.com/auth/drive" : "https://www.googleapis.com/auth/drive.file") + " openid email") +
                      "&code_challenge=" + challenge + "&code_challenge_method=S256" +
                      "&access_type=offline&prompt=consent&state=" + state;
    if (GdUrl(url) != url) std::thread([url] { GdHttp(L"GET", url, {}, nullptr, 0); }).detach();   // test: the stand-in "browser"
    else ShellExecuteW(nullptr, L"open", U2W(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);

    std::string code, err;
    ULONGLONG until = GetTickCount64() + 5 * 60 * 1000;
    while (code.empty() && err.empty()) {
        if (g_gdCancelSignIn) { err = "cancelled"; break; }
        if (GetTickCount64() > until) { err = "no answer from the browser within 5 minutes"; break; }
        fd_set fs1; FD_ZERO(&fs1); FD_SET(ls, &fs1);
        timeval tv{0, 300000};
        if (select(0, &fs1, nullptr, nullptr, &tv) <= 0) continue;
        SOCKET cs = accept(ls, nullptr, nullptr);
        if (cs == INVALID_SOCKET) continue;
        DWORD rto = 5000; setsockopt(cs, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rto, sizeof(rto));
        std::string req; char buf[4096];
        while (req.find("\r\n\r\n") == std::string::npos && req.size() < 65536) {
            int n = recv(cs, buf, sizeof(buf), 0);
            if (n <= 0) break;
            req.append(buf, n);
        }
        std::string line = req.substr(0, req.find("\r\n"));     // GET /?state=..&code=.. HTTP/1.1
        size_t q = line.find('?'), sp = line.rfind(' ');
        std::map<std::string, std::string> params;
        if (q != std::string::npos && sp != std::string::npos && sp > q) {
            std::string qs = line.substr(q + 1, sp - q - 1);
            for (size_t i = 0; i <= qs.size();) {
                size_t e = qs.find('&', i); if (e == std::string::npos) e = qs.size();
                std::string kv = qs.substr(i, e - i); size_t eq = kv.find('=');
                std::string k = kv.substr(0, eq), v = eq == std::string::npos ? "" : kv.substr(eq + 1), d;
                for (size_t x = 0; x < v.size(); x++) {
                    if (v[x] == '%' && x + 2 < v.size()) { d += (char)strtol(v.substr(x + 1, 2).c_str(), nullptr, 16); x += 2; }
                    else d += v[x] == '+' ? ' ' : v[x];
                }
                params[k] = d; i = e + 1;
            }
        }
        bool ours = params.count("state") && params["state"] == state;
        std::string page;
        if (ours && params.count("code")) { code = params["code"]; page = "ANTI OCD is signed in to Google Drive. You can close this tab."; }
        else if (ours && params.count("error")) { err = params["error"] == "access_denied" ? "you didn't allow access" : params["error"]; page = "Sign-in didn't finish: " + err + ". You can close this tab."; }
        else page = "";                                          // the browser asking for /favicon.ico etc.
        std::string html = "<!doctype html><meta charset=utf-8><title>ANTI OCD</title><body style=\"font:16px Segoe UI,sans-serif;"
                           "background:#141414;color:#eee;display:flex;align-items:center;justify-content:center;height:90vh\">" + page + "</body>";
        std::string resp = std::string(page.empty() ? "HTTP/1.1 404 Not Found" : "HTTP/1.1 200 OK") +
                           "\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\nContent-Length: " + std::to_string(html.size()) + "\r\n\r\n" + html;
        send(cs, resp.data(), (int)resp.size(), 0);
        shutdown(cs, SD_SEND); Sleep(50); closesocket(cs);
    }
    closesocket(ls); WSACleanup();
    if (code.empty()) { finish(false, err); return; }

    std::string body = "code=" + UrlEnc(code) + "&client_id=" + UrlEnc(c.clientId) + "&client_secret=" + UrlEnc(c.secret) +
                       "&redirect_uri=" + UrlEnc(redirect) + "&grant_type=authorization_code&code_verifier=" + verifier;
    GdResp r = GdHttp(L"POST", "https://oauth2.googleapis.com/token", {L"Content-Type: application/x-www-form-urlencoded"}, body.data(), (DWORD)body.size());
    if (r.status != 200) { finish(false, GdErrText(r)); return; }
    try {
        auto j = json::parse(r.body);
        res.refresh = j.value("refresh_token", std::string());
        std::string idt = j.value("id_token", std::string());
        size_t p1 = idt.find('.'), p2 = idt.find('.', p1 + 1);
        if (p1 != std::string::npos && p2 != std::string::npos)
            try { res.email = json::parse(B64UrlDecode(idt.substr(p1 + 1, p2 - p1 - 1))).value("email", std::string()); } catch (...) {}
        {
            std::lock_guard<std::mutex> lk(g_gdMx);
            g_gdAccess = j.value("access_token", std::string());
            g_gdAccessUntil = GetTickCount64() + (ULONGLONG)std::max(60, j.value("expires_in", 3600) - 120) * 1000;
        }
        if (res.refresh.empty()) { finish(false, "Google didn't give a lasting sign-in - try again"); return; }
    } catch (...) { finish(false, "Google's answer couldn't be read"); return; }
    finish(true, "");
}
static void GdStartSignIn() {
    if (g_gdSigningIn) return;
    GdCreds c = GdGetCreds();
    if (c.clientId.empty() || c.secret.empty()) { PushToast("Fill in the Client ID and Client secret first (Settings > Recording > Google Drive)", 2); return; }
    g_gdSigningIn = true; g_gdCancelSignIn = false;
    PushToast("Opening Google's sign-in page in your browser...", 0);
    std::thread(GdSignInThread, c, S.gdFull).detach();
}
static void GdSignOut() {
    std::string rt = S.gdRefresh;
    S.gdRefresh.clear(); S.gdEmail.clear(); S.gdSignedFull = false; SaveSettings();
    { std::lock_guard<std::mutex> lk(g_gdMx); g_gdAccess.clear(); g_gdAccessUntil = 0; g_gdFolderIds.clear(); g_gdCreds.refresh.clear(); }
    if (!rt.empty()) std::thread([rt]() {                // also tell Google to forget this sign-in
        std::string b = "token=" + UrlEnc(rt);
        GdHttp(L"POST", "https://oauth2.googleapis.com/revoke", {L"Content-Type: application/x-www-form-urlencoded"}, b.data(), (DWORD)b.size());
    }).detach();
    PushToast("Signed out of Google Drive", 1);
}

// ---------------------------------------------------------------- Drive folders + files
static std::vector<std::string> GdSegments(const std::wstring& dir) {   // "gdrive:\A\B" -> {A, B}
    std::vector<std::string> out;
    std::wstring rest = dir.substr(7);
    for (auto& part : fs::path(rest)) { std::wstring s = part.wstring(); if (s.empty() || s == L"\\" || s == L"/") continue; out.push_back(W2U(s)); }
    return out;
}
static bool GdFindFolder(const std::string& tok, const std::string& parent, const std::string& name, std::string& id, std::string& err) {
    std::string q = "name = '" + GdQ(name) + "' and mimeType = 'application/vnd.google-apps.folder' and '" + parent + "' in parents and trashed = false";
    GdResp r = GdHttp(L"GET", "https://www.googleapis.com/drive/v3/files?spaces=drive&fields=files(id)&q=" + UrlEnc(q), {GdAuth(tok)}, nullptr, 0);
    if (r.status != 200) { err = GdErrText(r); return false; }
    try { auto j = json::parse(r.body); if (!j["files"].empty()) id = j["files"][0].value("id", std::string()); } catch (...) { err = "bad answer"; return false; }
    return true;
}
static bool GdFolderFor(const std::string& tok, const std::wstring& dir, std::string& id, std::string& err) {
    auto segs = GdSegments(dir);
    std::string parent = "root", key;
    for (size_t i = 0; i < segs.size(); i++) {
        key += (i ? "/" : "") + segs[i];
        {
            std::lock_guard<std::mutex> lk(g_gdMx);
            auto it = g_gdFolderIds.find(key);
            if (it != g_gdFolderIds.end()) { parent = it->second; if (i == 0) g_gdRootId = parent; continue; }
        }
        std::string found;
        if (!GdFindFolder(tok, parent, segs[i], found, err)) return false;
        if (found.empty()) {                              // make it
            std::string meta = "{\"name\":\"" + JsonEsc(segs[i]) + "\",\"mimeType\":\"application/vnd.google-apps.folder\",\"parents\":[\"" + parent + "\"]}";
            GdResp r = GdHttp(L"POST", "https://www.googleapis.com/drive/v3/files?fields=id", {GdAuth(tok), L"Content-Type: application/json; charset=UTF-8"}, meta.data(), (DWORD)meta.size());
            if (r.status != 200) { err = "couldn't make the folder " + segs[i] + " in Drive: " + GdErrText(r); return false; }
            try { found = json::parse(r.body).value("id", std::string()); } catch (...) {}
            if (found.empty()) { err = "couldn't make the folder " + segs[i] + " in Drive"; return false; }
        }
        std::lock_guard<std::mutex> lk(g_gdMx);
        g_gdFolderIds[key] = found; parent = found;
        if (i == 0) g_gdRootId = found;
    }
    id = parent;
    return true;
}
struct GdFile { std::string id, md5; uint64_t size = 0; };
static bool GdFilesNamed(const std::string& tok, const std::string& folder, const std::string& name, std::vector<GdFile>& out, std::string& err) {
    std::string q = "name = '" + GdQ(name) + "' and '" + folder + "' in parents and trashed = false";
    GdResp r = GdHttp(L"GET", "https://www.googleapis.com/drive/v3/files?spaces=drive&fields=files(id,size,md5Checksum)&q=" + UrlEnc(q), {GdAuth(tok)}, nullptr, 0);
    if (r.status != 200) { err = GdErrText(r); return false; }
    try {
        json j = json::parse(r.body);                     // (kept alive for the loop)
        for (auto& f : j["files"])
            out.push_back({f.value("id", std::string()), f.value("md5Checksum", std::string()), (uint64_t)std::stoull(f.value("size", std::string("0")))});
    } catch (...) { err = "bad answer"; return false; }
    return true;
}

static void GdStatus(const std::string& s) { std::lock_guard<std::mutex> lk(g_cloudMx); g_cloudStatus = s; }
static std::string FileMd5(const std::wstring& path, const std::string& shown, uint64_t total) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) return "";
    Hasher md5(BCRYPT_MD5_ALGORITHM);
    std::vector<char> buf(8 << 20);
    uint64_t done = 0; int lastPct = -1;
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, buf.data(), (DWORD)buf.size(), &got, nullptr) || got == 0) break;
        md5.Add(buf.data(), got); done += got;
        int pct = total ? (int)(done * 100 / total) : 100;
        if (pct != lastPct) { lastPct = pct; GdStatus("Checking " + shown + " - " + std::to_string(pct) + "%"); }
    }
    CloseHandle(h);
    return done == total ? md5.Hex() : "";
}
static bool GdRemoveLocal(const std::wstring& p, int after) {          // after: 0 Recycle Bin, 1 delete
    if (after == 0 && HasRecycleBin(p)) {
        std::wstring from = p; from.push_back(L'\0');
        SHFILEOPSTRUCTW op{}; op.wFunc = FO_DELETE; op.pFrom = from.c_str();
        op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
        return SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted && GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES;
    }
    return DeleteFileW(p.c_str()) != 0;
}

// The upload that's under way, so it can go on where it stopped after ANTI OCD (or the PC) was closed.
// Google keeps an unfinished upload for a week. Its address is saved encrypted, like the sign-in.
static fs::path GdResumeFile() { return DataDir() / L"gdrive-resume.json"; }
static void GdSaveResume(const std::string& src, uint64_t size, int64_t mtime, const std::string& folder, const std::string& name, const std::string& session) {
    json j = {{"src", src}, {"size", size}, {"mtime", mtime}, {"folder", folder}, {"name", name}, {"session", ProtectString(session)}};
    WriteFileAtomic(GdResumeFile(), j.dump());
}
static void GdClearResume() { std::error_code ec; fs::remove(GdResumeFile(), ec); }

// Upload one finished video (called by the one-at-a-time cloud worker instead of the folder move)
static bool GdUploadMove(const CloudMove& m, std::string& err) {
    GdCreds c = GdGetCreds();
    fs::path src(m.src);
    std::error_code ec;
    uint64_t size = fs::file_size(src, ec);
    if (ec) { err = "can't read the video"; return false; }
    std::string tok;
    if (!GdToken(tok, err)) return false;
    std::string folder;
    if (!GdFolderFor(tok, m.dstDir, folder, err)) {
        std::lock_guard<std::mutex> lk(g_gdMx); g_gdFolderIds.clear();     // a folder deleted in Drive: look again next time
        return false;
    }
    std::wstring wname = src.filename().wstring();
    if (!m.partBase.empty()) {                            // an old "Game - Part 2" gets its date name in Drive
        wname = DateName(src, m.partBase, m.date, {}).filename().wstring();
        ReportCloudName(m.gameId, W2U(LowerW(wname)), m.date, 0);
    }
    std::string shown = W2U(src.filename().wstring());
    const int64_t mtime = FileWriteUnix(src);
    std::string localMd5, session;
    uint64_t off = 0;
    auto rangeEnd = [](const std::string& rg) -> uint64_t {      // "bytes=0-1234" -> 1235
        size_t d = rg.find('-'); return d == std::string::npos ? 0 : std::strtoull(rg.c_str() + d + 1, nullptr, 10) + 1;
    };
    const std::wstring askRange = L"Content-Range: bytes */" + std::to_wstring(size);
    try {                                                 // this very video was cut off earlier: ask Drive how much it has
        std::string raw;
        if (ReadFileAll(GdResumeFile(), raw)) {
            json j = json::parse(raw);
            if (j.value("src", std::string()) == W2U(m.src) && j.value("size", (uint64_t)0) == size && j.value("mtime", (int64_t)0) == mtime &&
                j.value("folder", std::string()) == folder) {
                std::string ses = UnprotectString(j.value("session", std::string()));
                GdResp r = ses.empty() ? GdResp() : GdHttp(L"PUT", ses, {askRange}, nullptr, 0);
                if (r.status == 308 && !r.range.empty()) { session = ses; off = std::min(rangeEnd(r.range), size); wname = U2W(j.value("name", W2U(wname))); GdLog("continuing " + shown + " at " + std::to_string(off)); }
            }
        }
    } catch (...) {}
    // the same name already in Drive: the same video (an earlier upload that couldn't clean up here), or a different one
    for (int n = 1; session.empty() && n < 100; n++) {
        std::wstring cand = n == 1 ? wname : fs::path(wname).stem().wstring() + L" (" + std::to_wstring(n) + L")" + fs::path(wname).extension().wstring();
        std::vector<GdFile> same;
        if (!GdFilesNamed(tok, folder, W2U(cand), same, err)) return false;
        bool sameVideo = false;
        for (auto& f : same) if (f.size == size) {
            if (localMd5.empty()) localMd5 = FileMd5(m.src, shown, size);
            if (!localMd5.empty() && f.md5 == localMd5) sameVideo = true;
        }
        if (sameVideo) {
            if (!GdRemoveLocal(m.src, c.after)) err = "already in Drive, but the copy on this PC couldn't be removed";
            return true;
        }
        if (same.empty()) { wname = cand; break; }
    }
    std::string ext = LowerU(W2U(src.extension().wstring()));
    std::string mime = ext == ".mkv" ? "video/x-matroska" : ext == ".mov" ? "video/quicktime" : ext == ".webm" ? "video/webm" :
                       ext == ".avi" ? "video/x-msvideo" : ext == ".ts" ? "video/mp2t" : ext == ".flv" ? "video/x-flv" :
                       ext == ".wmv" ? "video/x-ms-wmv" : "video/mp4";
    std::string meta = "{\"name\":\"" + JsonEsc(W2U(wname)) + "\",\"parents\":[\"" + folder + "\"]}";
    auto startSession = [&](std::string& url) {
        GdResp r = GdHttp(L"POST", "https://www.googleapis.com/upload/drive/v3/files?uploadType=resumable&fields=id,size,md5Checksum",
                          {GdAuth(tok), L"Content-Type: application/json; charset=UTF-8", U2W("X-Upload-Content-Type: " + mime),
                           L"X-Upload-Content-Length: " + std::to_wstring(size)}, meta.data(), (DWORD)meta.size());
        if (r.status != 200 || r.location.empty()) { GdLog("start " + W2U(wname) + ": " + GdBrief(r)); err = "Drive didn't start the upload: " + GdErrText(r); return false; }
        url = r.location;
        GdSaveResume(W2U(m.src), size, mtime, folder, W2U(wname), url);
        return true;
    };
    if (session.empty()) {
        if (!startSession(session)) return false;
        GdLog("upload " + W2U(wname) + "  " + std::to_string(size) + " bytes");
    }

    HANDLE h = CreateFileW(m.src.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = "can't open the video"; return false; }
    const uint64_t kChunk = 32ull << 20;                  // a multiple of 256 KB, as Drive wants
    std::vector<char> buf((size_t)kChunk);
    Hasher md5(BCRYPT_MD5_ALGORITHM); uint64_t hashed = 0;   // the checksum is worked out while uploading: no second read of the video
    int fails = 0, restarts = 0;
    std::string fileId, driveMd5; uint64_t driveSize = 0;
    ULONGLONG t0 = GetTickCount64(); uint64_t off0 = off;
    auto progress = [&](uint64_t at, bool paused) {
        double secs = (GetTickCount64() - t0) / 1000.0;
        double bps = secs > 2 && at > off0 ? (at - off0) / secs : 0;
        int pct = size ? (int)(at * 100 / size) : 100;
        size_t waiting; { std::lock_guard<std::mutex> lk(g_cloudMx); waiting = g_cloudJobs.size(); }
        g_cloudPct = pct;
        std::string st = (paused ? "Paused while you play - " : "Uploading ") + shown + " - " + std::to_string(pct) + "% of " + FmtSize(size);
        if (!paused && bps > 0) st += Fmt("  (%.1f MB/s, ", bps / 1048576.0) + FmtDuration(std::max<int64_t>(60, (int64_t)((size - at) / bps))) + " left)";
        if (waiting) st += "  (" + std::to_string(waiting) + " more waiting)";
        GdStatus(st);
    };
    while (fileId.empty()) {
        if (g_cloudCancel) { err = "stopped"; break; }
        if (g_gdPauseInGame && g_gameRunning) {           // your connection is for the game
            while (g_gdPauseInGame && g_gameRunning && !g_cloudCancel) { progress(off, true); Sleep(1000); }
            t0 = GetTickCount64(); off0 = off;
            continue;
        }
        DWORD n = (DWORD)std::min<uint64_t>(kChunk, size - off);
        LARGE_INTEGER li; li.QuadPart = (LONGLONG)off;
        DWORD got = 0;
        if (size > 0 && (!SetFilePointerEx(h, li, nullptr, FILE_BEGIN) || !ReadFile(h, buf.data(), n, &got, nullptr) || got != n)) {
            err = "couldn't read the video"; break;
        }
        if (off <= hashed && hashed < off + n) { md5.Add(buf.data() + (hashed - off), (size_t)(off + n - hashed)); hashed = off + n; }
        std::wstring cr = size == 0 ? L"Content-Range: bytes */0"
                                    : L"Content-Range: bytes " + std::to_wstring(off) + L"-" + std::to_wstring(off + n - 1) + L"/" + std::to_wstring(size);
        GdResp r = GdHttp(L"PUT", session, {cr}, buf.data(), n, 600000,   // 10 min: 32 MB even at ~0.5 Mbit/s
                          [&](DWORD sent) { progress(off + sent, false); return !g_cloudCancel; });
        if (g_cloudCancel && r.status == 0) { err = "stopped"; break; }
        if (r.status == 200 || r.status == 201) {
            try {
                auto j = json::parse(r.body);
                fileId = j.value("id", std::string()); driveMd5 = j.value("md5Checksum", std::string());
                driveSize = std::stoull(j.value("size", std::string("0")));
            } catch (...) {}
            if (fileId.empty()) { err = "Drive's answer couldn't be read"; break; }
            break;
        }
        if (r.status == 308) {                            // piece taken: carry on from what Drive has
            off = r.range.empty() ? 0 : rangeEnd(r.range);
            fails = 0;
            progress(off, false);
            continue;
        }
        if (r.status == 404 || r.status == 410) {        // the upload session ran out: start over (once or twice)
            if (++restarts > 2 || !startSession(session)) { if (err.empty()) err = "Drive dropped the upload"; break; }
            off = 0; t0 = GetTickCount64(); off0 = 0; continue;
        }
        GdLog("piece at " + std::to_string(off) + " of " + W2U(wname) + ": " + GdBrief(r));
        if (r.status == 401) { std::string e2; if (!GdToken(tok, e2, true)) { err = e2; break; } }
        else if (r.status >= 400 && r.status < 500 && r.status != 408 && r.status != 429) {
            err = GdErrText(r); break;                     // Google said no (full Drive, not allowed...): retrying won't help
        }
        // network trouble or Drive busy (5xx / 429): wait, ask Drive how much it has, continue from there
        if (++fails > 8) { err = "upload kept failing: " + GdErrText(r); break; }
        GdStatus("Upload of " + shown + " interrupted - trying again (" + std::to_string(fails) + "/8)...");
        for (int w = std::min(60000, 2000 << std::min(fails, 5)); w > 0 && !g_cloudCancel; w -= 250) Sleep(250);
        if (g_cloudCancel) { err = "stopped"; break; }
        GdResp s = GdHttp(L"PUT", session, {askRange}, nullptr, 0);
        if (s.status == 308) off = s.range.empty() ? 0 : rangeEnd(s.range);
        else if (s.status == 200 || s.status == 201) {
            try { auto j = json::parse(s.body); fileId = j.value("id", std::string()); driveMd5 = j.value("md5Checksum", std::string());
                  driveSize = std::stoull(j.value("size", std::string("0"))); } catch (...) {}
        }
    }
    CloseHandle(h);
    if (fileId.empty()) { if (err.empty()) err = "upload didn't finish"; GdLog("stopped " + W2U(wname) + ": " + err); return false; }
    GdLog("uploaded " + W2U(wname) + "  md5 " + driveMd5);
    GdClearResume();
    // Drive has it - make sure it's the very same file before anything here is removed
    if (localMd5.empty() && hashed == size) localMd5 = md5.Hex();
    if (localMd5.empty()) localMd5 = FileMd5(m.src, shown, size);
    if (driveSize != size || localMd5.empty() || driveMd5 != localMd5) {
        std::string e2; GdToken(tok, e2);                 // a long upload outlives the hour a token lasts
        GdHttp(L"DELETE", "https://www.googleapis.com/drive/v3/files/" + fileId, {GdAuth(tok)}, nullptr, 0);   // not a good copy: take it away again
        err = "the copy in Drive didn't match this PC's (size or checksum) - it was removed from Drive, the video stays here";
        return false;
    }
    if (!GdRemoveLocal(m.src, c.after)) { err = "uploaded, but the copy on this PC couldn't be removed"; return true; }
    return true;
}

// ---------------------------------------------------------------- every frame (UI thread)
static void StartMoveToDrive(const std::string& onlyGame);
static void GdTick() {
    {
        std::lock_guard<std::mutex> lk(g_gdMx);
        g_gdCreds.clientId = S.gdClientId; g_gdCreds.secret = S.gdSecret; g_gdCreds.refresh = S.gdRefresh;
        g_gdCreds.folder = S.gdFolder; g_gdCreds.after = S.gdAfter;
    }
    g_gdPauseInGame = S.gdPauseInGame;
    { bool run = false; for (auto& g : G) if (g.running) { run = true; break; } g_gameRunning = run; }
    GdSignInResult r;
    { std::lock_guard<std::mutex> lk(g_gdMx); r = g_gdResult; g_gdResult = GdSignInResult(); }
    if (r.done) {
        if (r.ok) {
            S.gdRefresh = r.refresh; S.gdEmail = r.email; S.gdSignedFull = r.full; SaveSettings();
            { std::lock_guard<std::mutex> lk(g_gdMx); g_gdFolderIds.clear(); }
            g_gdNeedSignIn = false;
            { std::lock_guard<std::mutex> lk(g_gdMx); g_gdCreds.refresh = r.refresh; }
            PushToast("Signed in to Google Drive" + (r.email.empty() ? std::string() : " as " + r.email), 1);
            if (g_gdResumeAfterSignIn) { g_gdResumeAfterSignIn = false; StartMoveToDrive(g_gdResumeGame); }
        } else {
            g_gdResumeAfterSignIn = false;
            if (r.err != "cancelled") PushToast("Google sign-in didn't work: " + r.err, 2);
        }
    }
}
