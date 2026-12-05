#include "ipc/PipeServer.h"

#include "ServeMode.h"
#include "ipc/LineChannel.h"
#include "ipc/Session.h"
#include "plugins/PluginLoader.h"
#include "scripting/VMManager.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <sddl.h>

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace vortex::host {
namespace {

std::wstring envVar(const wchar_t* name) {
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n == 0) {
        return {};
    }
    std::wstring value(n, L'\0');
    GetEnvironmentVariableW(name, value.data(), n);
    value.resize(n - 1);
    return value;
}

// LineChannel over a connected pipe handle.
class PipeChannel : public ipc::LineChannel {
public:
    explicit PipeChannel(HANDLE h) : h_(h) {}

    ipc::ReadResult readLine(std::string& out) override {
        out.clear();
        bool tooLong = false;
        bool any = false;
        for (;;) {
            if (pos_ == len_) {
                DWORD got = 0;
                if (!ReadFile(h_, buf_, sizeof(buf_), &got, nullptr) || got == 0) {
                    if (!any) {
                        return ipc::ReadResult::Closed;
                    }
                    break;
                }
                pos_ = 0;
                len_ = got;
            }
            const char c = buf_[pos_++];
            any = true;
            if (c == '\n') {
                break;
            }
            if (tooLong) {
                continue;
            }
            if (out.size() >= ipc::kMaxLineBytes) {
                tooLong = true;
                out.clear();
                continue;
            }
            out.push_back(c);
        }
        if (!out.empty() && out.back() == '\r') {
            out.pop_back();
        }
        return tooLong ? ipc::ReadResult::TooLong : ipc::ReadResult::Line;
    }

    bool writeLine(const std::string& line) override {
        std::string data = line;
        data.push_back('\n');
        DWORD off = 0;
        while (off < data.size()) {
            DWORD wrote = 0;
            if (!WriteFile(h_, data.data() + off, static_cast<DWORD>(data.size() - off), &wrote, nullptr) ||
                wrote == 0) {
                return false;
            }
            off += wrote;
        }
        return true;
    }

private:
    HANDLE h_;
    char buf_[4096] = {};
    DWORD pos_ = 0;
    DWORD len_ = 0;
};

// The current user's SID as a string, e.g. "S-1-5-21-...".
std::wstring currentUserSid() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        throw std::runtime_error("OpenProcessToken failed");
    }
    DWORD need = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &need);
    std::vector<BYTE> buf(need);
    const BOOL ok = GetTokenInformation(token, TokenUser, buf.data(), need, &need);
    CloseHandle(token);
    if (!ok) {
        throw std::runtime_error("GetTokenInformation failed");
    }
    auto* user = reinterpret_cast<TOKEN_USER*>(buf.data());
    LPWSTR str = nullptr;
    if (!ConvertSidToStringSidW(user->User.Sid, &str)) {
        throw std::runtime_error("ConvertSidToStringSid failed");
    }
    std::wstring out(str);
    LocalFree(str);
    return out;
}

// A protected DACL that grants full access to the given SID only.
class OwnerOnlySecurity {
public:
    explicit OwnerOnlySecurity(const std::wstring& sid) {
        const std::wstring sddl = L"D:P(A;;GA;;;" + sid + L")";
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd_, nullptr)) {
            throw std::runtime_error("could not build the owner-only security descriptor");
        }
        attr_.nLength = sizeof(attr_);
        attr_.lpSecurityDescriptor = sd_;
        attr_.bInheritHandle = FALSE;
    }
    ~OwnerOnlySecurity() {
        if (sd_) {
            LocalFree(sd_);
        }
    }
    OwnerOnlySecurity(const OwnerOnlySecurity&) = delete;
    OwnerOnlySecurity& operator=(const OwnerOnlySecurity&) = delete;

    SECURITY_ATTRIBUTES* attributes() { return &attr_; }

private:
    PSECURITY_DESCRIPTOR sd_ = nullptr;
    SECURITY_ATTRIBUTES attr_{};
};

// 32 random bytes from the system RNG, hex encoded.
std::string makeToken() {
    unsigned char raw[32];
    if (BCryptGenRandom(nullptr, raw, sizeof(raw), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        throw std::runtime_error("random token generation failed");
    }
    static const char digits[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(sizeof(raw) * 2);
    for (unsigned char b : raw) {
        hex.push_back(digits[b >> 4]);
        hex.push_back(digits[b & 0x0F]);
    }
    return hex;
}

// Writes the token to %LOCALAPPDATA%\VortexScriptHost\session.token, readable by this user only.
void storeToken(const std::wstring& sid, const std::string& token, std::wstring& pathOut) {
    const std::wstring base = envVar(L"LOCALAPPDATA");
    if (base.empty()) {
        throw std::runtime_error("LOCALAPPDATA is not set");
    }
    const std::wstring dir = base + L"\\VortexScriptHost";
    CreateDirectoryW(dir.c_str(), nullptr);  // fails harmlessly if the folder exists
    pathOut = dir + L"\\session.token";
    DeleteFileW(pathOut.c_str());

    OwnerOnlySecurity sec(sid);
    HANDLE h = CreateFileW(pathOut.c_str(), GENERIC_WRITE, 0, sec.attributes(), CREATE_NEW,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        throw std::runtime_error("could not create the token file");
    }
    DWORD written = 0;
    WriteFile(h, token.data(), static_cast<DWORD>(token.size()), &written, nullptr);
    CloseHandle(h);
}

}  // namespace

int runPipeServe(const std::vector<std::string>& args) {
    try {
        scripting::VMManager vm;
        plugins::PluginLoader loader(vm);  // declared after vm, so it unloads first
        if (!loadPlugins(args, loader, std::cout)) {
            return 2;
        }

        const std::wstring user = envVar(L"USERNAME");
        const std::wstring sid = currentUserSid();
        const std::wstring pipeName = L"\\\\.\\pipe\\vortex-script-host-" + user;
        const std::string token = makeToken();
        std::wstring tokenPath;
        storeToken(sid, token, tokenPath);

        OwnerOnlySecurity pipeSec(sid);
        std::wcout << L"vortex script host: serving on the per-user pipe. Token file: " << tokenPath << L"\n";

        bool shutdown = false;
        bool first = true;
        while (!shutdown) {
            HANDLE pipe = CreateNamedPipeW(
                pipeName.c_str(),
                PIPE_ACCESS_DUPLEX | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                1, static_cast<DWORD>(ipc::kMaxLineBytes), static_cast<DWORD>(ipc::kMaxLineBytes), 0,
                pipeSec.attributes());
            if (pipe == INVALID_HANDLE_VALUE) {
                std::cout << "could not create the pipe (error " << GetLastError() << ")\n";
                break;
            }
            first = false;

            if (ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED) {
                PipeChannel channel(pipe);
                shutdown = ipc::serveConnection(channel, vm, token);
            }
            DisconnectNamedPipe(pipe);
            CloseHandle(pipe);
        }

        DeleteFileW(tokenPath.c_str());
        return 0;
    } catch (const std::exception& e) {
        std::cout << "error: " << e.what() << "\n";
        return 1;
    }
}

}  // namespace vortex::host
