#include "CrashHandler.hpp"

#include "CrashReport.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <string>
#include <system_error>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <csignal>
#include <cstdlib>
#include <process.h>
#else
#include <csignal>
#include <execinfo.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>
#endif

namespace viewer::crash
{

namespace
{

constexpr int kMaxFrames = 64;
constexpr size_t kPathSize = 4096;

// Made ready by installHandler, read by the handler.
char gFolder[kPathSize];     // crash/<started>-<pid> (UTF-8)
char gReport[kPathSize];     // .../report.txt
char gLogLine[kPathSize + 128]; // "[error] ... crashed; ..." for the log
bool gLogged = false;
int64_t gStarted = 0;
// What std::terminate was called for (onTerminate), when it's known.
char gTerminate[1024];
std::atomic<bool> gCrashing{false};

// Formats into a fixed buffer and writes it out: no allocation.
class Writer
{
public:
    using Sink = void (*)(const char* data, size_t size, void* context);

    Writer(Sink sink, void* context) : sink_(sink), context_(context) {}
    ~Writer() { flush(); }

    Writer& text(const char* s)
    {
        while(*s)
        {
            put(*s++);
        }
        return *this;
    }
    Writer& hex(uint64_t value)
    {
        char digits[16];
        for(int i = 15; i >= 0; i--)
        {
            digits[i] = "0123456789abcdef"[value & 0xF];
            value >>= 4;
        }
        text("0x");
        for(char d : digits)
        {
            put(d);
        }
        return *this;
    }
    Writer& number(int64_t value)
    {
        if(value < 0)
        {
            put('-');
            value = -value;
        }
        char digits[20];
        int n = 0;
        do
        {
            digits[n++] = static_cast<char>('0' + value % 10);
            value /= 10;
        } while(value != 0 && n < 20);
        while(n > 0)
        {
            put(digits[--n]);
        }
        return *this;
    }
    Writer& line(const char* key, const char* value)
    {
        return text(key).text(": ").text(value).text("\n");
    }
    void flush()
    {
        if(size_ > 0)
        {
            sink_(buffer_, size_, context_);
            size_ = 0;
        }
    }

private:
    void put(char c)
    {
        if(size_ == sizeof(buffer_))
        {
            flush();
        }
        buffer_[size_++] = c;
    }

    Sink sink_;
    void* context_;
    char buffer_[2048];
    size_t size_ = 0;
};

const char* osName()
{
#if defined(_WIN32)
    return "windows";
#elif defined(__APPLE__)
    return "macos";
#else
    return "linux";
#endif
}

void writeHeader(Writer& w, const char* reason)
{
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
        std::chrono::system_clock::now().time_since_epoch());
    w.text(kReportHeader.data()).text("\n");
    w.line("version", VIEWER_VERSION);
    w.line("os", osName());
    w.text("time: ").number(now.count()).text("\n");
    w.line("reason", reason);
    w.line("seen by", "viewer");
    w.line("log", gLogged ? "yes" : "no");
    if(gTerminate[0] != '\0')
    {
        w.line("terminate", gTerminate);
    }
}

// The last part of a path, either separator.
const char* baseName(const char* path)
{
    const char* name = path;
    for(const char* p = path; *p; p++)
    {
        if(*p == '/' || *p == '\\')
        {
            name = p + 1;
        }
    }
    return name;
}

// std::terminate: what it was for, then abort() (which the handler sees).
[[noreturn]] void onTerminate()
{
    const char* what = "no exception";
    std::string message;
    if(const std::exception_ptr current = std::current_exception())
    {
        what = "an exception that isn't a std::exception";
        try
        {
            std::rethrow_exception(current);
        }
        catch(const std::exception& e)
        {
            message = std::format("{}", e.what());
            what = message.c_str();
        }
        catch(...)
        {
        }
    }
    std::strncpy(gTerminate, what, sizeof(gTerminate) - 1);
    // One line: the report's a line per field.
    for(char& c : gTerminate)
    {
        if(c == '\n' || c == '\r')
        {
            c = ' ';
        }
    }
    std::abort();
}

void prepare(bool logged)
{
    gLogged = logged;
    gStarted = std::chrono::duration_cast<std::chrono::seconds>(
                   std::chrono::system_clock::now().time_since_epoch())
                   .count();
#if defined(_WIN32)
    const int pid = _getpid();
#else
    const int pid = static_cast<int>(getpid());
#endif
    std::error_code error;
    std::filesystem::create_directories(directory(), error);
    const std::filesystem::path folder = directory() / std::format("{}-{}", gStarted, pid);
    const std::u8string f = folder.u8string();
    const std::u8string r = (folder / kReportFile).u8string();
    std::snprintf(gFolder, sizeof(gFolder), "%s", reinterpret_cast<const char*>(f.c_str()));
    std::snprintf(gReport, sizeof(gReport), "%s", reinterpret_cast<const char*>(r.c_str()));
    std::snprintf(gLogLine, sizeof(gLogLine), "\n[error] the viewer crashed; a crash report is in %s\n",
                  gFolder);
    std::set_terminate(onTerminate);
}

#if defined(_WIN32)

// --- Windows ----------------------------------------------------------------

std::wstring wide(const char* utf8)
{
    const int size = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, nullptr, 0);
    std::wstring out(size > 0 ? size - 1 : 0, L'\0');
    if(size > 1)
    {
        MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out.data(), size);
    }
    return out;
}

// Wide copies, made by installHandler.
wchar_t gFolderW[kPathSize];
wchar_t gReportW[kPathSize];

void writeToHandle(const char* data, size_t size, void* context)
{
    DWORD written = 0;
    WriteFile(static_cast<HANDLE>(context), data, static_cast<DWORD>(size), &written, nullptr);
}

const char* exceptionName(DWORD code)
{
    switch(code)
    {
    case EXCEPTION_ACCESS_VIOLATION: return "access violation";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "array bounds exceeded";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "datatype misalignment";
    case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "float divide by zero";
    case EXCEPTION_IN_PAGE_ERROR: return "in-page error";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "illegal instruction";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "integer divide by zero";
    case EXCEPTION_PRIV_INSTRUCTION: return "privileged instruction";
    case EXCEPTION_STACK_OVERFLOW: return "stack overflow";
    case EXCEPTION_BREAKPOINT: return "breakpoint";
    default: return "exception";
    }
}

// The module `address` is in: its file's name and where it's loaded.
void writeFrame(Writer& w, uint64_t address, uint64_t imageBase)
{
    HMODULE module = reinterpret_cast<HMODULE>(imageBase);
    if(!module)
    {
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(address), &module);
    }
    w.hex(address).text(" ");
    wchar_t path[MAX_PATH];
    char name[MAX_PATH * 3];
    if(module && GetModuleFileNameW(module, path, MAX_PATH) > 0 &&
       WideCharToMultiByte(CP_UTF8, 0, path, -1, name, sizeof(name), nullptr, nullptr) > 0)
    {
        w.text(baseName(name)).text(" ").hex(address - reinterpret_cast<uint64_t>(module));
    }
    else
    {
        w.text("? ").hex(address);
    }
    w.text("\n");
}

// The stack from `context` (the crash's), by the unwind tables (x64's
// .pdata, which MinGW's GCC writes too).
void writeStack(Writer& w, CONTEXT context)
{
    w.text("frames:\n");
    for(int i = 0; i < kMaxFrames && context.Rip != 0; i++)
    {
        DWORD64 imageBase = 0;
        const DWORD64 pc = context.Rip;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(pc, &imageBase, nullptr);
        writeFrame(w, pc, imageBase);
        if(function)
        {
            void* handlerData = nullptr;
            DWORD64 establisher = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, pc, function, &context, &handlerData,
                             &establisher, nullptr);
        }
        else
        {
            // A leaf function: the return address is on top of the stack.
            if(context.Rsp == 0)
            {
                break;
            }
            context.Rip = *reinterpret_cast<DWORD64*>(context.Rsp);
            context.Rsp += 8;
        }
    }
}

void writeReport(const char* reason, const CONTEXT& context, const char* extra)
{
    CreateDirectoryW(gFolderW, nullptr);
    const HANDLE file = CreateFileW(gReportW, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if(file != INVALID_HANDLE_VALUE)
    {
        Writer w(writeToHandle, file);
        writeHeader(w, reason);
        if(extra)
        {
            w.text(extra);
        }
        w.text("thread: ").number(static_cast<int64_t>(GetCurrentThreadId())).text("\n");
        writeStack(w, context);
        w.flush();
        CloseHandle(file);
    }
    const HANDLE error = GetStdHandle(STD_ERROR_HANDLE);
    if(error && error != INVALID_HANDLE_VALUE)
    {
        writeToHandle(gLogLine, std::strlen(gLogLine), error);
    }
    // stderr itself (the log, when it's a file) is the C runtime's.
    std::fputs(gLogLine, stderr);
}

LONG WINAPI onException(EXCEPTION_POINTERS* pointers)
{
    if(gCrashing.exchange(true))
    {
        // Another thread's reporting; it ends the process.
        Sleep(INFINITE);
    }
    const EXCEPTION_RECORD& record = *pointers->ExceptionRecord;
    char reason[96];
    std::snprintf(reason, sizeof(reason), "%s (0x%08lX)", exceptionName(record.ExceptionCode),
                  static_cast<unsigned long>(record.ExceptionCode));
    char extra[160] = "";
    if((record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION ||
        record.ExceptionCode == EXCEPTION_IN_PAGE_ERROR) &&
       record.NumberParameters >= 2)
    {
        const ULONG_PTR kind = record.ExceptionInformation[0];
        std::snprintf(extra, sizeof(extra), "address: 0x%016llx (%s)\n",
                      static_cast<unsigned long long>(record.ExceptionInformation[1]),
                      kind == 0 ? "reading" : kind == 1 ? "writing" : "executing");
    }
    writeReport(reason, *pointers->ContextRecord, extra);
    // The process ends with the exception's code (the launcher sees it),
    // without Windows' own "stopped working" window.
    return EXCEPTION_EXECUTE_HANDLER;
}

void onAbort(int)
{
    if(gCrashing.exchange(true))
    {
        Sleep(INFINITE);
    }
    CONTEXT context{};
    RtlCaptureContext(&context);
    writeReport("aborted", context, nullptr);
    // abort()'s own exit code, without its message box.
    _exit(3);
}

#else

// --- Linux (and other POSIX) ------------------------------------------------

constexpr int kSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT, SIGTRAP, SIGSYS};
alignas(16) char gAlternateStack[64 * 1024];

void writeToFd(const char* data, size_t size, void* context)
{
    const int fd = static_cast<int>(reinterpret_cast<intptr_t>(context));
    while(size > 0)
    {
        const ssize_t n = write(fd, data, size);
        if(n <= 0)
        {
            return;
        }
        data += n;
        size -= static_cast<size_t>(n);
    }
}

const char* signalName(int signal)
{
    switch(signal)
    {
    case SIGSEGV: return "SIGSEGV";
    case SIGBUS: return "SIGBUS";
    case SIGILL: return "SIGILL";
    case SIGFPE: return "SIGFPE";
    case SIGABRT: return "SIGABRT";
    case SIGTRAP: return "SIGTRAP";
    case SIGSYS: return "SIGSYS";
    default: return "signal";
    }
}

const char* codeName(int signal, int code)
{
    if(code <= 0)
    {
        return "sent"; // raise(), kill(): abort() is one
    }
    if(signal == SIGSEGV)
    {
        return code == SEGV_MAPERR ? "not mapped" : code == SEGV_ACCERR ? "not allowed" : "fault";
    }
    if(signal == SIGBUS)
    {
        return code == BUS_ADRALN ? "misaligned" : code == BUS_ADRERR ? "no such address" : "fault";
    }
    if(signal == SIGFPE)
    {
        return code == FPE_INTDIV ? "integer divide by zero" : "arithmetic";
    }
    return "fault";
}

// Hex digits to a number, moving `p` past them.
uint64_t parseHex(const char*& p)
{
    uint64_t value = 0;
    for(;; p++)
    {
        const char c = *p;
        const int digit = c >= '0' && c <= '9'   ? c - '0'
                          : c >= 'a' && c <= 'f' ? c - 'a' + 10
                          : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                 : -1;
        if(digit < 0)
        {
            return value;
        }
        value = value * 16 + static_cast<uint64_t>(digit);
    }
}

// Each frame's module, from /proc/self/maps: its file's name and the
// frame's offset from where that file's start is loaded.
struct FrameModule
{
    char name[128];
    uint64_t offset;
};
FrameModule gModules[kMaxFrames];

void findModules(void* const* frames, int count)
{
    for(int i = 0; i < count; i++)
    {
        gModules[i].name[0] = '\0';
    }
    const int fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
    if(fd < 0)
    {
        return;
    }
    // "start-end perms offset dev inode path": a line at a time.
    char chunk[4096];
    char line[1024];
    size_t length = 0;
    static char basePath[1024];
    uint64_t base = 0;
    basePath[0] = '\0';
    const auto handle = [&](char* text)
    {
        const char* p = text;
        const uint64_t start = parseHex(p);
        if(*p++ != '-')
        {
            return;
        }
        const uint64_t end = parseHex(p);
        // Past the permissions to the file offset.
        while(*p && *p != ' ')
        {
            p++;
        }
        while(*p == ' ')
        {
            p++;
        }
        while(*p && *p != ' ')
        {
            p++;
        }
        while(*p == ' ')
        {
            p++;
        }
        const uint64_t offset = parseHex(p);
        // Past dev and inode to the path.
        for(int field = 0; field < 2; field++)
        {
            while(*p == ' ')
            {
                p++;
            }
            while(*p && *p != ' ')
            {
                p++;
            }
        }
        while(*p == ' ')
        {
            p++;
        }
        const char* path = p;
        if(*path != '/')
        {
            return; // anonymous, [stack], [vdso]...
        }
        if(offset == 0)
        {
            // A file's first mapping: where it's loaded.
            base = start;
            std::strncpy(basePath, path, sizeof(basePath) - 1);
        }
        for(int i = 0; i < count; i++)
        {
            const auto address = reinterpret_cast<uint64_t>(frames[i]);
            if(address < start || address >= end || gModules[i].name[0] != '\0')
            {
                continue;
            }
            std::strncpy(gModules[i].name, baseName(path), sizeof(gModules[i].name) - 1);
            gModules[i].name[sizeof(gModules[i].name) - 1] = '\0';
            gModules[i].offset =
                std::strcmp(path, basePath) == 0 ? address - base : address - start + offset;
        }
    };
    for(;;)
    {
        const ssize_t n = read(fd, chunk, sizeof(chunk));
        if(n <= 0)
        {
            break;
        }
        for(ssize_t i = 0; i < n; i++)
        {
            if(chunk[i] == '\n')
            {
                line[length] = '\0';
                handle(line);
                length = 0;
            }
            else if(length + 1 < sizeof(line))
            {
                line[length++] = chunk[i];
            }
        }
    }
    close(fd);
}

void onSignal(int signal, siginfo_t* info, void* contextPointer)
{
    if(gCrashing.exchange(true))
    {
        // Another thread's reporting; it ends the process.
        for(;;)
        {
            pause();
        }
    }
    // Something here hanging (a lock the crash left held) mustn't keep the
    // process from ending: SIGALRM's own action ends it.
    alarm(10);

    void* frames[kMaxFrames + 8];
    int count = backtrace(frames, kMaxFrames + 8);
    // From the instruction that crashed: what's above it is this handler.
    uint64_t pc = 0;
#if defined(__x86_64__)
    pc = static_cast<uint64_t>(static_cast<ucontext_t*>(contextPointer)->uc_mcontext.gregs[REG_RIP]);
#elif defined(__aarch64__)
    pc = static_cast<ucontext_t*>(contextPointer)->uc_mcontext.pc;
#else
    (void)contextPointer;
#endif
    int first = 0;
    for(int i = 0; i < count; i++)
    {
        if(reinterpret_cast<uint64_t>(frames[i]) == pc)
        {
            first = i;
            break;
        }
    }
    void** stack = frames + first;
    count = count - first > kMaxFrames ? kMaxFrames : count - first;
    findModules(stack, count);

    mkdir(gFolder, 0700);
    const int fd = open(gReport, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if(fd >= 0)
    {
        Writer w(writeToFd, reinterpret_cast<void*>(static_cast<intptr_t>(fd)));
        char reason[96];
        std::snprintf(reason, sizeof(reason), "%s (%s)", signalName(signal),
                      codeName(signal, info->si_code));
        writeHeader(w, reason);
        if(info->si_code > 0 && (signal == SIGSEGV || signal == SIGBUS))
        {
            w.text("address: ").hex(reinterpret_cast<uint64_t>(info->si_addr)).text("\n");
        }
        // The thread's name ("viewer", "worker 3"...).
        char name[32] = "?";
        if(const int comm = open("/proc/thread-self/comm", O_RDONLY | O_CLOEXEC); comm >= 0)
        {
            const ssize_t n = read(comm, name, sizeof(name) - 1);
            name[n > 0 ? n : 0] = '\0';
            if(n > 0 && name[n - 1] == '\n')
            {
                name[n - 1] = '\0';
            }
            close(comm);
        }
        w.line("thread", name);
        w.text("frames:\n");
        for(int i = 0; i < count; i++)
        {
            w.hex(reinterpret_cast<uint64_t>(stack[i])).text(" ");
            if(gModules[i].name[0] != '\0')
            {
                w.text(gModules[i].name).text(" ").hex(gModules[i].offset);
            }
            else
            {
                w.text("? ").hex(reinterpret_cast<uint64_t>(stack[i]));
            }
            w.text("\n");
        }
        w.flush();
        close(fd);
    }
    writeToFd(gLogLine, std::strlen(gLogLine), reinterpret_cast<void*>(intptr_t{STDERR_FILENO}));

    // Its own action now: once this returns, the fault happens again (or
    // the signal sent is delivered) and the process ends as it would have.
    struct sigaction action{};
    action.sa_handler = SIG_DFL;
    sigemptyset(&action.sa_mask);
    sigaction(signal, &action, nullptr);
    if(info->si_code <= 0)
    {
        raise(signal);
    }
}

#endif

} // namespace

void installHandler(bool logged)
{
    prepare(logged);
#if defined(_WIN32)
    wcsncpy(gFolderW, wide(gFolder).c_str(), kPathSize - 1);
    wcsncpy(gReportW, wide(gReport).c_str(), kPathSize - 1);
    // Room on this thread's stack for the handler after a stack overflow.
    ULONG guarantee = 64 * 1024;
    SetThreadStackGuarantee(&guarantee);
    SetErrorMode(GetErrorMode() | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(onException);
    std::signal(SIGABRT, onAbort);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#else
    // backtrace() loads libgcc the first time, which isn't for a handler.
    void* warmUp[1];
    backtrace(warmUp, 1);
    // Its own stack, to run on after a stack overflow (this thread's).
    stack_t alternate{};
    alternate.ss_sp = gAlternateStack;
    alternate.ss_size = sizeof(gAlternateStack);
    sigaltstack(&alternate, nullptr);
    struct sigaction action{};
    action.sa_sigaction = onSignal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for(const int signal : kSignals)
    {
        sigaction(signal, &action, nullptr);
    }
#endif
}

} // namespace viewer::crash
