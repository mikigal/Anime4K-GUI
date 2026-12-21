#ifndef CONFIGURATION_H
#define CONFIGURATION_H

#include <pch.h>

#include "Encoder.h"
#include "Resolution.h"
#include "Shader.h"

namespace Upscaler {
    class App;

    class Configuration {
    private:
        App* Instance;

    public:
        // Renderer needs pointer to these fields
        int m_Resolution = 0;
        int m_Shader = 0;
        int m_Encoder = 0;
        int m_Crf = 18;
        int m_Cq = 18;
        int m_CpuThreads = std::thread::hardware_concurrency();
        int m_OutputFormat = 0;
        int m_ConcurrentJobs = 1;
        bool m_DebugMode = false;

        int m_CustomWidth = 3840;
        int m_CustomHeight = 2160;

        // Folder (UTF-8) where upscaled videos are saved, empty means next to the source video
        std::string m_OutputDirectory;

        // Process only a short fragment of each video, to quickly check settings (seconds)
        bool m_TestClip = false;
        int m_TestClipStart = 0;
        int m_TestClipLength = 10;

        // Graphics card chosen by the user (name as shown in the GPU list), empty means automatic choice
        std::string m_GpuName;

        // Shut down the computer when the batch is finished. Deliberately not saved to the config file,
        // so the computer is never turned off because of a choice made during some previous launch
        bool m_ShutdownWhenDone = false;

        void Load();
        void Save();

        Configuration(App* instance)
            : Instance(instance) {
        }

        NLOHMANN_DEFINE_TYPE_INTRUSIVE(Configuration, m_Resolution, m_Shader, m_Encoder, m_Crf, m_Cq, m_CpuThreads, m_OutputFormat,
            m_ConcurrentJobs, m_DebugMode, m_CustomWidth, m_CustomHeight, m_OutputDirectory,
            m_TestClip, m_TestClipStart, m_TestClipLength, m_GpuName)


        Resolution& GetSelectedResolution() const;
        Encoder& GetSelectedEncoder() const;
        Shader& GetSelectedShader() const;
        std::string& GetSelectedOutputFormat() const;
        std::array<int, 2> GetSelectedResolutionValues() const;
    };
}

#endif // CONFIGURATION_H