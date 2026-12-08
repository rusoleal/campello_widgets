#include <campello_widgets/ui/raster_thread.hpp>
#include <campello_gpu/surface.hpp>
#include <campello_widgets/ui/frame_timings.hpp>
#include <campello_widgets/ui/thread_checker.hpp>

namespace systems::leal::campello_widgets
{

    RasterThread::RasterThread(RasterFn raster_fn)
        : raster_fn_(std::move(raster_fn))
    {
    }

    RasterThread::~RasterThread()
    {
        stop();
    }

    void RasterThread::start()
    {
        if (running_) return;
        running_ = true;
        worker_  = std::thread(&RasterThread::workerLoop, this);
    }

    void RasterThread::stop()
    {
        if (!running_) return;

        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_requested_ = true;
        }
        slot_filled_cv_.notify_all();
        slot_empty_cv_.notify_all();

        if (worker_.joinable())
            worker_.join();

        running_ = false;
    }

    void RasterThread::submit(FramePackage package)
    {
        std::unique_lock<std::mutex> lock(mutex_);
        // Wait until the worker has picked up any previous package (mailbox empty).
        slot_empty_cv_.wait(lock, [&] { return !pending_.has_value() || stop_requested_; });
        if (stop_requested_) return;
        pending_ = std::move(package);
        lock.unlock();
        slot_filled_cv_.notify_one();
    }

    bool RasterThread::isRunning() const noexcept
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return running_;
    }

    void RasterThread::drain()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        // Wait until neither a package is pending pickup NOR the worker is
        // actively inside raster_fn_ — i.e. the raster thread is truly idle.
        idle_cv_.wait(lock, [&] { return (!busy_ && !pending_.has_value()) || stop_requested_; });
    }

    namespace
    {
        thread_local bool t_is_raster_thread = false;
    }

    bool RasterThread::isCurrentThreadRasterThread() noexcept
    {
        return t_is_raster_thread;
    }

    void RasterThread::workerLoop()
    {
        t_is_raster_thread = true;
        ThreadChecker::rasterInstance().bindToCurrentThread();

        for (;;)
        {
            FramePackage pkg;
            {
                std::unique_lock<std::mutex> lock(mutex_);
                slot_filled_cv_.wait(lock, [&] { return pending_.has_value() || stop_requested_; });
                if (stop_requested_ && !pending_.has_value())
                    return;
                pkg = std::move(*pending_);
                pending_.reset(); // "pickup" happens here, before raster_fn_ runs
                busy_ = true;
            }
            slot_empty_cv_.notify_one(); // unblocks submit()
            idle_cv_.notify_all();       // unblocks drain(): pending_ just cleared (busy_ still true, but re-check)
            raster_fn_(pkg);
            // The present (if any) is queued now: report it for latency
            // measurement, unless the surface reports exact display times,
            // which the platform's raster function reports instead (see
            // FrameTimings).
            if (!(pkg.surface && pkg.surface->supportsPresentTiming()))
                FrameTimings::reportPresented(pkg.frame_id, FrameTimings::nowNs(),
                                              FramePresentKind::submitted);
            {
                std::lock_guard<std::mutex> lock(mutex_);
                busy_ = false;
            }
            idle_cv_.notify_all();       // unblocks drain(): busy_ cleared, truly idle now
        }
    }

} // namespace systems::leal::campello_widgets
