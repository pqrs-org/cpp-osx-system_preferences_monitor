#include <atomic>
#include <boost/ut.hpp>
#include <cstdlib>
#include <future>
#include <pqrs/osx/system_preferences_monitor.hpp>
#include <stdexcept>
#include <vector>

namespace {
// Keep tests independent of actual preferences and the logged-in user.
std::atomic<bool> native_scroll{true};
std::atomic<int> native_queries{0};
class dispatcher_client final : public pqrs::dispatcher::dispatcher_client {
public:
  explicit dispatcher_client(std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher)
      : pqrs::dispatcher::dispatcher_client(dispatcher) {}
  ~dispatcher_client() override { detach_from_dispatcher(); }
};

class test_context final {
public:
  test_context() {
    native_scroll = true;
    native_queries = 0;
  }
  ~test_context() {
    client_.reset();
    dispatcher->terminate();
  }

  template <typename Function>
  void run(Function function, pqrs::dispatcher::time_point when = pqrs::dispatcher::dispatcher::when_immediately()) {
    auto task = std::make_shared<std::packaged_task<void()>>(std::move(function));
    auto done = task->get_future();
    if (!client_->enqueue_to_dispatcher([task] {
          (*task)();
        },
                                        when)) {
      throw std::runtime_error("test dispatcher rejected work");
    }
    if (done.wait_for(std::chrono::seconds(5)) != std::future_status::ready) {
      std::abort();
    }
    done.get();
  }

  void advance(pqrs::dispatcher::time_point when) {
    time_source->set_now(when);
    run([] {},
        when);
  }

  const std::shared_ptr<pqrs::dispatcher::pseudo_time_source> time_source{std::make_shared<pqrs::dispatcher::pseudo_time_source>()};
  const std::shared_ptr<pqrs::dispatcher::dispatcher> dispatcher{std::make_shared<pqrs::dispatcher::dispatcher>(time_source)};

private:
  std::unique_ptr<dispatcher_client> client_{std::make_unique<dispatcher_client>(dispatcher)};
};

template <typename T>
concept has_async_start = requires(T& object) { object.async_start(std::chrono::seconds(1)); };
static_assert(!has_async_start<pqrs::osx::system_preferences_monitor>);
} // namespace

extern "C" io_registry_entry_t IORegistryEntryFromPath(mach_port_t, const io_string_t) {
  return IO_OBJECT_NULL;
}

extern "C" CFPropertyListRef CFPreferencesCopyAppValue(CFStringRef, CFStringRef) {
  ++native_queries;
  return CFRetain(native_scroll ? kCFBooleanTrue : kCFBooleanFalse);
}

int main() {
  using namespace boost::ut;
  using namespace std::chrono_literals;
  using monitor = pqrs::osx::system_preferences_monitor;
  using make_error = monitor::make_error;
  using pqrs::dispatcher::time_point;

  "make validates intervals and releases handlers on failure"_test = [] {
    test_context context;
    for (auto interval : {0ms,
                          -1ms,
                          std::chrono::milliseconds::min()}) {
      auto capture = std::make_shared<int>(42);
      std::weak_ptr<int> weak = capture;
      auto result = monitor::make({
          .dispatcher = context.dispatcher,
          .check_interval = interval,
          .handlers = {.system_preferences_changed = [capture](auto) {}},
      });
      capture.reset();
      expect(!result.has_value()) << fatal;
      expect(result.error() == make_error::invalid_check_interval);
      expect(weak.expired());
    }
    expect(native_queries == 0);
  };

  "make rejects an expired or terminated dispatcher"_test = [] {
    auto source = std::make_shared<pqrs::dispatcher::pseudo_time_source>();
    auto dispatcher = std::make_shared<pqrs::dispatcher::dispatcher>(source);
    dispatcher->terminate();
    for (bool expired : {false,
                         true}) {
      if (expired) {
        dispatcher.reset();
      }
      auto capture = std::make_shared<int>(42);
      std::weak_ptr<int> weak = capture;
      auto result = monitor::make({
          .dispatcher = dispatcher,
          .handlers = {.system_preferences_changed = [capture](auto) {}},
      });
      capture.reset();
      expect(!result.has_value()) << fatal;
      expect(result.error() == make_error::dispatcher_unavailable);
      expect(weak.expired());
    }
  };

  "automatic polls and manual refresh continue after handler exceptions"_test = [] {
    test_context context;
    std::vector<bool> states;
    auto result = monitor::make({
        .dispatcher = context.dispatcher,
        .check_interval = 1s,
        .handlers = {
            .system_preferences_changed = [&](auto properties) {
              expect(context.dispatcher->dispatcher_thread());
              states.push_back(properties.get_scroll_direction_is_natural());
              if (states.size() == 1) {
                throw std::runtime_error("test handler error");
              }
              if (states.size() == 2) {
                throw 42;
              }
            },
        },
    });
    expect(result.has_value()) << fatal;
    auto instance = std::move(*result);
    context.run([] {});
    expect(states == std::vector<bool>{true});
    expect(native_queries == 1);
    context.advance(time_point(500ms));
    expect(native_queries == 1);

    native_scroll = false;
    context.advance(time_point(1s + 1ms));
    expect(states == std::vector<bool>{true,
                                       false});
    context.advance(time_point(2s + 1ms));
    expect(states.size() == 2);
    expect(native_queries == 3);

    // Force unchanged preferences to be delivered without changing the interval.
    instance->async_trigger_system_preferences_changed();
    context.run([] {});
    expect(states == std::vector<bool>{true,
                                       false,
                                       false});
    context.advance(time_point(3s + 1ms));
    expect(states.size() == 3);
    expect(native_queries == 5);

    // A forced refresh also updates the cache used by later periodic polls.
    native_scroll = true;
    instance->async_trigger_system_preferences_changed();
    context.run([] {});
    expect(states == std::vector<bool>{true,
                                       false,
                                       false,
                                       true});
    context.advance(time_point(4s + 1ms));
    expect(states.size() == 4);
    expect(native_queries == 7);
    instance.reset();
    context.advance(time_point(1h));
    expect(native_queries == 7);
  };

  "the initial poll precedes a refresh requested immediately after make"_test = [] {
    test_context context;
    int calls = 0;
    std::unique_ptr<monitor> instance;
    context.run([&] {
      auto result = monitor::make({
          .dispatcher = context.dispatcher,
          .check_interval = 1s,
          .handlers = {.system_preferences_changed = [&](auto) {
            ++calls;
          }},
      });
      expect(result.has_value()) << fatal;
      instance = std::move(*result);
      instance->async_trigger_system_preferences_changed();
    });
    context.run([] {});
    expect(calls == 2);
    expect(native_queries == 2);
    context.advance(time_point(1s + 1ms));
    expect(calls == 2);
    expect(native_queries == 3);
  };

  "destruction waits for a running handler and releases captures"_test = [] {
    test_context context;
    std::promise<void> entered, release, destroying;
    auto entered_result = entered.get_future();
    auto released = release.get_future().share();
    auto capture = std::make_shared<int>(42);
    std::weak_ptr<int> weak = capture;
    auto result = monitor::make({
        .dispatcher = context.dispatcher,
        .check_interval = 1ms,
        .handlers = {
            .system_preferences_changed = [&, capture](auto) {
              entered.set_value();
              released.wait();
            },
        },
    });
    expect(result.has_value()) << fatal;
    auto instance = std::move(*result);
    capture.reset();
    const auto started = entered_result.wait_for(5s);
    auto destruction = std::async(std::launch::async, [&] {
      destroying.set_value();
      instance.reset();
    });
    destroying.get_future().wait();
    const auto before_release = destruction.wait_for(100ms);
    release.set_value();
    expect(started == std::future_status::ready);
    expect(before_release == std::future_status::timeout);
    expect(destruction.wait_for(5s) == std::future_status::ready) << fatal;
    destruction.get();
    expect(weak.expired());
    context.advance(time_point(1h));
    expect(native_queries == 1);
  };

  "immediate destruction cancels the first poll and queued refreshes"_test = [] {
    test_context context;
    context.run([&] {
      auto capture = std::make_shared<int>(42);
      std::weak_ptr<int> weak = capture;
      auto result = monitor::make({
          .dispatcher = context.dispatcher,
          .handlers = {.system_preferences_changed = [capture](auto) {
            expect(false);
          }},
      });
      expect(result.has_value()) << fatal;
      auto instance = std::move(*result);
      capture.reset();
      instance->async_trigger_system_preferences_changed();
      instance.reset();
      expect(weak.expired());
    });
    context.advance(time_point(1h));
    expect(native_queries == 0);
  };

  "a handler can enqueue destruction after returning"_test = [] {
    test_context context;
    std::unique_ptr<monitor> instance;
    std::promise<void> destroyed;
    context.run([&] {
      auto result = monitor::make({
          .dispatcher = context.dispatcher,
          .handlers = {
              .system_preferences_changed = [&](auto) {
                expect(instance->enqueue_to_dispatcher([&] {
                  instance.reset();
                  destroyed.set_value();
                }));
              },
          },
      });
      expect(result.has_value()) << fatal;
      instance = std::move(*result);
    });
    expect(destroyed.get_future().wait_for(5s) == std::future_status::ready) << fatal;
    context.advance(time_point(1h));
    expect(!instance);
    expect(native_queries == 1);
  };

  "very large intervals saturate the polling deadline"_test = [] {
    test_context context;
    context.time_source->set_now(time_point::max() - 1ms);
    auto result = monitor::make({
        .dispatcher = context.dispatcher,
        .check_interval = std::chrono::milliseconds::max(),
    });
    expect(result.has_value()) << fatal;
    auto instance = std::move(*result);
    context.advance(time_point::max() - 1ms);
    expect(native_queries == 1);
    context.advance(time_point::max());
    expect(native_queries == 2);
    context.advance(time_point::max());
    expect(native_queries == 2);
  };
}
