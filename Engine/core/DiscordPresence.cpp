#include "Engine/core/DiscordPresence.h"
#include <Windows.h>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace e999 {
namespace {
enum : unsigned { Handshake = 0, Frame = 1, Close = 2, Ping = 3, Pong = 4 };
// Discord accepts 2..128 characters for details / state; cut on a UTF-8 boundary.
std::string Fit(std::string text)
{
    if (text.size() > 128) { size_t n = 128; while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n; text.resize(n); }
    if (text.size() == 1) text += ' ';
    return text;
}
bool Numeric(const std::string& id)
{
    if (id.empty() || id.size() > 32) return false;
    for (char c : id) if (c < '0' || c > '9') return false;
    return true;
}
}  // namespace

std::string DiscordJsonString(const std::string& utf8)
{
    std::string out = "\"";
    for (unsigned char c : utf8) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c < 0x20) { char code[8]; std::snprintf(code, sizeof code, "\\u%04x", c); out += code; }
        else out += static_cast<char>(c);
    }
    return out + "\"";
}

std::string DiscordActivityJson(const DiscordActivity& a, unsigned long pid, const std::string& nonce)
{
    std::string activity;
    auto add = [&](const std::string& part) { if (!activity.empty()) activity += ','; activity += part; };
    if (!a.details.empty()) add("\"details\":" + DiscordJsonString(Fit(a.details)));
    if (!a.state.empty()) add("\"state\":" + DiscordJsonString(Fit(a.state)));
    if (a.start > 0) add("\"timestamps\":{\"start\":" + std::to_string(a.start) + "}");
    if (!a.largeImage.empty()) {
        std::string assets = "\"large_image\":" + DiscordJsonString(a.largeImage);
        if (!a.largeText.empty()) assets += ",\"large_text\":" + DiscordJsonString(Fit(a.largeText));
        add("\"assets\":{" + assets + "}");
    }
    return "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(pid) + ",\"activity\":{" + activity + "}},\"nonce\":" + DiscordJsonString(nonce) + "}";
}

DiscordPresence::DiscordPresence(std::wstring pipeBase) : m_PipeBase(std::move(pipeBase)) {}
DiscordPresence::~DiscordPresence() { Stop(); }

void DiscordPresence::Start(const std::string& clientId)
{
    Stop();
    if (!Numeric(clientId)) { std::lock_guard lock(m_Mutex); m_Error = clientId.empty() ? "" : "Discord application ID must be digits"; return; }
    { std::lock_guard lock(m_Mutex); m_ClientId = clientId; m_Running = true; m_Dirty = m_HasActivity; m_Error.clear(); }
    m_Thread = std::thread([this] { Loop(); });
}

void DiscordPresence::Set(const DiscordActivity& activity)
{
    std::lock_guard lock(m_Mutex);
    if (m_HasActivity && m_Activity == activity) return;
    m_Activity = activity; m_HasActivity = true; m_Dirty = true; m_Wake.notify_all();
}

void DiscordPresence::Clear()
{
    std::lock_guard lock(m_Mutex);
    if (!m_HasActivity) return;
    m_HasActivity = false; m_Dirty = true; m_Wake.notify_all();
}

void DiscordPresence::Stop()
{
    { std::lock_guard lock(m_Mutex); m_Running = false; m_Wake.notify_all(); }
    if (m_Thread.joinable()) m_Thread.join();
}

std::string DiscordPresence::LastError() const { std::lock_guard lock(m_Mutex); return m_Error; }

void DiscordPresence::Loop()
{
    std::unique_lock lock(m_Mutex);
    while (m_Running) {
        if (!m_Pipe) {
            lock.unlock(); const bool ok = Connect(); lock.lock();
            if (!ok) { m_Wake.wait_for(lock, std::chrono::seconds(5), [&] { return !m_Running; }); continue; }
            m_Dirty = true;  // a fresh connection has no activity yet
        }
        if (m_Dirty) {
            const bool has = m_HasActivity; const DiscordActivity activity = m_Activity; m_Dirty = false;
            lock.unlock();
            const std::string nonce = std::to_string(++m_Nonce);
            const bool ok = Write(Frame, has ? DiscordActivityJson(activity, GetCurrentProcessId(), nonce)
                                             : "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) + "},\"nonce\":" + DiscordJsonString(nonce) + "}");
            lock.lock();
            if (!ok) { m_Dirty = true; lock.unlock(); Disconnect(); lock.lock(); continue; }
        }
        lock.unlock(); const bool alive = Pump(0); lock.lock();
        if (!alive) { m_Dirty = true; lock.unlock(); Disconnect(); lock.lock(); continue; }
        m_Wake.wait_for(lock, std::chrono::milliseconds(500), [&] { return !m_Running || m_Dirty; });
    }
    const bool connected = m_Pipe != nullptr;
    lock.unlock();
    if (connected) {
        Write(Frame, "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(GetCurrentProcessId()) + "},\"nonce\":\"stop\"}");
        Pump(200);
        Disconnect();
    }
}

bool DiscordPresence::Connect()
{
    for (int i = 0; i < 10; ++i) {
        const std::wstring name = m_PipeBase + std::to_wstring(i);
        HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE) continue;
        m_Pipe = pipe;
        std::string id; { std::lock_guard lock(m_Mutex); id = m_ClientId; }
        if (!Write(Handshake, "{\"v\":1,\"client_id\":" + DiscordJsonString(id) + "}")) { Disconnect(); continue; }
        // Discord answers the handshake with a READY dispatch (or closes with an error).
        m_Connected = false;
        const auto deadline = GetTickCount64() + 3000;
        while (!m_Connected && GetTickCount64() < deadline) if (!Pump(50)) break;
        if (m_Connected) return true;
        Disconnect();
    }
    return false;
}

void DiscordPresence::Disconnect()
{
    if (m_Pipe) CloseHandle(static_cast<HANDLE>(m_Pipe));
    m_Pipe = nullptr; m_Connected = false;
}

bool DiscordPresence::Write(unsigned opcode, const std::string& json)
{
    if (!m_Pipe) return false;
    std::vector<char> data(8 + json.size());
    const uint32_t header[2]{opcode, static_cast<uint32_t>(json.size())};
    memcpy(data.data(), header, 8); memcpy(data.data() + 8, json.data(), json.size());
    DWORD written = 0;
    return WriteFile(static_cast<HANDLE>(m_Pipe), data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size();
}

bool DiscordPresence::Pump(unsigned waitMs)
{
    const auto deadline = GetTickCount64() + waitMs;
    for (;;) {
        DWORD available = 0;
        if (!m_Pipe || !PeekNamedPipe(static_cast<HANDLE>(m_Pipe), nullptr, 0, nullptr, &available, nullptr)) return false;
        if (available >= 8) {
            uint32_t header[2]{}; DWORD read = 0;
            if (!ReadFile(static_cast<HANDLE>(m_Pipe), header, 8, &read, nullptr) || read != 8 || header[1] > (1u << 20)) return false;
            std::string payload(header[1], '\0');
            for (DWORD done = 0; done < header[1]; done += read)
                if (!ReadFile(static_cast<HANDLE>(m_Pipe), payload.data() + done, header[1] - done, &read, nullptr) || read == 0) return false;
            if (header[0] == Close) { std::lock_guard lock(m_Mutex); m_Error = "Discord closed the connection: " + payload; return false; }
            if (header[0] == Ping) { if (!Write(Pong, payload)) return false; continue; }
            if (payload.find("\"READY\"") != std::string::npos) m_Connected = true;
            else if (payload.find("\"ERROR\"") != std::string::npos) { std::lock_guard lock(m_Mutex); m_Error = "Discord error: " + payload; }
            continue;
        }
        if (GetTickCount64() >= deadline) return true;
        Sleep(10);
    }
}

}  // namespace e999
