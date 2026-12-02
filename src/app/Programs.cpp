#include "Programs.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/core/Log.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_process.h>
#include <SDL3/SDL_properties.h>
#include <SDL3/SDL_stdinc.h>

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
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

ProgramExit classifyExit(int status)
{
    ProgramExit exit;
#if defined(_WIN32)
    const auto code = static_cast<uint32_t>(status);
    if(code == 0x40010004u) // DBG_TERMINATE_PROCESS: a debugger ended it
    {
        exit.how = ProgramExit::How::Stopped;
        exit.description = "ended by a debugger";
    }
    else if(code >= 0xC0000000u) // NTSTATUS errors: an unhandled exception
    {
        exit.how = ProgramExit::How::Crashed;
        exit.description = std::format("exception 0x{:08X}", code);
    }
    else if(code == 3) // abort(), and so std::terminate
    {
        exit.how = ProgramExit::How::Crashed;
        exit.description = "aborted";
    }
    else
    {
        exit.code = status;
    }
#else
    if(status >= 0)
    {
        exit.code = status;
        return exit;
    }
    const int signal = -status;
    static constexpr std::pair<int, const char*> kNames[] = {
        {SIGHUP, "SIGHUP"},   {SIGINT, "SIGINT"},   {SIGQUIT, "SIGQUIT"}, {SIGILL, "SIGILL"},
        {SIGTRAP, "SIGTRAP"}, {SIGABRT, "SIGABRT"}, {SIGBUS, "SIGBUS"},   {SIGFPE, "SIGFPE"},
        {SIGKILL, "SIGKILL"}, {SIGSEGV, "SIGSEGV"}, {SIGPIPE, "SIGPIPE"}, {SIGALRM, "SIGALRM"},
        {SIGTERM, "SIGTERM"}, {SIGSYS, "SIGSYS"},
    };
    exit.description = std::format("signal {}", signal);
    for(const auto& [number, name] : kNames)
    {
        if(number == signal)
        {
            exit.description = name;
        }
    }
    exit.how = signal == SIGTERM || signal == SIGINT || signal == SIGHUP
                   ? ProgramExit::How::Stopped
                   : ProgramExit::How::Crashed;
#endif
    return exit;
}

std::optional<ProgramExit> runAndWait(const fs::path& program,
                                      const std::vector<std::string>& arguments)
{
    const std::u8string name = program.u8string();
    std::vector<std::string> all{std::string(name.begin(), name.end())};
    all.insert(all.end(), arguments.begin(), arguments.end());
    std::vector<const char*> argv;
    for(const std::string& a : all)
    {
        argv.push_back(a.c_str());
    }
    argv.push_back(nullptr);

    SDL_Environment* environment = SDL_CreateEnvironment(true);
    if(environment)
    {
        SDL_SetEnvironmentVariable(environment, kWatchedVariable, "1", true);
    }
    const SDL_PropertiesID properties = SDL_CreateProperties();
    SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, argv.data());
    if(environment)
    {
        SDL_SetPointerProperty(properties, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, environment);
    }
    std::fflush(nullptr);
    SDL_Process* process = SDL_CreateProcessWithProperties(properties);
    SDL_DestroyProperties(properties);
    if(environment)
    {
        SDL_DestroyEnvironment(environment);
    }
    if(!process)
    {
        log::error("{} couldn't be started: {}", all[0], SDL_GetError());
        return std::nullopt;
    }
    int status = 0;
    if(!SDL_WaitProcess(process, true, &status))
    {
        log::error("{}: couldn't wait for it: {}", all[0], SDL_GetError());
        SDL_DestroyProcess(process);
        return std::nullopt;
    }
    SDL_DestroyProcess(process);
    return classifyExit(status);
}

fs::path logDirectory()
{
#if defined(_WIN32)
    const wchar_t* local = _wgetenv(L"LOCALAPPDATA");
    if(local != nullptr && *local != L'\0')
    {
        return fs::path(local) / branding::kDirectory;
    }
#elif defined(__APPLE__)
    if(const char* home = std::getenv("HOME"); home && *home)
    {
        return fs::path(home) / "Library" / "Logs" / branding::kDirectory;
    }
#else
    if(const char* state = std::getenv("XDG_STATE_HOME"); state && *state)
    {
        return fs::path(state) / branding::kDirectory;
    }
    if(const char* home = std::getenv("HOME"); home && *home)
    {
        return fs::path(home) / ".local" / "state" / branding::kDirectory;
    }
#endif
    return fs::temp_directory_path() / branding::kDirectory;
}

bool logToFileWithoutConsole(const std::string& name)
{
#if defined(_WIN32)
    const HANDLE handle = GetStdHandle(STD_ERROR_HANDLE);
    if(handle != nullptr && handle != INVALID_HANDLE_VALUE &&
       GetFileType(handle) != FILE_TYPE_UNKNOWN)
    {
        return false;
    }
#else
    // A terminal, or a pipe (an IDE, `| tee`): someone's reading. Otherwise
    // it's /dev/null, the journal's socket, ~/.xsession-errors...
    struct stat status{};
    if(isatty(STDERR_FILENO) ||
       (fstat(STDERR_FILENO, &status) == 0 && S_ISFIFO(status.st_mode)))
    {
        return false;
    }
#endif
    const fs::path directory = logDirectory();
    const fs::path file = directory / (name + ".log");
    std::error_code error;
    fs::create_directories(directory, error);
    fs::rename(file, directory / (name + ".old.log"), error); // none the first time
#if defined(_WIN32)
    if(_wfreopen(file.c_str(), L"w", stderr) == nullptr)
#else
    if(std::freopen(file.c_str(), "w", stderr) == nullptr)
#endif
    {
        return false;
    }
    // Unbuffered: a crash loses no lines.
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    return true;
}

} // namespace viewer
