#ifndef ANIME4K_GUI_VIDEOPROCESSOR_H
#define ANIME4K_GUI_VIDEOPROCESSOR_H

namespace Upscaler {
    class Video;
    class Shader;
    class Resolution;
    class Encoder;
    class App;

    class VideoProcessor {
    private:
        App* Instance;
        std::atomic<bool> m_CancelRequested;
        std::atomic<bool> m_BatchCompleted = false;
        std::string GetStatusFromLine(std::string& line, const std::string& field);
        std::string BuildFFmpegCommand(Video& video);
        std::string GetOutputPath(Video& video);
        std::array<int, 2> GetTestClip(Video& video);
        void StartVideoProcessing(Video& vide);

    public:
        void ValidateFFmpeg();
        void HandleButton();
        void StartBatchProcessing();
        bool IsProcessing();
        void CancelProcessing();

        // True only once after a batch went through all videos without being cancelled
        bool ConsumeBatchCompleted() { return m_BatchCompleted.exchange(false); }

        VideoProcessor(App* instance)
            : Instance(instance) {
        }
    };
}

#endif //ANIME4K_GUI_VIDEOPROCESSOR_H