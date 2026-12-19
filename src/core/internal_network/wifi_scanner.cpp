// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <chrono>
#include <cstring>
#include <thread>
#include <vector>

#if defined(__linux__) && !defined(__ANDROID__)
#include <iwlib.h>
#elif defined(__FreeBSD__)
#include <sys/types.h>
#include <sys/time.h>
#include <sys/socket.h>
#include <net/if.h>
#include <net/ethernet.h>
#include <net80211/ieee80211_ioctl.h>
#endif

#include "common/logging.h"
#include "core/internal_network/network_interface.h"
#include "core/internal_network/wifi_scanner.h"

using namespace std::chrono_literals;

namespace Network {
#if defined(__linux__) && !defined(__ANDROID__)
static u8 QualityToPercent(const iwrange& r, const wireless_scan* ws) {
    const iw_quality qual = ws->stats.qual;
    const int lvl = qual.level;
    const int max = r.max_qual.level ? r.max_qual.level : 100;
    return u8(std::clamp(100 * lvl / max, 0, 100));
}

// TODO(crueter, Maufeat): Check if driver supports wireless extensions, fallback to nl80211 if not
std::vector<Network::ScanData> ScanWifiNetworks(std::chrono::milliseconds deadline) {
    std::vector<Network::ScanData> out;
    int sock = iw_sockets_open();
    if (sock < 0) {
        LOG_ERROR(Network, "iw_sockets_open() failed");
        return out;
    }

    char ifname[IFNAMSIZ] = {0};
    char *args[1] = {ifname};

    iw_enum_devices(sock, [](int f_skfd, char* f_ifname, char* f_args[], int) -> int {
        iwrange range;
        int res = iw_get_range_info(f_skfd, f_ifname, &range);
        LOG_INFO(Network, "ifname {} returned {} on iw_get_range_info", f_ifname, res);
        if (res >= 0) {
            strncpy(f_args[0], f_ifname, IFNAMSIZ - 1);
            f_args[0][IFNAMSIZ - 1] = 0;
            return 1;
        }
        return 0;
    }, args, 0);

    if (strlen(ifname) == 0) {
        LOG_WARNING(Network, "No wireless interface found");
        iw_sockets_close(sock);
        return out;
    }

    iwrange range{};
    if (iw_get_range_info(sock, ifname, &range) < 0) {
        LOG_WARNING(Network, "iw_get_range_info failed on {}", ifname);
        iw_sockets_close(sock);
        return out;
    }

    wireless_scan_head head{};
    const auto start = std::chrono::steady_clock::now();
    bool have = false;

    while (!have && std::chrono::steady_clock::now() - start < deadline) {
        std::this_thread::sleep_for(100ms);
        if (iw_scan(sock, ifname, range.we_version_compiled, &head) != 0)
            continue;

        out.clear();
        for (auto* ws = head.result; ws; ws = ws->next) {
            if (ws->b.has_essid) {
                Network::ScanData sd{};
                sd.ssid_len = static_cast<u8>(std::min<int>(ws->b.essid_len, 0x20));
                std::memcpy(sd.ssid, ws->b.essid, sd.ssid_len);
                sd.quality = QualityToPercent(range, ws);
                sd.flags |= 1;
                if (ws->b.has_key)
                    sd.flags |= 2;

                out.emplace_back(sd);
                char tmp[0x22]{};
                std::memcpy(tmp, sd.ssid, sd.ssid_len);
            }
        }
        have = !out.empty();
    }

    iw_sockets_close(sock);
    return out;
}
#elif defined(__FreeBSD__)
std::vector<Network::ScanData> ScanWifiNetworks(std::chrono::milliseconds deadline) {
    return {}; // disabled, pretend no results
}
#else
std::vector<Network::ScanData> ScanWifiNetworks(std::chrono::milliseconds deadline) {
    return {}; // disabled, pretend no results
}
#endif

} // namespace Network
