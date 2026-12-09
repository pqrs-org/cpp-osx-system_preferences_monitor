#include <atomic>
#include <boost/ut.hpp>
#include <pqrs/osx/system_preferences_monitor.hpp>
#include <pqrs/thread_wait.hpp>
#include <stdexcept>

int main() {
  using namespace boost::ut;
  using namespace boost::ut::literals;

  "monitor"_test = [] {
    auto time_source = std::make_shared<pqrs::dispatcher::hardware_time_source>();
    auto dispatcher = std::make_shared<pqrs::dispatcher::dispatcher>(time_source);

    auto monitor = std::make_shared<pqrs::osx::system_preferences_monitor>(dispatcher);

    monitor = nullptr;

    dispatcher->terminate();
    dispatcher = nullptr;
  };

  "async_trigger_system_preferences_changed"_test = [] {
    auto time_source = std::make_shared<pqrs::dispatcher::hardware_time_source>();
    auto dispatcher = std::make_shared<pqrs::dispatcher::dispatcher>(time_source);

    auto monitor = std::make_shared<pqrs::osx::system_preferences_monitor>(dispatcher);

    std::atomic<int> disconnected_calls{0};
    auto disconnected = monitor->connect({
        .system_preferences_changed = [&](const auto&) {
          ++disconnected_calls;
        },
    });
    disconnected.reset();

    std::atomic<int> throwing_calls{0};
    auto throwing = monitor->connect({
        .system_preferences_changed = [&](const auto&) {
          ++throwing_calls;
          throw std::runtime_error("test handler error");
        },
    });
    auto notified = pqrs::make_thread_wait();
    std::atomic<int> calls{0};
    std::atomic<bool> dispatcher_thread = false;
    std::atomic<bool> has_properties = false;

    auto connection = monitor->connect({
        .system_preferences_changed = [&](const auto& properties_ptr) {
          has_properties = pqrs::unwrap_not_null(properties_ptr) != nullptr;
          dispatcher_thread = dispatcher->dispatcher_thread();
          if (++calls == 2) {
            notified->notify();
          }
        },
    });

    monitor->async_trigger_system_preferences_changed();
    monitor->async_trigger_system_preferences_changed();

    expect(notified->wait_notice_for(std::chrono::seconds(5)));
    expect(calls.load() == 2);
    expect(throwing_calls.load() == 2);
    expect(disconnected_calls.load() == 0);
    expect(dispatcher_thread.load());
    expect(has_properties.load());

    connection.reset();
    throwing.reset();
    monitor = nullptr;

    dispatcher->terminate();
    dispatcher = nullptr;
  };

  return 0;
}
