#pragma once
#include "settings.hpp"
#include "output_snapshot.hpp"
#include <algorithm>
#include <cmath>
#include <locale>
#include <optional>
#include <sstream>
#include <windows.h>
namespace og {
class OutputFramingPreview {
  public:
    struct OutputRequest { RECT display{}, clone{}; };
  private:
    std::optional<OutputRequest> outputRequest_;
    std::string snapshotRequest_;
    HANDLE pipe_{};
    std::string line_;
    double values_[6]{};
    uint64_t refreshed_{};
    bool active_{}, discarding_{};
    bool command(uint64_t now) {
        if (line_.rfind("snapshot ", 0) == 0) {
            auto id = line_.substr(9);
            if (snapshotId(id) && snapshotRequest_.empty()) snapshotRequest_ = id;
            return false;
        }
        if (line_ == "R") { active_ = false; return true; }
        if (line_.rfind("output ", 0) == 0) {
            std::istringstream command(line_.substr(7));
            OutputRequest request;
            auto rectangle = [&](RECT& bounds) {
                long x{}, y{}, width{}, height{};
                if (!(command >> x >> y >> width >> height) || x < -131072 || x > 131072 ||
                    y < -131072 || y > 131072 || width > 32768 || height > 32768 ||
                    !((width == 0 && height == 0) || (width >= 64 && height >= 64))) return false;
                bounds = {x, y, x + width, y + height};
                return true;
            };
            if (!rectangle(request.display)) return false;
            command >> std::ws;
            if (!command.eof() && !rectangle(request.clone)) return false;
            command >> std::ws;
            if (!command.eof()) return false;
            outputRequest_ = request;
            active_ = false;
            return true;
        }
        std::istringstream input(line_);
        input.imbue(std::locale::classic());
        char command{};
        double next[6]{};
        if (!(input >> command) || command != 'F') return false;
        for (unsigned i = 0; i < 6; ++i)
            if (!(input >> next[i]) || !std::isfinite(next[i]) ||
                next[i] < (i < 4 ? 0 : -100) || next[i] > (i < 4 ? 30 : 100)) return false;
        input >> std::ws;
        if (!input.eof()) return false;
        std::copy(next, next + 6, values_);
        active_ = true;
        refreshed_ = now;
        return false;
    }
  public:
    std::string takeSnapshotRequest() { auto id = std::move(snapshotRequest_); snapshotRequest_.clear(); return id; }
    std::optional<OutputRequest> takeOutputRequest() {
        auto result = outputRequest_; outputRequest_.reset(); return result;
    }
    explicit OutputFramingPreview(HANDLE pipe)
        : pipe_(pipe && pipe != INVALID_HANDLE_VALUE && GetFileType(pipe) == FILE_TYPE_PIPE ? pipe : nullptr) {}
    // Exactly one bounded, nonblocking read per output iteration. Only the
    // explicitly inherited pipe is accepted; there is no public endpoint.
    bool poll(uint64_t now) {
        bool restore = false;
        if (pipe_) {
            DWORD available{};
            if (!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr)) {
                pipe_ = nullptr; active_ = false; line_.clear(); restore = true;
            } else if (available) {
                char bytes[4096]; DWORD read{};
                if (!ReadFile(pipe_, bytes, std::min<DWORD>(available, sizeof(bytes)), &read, nullptr) || !read) {
                    pipe_ = nullptr; active_ = false; line_.clear(); restore = true;
                } else for (DWORD i = 0; i < read; ++i) {
                    if (bytes[i] == '\n') {
                        if (!discarding_) restore = command(now) || restore;
                        line_.clear(); discarding_ = false;
                    } else if (!discarding_) {
                        if (line_.size() >= 255) { line_.clear(); discarding_ = true; }
                        else line_ += bytes[i];
                    }
                }
            }
        }
        if (active_ && now - refreshed_ >= 2000) { active_ = false; restore = true; }
        return restore;
    }
    void apply(const Config& saved, Config& output) const {
        output.reserve = active_ ? Edges{values_[0], values_[1], values_[2], values_[3]} : saved.reserve;
        output.offsetX = active_ ? values_[4] : saved.offsetX;
        output.offsetY = active_ ? values_[5] : saved.offsetY;
    }
};
}
