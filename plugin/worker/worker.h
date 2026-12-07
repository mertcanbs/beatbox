#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace beatbox {

// One background thread that runs `step` whenever it is woken, and every kPollInterval for as long as the last step
// returned true. Polling is how it notices what the audio thread did (a take ending, dial automation): the audio
// thread never wakes it, since that would take a lock.
class Worker {
public:
    static constexpr std::chrono::milliseconds kPollInterval{15};

    explicit Worker(std::function<bool()> step);
    ~Worker() { stop(); }
    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void wake(); // any thread but the audio thread
    void stop(); // finishes the running step, then joins; no step runs after it. Not from the step itself

private:
    void run();

    std::function<bool()> step;
    std::mutex mutex;
    std::condition_variable condition;
    bool woken = false;
    bool quit = false;
    std::thread thread; // last: starts once the rest is initialised
};

}
