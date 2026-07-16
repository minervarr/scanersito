// Unified input for interactive loops: barcodes arrive from the USB scanner,
// commands from the keyboard — both land in one thread-safe queue so the
// loop (and the DB, which stays on the main thread) has a single source.
#pragma once

#include "scanner/usb_scanner.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <iostream>
#include <mutex>
#include <optional>
#include <queue>
#include <string>
#include <thread>

namespace cli {

class InputQueue {
public:
    void push(std::string line)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push(std::move(line));
        }
        cv_.notify_one();
    }

    // Blocks until a line is available; nullopt after shutdown() (Ctrl+C,
    // stdin EOF) — callers treat that as "cancel and leave".
    std::optional<std::string> pop()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait(lock, [this] { return !queue_.empty() || shutdown_; });
        if (queue_.empty())
            return std::nullopt;
        std::string line = std::move(queue_.front());
        queue_.pop();
        return line;
    }

    void shutdown()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            shutdown_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex              mutex_;
    std::condition_variable cv_;
    std::queue<std::string> queue_;
    bool                    shutdown_ = false;
};

// Starts the producer threads and joins them on destruction.
//   * stdin thread: always on — typed commands and --keyboard barcodes.
//   * scanner thread: only when a UsbScanner is provided; pushes each
//     decoded barcode as if it had been typed.
class InputSources {
public:
    InputSources(InputQueue& queue, scanner::UsbScanner* dev)
        : queue_(queue), scanner_(dev)
    {
        stdin_thread_ = std::thread([this] {
            std::string line;
            while (std::getline(std::cin, line))
                queue_.push(line);
            queue_.shutdown(); // EOF / console closed
        });

        if (scanner_) {
            scanner_thread_ = std::thread([this] {
                std::string code, error;
                while (!stop_) {
                    // Short timeout keeps shutdown responsive.
                    auto st = scanner_->read_barcode(code, 500, error);
                    if (st == scanner::ReadStatus::Ok && !code.empty())
                        queue_.push(code);
                    else if (st == scanner::ReadStatus::Error) {
                        std::fprintf(stderr, "\n[x] scanner: %s\n", error.c_str());
                        return;
                    }
                }
            });
        }
    }

    ~InputSources()
    {
        stop_ = true;
        if (scanner_thread_.joinable())
            scanner_thread_.join();
        // The stdin thread blocks inside getline until the user hits Enter
        // or the stream closes; detach instead of holding the process open.
        if (stdin_thread_.joinable())
            stdin_thread_.detach();
    }

private:
    InputQueue&          queue_;
    scanner::UsbScanner* scanner_;
    std::atomic<bool>    stop_{false};
    std::thread          stdin_thread_;
    std::thread          scanner_thread_;
};

} // namespace cli
