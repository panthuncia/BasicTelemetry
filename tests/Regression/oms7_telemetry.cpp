// Review round 7, area oms: BasicTelemetry. No device.
// Usage: Regression_oms7_telemetry <F3|F4> [scratch folder for F3]
// Exit: 0 pass, 1 bug, 2 the control or the setup is broken.
//
// Origin of the expected values:
// F3: Artifacts.cpp at WriteJson: "Recorded names can carry non-UTF-8 bytes ... replace them rather than throw, since this
//     runs from Session's destructor". Scope text is such a name, and is also cut to 128 bytes wherever that falls.
// F4: two threads record the same number of samples, so half of the merged samples come from each. The test accepts a quarter.
#include <BasicTelemetry/Artifacts.h>
#include <BasicTelemetry/Telemetry.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

namespace {

using namespace basic_telemetry;

// The number of lines in events.jsonl for a session of one scope with this text; -1 when writing it threw or failed.
int EventsWritten(const std::filesystem::path& folder, std::string_view text) {
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    Session session({ .mode = CaptureMode::Trace, .maximumTraceEvents = 128 });
    {
        static const Callsite callsite("oms.text");
        Scope scope(callsite);
        scope.Text(text);
    }
    std::string error;
    try {
        if (!WriteArtifacts(session.Snapshot(), { .outputDirectory = folder, .writeSqlite = false, .writeMarkdown = false }, &error)) {
            std::printf("  WriteArtifacts failed: %s\n", error.c_str());
            return -1;
        }
    } catch (const std::exception& thrown) {
        std::printf("  WriteArtifacts threw: %s\n", thrown.what());
        return -1;
    }
    std::ifstream input(folder / "events.jsonl", std::ios::binary);
    int lines = 0;
    for (std::string line; std::getline(input, line);) lines += !line.empty();
    return lines;
}

int F3(const std::filesystem::path& folder) {
    if (EventsWritten(folder, "meshes/plain.nif") != 1) { std::puts("CONTROL broken: an ASCII text is not written"); return 2; }
    std::puts("CONTROL ok: an ASCII text is written");
    int bugs = 0;
    if (const int lines = EventsWritten(folder, "meshes/m\xF6" "bel.nif"); lines != 1) {
        std::printf("BUG oms-F3: expected 1 event for a text in a legacy code page, got %d\n", lines);
        ++bugs;
    }
    // Valid UTF-8 whose two-byte character lies on bytes 127 and 128.
    if (const int lines = EventsWritten(folder, std::string(127, 'a') + "\xC3\xB6" + ".nif"); lines != 1) {
        std::printf("BUG oms-F3: expected 1 event for a long UTF-8 text, got %d\n", lines);
        ++bugs;
    }
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    if (!bugs) std::puts("PASS oms-F3");
    return bugs ? 1 : 0;
}

struct Kept { std::int64_t tens = 0, thousands = 0; std::uint64_t count = 0; };

// Two threads record 64 samples each, one after the other: 10 on the first, 1000 on the second.
Kept Merged(std::size_t retained) {
    Session session({ .mode = CaptureMode::Summary, .retainedSamplesPerMetric = retained });
    const Distribution distribution("oms.distribution");
    for (const std::uint64_t value : { std::uint64_t{ 10 }, std::uint64_t{ 1000 } })
        std::thread([&] { for (int i = 0; i < 64; ++i) distribution.Record(value); }).join();
    Kept kept;
    for (const auto& metric : session.Snapshot().metrics) {
        if (metric.name != "oms.distribution") continue;
        const auto& samples = metric.distribution.retainedSamples;
        kept = { std::ranges::count(samples, std::uint64_t{ 10 }), std::ranges::count(samples, std::uint64_t{ 1000 }), metric.distribution.count };
    }
    return kept;
}

int F4() {
    if (const auto all = Merged(256); all.count != 128 || all.tens != 64 || all.thousands != 64) {
        std::puts("CONTROL broken: with room for every sample, not every sample is kept");
        return 2;
    }
    std::puts("CONTROL ok: with room for every sample, both threads' samples are kept");
    const auto kept = Merged(64);
    if (kept.count != 128) { std::puts("SETUP broken: samples were lost"); return 2; }
    if (std::min(kept.tens, kept.thousands) >= 16) { std::puts("PASS oms-F4"); return 0; }
    std::printf("BUG oms-F4: expected about 32 of the 64 kept samples from each thread, got %lld and %lld\n",
        static_cast<long long>(kept.tens), static_cast<long long>(kept.thousands));
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    const std::string_view which = argc > 1 ? argv[1] : "";
    try {
        if (which == "F3") return F3(argc > 2 ? std::filesystem::path(argv[2]) : std::filesystem::temp_directory_path() / "review7_oms_f3");
        if (which == "F4") return F4();
    } catch (const std::exception& error) {
        std::printf("SETUP broken: %s\n", error.what());
        return 2;
    }
    std::puts("usage: Regression_oms7_telemetry <F3|F4> [folder]");
    return 2;
}
