// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "core/profile.hpp"
#include "service/cli.hpp"
#include "service/receiver.hpp"

#include <chrono>
#include <cstddef>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace wolng {

struct Outcome {
    enum class Kind : std::uint8_t { executed, unchanged, failed };
    Kind kind = Kind::executed;
    std::string state;          // unchanged: the state that rules the action out
    std::optional<Error> error; // failed
    std::string reason;         // failed: timeout, no_shutdown_component, ...
    std::string out;            // command output (BM-5)
    std::string err;

    static Outcome unchanged(std::string state);
    static Outcome failed(Error error, std::string reason = {});
};

// Two-state check (BM-4, DK-5): start only when off, all other actions only when running.
bool allowed_when(bool running, Action action);

// A platform of W1/W2 (MACH-1). Callbacks run on the loop thread.
class MachinePlatform {
public:
    virtual ~MachinePlatform() = default;
    virtual const std::string& name() const = 0;
    // Switched on explicitly or a profile: platform_unavailable at warn instead of info.
    virtual bool named() const = 0;
    virtual bool supports(Action action) const = 0;
    virtual void load(std::function<void(Expected<std::vector<Machine>>)> done) = 0;
    // State check and execution.
    virtual void perform(const Machine& machine, const Mac& mac, Action action, std::function<void(Outcome)> done) = 0;
    // Current state for machine list; "-" without a state query.
    virtual void state(const Machine& machine, std::function<void(Expected<std::string>)> done) = 0;
};

using PlatformList = std::vector<std::shared_ptr<MachinePlatform>>;
using PlatformFactory = std::function<PlatformList(const ServiceConfig& config)>;

// Blocking calls of a native platform (Hyper-V, libvirt, Docker); may run on several threads at once.
class NativeBackend {
public:
    virtual ~NativeBackend() = default;
    virtual Expected<std::vector<Machine>> list() = 0;
    virtual Outcome perform(const Machine& machine, Action action) = 0;
    virtual Expected<std::string> state(const Machine& machine) = 0;
};

// Runs a job on another thread (MACH-7).
class Worker {
public:
    virtual ~Worker() = default;
    virtual void start(std::function<void()> job) = 0;
};

// One detached thread per job.
Worker& thread_worker();

// Native platform: every call in a worker, with a timeout on the loop (MACH-7). A call that runs
// into the timeout is not waited for; its late result is dropped.
class NativePlatform final : public MachinePlatform {
public:
    NativePlatform(std::string name, bool named, std::chrono::seconds timeout, std::shared_ptr<NativeBackend> backend,
                   EventLoop& loop, Worker& worker);
    ~NativePlatform() override;

    const std::string& name() const override { return name_; }
    bool named() const override { return named_; }
    bool supports(Action) const override { return true; }
    void load(std::function<void(Expected<std::vector<Machine>>)> done) override;
    void perform(const Machine& machine, const Mac& mac, Action action, std::function<void(Outcome)> done) override;
    void state(const Machine& machine, std::function<void(Expected<std::string>)> done) override;

private:
    struct Link {
        std::mutex mutex;
        EventLoop* loop = nullptr;
    };

    template <class R> void call(std::function<R(NativeBackend&)> work, std::function<void(R)> done, R on_timeout);
    Error timeout_error() const;

    std::string name_;
    bool named_;
    std::chrono::seconds timeout_;
    std::shared_ptr<NativeBackend> backend_;
    EventLoop& loop_;
    Worker& worker_;
    std::shared_ptr<Link> link_;
};

// What decides the platforms of a configuration; equal signatures keep the caches.
std::string platform_signature(const ServiceConfig& config);

// Machines of W1/W2 (spec 10, 11a): caches, MAC assignment, pending actions and one queue per machine.
// MACs of no machine go to the relay, if any (MACH-2).
class MachineService final : public ReceiverExtension {
public:
    MachineService(EventLoop& loop, Logger& log, const Clock& clock, const Translator* translator,
                   PlatformFactory factory, std::unique_ptr<ReceiverExtension> relay = nullptr);
    ~MachineService() override;

    void configure(const ServiceConfig& config, ReceiverContext& context) override;
    void handle(const Datagram& d, const PacketParse& parse, Event event, ReceiverContext& context) override;
    bool claims(const Mac& mac) const override;
    void stop() override;

    std::size_t pending_count() const { return pending_.size(); }

private:
    struct Slot {
        std::shared_ptr<MachinePlatform> platform;
        std::vector<Machine> machines;
        bool loaded = false;
        bool loading = false;
        SteadyTime loaded_at{};
        std::optional<SteadyTime> unknown_reload_at;
    };
    struct Target {
        std::string id;
        Machine machine;
        std::shared_ptr<MachinePlatform> platform;
    };
    struct Job {
        Target target;
        Mac mac{};
        Action action = Action::start;
        Event event;
    };
    struct Pending {
        Job job;
        EventLoop::TimerId timer = 0;
    };
    struct Queue {
        std::deque<Job> jobs;
        bool busy = false;
    };
    struct Deferred {
        Datagram datagram;
        PacketParse parse;
        Event event;
    };

    void load(std::size_t slot);
    void loaded(std::size_t slot, Expected<std::vector<Machine>> result);
    bool loading() const;
    void rebuild_index();
    void log_conflicts(const Slot& slot);
    void process(const Datagram& d, const PacketParse& parse, Event event, bool retry);
    void dispatch(const Target& target, const Mac& mac, const VerifyResult& r, Event event);
    void drop_pending(const std::string& id, const Event& event);
    void enqueue(Job job);
    void run_next(const std::string& id);
    void finished(const Job& job, const Outcome& outcome);
    void discard(Event event, std::string_view reason);
    void unknown(const Datagram& d, const PacketParse& parse, Event event);

    EventLoop& loop_;
    Logger& log_;
    const Clock& clock_;
    const Translator* translator_;
    PlatformFactory factory_;
    std::unique_ptr<ReceiverExtension> relay_;
    ReceiverContext* context_ = nullptr;
    ServiceConfig config_;
    std::string signature_;
    bool configured_ = false;
    std::uint64_t generation_ = 0;
    std::vector<Slot> slots_;
    std::map<Mac, std::vector<Target>> index_;
    std::map<std::string, Pending> pending_;
    std::map<std::string, Queue> queues_;
    std::vector<Deferred> deferred_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

// Packets kept while caches load for an unknown MAC (MACH-2); more are discarded.
constexpr std::size_t max_deferred = 64;

// Loads all platforms and the state of every machine; runs the loop until done (machine list, TGT-3).
std::vector<MachineListing> list_machines(const PlatformList& platforms, EventLoop& loop, const Translator* translator);

} // namespace wolng
