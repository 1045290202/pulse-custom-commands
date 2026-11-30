// Process runner for custom commands. Runs on a pulse.tasks host worker thread:
// only TaskProgress is touched here, never a UI service.
#pragma once
#include <pulse/app.hpp>
#include <windows.h>
#include <string>
#include <string_view>
#include <vector>

namespace cmdrun {

inline std::wstring Widen(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

// Console tools emit either UTF-8 or the ANSI code page; try UTF-8 strictly first.
inline std::string Decode(std::string_view bytes) {
    if (bytes.empty()) return {};
    for (const UINT cp : {CP_UTF8, CP_ACP}) {
        const DWORD flags = cp == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
        const int n = MultiByteToWideChar(cp, flags, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        if (n <= 0) continue;
        std::wstring wide(static_cast<size_t>(n), L'\0');
        MultiByteToWideChar(cp, flags, bytes.data(), static_cast<int>(bytes.size()), wide.data(), n);
        const int m = WideCharToMultiByte(CP_UTF8, 0, wide.data(), n, nullptr, 0, nullptr, nullptr);
        if (m <= 0) continue;
        std::string out(static_cast<size_t>(m), '\0');
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), n, out.data(), m, nullptr, nullptr);
        return out;
    }
    return std::string(bytes);
}

struct Result {
    bool started = false;
    bool cancelled = false;
    DWORD exit_code = 0;
    std::string output;
    std::string error;
};

inline void TrimLine(std::string& line) {
    while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
}

// Keeps only the tail so a chatty tool cannot grow this without bound.
inline void AppendBounded(std::string& sink, std::string_view text, size_t cap) {
    sink.append(text);
    if (sink.size() > cap) sink.erase(0, sink.size() - cap);
}

inline Result Run(const std::string& exe, const std::string& args, const std::string& workdir,
                  pulse::sdk::TaskProgress& progress) {
    Result result;
    const std::wstring wexe = Widen(exe);
    const std::wstring wdir = Widen(workdir);
    if (wexe.empty()) {
        result.error = "empty program path";
        return result;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    HANDLE out_read = nullptr, out_write = nullptr;
    if (!CreatePipe(&out_read, &out_write, &sa, 0)) {
        result.error = "CreatePipe failed";
        return result;
    }
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);

    HANDLE in_read = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = out_write;
    si.hStdError = out_write;
    si.hStdInput = in_read;

    // An absolute program path goes to lpApplicationName so spaces need no quoting;
    // a bare name is left to CreateProcessW's PATH search via the command line.
    const bool absolute = wexe.size() > 1 && (wexe[1] == L':' || wexe[0] == L'\\');
    std::wstring command = L"\"" + wexe + L"\"";
    if (!args.empty()) { command += L' '; command += Widen(args); }
    std::vector<wchar_t> buffer(command.begin(), command.end());
    buffer.push_back(L'\0');

    PROCESS_INFORMATION pi{};
    const BOOL ok = CreateProcessW(absolute ? wexe.c_str() : nullptr, buffer.data(), nullptr, nullptr, TRUE,
                                   CREATE_NO_WINDOW, nullptr, wdir.empty() ? nullptr : wdir.c_str(), &si, &pi);
    CloseHandle(out_write);
    if (in_read != INVALID_HANDLE_VALUE) CloseHandle(in_read);
    if (!ok) {
        CloseHandle(out_read);
        result.error = "CreateProcessW failed, GetLastError=" + std::to_string(GetLastError());
        return result;
    }
    result.started = true;

    std::string pending;
    DWORD exit_code = STILL_ACTIVE;
    for (;;) {
        DWORD available = 0;
        if (PeekNamedPipe(out_read, nullptr, 0, nullptr, &available, nullptr) && available > 0) {
            char chunk[4096];
            const DWORD want = available < sizeof(chunk) ? available : static_cast<DWORD>(sizeof(chunk));
            DWORD got = 0;
            if (ReadFile(out_read, chunk, want, &got, nullptr) && got > 0) {
                pending.append(chunk, got);
                size_t nl;
                while ((nl = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, nl);
                    pending.erase(0, nl + 1);
                    TrimLine(line);
                    if (!line.empty()) {
                        const std::string text = Decode(line);
                        AppendBounded(result.output, text + "\n", 8192);
                        progress.Report(-1, text.substr(0, 200));
                    }
                }
            }
        }

        if (progress.Cancelled()) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 3000);
            result.cancelled = true;
            break;
        }

        const DWORD wait = WaitForSingleObject(pi.hProcess, 20);
        if (wait == WAIT_OBJECT_0) {
            // Drain whatever the child wrote before exiting.
            for (;;) {
                DWORD available2 = 0;
                if (!PeekNamedPipe(out_read, nullptr, 0, nullptr, &available2, nullptr) || available2 == 0) break;
                char chunk[4096];
                const DWORD want = available2 < sizeof(chunk) ? available2 : static_cast<DWORD>(sizeof(chunk));
                DWORD got = 0;
                if (!ReadFile(out_read, chunk, want, &got, nullptr) || got == 0) break;
                pending.append(chunk, got);
            }
            break;
        }
    }

    if (!pending.empty()) {
        TrimLine(pending);
        if (!pending.empty()) AppendBounded(result.output, Decode(pending) + "\n", 8192);
    }
    GetExitCodeProcess(pi.hProcess, &exit_code);
    result.exit_code = exit_code;
    CloseHandle(out_read);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return result;
}

}  // namespace cmdrun