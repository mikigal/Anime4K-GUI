#ifndef STREAMINFO_H
#define STREAMINFO_H

#include <format>
#include <string>

namespace Upscaler {
    // Describes one audio or subtitle stream of a video file, as reported by ffprobe
    struct StreamInfo {
        int Index = 0; // Absolute stream index in the container (used in ffmpeg's "-map 0:<index>")
        std::string Codec;
        std::string Language;
        std::string Title;
        int Channels = 0; // Audio only
        bool Bitmap = false; // Subtitles only: image based subtitles (PGS, VobSub...) can not be burned in

        // Text shown in the track selector, e.g. "jpn, aac, 2ch - Commentary"
        [[nodiscard]] std::string Describe() const {
            std::string text = Language.empty() ? "und" : Language;
            if (!Codec.empty()) {
                text += ", " + Codec;
            }
            if (Channels > 0) {
                text += std::format(", {}ch", Channels);
            }
            if (!Title.empty()) {
                text += " - " + Title;
            }
            return text;
        }
    };
}

#endif //STREAMINFO_H
