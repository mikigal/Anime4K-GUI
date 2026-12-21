#ifndef UTILITIES_H
#define UTILITIES_H
#include <pch.h>

#include "Data/UpscalingStatus.h"

#ifdef _WIN32
#include "WindowsUtilities.h"
#endif

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#endif

namespace Upscaler {
    class Utilities {
    public:

        static std::vector<std::string> Split(const std::string& input, const std::string& delimiter) {
            std::vector<std::string> tokens;
            size_t start = 0;
            size_t end = 0;

            while ((end = input.find(delimiter, start)) != std::string::npos) {
                tokens.push_back(input.substr(start, end - start));
                start = end + delimiter.length();
            }

            // Ostatni fragment po ostatnim delimiterze
            tokens.push_back(input.substr(start));

            return tokens;
        }

        static std::string FormatTime(int totalSeconds) {
            if (totalSeconds <= 0) {
                return "00:00";
            }

            int hours = totalSeconds / 3600;
            int minutes = (totalSeconds % 3600) / 60;
            int seconds = totalSeconds % 60;

            std::ostringstream oss;
            if (hours > 0) {
                oss << std::setw(2) << std::setfill('0') << hours << ":"
                    << std::setw(2) << std::setfill('0') << minutes << ":"
                    << std::setw(2) << std::setfill('0') << seconds;
                return oss.str();
            }

            oss << std::setw(2) << std::setfill('0') << minutes << ":"
                    << std::setw(2) << std::setfill('0') << seconds;
            return oss.str();
        }

        static std::string ToMegabytes(uintmax_t bytes) {
            double bytesPerMb = 1024.0 * 1024.0;
            double bytesPerGb = 1024.0 * 1024.0 * 1024.0;

            std::ostringstream oss;
            if (bytes >= static_cast<uintmax_t>(bytesPerGb)) {
                double gb = bytes / bytesPerGb;
                oss << std::fixed << std::setprecision(2) << gb << " GB";
                return oss.str();
            }

            double mb = bytes / bytesPerMb;
            oss << std::fixed << std::setprecision(0) << mb << " MB";
            return oss.str();
        }

        // All strings inside the app (GLFW drop paths, ffmpeg command lines, logs) are UTF-8.
        // std::filesystem::path(std::string) and path::string() use the ANSI code page on Windows,
        // which destroys non-Latin characters (e.g. Cyrillic), so always convert explicitly.
        static std::filesystem::path PathFromUtf8(const std::string& utf8) {
            return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
        }

        // Converts a UTF-8 string to the type used by TinyProcessLib::Process. On Windows the library is built
        // with UNICODE and takes wide strings (CreateProcessW), so non-ASCII characters (e.g. Cyrillic) in paths
        // survive. On other systems it is the same UTF-8 string.
        static TinyProcessLib::Process::string_type ToProcessString(const std::string& utf8) {
#ifdef _WIN32
            if (utf8.empty()) {
                return {};
            }

            int size = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
            if (size <= 0) {
                return {};
            }

            std::wstring wide(static_cast<size_t>(size), L'\0');
            MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), size);
            return wide;
#else
            return utf8;
#endif
        }

        static std::string PathToUtf8(const std::filesystem::path& path) {
            std::u8string utf8 = path.u8string();
            return std::string(utf8.begin(), utf8.end());
        }

        // outputDirectory (UTF-8) is where the file should be placed, empty means next to the source file
        // testClip adds a different suffix, so a short test fragment never overwrites a fully upscaled video
        static std::string AddUpscaledSuffix(std::string pathStr, std::string extension, const std::string& outputDirectory = "", bool testClip = false) {
            namespace fs = std::filesystem;

            fs::path path = PathFromUtf8(pathStr);
            fs::path parent = outputDirectory.empty() ? path.parent_path() : PathFromUtf8(outputDirectory);
            std::string stem = PathToUtf8(path.stem());

            std::string extensionLower = extension;
            std::ranges::transform(extensionLower, extensionLower.begin(), ::tolower);
            fs::path newPath = parent / PathFromUtf8(stem + (testClip ? "_upscaled_test." : "_upscaled.") + extensionLower);
            return PathToUtf8(newPath);
        }


        static bool IsSupportedVideoFile(const std::string& path) {
            std::string lower = path;
            std::ranges::transform(lower, lower.begin(), ::tolower);
            return lower.ends_with(".mp4") || lower.ends_with(".avi") || lower.ends_with(".mkv");
        }

        // Supported videos placed directly in the folder (not in its subfolders), sorted by name. Paths are UTF-8
        static std::vector<std::string> ListVideoFiles(const std::string& folderUtf8) {
            namespace fs = std::filesystem;

            std::vector<std::string> files;
            std::error_code error;
            for (fs::directory_iterator it(PathFromUtf8(folderUtf8), error), end; !error && it != end; it.increment(error)) {
                std::error_code entryError;
                if (!it->is_regular_file(entryError)) {
                    continue;
                }

                std::string path = PathToUtf8(it->path());
                if (IsSupportedVideoFile(path)) {
                    files.push_back(path);
                }
            }

            std::ranges::sort(files);
            return files;
        }

        // Escapes a value (e.g. a file path) for use as an ffmpeg filter option, in two steps:
        // 1. option level: '\\', ':' and '\'' are escaped with a backslash
        // 2. filtergraph level: the whole value is wrapped in single quotes (a quote inside becomes '\'')
        // The result is safe for paths with spaces, drive letters, commas, brackets, quotes and so on.
        static std::string EscapeFilterValue(const std::string& value) {
            std::string option;
            for (char c : value) {
                if (c == '\\' || c == ':' || c == '\'') {
                    option += '\\';
                }
                option += c;
            }

            std::string quoted = "'";
            for (char c : option) {
                if (c == '\'') {
                    quoted += "'\\''";
                } else {
                    quoted += c;
                }
            }
            quoted += "'";
            return quoted;
        }

       template<typename T>
       static std::string ReplaceAll(std::string str, const std::string& from, const T& value) {
            std::ostringstream oss;
            oss << value;
            std::string to = oss.str();
            size_t pos = 0;

            while ((pos = str.find(from, pos)) != std::string::npos) {
                str.replace(pos, from.length(), to);
                pos += to.length();
            }

            return str;
        }

        static std::string FormatStatus(int upscalingStatus) {
            switch (upscalingStatus) {
                case STATUS_NOT_STARTED:
                    return "Not started";
                case STATUS_WAITING:
                    return "Waiting";
                case STATUS_PROCESSING:
                    return "Processing";
                case STATUS_FAILED:
                    return "Failed";
                case STATUS_FINISHED:
                    return "Finished";
                case STATUS_TEST_FINISHED:
                    return "Test finished";
                case STATUS_CANCELLED:
                    return "Cancelled";
                default:
                     return "Unknown";
            }
        }

        static bool IsEmpty(std::string str) {
            return str.empty() || std::all_of(str.begin(), str.end(), [](unsigned char c){ return std::isspace(c); });
        }

        static bool IsLinux() {
#ifdef __linux__
            return true;
#else
            return false;
#endif
        }


#ifdef __APPLE__
        static std::string GetAppBundlePath() {
            CFBundleRef mainBundle = CFBundleGetMainBundle();
            if (!mainBundle)
                return "";

            CFURLRef bundleURL = CFBundleCopyBundleURL(mainBundle);
            if (!bundleURL)
                return "";

            char path[PATH_MAX];
            if (!CFURLGetFileSystemRepresentation(bundleURL, true, (UInt8*)path, PATH_MAX))
            {
                CFRelease(bundleURL);
            }

            CFRelease(bundleURL);
            return std::string(path);
        }
#endif

        static std::string GetFFmpegPath() {
#ifdef _WIN32
            std::filesystem::path ffmpegPath = std::filesystem::path("ffmpeg") / "ffmpeg.exe";
            return ffmpegPath.string();
#elifdef  __APPLE__
            return GetAppBundlePath() + "/Contents/Resources/ffmpeg";
#else
            // Use ffmpeg from path
            return "ffmpeg";
#endif
        }


        static std::string GetFFprobePath() {
#ifdef _WIN32
            std::filesystem::path ffprobePath = std::filesystem::path("ffmpeg") / "ffprobe.exe";
            return ffprobePath.string();
#elifdef  __APPLE__
            return GetAppBundlePath() + "/Contents/Resources/ffprobe";
#else
            // Use ffprobe from path
            return "ffprobe";
#endif
        }

        // Turns the computer off. Applications are not force closed, so one with unsaved work may block it
        static void ShutdownComputer(Logger& logger) {
#ifdef _WIN32
            const char* command = "shutdown /s /t 0";
#elifdef  __APPLE__
            const char* command = "osascript -e 'tell app \"System Events\" to shut down'";
#else
            const char* command = "systemctl poweroff";
#endif
            TinyProcessLib::Process process(ToProcessString(command), TinyProcessLib::Process::string_type());
            int exitCode = process.get_exit_status();
            if (exitCode != 0) {
                logger.Error("Could not shut down the computer, exit code: {}", exitCode);
            }
        }

        static void PreventSleep(Logger& logger) {
#ifdef _WIN32
            Windows::PreventSleep(logger);
#else
            logger.Warn("Sleep prevention is not supported on your operating system. Please ensure your computer does not go to sleep while processing videos.");
#endif

        }
    };
}
#endif //UTILITIES_H
