// Discord Rich Presence IPC (Engine/core/DiscordPresence): a fake Discord on a private pipe checks the handshake,
// SET_ACTIVITY JSON (escaping, UTF-8, elapsed time), ping / pong, no resend for an unchanged activity, resending after
// a reconnect, clearing on Stop and rejection of a non-numeric application ID. A running Discord is never touched.
#include "Engine/core/DiscordPresence.h"
#include <Windows.h>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
using namespace e999;
static void Need(bool ok, const std::string& message) { if (!ok) throw std::runtime_error(message); }
static HANDLE Serve(const std::wstring& name)
{
    HANDLE pipe = CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 65536, 65536, 0, nullptr);
    Need(pipe != INVALID_HANDLE_VALUE, "Cannot create the fake Discord pipe");
    return pipe;
}
static void Accept(HANDLE pipe) { Need(ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED, "Client did not connect"); }
static void ReadExact(HANDLE pipe, void* data, DWORD size)
{
    for (DWORD done = 0, read = 0; done < size; done += read)
        Need(ReadFile(pipe, static_cast<char*>(data) + done, size - done, &read, nullptr) && read > 0, "Pipe read failed");
}
static std::string ReadFrame(HANDLE pipe, uint32_t& opcode)
{
    uint32_t header[2]{}; ReadExact(pipe, header, 8); opcode = header[0];
    std::string payload(header[1], '\0'); if (header[1]) ReadExact(pipe, payload.data(), header[1]);
    return payload;
}
static void WriteFrame(HANDLE pipe, uint32_t opcode, const std::string& json)
{
    const uint32_t header[2]{opcode, static_cast<uint32_t>(json.size())}; DWORD written = 0;
    Need(WriteFile(pipe, header, 8, &written, nullptr) && WriteFile(pipe, json.data(), DWORD(json.size()), &written, nullptr), "Pipe write failed");
}
static void Handshake(HANDLE pipe)
{
    uint32_t op = 99; const auto hello = ReadFrame(pipe, op);
    Need(op == 0 && hello.find("\"client_id\":\"123456\"") != std::string::npos && hello.find("\"v\":1") != std::string::npos, "Bad handshake: " + hello);
    WriteFrame(pipe, 1, R"({"cmd":"DISPATCH","data":{"v":1},"evt":"READY","nonce":null})");
}
int main()
{
    try {
        Need(DiscordJsonString("a\"b\\c\n") == "\"a\\\"b\\\\c\\u000a\"", "JSON escaping");
        DiscordActivity longText; std::string hangul; for (int i = 0; i < 50; ++i) hangul += "\xEA\xB0\x80";  // 50 x U+AC00
        longText.details = hangul;
        const auto json = DiscordActivityJson(longText, 1, "n");
        Need(json.find("\"details\":\"" + hangul.substr(0, 126) + "\"") != std::string::npos, "Long UTF-8 text was not cut at 128 bytes on a character boundary");

        const std::wstring base = L"\\\\.\\pipe\\e999-discord-test-" + std::to_wstring(GetCurrentProcessId()) + L"-";
        HANDLE server = Serve(base + L"0");
        DiscordPresence presence(base);
        DiscordActivity editing; editing.details = "Editing \"Q\""; editing.state = "\xED\x95\x9C\xEA\xB8\x80 project"; editing.start = 1700000000;
        presence.Set(editing);
        presence.Start("123456");
        Accept(server); Handshake(server);
        uint32_t op = 0; auto frame = ReadFrame(server, op);
        Need(op == 1 && frame.find("\"cmd\":\"SET_ACTIVITY\"") != std::string::npos && frame.find("\"details\":\"Editing \\\"Q\\\"\"") != std::string::npos
                 && frame.find(editing.state) != std::string::npos && frame.find("\"timestamps\":{\"start\":1700000000}") != std::string::npos
                 && frame.find("\"pid\":" + std::to_string(GetCurrentProcessId())) != std::string::npos, "Bad first activity: " + frame);
        Need(presence.Connected(), "Presence did not report the READY connection");

        WriteFrame(server, 3, "{\"ping\":7}");
        frame = ReadFrame(server, op); Need(op == 4 && frame == "{\"ping\":7}", "Ping was not answered");

        presence.Set(editing);  // unchanged: nothing is sent
        DiscordActivity playing = editing; playing.details = "Playing";
        presence.Set(playing);
        frame = ReadFrame(server, op); Need(op == 1 && frame.find("\"details\":\"Playing\"") != std::string::npos, "Changed activity was not sent (or an unchanged one was): " + frame);

        // Discord restarts: the activity is sent again on the new connection.
        DisconnectNamedPipe(server); CloseHandle(server);
        server = Serve(base + L"0"); Accept(server); Handshake(server);
        frame = ReadFrame(server, op); Need(op == 1 && frame.find("\"details\":\"Playing\"") != std::string::npos, "Activity was not resent after reconnecting: " + frame);

        std::thread stop([&] { presence.Stop(); });
        frame = ReadFrame(server, op); stop.join();
        Need(op == 1 && frame.find("SET_ACTIVITY") != std::string::npos && frame.find("\"activity\"") == std::string::npos, "Stop did not clear the activity: " + frame);
        CloseHandle(server);

        DiscordPresence invalid(base); invalid.Start("not-an-id");
        Need(!invalid.Connected() && !invalid.LastError().empty(), "Non-numeric application ID was accepted");
        std::cout << "Discord presence: handshake, activity JSON, ping, change detection, reconnect, clear and ID check passed.\n";
        return 0;
    } catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
