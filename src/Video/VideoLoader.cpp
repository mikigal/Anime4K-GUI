#include "VideoLoader.h"
#include <pch.h>

#include "App.h"
#include "Utilities/Logger.h"
#include "Utilities/Utilities.h"

namespace Upscaler {
    void VideoLoader::LoadVideo(std::string& path) {
        Instance->GetLogger().Debug("Loading video metadata: {}", path);

        long startMillis = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        // Path comes from GLFW as UTF-8, don't let std::filesystem treat it as ANSI
        std::filesystem::path filePath = Utilities::PathFromUtf8(path);
        std::string filePathUtf8 = Utilities::PathToUtf8(filePath);
        std::string jsonString = "";

        TinyProcessLib::Process process(
            Utilities::ToProcessString(std::format("{} -v quiet -print_format json -show_format -show_streams \"{}\"", Utilities::GetFFprobePath(), filePathUtf8)), TinyProcessLib::Process::string_type(),
            [&jsonString](const char* bytes, size_t n) {
                jsonString.append(bytes, n);
            },
            [this](const char* bytes, size_t n) {
                Instance->GetLogger().Info("An error occurred while executing ffprobe, stderr: {}", std::string(bytes, n));
            });

        int exitCode = process.get_exit_status();
        Instance->GetLogger().Debug("ffprobe exited with code {}", exitCode);
        if (exitCode != 0) {
            Instance->GetLogger().Error("Can not analyze file, an error occurred while executing ffprobe, exit code: {}", exitCode);
            return;
        }

        uintmax_t size = std::filesystem::file_size(filePath);

        int height;
        int width;
        int duration;
        int frameRate;
        int totalFrames;
        std::string pixelFormat;
        bool hasSubtitlesStream = false;

        try {
            nlohmann::json json = nlohmann::json::parse(jsonString);
            for (nlohmann::basic_json<> stream: json["streams"]) {
                if (stream["codec_type"] == "subtitle") {
                    hasSubtitlesStream = true;
                }

                if (stream["codec_type"] == "video") {
                    height = stream["height"].get<int>();
                    width = stream["width"].get<int>();
                    duration = std::stof(json["format"]["duration"].get<std::string>());
                    pixelFormat = stream["pix_fmt"].get<std::string>();

                    std::vector<std::string> frameRateSplit = Utilities::Split(stream["avg_frame_rate"].get<std::string>(), "/");
                    float base = std::stof(frameRateSplit[0]);
                    float divider = std::stof(frameRateSplit[1]);
                    frameRate = base / divider;
                }
            }

            totalFrames = frameRate * duration;
            Video video(Utilities::PathToUtf8(filePath.filename()), duration, size, width, height, frameRate, totalFrames, hasSubtitlesStream,
                        pixelFormat, filePathUtf8, STATUS_NOT_STARTED, 0, -1, -1, nullptr);

            long endMillis = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            Instance->GetLogger().Info("Loaded video {} metadata, took {}ms", filePathUtf8, endMillis - startMillis);

            m_Videos.push_back(video);
        } catch (std::exception& e) {
            Instance->GetLogger().Error("Could not analyze file {} using ffprobe, probably it's corrupted", Utilities::PathToUtf8(filePath.filename()));
            Instance->GetLogger().Debug("Exception: {}", e.what());
        }

    }
}
