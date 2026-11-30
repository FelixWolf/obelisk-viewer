#include "Programs.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_process.h>

#include <cstdio>
#include <cstdlib>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <unistd.h>
#endif

namespace viewer
{

namespace fs = std::filesystem;

fs::path siblingProgram(std::string_view name)
{
    const char* base = SDL_GetBasePath();
    std::string file(name);
#if defined(_WIN32)
    file += ".exe";
#endif
    // SDL's paths are UTF-8.
    const std::string folder = base ? base : "";
    return fs::path(std::u8string(folder.begin(), folder.end())) / file;
}

bool startInPlace(const fs::path& program, const std::vector<std::string>& arguments)
{
    const std::u8string name = program.u8string();
    std::vector<std::string> all{std::string(name.begin(), name.end())};
    all.insert(all.end(), arguments.begin(), arguments.end());
#if defined(_WIN32)
    std::vector<const char*> argv;
    for(const std::string& a : all)
    {
        argv.push_back(a.c_str());
    }
    argv.push_back(nullptr);
    // Not waited for, and not ended when this one is.
    SDL_Process* process = SDL_CreateProcess(argv.data(), false);
    if(!process)
    {
        log::error("{} couldn't be started: {}", all[0], SDL_GetError());
        return false;
    }
    SDL_DestroyProcess(process);
    return true;
#else
    std::vector<char*> argv;
    for(std::string& a : all)
    {
        argv.push_back(a.data());
    }
    argv.push_back(nullptr);
    std::fflush(nullptr);
    execv(program.c_str(), argv.data());
    log::error("{} couldn't be started: {}", all[0], std::strerror(errno));
    return false;
#endif
}

#if defined(_WIN32)
void logToFileWithoutConsole(const std::string& name)
{
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if(handle != nullptr && handle != INVALID_HANDLE_VALUE &&
       GetFileType(handle) != FILE_TYPE_UNKNOWN)
    {
        return;
    }
    const wchar_t* local = _wgetenv(L"LOCALAPPDATA");
    if(local == nullptr || *local == L'\0')
    {
        return;
    }
    const fs::path directory = fs::path(local) / branding::kDirectory;
    const fs::path file = directory / (name + ".log");
    std::error_code error;
    fs::create_directories(directory, error);
    fs::rename(file, directory / (name + ".old.log"), error); // none the first time
    if(_wfreopen(file.c_str(), L"w", stderr) != nullptr)
    {
        // Unbuffered: a crash loses no lines.
        std::setvbuf(stderr, nullptr, _IONBF, 0);
    }
}
#endif

} // namespace viewer
