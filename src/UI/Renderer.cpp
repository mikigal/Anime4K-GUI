#include "Renderer.h"
#include "pch.h"
#include "Data/Data.h"
#include "Utilities/AssetLoader.h"
#include "Utilities/Logger.h"
#include "App.h"
#include "imgui_internal.h"
#include "Utilities/Utilities.h"
#include "RendererUtilities.h"

#ifdef _WIN32
#include "Utilities/WindowsUtilities.h"
#endif

#define WINDOW_WIDTH 1600
#define WINDOW_HEIGHT 800
#define MIN_WINDOW_WIDTH WINDOW_WIDTH
#define MIN_WINDOW_HEIGHT 700
#define SHUTDOWN_DELAY_SECONDS 60

namespace Upscaler {
    std::vector<std::string> Renderer::m_DroppedFiles;

    namespace {
        // Combo box choosing one of the streams of a video. Item 0 is a special entry (e.g. "All tracks"),
        // items 1..N are the streams. Bitmap streams are shown, but can't be selected when allowBitmap is false.
        void StreamCombo(const char* id, const std::vector<StreamInfo>& streams, int selected,
                         const char* zeroLabel, bool allowBitmap, const std::function<void(int)>& onSelect) {
            if (streams.empty()) {
                RendererUtilities::CenteredText("-");
                return;
            }

            if (selected < 0 || selected > static_cast<int>(streams.size())) {
                selected = 0;
            }

            std::string preview = selected == 0 ? zeroLabel : streams[selected - 1].Describe();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo(id, preview.c_str())) {
                if (ImGui::Selectable(zeroLabel, selected == 0)) {
                    onSelect(0);
                }

                for (int i = 0; i < static_cast<int>(streams.size()); ++i) {
                    bool disabled = streams[i].Bitmap && !allowBitmap;
                    std::string label = std::format("{}: {}{}", i + 1, streams[i].Describe(),
                                                    disabled ? " (image subtitles, not supported)" : "");

                    if (disabled) {
                        ImGui::BeginDisabled();
                    }
                    if (ImGui::Selectable(label.c_str(), selected == i + 1)) {
                        onSelect(i + 1);
                    }
                    if (disabled) {
                        ImGui::EndDisabled();
                    }
                }
                ImGui::EndCombo();
            }
        }
    }

    void Renderer::RenderUI() {
        for (std::string& path: m_DroppedFiles) {
            Instance->GetVideoLoader().LoadVideo(path);
        }
        m_DroppedFiles.clear();

        RenderVideoTable();
        RenderSettings();
        RenderLogs();
        RenderShutdownPopup();
    }

    void Renderer::RenderVideoTable() {
        ImGui::Begin("Video List");

#ifdef _WIN32
        // Adding videos changes the list that is used by the processing thread, so it's blocked while processing
        if (Instance->GetVideoProcessor().IsProcessing()) {
            ImGui::BeginDisabled();
        }

        if (ImGui::Button("Add files...")) {
            for (std::string& file : Windows::PickVideoFiles(m_Window)) {
                m_DroppedFiles.push_back(file);
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", AddFilesTooltip);

        ImGui::SameLine();
        if (ImGui::Button("Add folder...")) {
            std::string folder = Windows::PickFolder(m_Window, "");
            if (!folder.empty()) {
                std::vector<std::string> files = Utilities::ListVideoFiles(folder);
                Instance->GetLogger().Info("Found {} videos in folder {}", files.size(), folder);
                for (std::string& file : files) {
                    m_DroppedFiles.push_back(file);
                }
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", AddFolderTooltip);

        if (Instance->GetVideoProcessor().IsProcessing()) {
            ImGui::EndDisabled();
        }
#endif

        ImGui::BeginChild("VideoDropTargetChild", ImVec2(0, 0), true, ImGuiWindowFlags_None);

        // Smaller horizontal padding than the default style, so more space is left for the title and track selectors
        ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2(5.0f * m_Scale, 4.0f * m_Scale));
        if (ImGui::BeginTable("VideoTable##Persistent", 12, ImGuiTableFlags_BordersOuter | ImGuiTableFlags_RowBg |
                                                           ImGuiTableFlags_Resizable | ImGuiTableFlags_Reorderable)) {
            // Narrow columns have fixed widths, title and the track selectors share the remaining space
            ImGui::TableSetupColumn("ID", ImGuiTableColumnFlags_WidthFixed, 22.0f * m_Scale);
            ImGui::TableSetupColumn("Title", ImGuiTableColumnFlags_WidthStretch, 3.0f);
            ImGui::TableSetupColumn("Resolution", ImGuiTableColumnFlags_WidthFixed, 72.0f * m_Scale);
            ImGui::TableSetupColumn("Length", ImGuiTableColumnFlags_WidthFixed, 42.0f * m_Scale);
            ImGui::TableSetupColumn("Audio", ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableSetupColumn("Burn subtitles", ImGuiTableColumnFlags_WidthStretch, 2.0f);
            ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 58.0f * m_Scale);
            ImGui::TableSetupColumn("Progress", ImGuiTableColumnFlags_WidthFixed, 85.0f * m_Scale);
            ImGui::TableSetupColumn("ETA", ImGuiTableColumnFlags_WidthFixed, 62.0f * m_Scale);
            ImGui::TableSetupColumn("Speed", ImGuiTableColumnFlags_WidthFixed, 45.0f * m_Scale);
            ImGui::TableSetupColumn("Status", ImGuiTableColumnFlags_WidthFixed, 82.0f * m_Scale);
            ImGui::TableSetupColumn("Action", ImGuiTableColumnFlags_WidthFixed, 122.0f * m_Scale);
            ImGui::TableHeadersRow();

            for (int i = 0; i < Instance->GetVideoLoader().GetVideos().size(); ++i) {
                Video& video = Instance->GetVideoLoader().GetVideos()[i];
                ImGui::TableNextRow();

                ImGui::TableNextColumn();
                RendererUtilities::CenteredText("%d", i + 1);
                ImGui::TableNextColumn();
                RendererUtilities::CenteredText("%s", video.GetName().c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", video.GetName().c_str()); // Title can be cut by the column width
                ImGui::TableNextColumn();
                RendererUtilities::CenteredText("%dx%d", video.GetWidth(), video.GetHeight());
                ImGui::TableNextColumn();
                RendererUtilities::CenteredText("%s", Utilities::FormatTime(video.GetDuration()).c_str());

                // Streams selection can't be changed while processing
                ImGui::PushID(i);
                if (Instance->GetVideoProcessor().IsProcessing()) {
                    ImGui::BeginDisabled();
                }

                ImGui::TableNextColumn();
                StreamCombo("##audio", video.GetAudioStreams(), video.GetSelectedAudio(), "All tracks", true,
                            [&video](int value) { video.SetSelectedAudio(value); });
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", AudioTrackTooltip);
                ImGui::TableNextColumn();
                StreamCombo("##subtitles", video.GetSubtitleStreams(), video.GetSelectedSubtitle(), "None", false,
                            [&video](int value) { video.SetSelectedSubtitle(value); });
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", BurnSubtitlesTooltip);

                if (Instance->GetVideoProcessor().IsProcessing()) {
                    ImGui::EndDisabled();
                }
                ImGui::PopID();

                ImGui::TableNextColumn();
                RendererUtilities::CenteredText("%s", Utilities::ToMegabytes(video.GetSize()).c_str());
                ImGui::TableNextColumn();
                RenderProgress(video.GetProgress());
                ImGui::TableNextColumn();
                int eta = video.GetEta();
                RendererUtilities::CenteredText(eta == -1 ? "-" : Utilities::FormatTime(eta).c_str());
                ImGui::TableNextColumn();
                float speed = video.GetSpeed();
                RendererUtilities::CenteredText(speed == -1.0f ? "-" : "%.2fx", speed);
                ImGui::TableNextColumn();
                RendererUtilities::CenteredText("%s", Utilities::FormatStatus(video.GetStatus()).c_str());

                ImGui::TableNextColumn();
                ImGui::PushID(i);

                // Finished videos are skipped by "Start", "Redo" makes them ready to be upscaled again
                bool canRedo = video.GetStatus() == STATUS_FINISHED;
                float padding = ImGui::GetStyle().FramePadding.x * 2.0f * m_Scale;
                float removeWidth = ImGui::CalcTextSize("Remove").x + padding;
                float redoWidth = canRedo ? ImGui::CalcTextSize("Redo").x + padding + ImGui::GetStyle().ItemSpacing.x : 0.0f;
                float btnWidth = removeWidth + redoWidth;
                ImVec2 cursorPos = ImGui::GetCursorPos();
                ImGui::SetCursorPosX(cursorPos.x + (ImGui::GetColumnWidth() - btnWidth) * 0.5f);
                ImGui::SetCursorPosY(
                    cursorPos.y + (ImGui::GetTextLineHeightWithSpacing() - ImGui::GetFrameHeight()) * 0.5f);

                if (Instance->GetVideoProcessor().IsProcessing()) {
                    ImGui::BeginDisabled();
                }

                if (canRedo) {
                    if (ImGui::Button("Redo")) {
                        Instance->GetLogger().Info("File {} will be upscaled again", video.GetName());
                        video.SetStatus(STATUS_NOT_STARTED);
                        video.SetProgress(0);
                    }
                    ImGui::SameLine();
                }

                if (ImGui::Button("Remove")) {
                    Instance->GetLogger().Info("Removed file {}", video.GetName());
                    Instance->GetVideoLoader().GetVideos().erase(Instance->GetVideoLoader().GetVideos().begin() + i);
                    i--;
                }

                if (Instance->GetVideoProcessor().IsProcessing()) {
                    ImGui::EndDisabled();
                }

                ImGui::PopID();
            }

            ImGui::EndTable();
        }
        ImGui::PopStyleVar();

        if (ImGui::BeginDragDropTarget()) {
            ImGui::EndDragDropTarget();
        }

        ImGui::EndChild();
        ImGui::End();
    }
    void Renderer::RenderSettings() {
        ImGui::Begin("Settings");
        if (Instance->GetVideoProcessor().IsProcessing()) {
            ImGui::BeginDisabled();
        }

        RendererUtilities::ComboWithLabel("Target resolution", nullptr, "##resolution", &Instance->GetConfiguration().m_Resolution, Instance->GetData().GetResolutionsNames(), m_Scale);

        if (Instance->GetConfiguration().GetSelectedResolution().IsCustom()) {
            RenderCustomResolution();
        }

        RendererUtilities::ComboWithLabel("Shaders", ShadersTooltip, "##shaders", &Instance->GetConfiguration().m_Shader, Instance->GetData().GetShadersNames(), m_Scale);
        // Choice makes sense only when there is more than one GPU
        GpuDetector& gpuDetector = Instance->GetGpuDetector();
        if (gpuDetector.GetGpuCount() > 1) {
            int gpuIndex = gpuDetector.GetSelectedGpuComboIndex();
            int previousGpuIndex = gpuIndex;
            RendererUtilities::ComboWithLabel("Graphics card", GpuTooltip, "##gpu", &gpuIndex, gpuDetector.GetGpuComboNames(), m_Scale);
            if (gpuIndex != previousGpuIndex) {
                gpuDetector.SelectGpu(gpuIndex);
            }
        }

        RendererUtilities::ComboWithLabel("Encoder", EncoderTooltip, "##encoders", &Instance->GetConfiguration().m_Encoder, Instance->GetData().GetEncodersNames(), m_Scale);

        Encoder selectedEncoder = Instance->GetConfiguration().GetSelectedEncoder();
        if (selectedEncoder.GetCrfSupport()) {
            RendererUtilities::NumberInput("Constant Rate Factor (CRF)", CrfTooltip, "##crf", &Instance->GetConfiguration().m_Crf, 1, 51, m_Scale);
        }
        if (selectedEncoder.GetCqSupport()) {
            RendererUtilities::NumberInput("Constant Quality (CQ)", CqTooltip, "##cq", &Instance->GetConfiguration().m_Cq, 1, 51, m_Scale);
        }
        if (selectedEncoder.GetVideoToolboxCqSupport()) {
            RendererUtilities::NumberInput("Constant Quality (CQ)", nullptr, "##cq", &Instance->GetConfiguration().m_Cq, 1, 100, m_Scale);
        }
        if (selectedEncoder.GetThreadsLimitSupport()) {
            RendererUtilities::NumberInput("CPU threads", CpuThreadsTooltip, "##cpuThreads", &Instance->GetConfiguration().m_CpuThreads, 1, std::thread::hardware_concurrency(), m_Scale);
        }

        // Not implemented yet
        // if (selectedEncoder.Vendor != "cpu") {
        //     RendererUtilities::NumberInput("Concurrent jobs", ConcurrentJobsTooltip, "##concurrentJobs", &SelectedConcurrentJobs, 1, 4, m_Scale);
        // }

        RendererUtilities::ComboWithLabel("Output formats", OutputFormatTooltip, "##output_formats", &Instance->GetConfiguration().m_OutputFormat, Instance->GetData().GetOutputFormatsNames(), m_Scale);

        RenderOutputFolder();

        ImGui::Checkbox("Test clip", &Instance->GetConfiguration().m_TestClip);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", TestClipTooltip);
        if (Instance->GetConfiguration().m_TestClip) {
            RendererUtilities::NumberInput("Clip start (seconds)", nullptr, "##testClipStart", &Instance->GetConfiguration().m_TestClipStart, 0, 86400, m_Scale);
            RendererUtilities::NumberInput("Clip length (seconds)", nullptr, "##testClipLength", &Instance->GetConfiguration().m_TestClipLength, 1, 600, m_Scale);
        } else {
            ImGui::Spacing();
        }

        ImGui::Checkbox("Debug mode", &Instance->GetConfiguration().m_DebugMode);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", DebugModeTooltip);
        ImGui::Dummy(ImVec2(0, 10 * m_Scale));

        if (Instance->GetVideoProcessor().IsProcessing()) {
            ImGui::EndDisabled();
        }

        // Outside of the disabled block, so it can be changed while videos are being processed
        ImGui::Checkbox("Shut down PC when finished", &Instance->GetConfiguration().m_ShutdownWhenDone);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", ShutdownTooltip);
        ImGui::Spacing();

        if (Instance->HasCriticalError()) {
            ImGui::BeginDisabled();
        }
        if (ImGui::Button(Instance->GetVideoProcessor().IsProcessing() ? "Cancel" : "Start", ImVec2(300 * m_Scale, 30 * m_Scale))) {
            Instance->GetVideoProcessor().HandleButton();
        }
        if (Instance->HasCriticalError()) {
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                ImGui::SetTooltip("%s", "Can not start upscaling due to critical error. \nCcheck logs for more details");
            }
            ImGui::EndDisabled();
        }

        ImGui::End();
    }
    void Renderer::RenderLogs() {
        ImGui::Begin("Logs");
        std::string logsDisplayBuffer = Instance->GetLogger().GetLogs() + '\0';
        ImGui::InputTextMultiline("##logs", logsDisplayBuffer.data(), logsDisplayBuffer.size(),
                                  ImVec2(-FLT_MIN, 220.0f * m_Scale), ImGuiInputTextFlags_ReadOnly);
        ImGui::End();
    }
    void Renderer::RenderProgress(float progress) {
        float cellWidth = ImGui::GetContentRegionAvail().x;
        float height = 18.0f * m_Scale;

        ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(35, 35, 50, 255));
        ImGui::PushStyleColor(ImGuiCol_PlotHistogram, IM_COL32(120, 100, 255, 255));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(2, 2));

        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (3.0f * m_Scale));
        ImGui::ProgressBar(progress, ImVec2(cellWidth, height), "");

        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);

        ImVec2 barMin = ImGui::GetItemRectMin();
        ImVec2 barMax = ImGui::GetItemRectMax();
        ImVec2 barSize(
            barMax.x - barMin.x,
            barMax.y - barMin.y
        );

        std::string percentText = progress == 1 ? "Done" : std::to_string((int)(progress * 100.0f)) + "%";
        ImVec2 textSize = ImGui::CalcTextSize(percentText.c_str());

        ImVec2 textPos;
        textPos.x = barMin.x + (barSize.x - textSize.x) * 0.5f;
        textPos.y = barMin.y + (barSize.y - textSize.y) * 0.5f;

        ImGui::GetWindowDrawList()->AddText(
            textPos,
            ImGui::GetColorU32(ImGuiCol_Text),
            percentText.c_str()
        );
    }

    void Renderer::RenderOutputFolder() {
        std::string& outputDirectory = Instance->GetConfiguration().m_OutputDirectory;

        ImGui::Text("Output folder");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", OutputFolderTooltip);

        float width = 300.0f * m_Scale;
#ifdef _WIN32
        float browseWidth = ImGui::CalcTextSize("Browse...").x + ImGui::GetStyle().FramePadding.x * 2.0f;
        width -= browseWidth + ImGui::GetStyle().ItemSpacing.x;
#endif

        char buffer[1024];
        std::snprintf(buffer, sizeof(buffer), "%s", outputDirectory.c_str());
        ImGui::SetNextItemWidth(width);
        if (ImGui::InputTextWithHint("##output_folder", "Next to the original video", buffer, sizeof(buffer))) {
            outputDirectory = buffer;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", OutputFolderTooltip);

#ifdef _WIN32
        ImGui::SameLine();
        if (ImGui::Button("Browse...")) {
            std::string picked = Windows::PickFolder(m_Window, outputDirectory);
            if (!picked.empty()) {
                outputDirectory = picked;
            }
        }
#endif
        ImGui::Spacing();
    }

    void Renderer::UpdateShutdownCountdown() {
        if (Instance->GetVideoProcessor().ConsumeBatchCompleted() && Instance->GetConfiguration().m_ShutdownWhenDone) {
            m_ShutdownPending = true;
            m_ShutdownAt = std::chrono::steady_clock::now() + std::chrono::seconds(SHUTDOWN_DELAY_SECONDS);
            Instance->GetLogger().Warn("All videos are processed, computer will shut down in {} seconds", SHUTDOWN_DELAY_SECONDS);

            // Window may be minimized or hidden behind others, the user has to be able to see and cancel it
            glfwRestoreWindow(m_Window);
            glfwRequestWindowAttention(m_Window);
        }

        if (m_ShutdownPending && std::chrono::steady_clock::now() >= m_ShutdownAt) {
            m_ShutdownPending = false;
            Instance->GetLogger().Info("Shutting down the computer");
            Instance->GetConfiguration().Save();
            Utilities::ShutdownComputer(Instance->GetLogger());
        }
    }

    void Renderer::RenderShutdownPopup() {
        const char* popupName = "Shut down##shutdownPopup";
        if (m_ShutdownPending && !ImGui::IsPopupOpen(popupName)) {
            ImGui::OpenPopup(popupName);
        }

        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        if (ImGui::BeginPopupModal(popupName, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove)) {
            auto remaining = std::chrono::ceil<std::chrono::seconds>(m_ShutdownAt - std::chrono::steady_clock::now());
            ImGui::Text("All videos are processed.");
            ImGui::Text("The computer will shut down in %d seconds.", std::max(0, static_cast<int>(remaining.count())));
            ImGui::Spacing();

            if (ImGui::Button("Cancel shutdown", ImVec2(180 * m_Scale, 30 * m_Scale))) {
                m_ShutdownPending = false;
                Instance->GetLogger().Info("Shutdown cancelled");
            }
            ImGui::SameLine();
            if (ImGui::Button("Shut down now", ImVec2(180 * m_Scale, 30 * m_Scale))) {
                m_ShutdownAt = std::chrono::steady_clock::now();
            }

            if (!m_ShutdownPending) {
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
    }

    void Renderer::RenderCustomResolution() {
        ImGui::Text("Custom resolution");
        ImGui::SetNextItemWidth(137.0f * m_Scale);
        ImGui::InputInt("##custom_width", &Instance->GetConfiguration().m_CustomWidth, 0, 0);
        ImGui::SameLine();
        ImGui::Text(" x" );
        ImGui::SameLine();
        ImGui::SetNextItemWidth(137.0f * m_Scale);
        ImGui::InputInt("##custom_height", &Instance->GetConfiguration().m_CustomHeight, 0, 0);
        ImGui::Spacing();

        if (Instance->GetConfiguration().m_CustomWidth < 1) Instance->GetConfiguration().m_CustomWidth = 1;
        if (Instance->GetConfiguration().m_CustomWidth > 99999) Instance->GetConfiguration().m_CustomWidth = 99999;

        if (Instance->GetConfiguration().m_CustomHeight < 1) Instance->GetConfiguration().m_CustomHeight = 1;
        if (Instance->GetConfiguration().m_CustomHeight > 99999) Instance->GetConfiguration().m_CustomHeight = 99999;
    }

    bool Renderer::Init() {
        InitializeWindow();

        ImGui::CreateContext();
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = "imgui.ini";
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
        ImGui_ImplGlfw_InitForOpenGL(m_Window, true);
        ImGui_ImplOpenGL3_Init(GLSL_VERSION);

        ApplyStyle();

        bool firstFrame = true;
        while (!glfwWindowShouldClose(m_Window)) {
            glfwPollEvents();

            // Checked before the "minimized" check below, so the countdown works for a minimized window too
            UpdateShutdownCountdown();

            // Keep rendering area in sync with the window size (it changes when the window is resized or maximized)
            int framebufferWidth = 0;
            int framebufferHeight = 0;
            glfwGetFramebufferSize(m_Window, &framebufferWidth, &framebufferHeight);
            if (framebufferWidth <= 0 || framebufferHeight <= 0) {
                // Window is minimized
                glfwWaitEventsTimeout(0.1);
                continue;
            }
            glViewport(0, 0, framebufferWidth, framebufferHeight);

            glClearColor(0, 0, 0, 0);
            glClear(GL_COLOR_BUFFER_BIT);

            ImGui_ImplOpenGL3_NewFrame();
            ImGui_ImplGlfw_NewFrame();
            ImGui::NewFrame();

            ImGui::DockSpaceOverViewport(ImGui::GetMainViewport()->ID);
            if (firstFrame) {
                ImGuiID dockspace_id = ImGui::GetMainViewport()->ID;
                ImGui::DockBuilderRemoveNode(dockspace_id);
                ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
                ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->Size);

                ImGuiID mainDockId = dockspace_id;

                // Bottom dock (logs only now)
                ImGuiID logsDock;
                ImGui::DockBuilderSplitNode(mainDockId, ImGuiDir_Down, 0.33f, &logsDock, &mainDockId);

                // Right split (settings / video)
                ImGuiID settingsDock, videoDock;
                ImGui::DockBuilderSplitNode(mainDockId, ImGuiDir_Right, 0.2f, &settingsDock, &videoDock);

                // Flags
                ImGui::DockBuilderGetNode(videoDock)->LocalFlags |=
                    ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoResize;
                ImGui::DockBuilderGetNode(settingsDock)->LocalFlags |=
                    ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoResize;
                ImGui::DockBuilderGetNode(logsDock)->LocalFlags |=
                    ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoResize;

                // Dock windows
                ImGui::DockBuilderDockWindow("Video List", videoDock);
                ImGui::DockBuilderDockWindow("Settings", settingsDock);
                ImGui::DockBuilderDockWindow("Logs", logsDock);

                ImGui::DockBuilderFinish(dockspace_id);
                firstFrame = false;
            }

            RenderUI();

            ImGui::Render();
            ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

            glfwSwapBuffers(m_Window);
        }

        return true;
    }

    void Renderer::InitializeWindow() {
#ifdef _WIN32
        SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
#endif

        glfwInit();
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
        glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
        glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);

        int width;
        int height;
#ifdef _WIN32
        float xScale;
        float yScale;

        GLFWmonitor* monitor = glfwGetPrimaryMonitor();
        glfwGetMonitorContentScale(monitor, &xScale, &yScale);

        width = (int)(WINDOW_WIDTH * xScale);
        height = (int)(WINDOW_HEIGHT * yScale);
        m_Scale = xScale;
#else
        width = WINDOW_WIDTH;
        height = WINDOW_HEIGHT;
        m_Scale = 1.0f;
#endif
        GLFWwindow* window = glfwCreateWindow(width, height, "Anime4K-GUI", nullptr, nullptr);
        glfwSetDropCallback(window, DropCallback);

        if (window == nullptr) {
            Instance->GetLogger().Critical("Could not create GLFW window");
            glfwTerminate();
            exit(EXIT_FAILURE);
        }
        glfwMakeContextCurrent(window);

        // Window can be resized and maximized, but not below the size where panels (settings, video list) are still usable
        glfwSetWindowSizeLimits(window, static_cast<int>(MIN_WINDOW_WIDTH * m_Scale), static_cast<int>(MIN_WINDOW_HEIGHT * m_Scale),
                                GLFW_DONT_CARE, GLFW_DONT_CARE);

        if (!gladLoadGLLoader(reinterpret_cast<GLADloadproc>(glfwGetProcAddress))) {
            Instance->GetLogger().Critical("Could not initialize GLAD");
            exit(EXIT_FAILURE);
        }

#ifdef _WIN32
        Windows::SetIcon(window);
        Windows::EnableWindowDarkMode(window);
#endif

        this->m_Window = window;
    }

    void Renderer::Terminate() {
        ImGui_ImplOpenGL3_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();

        glfwDestroyWindow(m_Window);
        glfwTerminate();
    }

    void Renderer::DropCallback(GLFWwindow* window, int count, const char** paths) {
        for (int i = 0; i < count; ++i) {
            std::string path(paths[i]);
            if (Utilities::IsSupportedVideoFile(path)) {
                m_DroppedFiles.push_back(path);
            }
        }
    }

    void Renderer::ApplyStyle() {
        ImGuiIO& io = ImGui::GetIO();
        ImFontConfig config;
        config.OversampleH = 1;
        config.OversampleV = 1;
        config.FontDataOwnedByAtlas = false;
        config.PixelSnapH = true;

        AssetLoader::AssetData font = Instance->GetAssetLoader().GetFileData("OpenSans.ttf");
        m_Font = io.Fonts->AddFontFromMemoryTTF(font.data(), font.size(), 18.0f * m_Scale, &config, nullptr);
        io.FontDefault = m_Font;
        io.Fonts->Build();

        ImGuiStyle& style = ImGui::GetStyle();
        ImVec4* colors = style.Colors;

        colors[ImGuiCol_WindowBg] = ImVec4(0.07f, 0.07f, 0.09f, 1.00f);
        colors[ImGuiCol_MenuBarBg] = ImVec4(0.12f, 0.12f, 0.15f, 1.00f);

        colors[ImGuiCol_PopupBg] = ImVec4(0.18f, 0.18f, 0.22f, 1.00f);

        colors[ImGuiCol_Header] = ImVec4(0.18f, 0.18f, 0.22f, 1.00f);
        colors[ImGuiCol_HeaderHovered] = ImVec4(0.30f, 0.30f, 0.40f, 1.00f);
        colors[ImGuiCol_HeaderActive] = ImVec4(0.25f, 0.25f, 0.35f, 1.00f);

        colors[ImGuiCol_Button] = ImVec4(0.20f, 0.22f, 0.27f, 1.00f);
        colors[ImGuiCol_ButtonHovered] = ImVec4(0.30f, 0.32f, 0.40f, 1.00f);
        colors[ImGuiCol_ButtonActive] = ImVec4(0.35f, 0.38f, 0.50f, 1.00f);

        colors[ImGuiCol_FrameBg] = ImVec4(0.15f, 0.15f, 0.18f, 1.00f);
        colors[ImGuiCol_FrameBgHovered] = ImVec4(0.22f, 0.22f, 0.27f, 1.00f);
        colors[ImGuiCol_FrameBgActive] = ImVec4(0.25f, 0.25f, 0.30f, 1.00f);

        colors[ImGuiCol_Tab] = ImVec4(0.18f, 0.18f, 0.22f, 1.00f);
        colors[ImGuiCol_TabHovered] = ImVec4(0.35f, 0.35f, 0.50f, 1.00f);
        colors[ImGuiCol_TabActive] = ImVec4(0.25f, 0.25f, 0.38f, 1.00f);
        colors[ImGuiCol_TabUnfocused] = ImVec4(0.13f, 0.13f, 0.17f, 1.00f);
        colors[ImGuiCol_TabUnfocusedActive] = ImVec4(0.20f, 0.20f, 0.25f, 1.00f);

        colors[ImGuiCol_TitleBg] = ImVec4(0.12f, 0.12f, 0.15f, 1.00f);
        colors[ImGuiCol_TitleBgActive] = ImVec4(0.15f, 0.15f, 0.20f, 1.00f);
        colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);

        colors[ImGuiCol_Border] = ImVec4(0.20f, 0.20f, 0.25f, 0.50f);
        colors[ImGuiCol_BorderShadow] = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);

        colors[ImGuiCol_Text] = ImVec4(0.90f, 0.90f, 0.95f, 1.00f);
        colors[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.50f, 0.55f, 1.00f);

        colors[ImGuiCol_CheckMark] = ImVec4(0.50f, 0.70f, 1.00f, 1.00f);
        colors[ImGuiCol_SliderGrab] = ImVec4(0.50f, 0.70f, 1.00f, 1.00f);
        colors[ImGuiCol_SliderGrabActive] = ImVec4(0.60f, 0.80f, 1.00f, 1.00f);
        colors[ImGuiCol_ResizeGrip] = ImVec4(0.50f, 0.70f, 1.00f, 0.50f);
        colors[ImGuiCol_ResizeGripHovered] = ImVec4(0.60f, 0.80f, 1.00f, 0.75f);
        colors[ImGuiCol_ResizeGripActive] = ImVec4(0.70f, 0.90f, 1.00f, 1.00f);

        colors[ImGuiCol_ScrollbarBg] = ImVec4(0.10f, 0.10f, 0.12f, 1.00f);
        colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.30f, 0.30f, 0.35f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.40f, 0.40f, 0.50f, 1.00f);
        colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.45f, 0.45f, 0.55f, 1.00f);

        colors[ImGuiCol_TableHeaderBg] = ImVec4(0.13f, 0.13f, 0.17f, 1.00f);
        colors[ImGuiCol_TableBorderLight] = ImVec4(0.20f, 0.20f, 0.25f, 0.20f);
        colors[ImGuiCol_TableBorderStrong] = ImVec4(0.20f, 0.20f, 0.25f, 0.30f);
        colors[ImGuiCol_TableRowBg] = ImVec4(0.09f, 0.09f, 0.11f, 1.00f);
        colors[ImGuiCol_TableRowBgAlt] = ImVec4(0.10f, 0.10f, 0.13f, 1.00f);

        style.WindowRounding = 5.0f;
        style.FrameRounding = 5.0f;
        style.GrabRounding = 5.0f;
        style.TabRounding = 5.0f;
        style.PopupRounding = 5.0f;
        style.ScrollbarRounding = 5.0f;
        style.WindowPadding = ImVec2(10, 10);
        style.FramePadding = ImVec2(6, 4);
        style.ItemSpacing = ImVec2(8, 6);
        style.PopupBorderSize = 0.f;
        style.CellPadding = ImVec2(10, 4);
        style.ScaleAllSizes(m_Scale);
    }

    float Renderer::GetScale() {
        return m_Scale;
    }
} // Upscaler
