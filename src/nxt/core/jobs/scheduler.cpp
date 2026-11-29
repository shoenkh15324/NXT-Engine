#include <nxt/core/diagnostics/assert.hpp>
#include <nxt/core/jobs/scheduler.hpp>
#include <thread>
#include <utility>

namespace nxt::core::jobs {

Scheduler::Scheduler(std::size_t workerCount, std::size_t queueCapacity) : pool_(workerCount, queueCapacity) {}

Scheduler::~Scheduler() {
    // join 없이 파괴하면 worker가 이미 파괴된 카운터를 만진다. 멤버 순서로 pool이
    // 먼저 사라지게 해 두었지만, 계약 위반은 여기서 먼저 잡는다.
    NXT_ASSERT(!pool_.running());
}

void Scheduler::start(ThreadSource& source) {
    NXT_ASSERT(!pool_.running());
    NXT_ASSERT(std::this_thread::get_id() == owner_);

    pool_.start(source);
}

void Scheduler::stop() noexcept {
    NXT_ASSERT(pool_.running());
    NXT_ASSERT(std::this_thread::get_id() == owner_);

    pool_.stop();
}

void Scheduler::join() {
    NXT_ASSERT(pool_.running());
    NXT_ASSERT(std::this_thread::get_id() == owner_);

    pool_.join();
}

void Scheduler::submit(JobFunction function) {
    NXT_ASSERT(pool_.running());
    NXT_ASSERT(std::this_thread::get_id() == owner_);
    NXT_ASSERT(function);

    // add가 먼저다. worker가 complete()를 부르기 전에 기대 완료 수가 올라가 있어야
    // 카운터가 underflow하지 않는다(1-B2 계약).
    counter_.add();

    Job job{std::move(function), &counter_};
    Worker& target = pool_.worker(next_);
    next_ = (next_ + 1) % pool_.workerCount();

    // 큐가 가득 차면 그 worker가 하나를 비울 때까지 기다린다. 잡을 버리면 카운터가
    // 영원히 0이 되지 않는다. trySubmit은 실패할 때 인자를 move하지 않으므로 같은
    // 잡으로 다시 시도할 수 있다. 큐 용량을 worker 수보다 넉넉히 잡으면 드물다.
    while (!target.trySubmit(std::move(job))) {
        std::this_thread::yield();
    }
}

void Scheduler::waitIdle() noexcept {
    NXT_ASSERT(pool_.running());
    NXT_ASSERT(std::this_thread::get_id() == owner_);

    // 제출이 이 스레드에서만 일어나므로 이 호출이 블록하는 동안 새 잡은 들어오지
    // 않는다. 따라서 지금까지 제출한 잡만 기다리게 된다.
    counter_.wait();
}

std::size_t Scheduler::workerCount() const noexcept {
    return pool_.workerCount();
}

bool Scheduler::running() const noexcept {
    return pool_.running();
}

} // namespace nxt::core::jobs
