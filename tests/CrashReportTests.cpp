#include "CrashReport.hpp"
#include "Programs.hpp"

#include "viewer/core/Branding.hpp"
#include "viewer/llsd/Serialization.hpp"

#include <doctest/doctest.h>
#include <zlib.h>

#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <string>

using namespace viewer;
namespace fs = std::filesystem;

namespace
{

constexpr const char* kReport = "crash report 1\n"
                                "version: 1.2.3\n"
                                "os: linux\n"
                                "time: 1764600000\n"
                                "reason: SIGSEGV (not mapped)\n"
                                "seen by: viewer\n"
                                "log: yes\n"
                                "address: 0x0000000000000000\n"
                                "thread: viewer\n"
                                "frames:\n"
                                "0x00005555555551a0 obelisk 0x00000000000011a0\n";

void writeFile(const fs::path& file, const std::string& text)
{
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << text;
}

std::string readFile(const fs::path& file)
{
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

} // namespace

TEST_CASE("crash report: fields")
{
    crash::Report report;
    report.text = kReport;
    crash::parseReport(report);
    CHECK(report.version == "1.2.3");
    CHECK(report.reason == "SIGSEGV (not mapped)");
    CHECK(report.logged);

    crash::Report note;
    note.text = "crash report 1\r\nreason: SIGKILL\r\nlog: no\r\n";
    crash::parseReport(note);
    CHECK(note.reason == "SIGKILL");
    CHECK_FALSE(note.logged);
}

TEST_CASE("crash report: the log's redacted")
{
    const std::string log = "[info] starting in /home/someone/apps\n"
                            "[info] Test Resident: connecting\n"
                            "[info] logged in as Test Resident (01234567-89ab-cdef-0123-456789abcdef); "
                            "region at 1.2.3.4:13000\n"
                            "[info] chat: Other Person: my secret words\n"
                            "[info] chat: (to you) Object: hello Test Resident\n"
                            "[info] agent 01234567-89ab-cdef-0123-456789abcdef moved\n"
                            "[error] crashed";
    const std::string out = crash::redactLog(log, "/home/someone");
    CHECK(out.find("secret") == std::string::npos);
    CHECK(out.find("Test Resident") == std::string::npos);
    CHECK(out.find("01234567-89ab") == std::string::npos);
    CHECK(out.find("/home/someone") == std::string::npos);
    CHECK(out.find("[info] chat: (left out)\n") != std::string::npos);
    CHECK(out.find("~/apps") != std::string::npos);
    CHECK(out.find("(your name): connecting") != std::string::npos);
    CHECK(out.find("agent (your id) moved") != std::string::npos);
    CHECK(out.ends_with("[error] crashed"));
    // Nothing to take out: as it was.
    CHECK(crash::redactLog("[info] fine\n", "") == "[info] fine\n");
}

TEST_CASE("crash report: JSON strings")
{
    CHECK(crash::jsonString("a\"b\\c\nd\te\x01") == "\"a\\\"b\\\\c\\nd\\te\\u0001\"");
    CHECK(crash::jsonString("caf\xC3\xA9 \xF0\x9F\x98\x80") == "\"caf\xC3\xA9 \xF0\x9F\x98\x80\"");
    // Broken UTF-8: replaced, never passed on.
    CHECK(crash::jsonString("a\xC3") == "\"a\xEF\xBF\xBD\"");
    CHECK(crash::jsonString("\xFF") == "\"\xEF\xBF\xBD\"");
    CHECK(crash::jsonString("\xC0\xAF") == "\"\xEF\xBF\xBD\xEF\xBF\xBD\"");       // overlong
    CHECK(crash::jsonString("\xED\xA0\x80") == "\"\xEF\xBF\xBD\xEF\xBF\xBD\xEF\xBF\xBD\""); // surrogate

    // Packed for sending: zlib unpacks it as it was.
    const std::string big(100000, 'x');
    const std::vector<uint8_t> packed = crash::gzip(big);
    REQUIRE(!packed.empty());
    CHECK(packed.size() < 1000);
    CHECK(packed[0] == 0x1f);
    CHECK(packed[1] == 0x8b);
    std::string unpacked(big.size(), '\0');
    z_stream stream{};
    REQUIRE(inflateInit2(&stream, 15 + 16) == Z_OK);
    stream.next_in = const_cast<Bytef*>(packed.data());
    stream.avail_in = static_cast<uInt>(packed.size());
    stream.next_out = reinterpret_cast<Bytef*>(unpacked.data());
    stream.avail_out = static_cast<uInt>(unpacked.size());
    CHECK(inflate(&stream, Z_FINISH) == Z_STREAM_END);
    inflateEnd(&stream);
    CHECK(unpacked == big);

    const std::string body = crash::uploadBody(kReport, "line \xFF\n");
    const auto root = llsd::fromJson(body);
    REQUIRE(root);
    CHECK((*root)["report"].asString() == kReport);
    CHECK((*root)["log"].asString() == "line \xEF\xBF\xBD\n");
}

TEST_CASE("crash report: how a program ended")
{
    CHECK(classifyExit(0).how == ProgramExit::How::Exited);
    CHECK(classifyExit(kExitShowLauncher).code == kExitShowLauncher);
#if defined(_WIN32)
    const ProgramExit fault = classifyExit(static_cast<int>(0xC0000005u));
    CHECK(fault.how == ProgramExit::How::Crashed);
    CHECK(fault.description == "exception 0xC0000005");
    CHECK(classifyExit(3).how == ProgramExit::How::Crashed);
#else
    const ProgramExit fault = classifyExit(-SIGSEGV);
    CHECK(fault.how == ProgramExit::How::Crashed);
    CHECK(fault.description == "SIGSEGV");
    CHECK(classifyExit(-SIGKILL).how == ProgramExit::How::Crashed);
    CHECK(classifyExit(-SIGTERM).how == ProgramExit::How::Stopped);
    CHECK(classifyExit(-SIGINT).how == ProgramExit::How::Stopped);
#endif
}

#if !defined(_WIN32)
TEST_CASE("crash report: running a program and seeing it end")
{
    const auto crashed = runAndWait("/bin/sh", {"-c", "kill -SEGV $$"});
    REQUIRE(crashed);
    CHECK(crashed->how == ProgramExit::How::Crashed);
    CHECK(crashed->description == "SIGSEGV");
    // The viewer's told it's watched.
    const auto watched =
        runAndWait("/bin/sh", {"-c", std::format("test \"${}\" = 1 && exit 75", kWatchedVariable)});
    REQUIRE(watched);
    CHECK(watched->how == ProgramExit::How::Exited);
    CHECK(watched->code == kExitShowLauncher);
    CHECK_FALSE(runAndWait("/nonexistent/program", {}));
}

TEST_CASE("crash report: waiting, kept logs, notes")
{
    const fs::path state = fs::path(VIEWER_TEST_TEMP_DIR) / "crash-state";
    fs::remove_all(state);
    setenv("XDG_STATE_HOME", state.c_str(), 1);
    const fs::path logs = state / branding::kDirectory;
    const std::string logName = std::string(branding::kExecutable) + ".log";
    REQUIRE(logDirectory() == logs);

    CHECK(crash::pending().empty());

    // The viewer's report, and its run's log still the current one.
    writeFile(crash::directory() / "1000-42" / crash::kReportFile, kReport);
    writeFile(logs / logName, "[info] the crashed run\n");
    // Not ours, or not finished: left alone.
    writeFile(crash::directory() / "junk" / crash::kReportFile, kReport);
    fs::create_directories(crash::directory() / "999-1");

    auto reports = crash::pending();
    REQUIRE(reports.size() == 1);
    CHECK(reports[0].started == 1000);
    CHECK(crash::reportSince(1000));
    CHECK_FALSE(crash::reportSince(1001));
    CHECK(crash::logFor(reports[0]) == "[info] the crashed run\n");

    // The viewer starts again: that log's kept with it.
    crash::keepLog();
    writeFile(logs / logName, "[info] the next run\n");
    CHECK(readFile(reports[0].folder / logName) == "[info] the crashed run\n");
    CHECK(crash::logFor(reports[0]) == "[info] the crashed run\n");

    // The launcher's note for a run that left none, newest first.
    ProgramExit killed;
    killed.how = ProgramExit::How::Crashed;
    killed.description = "SIGKILL";
    crash::writeNote(killed, 2000);
    reports = crash::pending();
    REQUIRE(reports.size() == 2);
    CHECK(reports[0].started == 2000);
    CHECK(reports[0].reason == "SIGKILL");
    CHECK(reports[0].version == VIEWER_VERSION);

    // At most kKeep.
    for(int i = 0; i < 10; i++)
    {
        writeFile(crash::directory() / std::format("{}-1", 3000 + i) / crash::kReportFile, kReport);
    }
    reports = crash::pending();
    CHECK(reports.size() == crash::kKeep);
    CHECK(reports.back().started == 3005);
    CHECK_FALSE(fs::exists(crash::directory() / "1000-42"));

    crash::discard(reports.front());
    CHECK(crash::pending().size() == crash::kKeep - 1);

    unsetenv("XDG_STATE_HOME");
    fs::remove_all(state);
}
#endif
