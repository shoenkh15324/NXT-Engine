#pragma once

#include <cstddef>
#include <nxt/core/jobs/job.hpp>
#include <nxt/core/jobs/job_counter.hpp>
#include <nxt/core/jobs/worker_pool.hpp>
#include <thread>

namespace nxt::core::jobs {

/**
 * @brief 잡을 worker에 라운드 로빈으로 나눠 주고 프레임 동기점을 제공한다.
 *
 * submit()이 JobCounter에 기대 완료 수를 올린 뒤 worker 큐에 넣는다. waitIdle()은
 * 그 시점까지 제출된 잡이 모두 끝날 때까지 기다린다.
 *
 * 제출이 소유 스레드 하나에서만 일어나고 waitIdle()이 그 스레드를 블록하므로,
 * 대기 중에 새 잡이 끼어들 수 없다. 그래서 카운터 하나를 배치마다 재사용해도
 * "호출 전에 제출한 잡만 기다린다"가 성립한다.
 *
 * 계약:
 * - submit()과 waitIdle()은 Scheduler를 만든 스레드 하나만 부른다. 다른 스레드에서
 *   부르면 Debug에서 NXT_ASSERT가 중단한다. 잡 함수 안에서 부르는 것도 마찬가지다.
 * - start() → submit()/waitIdle() → stop() → join() 순서로 쓴다.
 * - stop() 뒤에는 submit()을 부르지 않는다. 그런 잡은 실행되지 않아 waitIdle()이
 *   멈춘다.
 * - 잡 함수는 예외를 던지면 안 되고, 다른 잡이나 waitIdle()을 기다리면 안 된다.
 *   worker가 자기 큐를 비우지 못해 교착한다.
 *
 * @note waitIdle()이 반환하면 그 전에 제출한 잡의 쓰기 결과를 안전하게 읽을 수 있다.
 *       JobCounter::wait()가 마지막 complete()의 종료까지 보장한다.
 */
class Scheduler final {
public:
    /**
     * @brief worker와 큐를 만든다. 스레드는 start()에서 만든다.
     *
     * @param[in] workerCount worker 수. 1 이상이어야 한다.
     * @param[in] queueCapacity worker마다 둘 큐의 용량. 1 이상이어야 한다.
     */
    Scheduler(std::size_t workerCount, std::size_t queueCapacity);

    ~Scheduler();

    Scheduler(const Scheduler&) = delete;
    Scheduler& operator=(const Scheduler&) = delete;
    Scheduler(Scheduler&&) = delete;
    Scheduler& operator=(Scheduler&&) = delete;

    /**
     * @brief worker 스레드를 만들고 실행 루프를 시작한다.
     *
     * @param[in] source 스레드를 만드는 source. join()까지 살아 있어야 한다.
     */
    void start(ThreadSource& source);

    /// @brief 모든 worker에 종료를 요청한다. 큐에 남은 잡은 실행된다.
    void stop() noexcept;

    /// @brief 모든 worker 스레드가 끝날 때까지 기다린다.
    void join();

    /**
     * @brief 잡 하나를 다음 worker에 제출한다.
     *
     * @param[in] function 실행할 함수. 비어 있으면 안 된다.
     *
     * @note 큐가 가득 차면 worker가 하나를 비울 때까지 이 스레드에서 기다린다.
     *       잡을 버리지 않으므로 waitIdle()이 멈추지 않는다.
     */
    void submit(JobFunction function);

    /**
     * @brief 지금까지 제출한 잡이 모두 끝날 때까지 기다린다.
     *
     * 이미 끝났으면 즉시 반환한다. 반환 뒤에 제출한 잡은 이 호출의 대상이 아니다.
     */
    void waitIdle() noexcept;

    /// @brief worker 수를 반환한다. parallel_for의 청크 수 계산에 쓴다.
    [[nodiscard]]
    std::size_t workerCount() const noexcept;

    /// @brief start()와 join() 사이인지 반환한다.
    [[nodiscard]]
    bool running() const noexcept;

private:
    /**
     * @brief 지금까지 제출한 잡의 완료를 세는 카운터이다.
     *
     * pool_보다 먼저 선언해 마지막에 파괴한다. join을 빠뜨린 Release 빌드에서
     * 카운터가 먼저 사라지는 일을 막는다.
     */
    JobCounter counter_;

    /// @brief worker 수명을 관리한다. counter_보다 나중에 선언해 먼저 파괴된다.
    WorkerPool pool_;

    /// @brief 다음에 제출할 worker index이다.
    std::size_t next_{0};

    /// @brief Scheduler를 만든 스레드이다. 제출과 대기는 이 스레드만 한다.
    std::thread::id owner_{std::this_thread::get_id()};
};

} // namespace nxt::core::jobs
