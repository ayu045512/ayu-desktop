#pragma once
#include "vendor/nlohmann/json.hpp"
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace lume::shell {
// A local, user-initiated diagnostic ZIP. Default: health, hardware and
// resource summaries with no raw logs, preference files, memory dumps or
// raw Windows crash event records. A separately confirmed private detailed
// export may include relevant local logs, settings and paths; never upload.
struct DiagnosticReportInput {
    std::filesystem::path dataDirectory;  // Lume's Data folder.
    std::filesystem::path logDirectory;   // diag::Directory().
    std::filesystem::path installDirectory;
    std::filesystem::path outputDirectory;  // Empty: the user's desktop. Keeps at most 5 own reports / 160 MiB.
    std::string version;
    std::string note;           // What the user saw, optional.
    bool detailed = false;     // Explicit user confirmation, never persisted.
    nlohmann::json modules = nlohmann::json::object();  // type -> state message.
};
struct DiagnosticReportResult {
    bool ok = false;
    std::filesystem::path path;
    std::string error;
};
DiagnosticReportResult WriteDiagnosticReport(const DiagnosticReportInput& input);
// The same facts as a short text a user can paste into a comment or chat:
// version, Windows, GPU driver, self-check, failing components, recent
// crashes and where the logs are. No files are written.
std::string DiagnosticText(const DiagnosticReportInput& input);
// Page command {"version":1,"scope":"diagnostic-report","action":"...","note":"..."}.
struct DiagnosticReportCommand {
    std::string action;  // create | create-detailed | open-logs | copy | self-check | open-help
    std::string note;
};
std::optional<DiagnosticReportCommand> ParseDiagnosticReportCommand(std::wstring_view message);
// Current-brand Windows error evidence filters, shared with regression tests.
bool DiagnosticEventMatches(std::string_view xml);
bool DiagnosticWerFolderMatches(std::wstring_view name);
// The environment section alone, also logged once at startup.
nlohmann::json DescribeSystem();
}  // namespace lume::shell
