#include "VideoProcessor.h"

#include "App.h"
#include "pch.h"
#include "Utilities/Utilities.h"
#include <chrono>
#include <thread>

namespace Upscaler {

    void VideoProcessor::StartBatchProcessing() {
        std::vector<Video>& videos = Instance->GetVideoLoader().GetVideos();

        // Test clips are meant to be repeated (with different settings), so already finished videos are not skipped then
        bool testClip = Instance->GetConfiguration().m_TestClip;
        auto isDone = [testClip](Video& v) { return !testClip && v.GetStatus() == STATUS_FINISHED; };

        if (videos.empty() || std::ranges::all_of(videos, isDone)) {
            Instance->GetLogger().Error("There's no videos to be upscaled");
            return;
        }

        Encoder& encoder = Instance->GetConfiguration().GetSelectedEncoder();
        Resolution& resolution = Instance->GetConfiguration().GetSelectedResolution();
        Shader& shader = Instance->GetConfiguration().GetSelectedShader();
        std::string& outputFormat = Instance->GetConfiguration().GetSelectedOutputFormat();

        Instance->GetLogger().Debug("Selected encoder: {}", encoder.GetName());
        Instance->GetLogger().Debug("Selected resolution: {}", resolution.GetVisibleName());
        Instance->GetLogger().Debug("Selected shader: {}", shader.GetName());

        for (Video& video : videos) {
            if (!isDone(video)) {
                video.SetStatus(STATUS_WAITING);
            }
        }

        m_BatchCompleted = false;

        std::thread([&videos, this, isDone]() {
            for (int i = 0; i < videos.size(); i++) {

                // User cancelled processing, ffmpeg process was already killed so stop this thread
                if (this->m_CancelRequested) {
                    m_CancelRequested = false;
                    return;
                }

                if (isDone(videos[i])) {
                    continue;
                }

                Video& video = videos[i];

                Instance->GetLogger().Info("Processing video: {} ({} / {})", video.GetName(), i + 1, videos.size());
                StartVideoProcessing(video);
            }

            // Cancelled while the last video was processed. The flag has to be cleared, or it would stop the next batch
            if (m_CancelRequested.exchange(false)) {
                return;
            }

            m_BatchCompleted = true;
        }).detach();

    }

    // It's already called in new thread from VideoProcessor::StartBatchProcessing()
    void VideoProcessor::StartVideoProcessing(Video& video) {
        const std::string& outputFormat = Instance->GetConfiguration().GetSelectedOutputFormat();

        int selectedAudio = video.GetSelectedAudio();
        if (selectedAudio > 0 && selectedAudio <= static_cast<int>(video.GetAudioStreams().size())) {
            Instance->GetLogger().Info("Keeping only audio track {}: {}", selectedAudio, video.GetAudioStreams()[selectedAudio - 1].Describe());
        }

        int selectedSubtitle = video.GetSelectedSubtitle();
        bool burningSubtitles = selectedSubtitle > 0 && selectedSubtitle <= static_cast<int>(video.GetSubtitleStreams().size());
        if (burningSubtitles) {
            Instance->GetLogger().Info("Burning subtitles track {} into the video: {}", selectedSubtitle, video.GetSubtitleStreams()[selectedSubtitle - 1].Describe());
        }

        if (video.HasSubtitlesSteam() && outputFormat != "MKV") {
            if (burningSubtitles) {
                // Selected track is part of the picture, only the soft (separate) subtitles streams are dropped
                Instance->GetLogger().Info("Selected output format {} does not support separate subtitles streams, only the burned in track will be visible", outputFormat);
            } else {
                Instance->GetLogger().Warn("Video {} has subtitles stream, but selected output format {} does not support it, subtitles will be removed. Consider using MKV to keep subtitles or burn one of the tracks into the video",
                    video.GetName(), outputFormat);
            }
        }

        // Make sure the folder for the upscaled file exists (it may be a folder chosen by the user)
        std::filesystem::path outputPath = Utilities::PathFromUtf8(GetOutputPath(video));
        std::error_code error;
        std::filesystem::create_directories(outputPath.parent_path(), error);
        if (error || !std::filesystem::is_directory(outputPath.parent_path())) {
            Instance->GetLogger().Error("Could not create output folder {}: {}", Utilities::PathToUtf8(outputPath.parent_path()), error.message());
            video.SetStatus(STATUS_FAILED);
            return;
        }
        Instance->GetLogger().Info("Output file: {}", Utilities::PathToUtf8(outputPath));

        // Test clip: only a fragment is processed, so progress is calculated from its length
        std::array<int, 2> testClip = GetTestClip(video);
        int totalFrames = video.GetTotalFrames();
        if (testClip[1] > 0) {
            totalFrames = std::max(1, testClip[1] * video.GetFrameRate());
            Instance->GetLogger().Info("Test clip: {}s starting from {}s", testClip[1], testClip[0]);
        }

        std::string command = BuildFFmpegCommand(video);
        Instance->GetLogger().Debug("Command: {}", command);

        video.SetStatus(STATUS_PROCESSING);
        video.SetProgress(0);

        TinyProcessLib::Process* process = new TinyProcessLib::Process(Utilities::ToProcessString(command), TinyProcessLib::Process::string_type(),
        [](const char* bytes, size_t n) {
            // For some reason ffmpeg outputs everything into stderr
        },
        [this, &video, totalFrames](const char* bytes, size_t n) {
            std::string line = std::string(bytes, n);

            // Print details about file in logs
            if (!line.starts_with("frame=") && !Utilities::IsEmpty(line)) {
                Instance->GetLogger().Debug("FFMPEG logs: {}", line);
                return;
            }

            // Extract progress information from ffmpeg's output
            std::string frameStr = GetStatusFromLine(line, "frame");
            std::string speedStr = GetStatusFromLine(line, "speed");

            // Update UI
            try {
                int frame = std::stoi(frameStr);
                video.SetProgress(std::min(1.0f, frame / static_cast<float>(totalFrames)));
                video.SetSpeed(std::stof(Utilities::ReplaceAll(speedStr, "x", "")));
                video.SetEta(((totalFrames - frame) / video.GetFrameRate()) / video.GetSpeed());
            } catch (const std::exception& e) {
                // FFMPEG sometimes don't show all values, so we can just ignore parsing errors
            }
        });

        video.SetUpscalingProcess(process);

        // Wait for the process to finish
        int exitCode = process->get_exit_status();
        delete process;
        video.SetUpscalingProcess(nullptr);
        Instance->GetLogger().Debug("ffmpeg exited with code {}", exitCode);

        // Process exited with error and user didn't cancel processing (then exitcode == 2)
        if (exitCode != 0 && !m_CancelRequested) {
            Instance->GetLogger().Error("An error occurred while executing ffmpeg, exit code: {}", exitCode);
            video.SetStatus(STATUS_FAILED);
            video.SetProgress(0);
            video.SetEta(-1);
            video.SetSpeed(-1);
            return;
        }

        // Update UI
        video.SetStatus(m_CancelRequested ? STATUS_CANCELLED : (testClip[1] > 0 ? STATUS_TEST_FINISHED : STATUS_FINISHED));
        video.SetProgress(m_CancelRequested ? 0 : 1);
        video.SetEta(-1);
        video.SetSpeed(-1);
    }

    std::string VideoProcessor::BuildFFmpegCommand(Video& video) {
        Encoder& encoder = Instance->GetConfiguration().GetSelectedEncoder();
        std::array<int, 2> resolutionValues = Instance->GetConfiguration().GetSelectedResolutionValues();

        std::string command = std::format("{} ", Utilities::GetFFmpegPath()); // FFMPEG exec path
        command += "-hide_banner "; // Hide FFMPEG's banner
        command += "-y "; // Override output file

        // Test clip, "-ss" before "-i" makes ffmpeg seek in the input, which is fast even for late start
        std::array<int, 2> testClip = GetTestClip(video);
        if (testClip[1] > 0 && testClip[0] > 0) {
            command += std::format("-ss {} ", testClip[0]);
        }
        command += std::format("-i \"{}\" ", video.GetPath()); // Path to input video

        // Use Vulkan only on Windows and Linux
#ifndef __APPLE__
        // On hybrid-GPU laptops (e.g. Intel iGPU + NVIDIA/AMD dGPU), Vulkan's default
        // device enumeration order is not guaranteed to prefer the discrete GPU, which
        // can silently push the whole shader pass onto a much weaker integrated GPU
        // while only NVENC/AMF encoding correctly uses the discrete one.
        // If GpuDetector found a discrete GPU, pin Vulkan to it by name so this can't happen.
        const std::string& preferredGpu = Instance->GetGpuDetector().GetPreferredVulkanDeviceName();
        if (!preferredGpu.empty()) {
            command += std::format("-init_hw_device \"vulkan=vk:{}\" ", preferredGpu);
        }
        else {
            command += "-init_hw_device vulkan ";
        }
#endif


        std::string videoFilter = std::format("libplacebo=w={}:h={}:upscaler=ewa_lanczos:custom_shader_path={},format={}", // libplacebo filter setup
            resolutionValues[0], resolutionValues[1], Instance->GetConfiguration().GetSelectedShader().GetPath(), video.GetPixelFormat());

        // Burn selected subtitles track into the video. It's done after upscaling, so subtitles are rendered
        // in the target resolution (sharp text) instead of being upscaled together with the picture
        int selectedSubtitle = video.GetSelectedSubtitle();
        if (selectedSubtitle > 0 && selectedSubtitle <= static_cast<int>(video.GetSubtitleStreams().size())) {
            // "si" is index of the subtitles stream among the other subtitles streams of the file
            std::string subtitlesFilter = std::format("subtitles=filename={}:si={}", Utilities::EscapeFilterValue(video.GetPath()), selectedSubtitle - 1);
            if (testClip[1] > 0 && testClip[0] > 0) {
                // After seeking, frames timestamps start from 0, but the filter reads subtitles from the whole file.
                // Shift timestamps back to the original ones for the filter, then move them to 0 again
                subtitlesFilter = std::format("setpts=PTS+{}/TB,{},setpts=PTS-STARTPTS", testClip[0], subtitlesFilter);
            }
            videoFilter += "," + subtitlesFilter;
            command += std::format("-vf \"{}\" ", videoFilter); // Quoted, because escaped path may contain spaces
        } else {
            command += std::format("-vf {} ", videoFilter);
        }
        command += "-dn "; // Remove data streams

        if (Instance->GetConfiguration().GetSelectedOutputFormat() == "MKV") {
            // Subtitles and attachments streams are supported in MKV, so we can just copy them without re-encoding
            // Metadata are required for attachments to work properly in MKV, so we need to copy it
            command += "-c:s copy "; // Don't re-encode subtitles stream
            command += "-map 0:s? "; // Map all subtitles streams if exists
            command += "-map 0:t? "; // Map all attachments if exists
        }
        else {
            // Remove metadata, and don't map subtitles and attachments streams, they are not supported in other containers
            command += "-sn "; // Remove subtitles streams
            command += "-map_metadata -1 "; // Remove metadata
        }

        command += "-c:a copy "; // Don't re-encode audio streams
        command += "-map 0:v? "; // Map all video streams if exists

        // Map only selected audio track, or all of them if user didn't choose any
        int selectedAudio = video.GetSelectedAudio();
        if (selectedAudio > 0 && selectedAudio <= static_cast<int>(video.GetAudioStreams().size())) {
            command += std::format("-map 0:{} ", video.GetAudioStreams()[selectedAudio - 1].Index);
        } else {
            command += "-map 0:a? "; // Map all audio streams if exists
        }
        command += "-map_chapters -1 "; // Do not copy chapter information
        command += std::format("-c:v {} ", encoder.GetValue()); // Set video encoder

        // Apply encoder specific parameters
        // If encoder does not support some placeholder it will be ignored
        for (const std::string& parameter : encoder.GetParams()) {
            std::string replaced = Utilities::ReplaceAll(parameter, "{CRF}", Instance->GetConfiguration().m_Crf);
            replaced = Utilities::ReplaceAll(replaced, "{CQ}", Instance->GetConfiguration().m_Cq);
            replaced = Utilities::ReplaceAll(replaced, "{VIDEOTOOLBOX_CQ}", Instance->GetConfiguration().m_Cq);
            command += replaced + " ";
        }

        // Apply encoder specific parameters
        // If encoder does not support thread limiting it will be ignored
        for (const std::string& parameter : encoder.GetThreadsLimitParams()) {
           command += Utilities::ReplaceAll(parameter, "{THREADS}", Instance->GetConfiguration().m_CpuThreads) + " ";
        }

        if (testClip[1] > 0) {
            command += std::format("-t {} ", testClip[1]); // Limit output duration
        }

        // Add output file path
        command += std::format("\"{}\"", GetOutputPath(video));

        return command;
    }

    // Returns {start, length} in seconds of the fragment to process, or {0, 0} if test clip is disabled
    std::array<int, 2> VideoProcessor::GetTestClip(Video& video) {
        Configuration& configuration = Instance->GetConfiguration();
        int duration = video.GetDuration();
        if (!configuration.m_TestClip || duration <= 0) {
            return {0, 0};
        }

        int length = std::clamp(configuration.m_TestClipLength, 1, duration);
        // Keep the whole clip inside the video, even if the start is set too late
        int start = std::clamp(configuration.m_TestClipStart, 0, duration - length);
        return {start, length};
    }

    std::string VideoProcessor::GetOutputPath(Video& video) {
        const std::string& format = Instance->GetConfiguration().GetSelectedOutputFormat();
        const std::string& outputDirectory = Instance->GetConfiguration().m_OutputDirectory;
        std::string outputPath = Utilities::AddUpscaledSuffix(video.GetPath(), format, outputDirectory, GetTestClip(video)[1] > 0);

        if (outputDirectory.empty()) {
            return outputPath;
        }

        // Files from different folders can have the same name, don't let them overwrite each other in the output folder
        int duplicates = 0;
        for (Video& other : Instance->GetVideoLoader().GetVideos()) {
            if (&other == &video) {
                break;
            }
            if (Utilities::AddUpscaledSuffix(other.GetPath(), format, outputDirectory, GetTestClip(other)[1] > 0) == outputPath) {
                duplicates++;
            }
        }

        if (duplicates > 0) {
            std::filesystem::path path = Utilities::PathFromUtf8(outputPath);
            std::string stem = Utilities::PathToUtf8(path.stem());
            std::string extension = Utilities::PathToUtf8(path.extension());
            outputPath = Utilities::PathToUtf8(path.parent_path() / Utilities::PathFromUtf8(std::format("{} ({}){}", stem, duplicates + 1, extension)));
        }

        return outputPath;
    }

    std::string VideoProcessor::GetStatusFromLine(std::string& line, const std::string& field) {
        const std::string token = field + "=";
        const size_t pos = line.find(token);

        if (pos == std::string::npos)
            return {};

        size_t i = pos + token.size();

        while (i < line.size() && std::isspace(static_cast<unsigned char>(line[i])))
            ++i;

        size_t j = i;

        while (j < line.size() && !std::isspace(static_cast<unsigned char>(line[j])))
            ++j;

        return line.substr(i, j - i);
    }

    void VideoProcessor::CancelProcessing() {
        if (std::any_of(Instance->GetVideoLoader().GetVideos().begin(),
                        Instance->GetVideoLoader().GetVideos().end(),
                        [](Video& video) {
                            return video.GetStatus() == STATUS_PROCESSING;
                        }))
        {
            Instance->GetLogger().Info("Cancelling processing...");
            m_CancelRequested = true;
        }

        for (Video& video : Instance->GetVideoLoader().GetVideos()) {
            if (video.GetStatus() != STATUS_PROCESSING) {
                continue;
            }

            // UI is updated and pointer is deleted in VideoProcessor::StartVideoProcessing after process is killed
            video.GetUpscalingProcess()->kill();
        }
    }

    void VideoProcessor::HandleButton() {
        if (!IsProcessing()) {
            StartBatchProcessing();
            return;
        }

        CancelProcessing();
    }

    bool VideoProcessor::IsProcessing() {
        for (Video& video : Instance->GetVideoLoader().GetVideos()) {
            if (video.GetStatus() == STATUS_PROCESSING) {
                return true;
            }
        }

        return false;
    }

    void VideoProcessor::ValidateFFmpeg() {
        std::string output;

        TinyProcessLib::Process process(
            Utilities::ToProcessString(std::format("{} -version", Utilities::GetFFmpegPath())), TinyProcessLib::Process::string_type(),
            [&output](const char* bytes, size_t n) {
                output.append(bytes, n);
            },
            [this](const char* bytes, size_t n) {
                std::string errorMessage = std::string(bytes, n);
                while (!errorMessage.empty() && (errorMessage.back() == '\n' || errorMessage.back() == '\r')) {
                    errorMessage.pop_back();
                }

                Instance->GetLogger().Critical("An error occurred while executing: ffmpeg -version, stderr: {}", errorMessage);
                Instance->GetLogger().Critical("There's problem with your FFMPEG installation, probably it wasn't found");
#ifdef _WIN32
                this->Instance->GetLogger().Critical("Make sure bundled FFMPEG is in the same directory as Anime4K-GUI.exe\n");
#elif __linux__
                Instance->GetLogger().Critical("Please install FFMPEG using your package manager and make sure it's available in $PATH\n");
#elif __APPLE__
                Instance->GetLogger().Critical("Could not find FFMPEG bundled in .app\n");
#endif
                Instance->SetCriticalError(true);
            });

        int exitCode = process.get_exit_status();
        Instance->GetLogger().Debug("ffmpeg -version exited with code {}", exitCode);
        if (exitCode != 0) {
            return;
        }

        std::string version = Utilities::Split(output, "Copyright")[0];
        Instance->GetLogger().Debug("{}\n", version);
        if (output.find("enable-libplacebo") == std::string::npos) {
            Instance->GetLogger().Critical("Your FFMPEG build does not include libplacebo, application will NOT work");
            Instance->GetLogger().Critical("Details about your FFMPEG: \n{}", output);
            Instance->SetCriticalError(true);
        }
    }

}
