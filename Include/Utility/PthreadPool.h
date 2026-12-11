#pragma once

#include <cstddef>
#include <exception>
#include <functional>
#include <pthread.h>
#include <vector>

// A frame stage publishes one batch at a time from the main thread.
class PthreadPool
{
public:
    PthreadPool() = default;
    ~PthreadPool();

    PthreadPool(const PthreadPool&) = delete;
    PthreadPool& operator=(const PthreadPool&) = delete;

    int Start(std::size_t workerCount);
    std::size_t GetWorkerCount() const { return threads.size(); }
    // Within a task, the index identifies its worker. Serial tasks use index 0.
    std::size_t GetCurrentWorkerIndex() const;

    void Run(std::size_t taskCount, const std::function<void(std::size_t)>& task);
    void RunRanges(std::size_t itemCount, std::size_t grain,
        const std::function<void(std::size_t, std::size_t)>& task);

private:
    void Stop();
    static void* RunWorker(void* pool);
    void Work();

    std::vector<pthread_t> threads;
    pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t workAvailable = PTHREAD_COND_INITIALIZER;
    pthread_cond_t batchDone = PTHREAD_COND_INITIALIZER;
    bool stopping = false;
    std::size_t nextWorkerIndex = 0;

    const std::function<void(std::size_t)>* currentTask = nullptr;
    std::size_t nextTask = 0;
    std::size_t taskCount = 0;
    std::size_t remaining = 0;
    std::exception_ptr taskError;
};
