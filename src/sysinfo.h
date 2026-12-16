#pragma once

#include "farui/farui.h"
#include "launcher.h"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fire {

class SysInfoSampler {
public:
    void refresh_disks();
    std::vector<farui::InfoRow> sample(const VolumeState& vol,
                                       int mic_muted,
                                       int64_t timer_rem_sec,
                                       const std::wstring& timer_lbl);

private:
    float sample_cpu_percent();

    uint64_t prev_idle_ = 0;
    uint64_t prev_kernel_ = 0;
    uint64_t prev_user_ = 0;
    bool     has_cpu_prev_ = false;
    float    last_cpu_ = 0.0f;

    struct DiskInfo {
        std::wstring label;
        std::wstring free_text;
        float        used_pct = 0.0f;
    };
    std::vector<DiskInfo> disks_;
    std::wstring          host_name_;
    std::wstring          user_name_;
    std::wstring          display_info_;
    bool                  static_info_init_ = false;
};

// Extracts a 32x32 premultiplied BGRA icon for a filesystem path (.exe, .lnk, folder, file).
// Safe to call from a background worker thread (caller must CoInitializeEx on that thread).
std::optional<farui::IconPixels> extract_icon_bgra(const std::wstring& path);

} // namespace fire
