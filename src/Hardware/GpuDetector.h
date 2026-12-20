#ifndef GPUDETECTOR_H
#define GPUDETECTOR_H

#ifdef _WIN32
    #include <setupapi.h>
#endif

namespace Upscaler {
    class App;

    class GpuDetector {
    public:
        App* Instance;
        std::vector<std::string> FindGPUs();
        std::string GetVendorFromDeviceID(const std::string&);
        void AnalyzeAvailableEncoders();

        // Applies the graphics card chosen in configuration (or automatic choice): sets which encoders
        // are available and which GPU is used for Vulkan shader upscaling
        void ApplyGpuSelection();

        // Selects GPU by index of GetGpuComboNames() (0 = automatic), keeps current encoder if it's still available
        void SelectGpu(int comboIndex);
        [[nodiscard]] int GetSelectedGpuComboIndex() const;
        [[nodiscard]] const std::vector<const char*>& GetGpuComboNames() const { return m_GpuComboNames; }
        [[nodiscard]] size_t GetGpuCount() const { return m_Gpus.size(); }

        // Name of the discrete GPU (Nvidia/AMD) that should be used for Vulkan-based
        // shader upscaling, so it isn't left to the Vulkan loader's default enumeration
        // order (which may pick an integrated GPU on hybrid-GPU/Optimus laptops).
        // Empty if no discrete GPU was found, in which case Vulkan device selection
        // falls back to the default behavior.
        const std::string& GetPreferredVulkanDeviceName() const { return m_PreferredVulkanDeviceName; }

#ifdef _WIN32
        std::wstring GetDevicePropertyString(HDEVINFO hDevInfo, SP_DEVINFO_DATA& devInfoData, DWORD property);
#endif

        GpuDetector(App* instance)
            : Instance(instance) {
        }

    private:
        std::string m_PreferredVulkanDeviceName;
        std::vector<std::string> m_Gpus; // Names of detected GPUs, in original case
        std::vector<std::string> m_GpuComboLabels; // "Automatic" + m_Gpus
        std::vector<const char*> m_GpuComboNames; // Pointers to m_GpuComboLabels, for ImGui
    };
}


#endif // GPUDETECTOR_H