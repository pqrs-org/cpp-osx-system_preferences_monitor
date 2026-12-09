#include <atomic>
#include <boost/ut.hpp>
#include <pqrs/osx/system_preferences_monitor.hpp>
#include <pqrs/thread_wait.hpp>
#include <stdexcept>

int main() {
  using namespace boost::ut;
  using namespace boost::ut::literals;

  "monitor"_test = [] {
    using namespace std::chrono_literals;

    auto time_source = std::make_shared<pqrs::dispatcher::hardware_time_source>();
    auto dispatcher = std::make_shared<pqrs::dispatcher::dispatcher>(time_source);

    auto monitor = std::make_shared<pqrs::osx::system_preferences_monitor>(dispatcher);

    expect(throws<std::invalid_argument>([&] {
      monitor->async_start(0ms);
    }));
    expect(throws<std::invalid_argument>([&] {
      monitor->async_start(-1ms);
    }));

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
    bool original_fkey_value = false;
    auto throwing = monitor->connect({
        .system_preferences_changed = [&](pqrs::osx::system_preferences::properties properties) {
          ++throwing_calls;
          original_fkey_value = properties.get_use_fkeys_as_standard_function_keys();
          properties.set_use_fkeys_as_standard_function_keys(!original_fkey_value);
          throw std::runtime_error("test handler error");
        },
    });
    auto notified = pqrs::make_thread_wait();
    std::atomic<int> calls{0};
    std::atomic<bool> dispatcher_thread = false;
    std::atomic<bool> values_are_independent = true;

    auto connection = monitor->connect({
        .system_preferences_changed = [&](const auto& properties) {
          if (properties.get_use_fkeys_as_standard_function_keys() != original_fkey_value) {
            values_are_independent = false;
          }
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
    expect(values_are_independent.load());

    connection.reset();
    throwing.reset();
    monitor = nullptr;

    dispatcher->terminate();
    dispatcher = nullptr;
  };

  "first periodic poll notifies after a manual refresh"_test = [] {
    using namespace std::chrono_literals;

    auto time_source = std::make_shared<pqrs::dispatcher::hardware_time_source>();
    auto dispatcher = std::make_shared<pqrs::dispatcher::dispatcher>(time_source);

    {
      pqrs::osx::system_preferences_monitor monitor(dispatcher);
      auto refreshed = pqrs::make_thread_wait();
      auto refresh_connection = monitor.connect({
          .system_preferences_changed = [refreshed](const auto&) {
            refreshed->notify();
          },
      });
      monitor.async_trigger_system_preferences_changed();
      expect(refreshed->wait_notice_for(5s));
      refresh_connection.reset();

      auto initial_poll_notified = pqrs::make_thread_wait();
      auto poll_connection = monitor.connect({
          .system_preferences_changed = [initial_poll_notified](const auto&) {
            initial_poll_notified->notify();
          },
      });
      monitor.async_start(1h);
      expect(initial_poll_notified->wait_notice_for(5s));
    }

    dispatcher->terminate();
  };

  return 0;
}
