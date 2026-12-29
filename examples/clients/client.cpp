// SPDX-License-Identifier: AGPL-3.0-only
// Windows console demo, single-threaded. Uses a named JSON input and a pipe for stdout.
#define NOMINMAX
#include <windows.h>
#include <nlohmann/json.hpp>
#include <iostream>
#include <filesystem>
#include <memory>
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;

int wmain(int argc, wchar_t** argv) {
    if (argc != 2) return 2;
    std::wstring exe = std::filesystem::absolute(argv[1]).wstring();
    std::wstring cmd = L"mangapr run examples/plan.json";
    SECURITY_ATTRIBUTES attr{sizeof(attr), nullptr, TRUE};
    HANDLE r, w;
    if (!CreatePipe(&r, &w, &attr, 0)) return 3;
    Handle reader(r, CloseHandle), writer(w, CloseHandle);
    if (!SetHandleInformation(r, HANDLE_FLAG_INHERIT, 0)) return 3;
    STARTUPINFOW start{};
    start.cb = sizeof(start);
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    start.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    start.hStdOutput = w;
    PROCESS_INFORMATION child{};
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                        nullptr, nullptr, &start, &child)) return 3;
    Handle process(child.hProcess, CloseHandle), thread(child.hThread, CloseHandle);
    writer.reset(); // Read before waiting: large responses can fill the pipe.
    std::string bytes;
    char buffer[8192];
    DWORD count = 0;
    while (ReadFile(r, buffer, sizeof(buffer), &count, nullptr) && count)
        bytes.append(buffer, count);
    WaitForSingleObject(process.get(), INFINITE);
    auto reply = nlohmann::json::parse(bytes, nullptr, false);
    if (reply.is_discarded() || !reply.value("ok", false)) {
        std::cerr << bytes;
        return 1;
    }
    auto &sheet = reply.at("result").at("batches").at(0).at("items").at(0);
    std::cout << "sheet " << sheet.at("sheet") << ", front " << sheet.at("front") << '\n';
    return sheet.at("sheet") == 11 ? 0 : 1;
}
