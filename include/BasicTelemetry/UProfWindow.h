#pragma once

#include <string>
#include <string_view>
#include <vector>

/**
 * AMD uProf profiling windows: profiling runs only while a named zone is open.
 *
 * Install names the zones. A BasicTelemetry Scope (BT_ZONE_SCOPE, BASIC_TELEMETRY_SCOPE, a tally zone while tallies record)
 * whose callsite has one of those names opens the window, as does a UProfWindow placed in code with that name. The window
 * is process-wide: profiling resumes when the first named zone on any thread opens and pauses when the last one closes.
 *
 * It speaks uProf's profile-control protocol (a shared slot per collection and two named events), as uProf's own
 * AMDProfileController does, but finds a collection attached with --pid too. The collection must start paused
 * (AMDuProfCLI collect --start-paused) to listen; until one runs, the window does nothing. Resume and pause are requests
 * the profiler acts on a little later, so a window should span a frame region, not a zone of a few microseconds.
 *
 * Windows only; elsewhere Install does nothing and no zone opens the window.
 */
namespace basic_telemetry::uprof
{
/** @brief Receives the window's few status lines (collection found, periodic request counts). Must not throw. */
using LogSink = void (*)(std::string_view message) noexcept;

/**
 * @brief Names the zones that open the window and installs the scope hook (SetScopeHook), replacing any other.
 * Call once, before any named zone can open. An empty list installs nothing.
 */
void Install(std::vector<std::string> zoneNames, LogSink log = nullptr);

/** @brief Opens the window when name is one of the installed zones; returns whether it did. */
bool Enter(std::string_view name) noexcept;

/** @brief Closes a window that Enter opened. */
void Leave() noexcept;

/** @brief A named window around code that has no BasicTelemetry Scope of that name. */
class Window
{
public:
    explicit Window(std::string_view name) noexcept : m_entered(Enter(name)) {}
    ~Window()
    {
        if (m_entered)
            Leave();
    }
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

private:
    bool m_entered;
};
}
