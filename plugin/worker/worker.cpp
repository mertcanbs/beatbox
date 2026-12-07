#include "worker/worker.h"

#include <utility>

namespace beatbox {

Worker::Worker(std::function<bool()> s) : step(std::move(s)), thread([this] { run(); }) {}

void Worker::stop() {
    if (!thread.joinable())
        return;
    {
        const std::lock_guard lock(mutex);
        quit = true;
    }
    condition.notify_one();
    thread.join();
}

void Worker::wake() {
    {
        const std::lock_guard lock(mutex);
        woken = true;
    }
    condition.notify_one();
}

void Worker::run() {
    bool poll = false;
    for (;;) {
        {
            std::unique_lock lock(mutex);
            const auto ready = [this] { return woken || quit; };
            if (poll)
                condition.wait_for(lock, kPollInterval, ready);
            else
                condition.wait(lock, ready);
            if (quit)
                return;
            woken = false;
        }
        poll = step();
    }
}

}
