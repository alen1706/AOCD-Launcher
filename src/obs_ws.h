// =============================================================================
//  Minimal OBS WebSocket (protocol v5, OBS 28+) client using WinHTTP.
//  Short-lived connections: Connect -> Request(...) x N -> Close.
// =============================================================================
#pragma once
#include <windows.h>
#include <winhttp.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

class ObsWs {
public:
    struct Result {
        bool ok = false;          // requestStatus.result
        int code = 0;             // requestStatus.code (100 = success, 204 = unknown request type ...)
        std::string comment;      // requestStatus.comment or connection error
        nlohmann::json data;      // responseData
    };

    std::string error;            // last connection error (human readable)
    std::string obsVersion;

    ~ObsWs() { Close(); }

    bool Connect(const std::wstring& host, int port, const std::string& password, DWORD timeoutMs = 3000) {
        Close();
        error.clear();
        ses_ = WinHttpOpen(L"ANTI OCD", WINHTTP_ACCESS_TYPE_NO_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!ses_) return Fail("WinHTTP unavailable");
        WinHttpSetTimeouts(ses_, (int)timeoutMs, (int)timeoutMs, (int)timeoutMs, (int)timeoutMs + 2000);
        con_ = WinHttpConnect(ses_, host.c_str(), (INTERNET_PORT)port, 0);
        if (!con_) return Fail("Bad OBS address");
        HINTERNET req = WinHttpOpenRequest(con_, L"GET", L"/", nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
        if (!req) return Fail("Couldn't open request");
        WinHttpSetOption(req, WINHTTP_OPTION_UPGRADE_TO_WEB_SOCKET, nullptr, 0);
        const wchar_t* proto = L"Sec-WebSocket-Protocol: obswebsocket.json\r\n";
        if (!WinHttpSendRequest(req, proto, (DWORD)-1L, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(req, nullptr)) {
            WinHttpCloseHandle(req);
            return Fail("OBS isn't reachable (is OBS running with the WebSocket server enabled?)");
        }
        ws_ = WinHttpWebSocketCompleteUpgrade(req, 0);
        WinHttpCloseHandle(req);
        if (!ws_) return Fail("OBS refused the WebSocket connection");

        // Hello (op 0)
        nlohmann::json hello;
        if (!ReadMsg(hello) || hello.value("op", -1) != 0) return Fail("Unexpected greeting from OBS");
        auto& hd = hello["d"];
        obsVersion = hd.value("obsWebSocketVersion", "");
        nlohmann::json ident = {{"op", 1}, {"d", {{"rpcVersion", 1}, {"eventSubscriptions", 0}}}};
        if (hd.contains("authentication")) {
            if (password.empty()) return Fail("OBS needs a WebSocket password (Settings > OBS)");
            std::string challenge = hd["authentication"].value("challenge", "");
            std::string salt = hd["authentication"].value("salt", "");
            std::string secret = B64(Sha256(password + salt));
            ident["d"]["authentication"] = B64(Sha256(secret + challenge));
        }
        if (!SendMsg(ident)) return Fail("Couldn't talk to OBS");
        nlohmann::json idd;
        if (!ReadMsg(idd) || idd.value("op", -1) != 2)
            return Fail(hd.contains("authentication") ? "OBS rejected the password" : "OBS didn't accept the connection");
        return true;
    }

    Result Request(const std::string& type, const nlohmann::json& data = nlohmann::json::object()) {
        Result r;
        if (!ws_) { r.comment = "Not connected"; return r; }
        std::string id = std::to_string(++reqId_);
        nlohmann::json msg = {{"op", 6}, {"d", {{"requestType", type}, {"requestId", id}}}};
        if (!data.empty()) msg["d"]["requestData"] = data;
        if (!SendMsg(msg)) { r.comment = "Connection lost"; return r; }
        for (int tries = 0; tries < 50; tries++) {
            nlohmann::json in;
            if (!ReadMsg(in)) { r.comment = "No answer from OBS"; return r; }
            if (in.value("op", -1) != 7) continue;          // ignore anything else
            auto& d = in["d"];
            if (d.value("requestId", "") != id) continue;
            auto& st = d["requestStatus"];
            r.ok = st.value("result", false);
            r.code = st.value("code", 0);
            r.comment = st.value("comment", "");
            if (d.contains("responseData")) r.data = d["responseData"];
            return r;
        }
        r.comment = "No answer from OBS";
        return r;
    }

    void Close() {
        if (ws_) { WinHttpWebSocketClose(ws_, WINHTTP_WEB_SOCKET_SUCCESS_CLOSE_STATUS, nullptr, 0); WinHttpCloseHandle(ws_); ws_ = nullptr; }
        if (con_) { WinHttpCloseHandle(con_); con_ = nullptr; }
        if (ses_) { WinHttpCloseHandle(ses_); ses_ = nullptr; }
    }

private:
    HINTERNET ses_ = nullptr, con_ = nullptr, ws_ = nullptr;
    unsigned reqId_ = 0;

    bool Fail(const char* msg) { error = msg; Close(); return false; }

    bool SendMsg(const nlohmann::json& j) {
        std::string s = j.dump();
        return WinHttpWebSocketSend(ws_, WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE, (PVOID)s.data(), (DWORD)s.size()) == NO_ERROR;
    }

    bool ReadMsg(nlohmann::json& out) {
        std::string acc;
        char buf[8192];
        for (;;) {
            DWORD got = 0;
            WINHTTP_WEB_SOCKET_BUFFER_TYPE type;
            if (WinHttpWebSocketReceive(ws_, buf, sizeof(buf), &got, &type) != NO_ERROR) return false;
            if (type == WINHTTP_WEB_SOCKET_CLOSE_BUFFER_TYPE) return false;
            acc.append(buf, got);
            if (type == WINHTTP_WEB_SOCKET_UTF8_MESSAGE_BUFFER_TYPE || type == WINHTTP_WEB_SOCKET_BINARY_MESSAGE_BUFFER_TYPE) break;
        }
        try { out = nlohmann::json::parse(acc); } catch (...) { return false; }
        return true;
    }

    static std::string Sha256(const std::string& in) {
        std::string out(32, '\0');
        BCRYPT_ALG_HANDLE alg = nullptr;
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) return out;
        BCryptHash(alg, nullptr, 0, (PUCHAR)in.data(), (ULONG)in.size(), (PUCHAR)out.data(), 32);
        BCryptCloseAlgorithmProvider(alg, 0);
        return out;
    }

    static std::string B64(const std::string& in) {
        DWORD n = 0;
        CryptBinaryToStringA((const BYTE*)in.data(), (DWORD)in.size(), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, nullptr, &n);
        std::string out(n, '\0');
        CryptBinaryToStringA((const BYTE*)in.data(), (DWORD)in.size(), CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF, out.data(), &n);
        while (!out.empty() && (out.back() == '\0' || out.back() == '\r' || out.back() == '\n')) out.pop_back();
        return out;
    }
};
