#include "Utility/PthreadPool.h"

#include <algorithm>
#include <cerrno>
#include <new>
#include <stdexcept>

namespace
{
thread_local std::size_t workerIndex = 0;
}

PthreadPool::~PthreadPool()
{
    Stop();
    pthread_cond_destroy(&batchDone);
    pthread_cond_destroy(&workAvailable);
    pthread_mutex_destroy(&mutex);
}

int PthreadPool::Start(std::size_t workerCount)
{
    Stop();
    nextWorkerIndex = 0;
    if (workerCount <= 1)
    {
        return 0;
    }

    try
    {
        threads.reserve(workerCount);
    }
    catch (...)
    {
        return ENOMEM;
    }
    for (std::size_t i = 0; i < workerCount; ++i)
    {
        pthread_t thread;
        const int error = pthread_create(&thread, nullptr, &PthreadPool::RunWorker, this);
        if (error != 0)
        {
            Stop();
            return error;
        }
        threads.push_back(thread);
    }
    return 0;
}

std::size_t PthreadPool::GetCurrentWorkerIndex() const
{
    return threads.empty() ? 0 : workerIndex;
}

void PthreadPool::Stop()
{
    if (threads.empty())
    {
        return;
    }

    pthread_mutex_lock(&mutex);
    stopping = true;
    pthread_cond_broadcast(&workAvailable);
    pthread_mutex_unlock(&mutex);
    for (const pthread_t thread : threads)
    {
        pthread_join(thread, nullptr);
    }
    threads.clear();
    stopping = false;
}

void PthreadPool::Run(std::size_t count, const std::function<void(std::size_t)>& task)
{
    if (count == 0)
    {
        return;
    }
    if (threads.empty())
    {
        for (std::size_t index = 0; index < count; ++index)
        {
            task(index);
        }
        return;
    }

    pthread_mutex_lock(&mutex);
    currentTask = &task;
    nextTask = 0;
    taskCount = count;
    remaining = count;
    taskError = nullptr;
    pthread_cond_broadcast(&workAvailable);
    while (remaining != 0)
    {
        pthread_cond_wait(&batchDone, &mutex);
    }
    currentTask = nullptr;
    const std::exception_ptr error = taskError;
    pthread_mutex_unlock(&mutex);

    if (error)
    {
        std::rethrow_exception(error);
    }
}

void PthreadPool::RunRanges(std::size_t itemCount, std::size_t grain,
    const std::function<void(std::size_t, std::size_t)>& task)
{
    const std::size_t count = itemCount / grain + (itemCount % grain != 0);
    Run(count, [&](std::size_t index) {
        const std::size_t begin = index * grain;
        task(begin, begin + std::min(grain, itemCount - begin));
    });
}

void* PthreadPool::RunWorker(void* pool)
{
    static_cast<PthreadPool*>(pool)->Work();
    return nullptr;
}

void PthreadPool::Work()
{
    pthread_mutex_lock(&mutex);
    workerIndex = nextWorkerIndex++;
    for (;;)
    {
        while (!stopping && nextTask == taskCount)
        {
            pthread_cond_wait(&workAvailable, &mutex);
        }
        if (stopping)
        {
            break;
        }

        const std::size_t index = nextTask++;
        const auto& task = *currentTask;
        pthread_mutex_unlock(&mutex);

        std::exception_ptr error;
        try
        {
            task(index);
        }
        catch (...)
        {
            error = std::current_exception();
        }

        pthread_mutex_lock(&mutex);
        if (error && !taskError)
        {
            taskError = error;
        }
        if (--remaining == 0)
        {
            pthread_cond_signal(&batchDone);
        }
    }
    pthread_mutex_unlock(&mutex);
}
