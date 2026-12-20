#include "GpuDetector.h"

#include <regex>

#include "App.h"
#include "pch.h"
#include "Data/Encoder.h"
#include "Utilities/Logger.h"
#include "Utilities/Utilities.h"

#if defined(_WIN32)
    #include <windows.h>
    #include <devguid.h>
    #include <setupapi.h>
    #pragma comment(lib, "setupapi.lib")
#elif defined(__linux__)
    #include <cstdio>
    #include <memory>
#elif defined(__APPLE__)
    #include <sys/sysctl.h>
#endif

namespace Upscaler {

#if defined(__APPLE__)

#endif

    void GpuDetector::AnalyzeAvailableEncoders() {
        m_Gpus = FindGPUs();
        Instance->GetLogger().Info("Available GPUs:");
        for (int i = 0; i < m_Gpus.size(); i++) {
            Instance->GetLogger().Info("  {}. {} {}", i + 1, m_Gpus[i], (i == m_Gpus.size() - 1 ? "\n" : ""));
        }

        m_GpuComboLabels.clear();
        m_GpuComboNames.clear();
        m_GpuComboLabels.push_back("Automatic");
        for (const std::string& gpu : m_Gpus) {
            m_GpuComboLabels.push_back(gpu);
        }
        for (const std::string& label : m_GpuComboLabels) {
            m_GpuComboNames.push_back(label.c_str());
        }

        ApplyGpuSelection();
    }

    int GpuDetector::GetSelectedGpuComboIndex() const {
        const std::string& selected = Instance->GetConfiguration().m_GpuName;
        for (int i = 0; i < m_Gpus.size(); i++) {
            if (m_Gpus[i] == selected) {
                return i + 1;
            }
        }

        return 0;
    }

    void GpuDetector::SelectGpu(int comboIndex) {
        Configuration& configuration = Instance->GetConfiguration();
        Data& data = Instance->GetData();

        // Remember the encoder, to keep it selected after the list of available encoders changes
        std::string previousEncoder;
        if (configuration.m_Encoder >= 0 && configuration.m_Encoder < data.GetEncodersNames().size()) {
            previousEncoder = data.GetEncodersNames()[configuration.m_Encoder];
        }

        configuration.m_GpuName = comboIndex > 0 && comboIndex <= m_Gpus.size() ? m_Gpus[comboIndex - 1] : "";
        Instance->GetLogger().Info("Selected GPU: {}", configuration.m_GpuName.empty() ? "Automatic" : configuration.m_GpuName);
        ApplyGpuSelection();
        data.RebuildEncodersNames();

        for (int i = 0; i < data.GetEncodersNames().size(); i++) {
            if (previousEncoder == data.GetEncodersNames()[i]) {
                configuration.m_Encoder = i;
                return;
            }
        }
        configuration.m_Encoder = 0;
    }

    void GpuDetector::ApplyGpuSelection() {
        // GPUs taken into account: only the chosen one, or all of them for the automatic choice
        const std::string& chosenGpu = Instance->GetConfiguration().m_GpuName;
        bool manual = !chosenGpu.empty() && std::ranges::find(m_Gpus, chosenGpu) != m_Gpus.end();
        if (!chosenGpu.empty() && !manual) {
            Instance->GetLogger().Warn("GPU {} from the configuration was not found, using automatic choice", chosenGpu);
        }
        std::vector<std::string> gpus = manual ? std::vector<std::string>{chosenGpu} : m_Gpus;

        bool nvidia = false;
        bool amd = false;
        bool intel = false;
        bool apple = false;
        bool nvidiaAv1Supported = false;
        bool amdAv1Supported = false;
        // Original-cased names, kept separately from the lowercased detection strings below,
        // so we can later tell FFmpeg's Vulkan device selector exactly which discrete GPU to use.
        std::string nvidiaGpuName;
        std::string amdGpuName;
        for (int i = 0; i < gpus.size(); i++) {
            std::string& gpu = gpus[i];
            std::string originalCaseName = gpu;
            std::ranges::transform(gpu, gpu.begin(),
                                   [](const unsigned char c) { return std::tolower(c); });

            // Fix potential vendor name mismatch
            std::string from = "advanced micro devices";
            int pos = gpu.find(from);
            if (pos != std::string::npos) {
                gpu.replace(pos, from.length(), "amd");
            }

            if (gpu.find("amd") != std::string::npos) {
                amd = true;
                amdGpuName = originalCaseName;
                // Only RX 7000 and RX 9000 support AV1 encoding
                amdAv1Supported = gpu.find("rx 7") != std::string::npos || gpu.find("rx 9") != std::string::npos;
            }

            if (gpu.find("nvidia") != std::string::npos) {
                nvidia = true;
                nvidiaGpuName = originalCaseName;
                // Only RTX 4000 and RTX 5000 support AV1 encoding
                nvidiaAv1Supported = gpu.find("rtx 40") != std::string::npos || gpu.find("rtx 50") != std::string::npos;
            }

            if (gpu.find("intel") != std::string::npos) {
                intel = true;
            }

            if (gpu.find("apple") != std::string::npos) {
                apple = true;
            }
        }

        // Check for iGPU
        if (nvidia && amd) {
#ifdef __linux__
            if (!std::filesystem::exists("/usr/bin/prime-run")) {
                Instance->GetLogger().Debug("Found AMD iGPU without prime offloading, ignoring it");
                amd = false;
            }
            else {
                Instance->GetLogger().Debug("Found AMD GPU and prime offloading");
            }
#else
            Instance->GetLogger().Debug("Found AMD GPU, ignoring it");
            amd = false;
#endif
        }

        if (nvidia && intel || amd && intel) {
            Instance->GetLogger().Debug("Found Intel iGPU, ignoring it");
            intel = false;
        }

        if (intel) {
            Instance->GetLogger().Warn("Found Intel dGPU which is not supported. Only CPU based encoders will be available");
        }

        // Vulkan-based shader upscaling (libplacebo) is initialized without pinning a
        // specific GPU (see VideoProcessor::BuildFFmpegCommand), so on hybrid-GPU laptops
        // the Vulkan loader may otherwise pick a weak integrated GPU first. Remember which
        // discrete GPU we settled on above so that command can explicitly request it.
        // If the user chose a GPU by hand, it is always used.
        if (manual) {
            m_PreferredVulkanDeviceName = chosenGpu;
        } else if (nvidia) {
            m_PreferredVulkanDeviceName = nvidiaGpuName;
        } else if (amd) {
            m_PreferredVulkanDeviceName = amdGpuName;
        } else {
            m_PreferredVulkanDeviceName.clear();
        }

        if (!m_PreferredVulkanDeviceName.empty()) {
            Instance->GetLogger().Debug("Preferred Vulkan device for shader upscaling: {}", m_PreferredVulkanDeviceName);
        }

#ifdef __linux__
        Instance->GetLogger().Warn("NVIDIA GPUs on Linux are supported only with nvidia-open drivers. If you encounter any issues make sure you use correct drivers");

        if (amd) {
            Instance->GetLogger().Critical("AMD (VAAPI) support is work in progress and will not work! Use CPU or NVENC based encoders");
        }
#endif
        Instance->GetLogger().Debug("Available encoders:");
        for (Encoder& encoder : Instance->GetData().GetEncoders()) {
            // Availability is calculated again every time, as it depends on the selected GPU
            encoder.SetAvailable(false);

            if (encoder.GetVendor() == "cpu") {
                encoder.SetAvailable(true);
            }

            if (encoder.GetVendor() == "nvidia" && nvidia && (encoder.GetType() != "av1" || (encoder.GetType() == "av1" && nvidiaAv1Supported))) {
                encoder.SetAvailable(true);
            }

            if (amd) {
                if (encoder.GetVendor() == "vaapi" && Utilities::IsLinux()) {
                    encoder.SetAvailable(true);
                }

                if (encoder.GetVendor() == "amd" && !Utilities::IsLinux() && (encoder.GetType() != "av1" || amdAv1Supported)) {
                    encoder.SetAvailable(true);
                }
            }

            if (encoder.GetVendor() == "apple" && apple) {
                encoder.SetAvailable(true);
            }

            if (encoder.IsAvailable()) {
                Instance->GetLogger().Debug("  - {}", encoder.GetName());
            }
        }
    }

    std::vector<std::string> GpuDetector::FindGPUs() {
        std::vector<std::string> gpus;

#if defined(_WIN32)

        HDEVINFO hDevInfo = SetupDiGetClassDevsW(&GUID_DEVCLASS_DISPLAY,nullptr,nullptr,DIGCF_PRESENT);

        if (hDevInfo == INVALID_HANDLE_VALUE) {
            Instance->GetLogger().Error("Could not get GPUs list");
            return gpus;
        }

        SP_DEVINFO_DATA devInfoData;
        devInfoData.cbSize = sizeof(SP_DEVINFO_DATA);

        for (DWORD i = 0; SetupDiEnumDeviceInfo(hDevInfo, i, &devInfoData); i++) {
            std::wstring name = GetDevicePropertyString(hDevInfo, devInfoData, SPDRP_DEVICEDESC);
            std::wstring vendor = GetDevicePropertyString(hDevInfo, devInfoData, SPDRP_MFG);

            std::string nameString = std::string(name.begin(), name.end());
            gpus.push_back(nameString);
        }

        SetupDiDestroyDeviceInfoList(hDevInfo);
#elif defined(__linux__)
        FILE* pipe = popen("lspci", "r");
        if (!pipe) {
            Instance->GetLogger().Error("Could not execute lspci");
            return gpus;
        }

        char buffer[512];
        while (fgets(buffer, sizeof(buffer), pipe) != nullptr) {
            std::string line(buffer);
            if (line.find("VGA") == std::string::npos &&
            line.find("3D") == std::string::npos &&
            line.find("Display") == std::string::npos) {
                continue;
            }

            int secondColon = line.find(':', line.find(':') + 1);
            if (secondColon == std::string::npos) {
                Instance->GetLogger().Warn("weird lspci entry {}", line);
            }

            std::string description = line.substr(secondColon + 1);
            description.erase(0, description.find_first_not_of(" \t"));
            description.erase(description.find_last_not_of(" \n\r\t") + 1);
            gpus.push_back(description);
        }

        pclose(pipe);
#elif defined(__APPLE__)

        auto GetFromSysctl = [](const char* name) -> std::string {
            size_t size = 0;
            if (sysctlbyname(name, nullptr, &size, nullptr, 0) != 0 || size == 0) return {};
            std::string s(size, '\0');
            if (sysctlbyname(name, s.data(), &size, nullptr, 0) != 0) return {};
            if (!s.empty() && s.back() == '\0') s.pop_back();
            return s;
        };

        std::string arch = GetFromSysctl("hw.machine");

        if (arch == "arm64") {
            std::string cpu = GetFromSysctl("machdep.cpu.brand_string") == "" ? GetFromSysctl("machdep.cpu.brand_string") : GetFromSysctl("machdep.cpu.brand_string") ;
            gpus.push_back(cpu);
        }
        else {
            Instance->GetLogger().Warn("Hardware encoders on Intel based Macs are not supported");
        }

#endif

        return gpus;
    }

    std::string GpuDetector::GetVendorFromDeviceID(const std::string& deviceID) {
        std::regex venRegex("VEN_([0-9A-Fa-f]{4})");
        std::smatch match;

        if (std::regex_search(deviceID, match, venRegex)) {
            std::string venID = match[1];
            if (venID == "10DE") return "NVIDIA";
            if (venID == "1002") return "AMD";
            if (venID == "8086") return "Intel";
            return "UnknownVendor(" + venID + ")";
        }

        return "UnknownVendor";
    }

#ifdef _WIN32
    std::wstring GpuDetector::GetDevicePropertyString(HDEVINFO hDevInfo, SP_DEVINFO_DATA& devInfoData, DWORD property) {
        wchar_t buffer[1024];
        DWORD size = 0;
        return SetupDiGetDeviceRegistryPropertyW(hDevInfo, &devInfoData, property, nullptr, (PBYTE)buffer,
            sizeof(buffer), &size) ? buffer : L"";
    }
#endif

}