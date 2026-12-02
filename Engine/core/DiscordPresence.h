#pragma once
// Discord Rich Presence over Discord's local IPC pipe (\\.\pipe\discord-ipc-0..9), no SDK or DLL.
// Each frame is [opcode u32][length u32][UTF-8 JSON]; the client sends a handshake with its
// application ID, then SET_ACTIVITY commands. A background thread connects, reconnects every
// few seconds while Discord is closed, answers pings and resends the current activity after a
// reconnect. When Discord is not running nothing happens.
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

namespace e999 {

// Application ID registered in the Discord Developer Portal for the editor (the user's
// "Engine999" application; its name and art are edited in the portal, not here). Empty disables
// the editor presence; E999_DISCORD_CLIENT_ID overrides it (testing another application).
inline constexpr const char* EditorDiscordClientId = "";  // "Engine999" (2026-12-03)

struct DiscordActivity {
    std::string details, state;  // first and second line under the application name
    long long start = 0;         // Unix seconds; Discord shows "elapsed" from it (0 = none)
    std::string largeImage, largeText;  // Art Assets key uploaded in the Developer Portal
    bool operator==(const DiscordActivity& o) const { return details == o.details && state == o.state && start == o.start && largeImage == o.largeImage && largeText == o.largeText; }
    bool operator!=(const DiscordActivity& o) const { return !(*this == o); }
};

std::string DiscordJsonString(const std::string& utf8);  // quoted, escaped JSON string
std::string DiscordActivityJson(const DiscordActivity& activity, unsigned long pid, const std::string& nonce);

class DiscordPresence {
public:
    // pipeBase is followed by 0..9; tests use their own pipe so a running Discord is untouched.
    explicit DiscordPresence(std::wstring pipeBase = L"\\\\.\\pipe\\discord-ipc-");
    ~DiscordPresence();
    DiscordPresence(const DiscordPresence&) = delete;
    DiscordPresence& operator=(const DiscordPresence&) = delete;
    void Start(const std::string& clientId);  // no-op for an empty or non-numeric ID
    void Set(const DiscordActivity& activity);
    void Clear();
    void Stop();  // clears the activity when connected, then closes the pipe
    bool Connected() const { return m_Connected; }
    std::string LastError() const;

private:
    void Loop();
    bool Connect();
    void Disconnect();
    bool Write(unsigned opcode, const std::string& json);
    bool Pump(unsigned waitMs);  // reads pending frames (ready / ping / close); false = closed
    void* m_Pipe = nullptr;
    std::wstring m_PipeBase;
    std::string m_ClientId;
    std::thread m_Thread;
    mutable std::mutex m_Mutex;
    std::condition_variable m_Wake;
    bool m_Running = false, m_Dirty = false, m_HasActivity = false;
    DiscordActivity m_Activity;
    std::string m_Error;
    std::atomic<bool> m_Connected{false};
    unsigned long long m_Nonce = 0;
};

}  // namespace e999
