#include <csignal>
#include <iostream>
#include <pqrs/osx/autorelease_pool.hpp>
#include <pqrs/osx/system_preferences_monitor.hpp>

namespace {
auto global_wait = pqrs::make_thread_wait();

class async_trigger_system_preferences_changed_example final : public pqrs::dispatcher::extra::dispatcher_client {
private:
  // Keep the guard first so member initialization failures also detach.
  pqrs::dispatcher::extra::dispatcher_client_constructor_exception_guard dispatcher_client_constructor_exception_guard_{*this};

public:
  async_trigger_system_preferences_changed_example(std::weak_ptr<pqrs::dispatcher::dispatcher> weak_dispatcher,
                                                   pqrs::not_null_shared_ptr_t<pqrs::osx::system_preferences_monitor> monitor)
      : dispatcher_client(weak_dispatcher),
        monitor_(monitor),
        timer_(*this) {
    dispatcher_client_constructor_exception_guard_.initialize([&] {
      timer_.start(
          [this] {
            monitor_->async_trigger_system_preferences_changed();
          },
          std::chrono::milliseconds(3000));
    });
  }

  ~async_trigger_system_preferences_changed_example() override {
    detach_from_dispatcher([this] {
      timer_.stop();
    });
  }

private:
  pqrs::not_null_shared_ptr_t<pqrs::osx::system_preferences_monitor> monitor_;
  pqrs::dispatcher::extra::timer timer_;
};
} // namespace

int main() {
  std::signal(SIGINT, [](int) {
    global_wait->notify();
  });

  auto time_source = std::make_shared<pqrs::dispatcher::hardware_time_source>();
  auto dispatcher = std::make_shared<pqrs::dispatcher::dispatcher>(
      time_source,
      pqrs::osx::autorelease_pool::execute_with_autorelease_pool);

  auto monitor = std::make_shared<pqrs::osx::system_preferences_monitor>(dispatcher);

  auto connection = monitor->connect({
      .system_preferences_changed = [](const auto& properties_ptr) {
        std::cout << "system_preferences_changed:" << std::endl;

        std::cout << "  use_fkeys_as_standard_function_keys: "
                  << properties_ptr->get_use_fkeys_as_standard_function_keys()
                  << std::endl;

        std::cout << "  scroll_direction_is_natural: "
                  << properties_ptr->get_scroll_direction_is_natural()
                  << std::endl;
      },
  });

  monitor->async_start(std::chrono::milliseconds(1000));

  // #define ENABLE_ASYNC_TRIGGER_SYSTEM_PREFERENCES_CHANGED_EXAMPLE 1

#ifdef ENABLE_ASYNC_TRIGGER_SYSTEM_PREFERENCES_CHANGED_EXAMPLE
  auto example = std::make_shared<async_trigger_system_preferences_changed_example>(dispatcher,
                                                                                    monitor);
#endif

  // ============================================================

  global_wait->wait_notice();

  // ============================================================

#ifdef ENABLE_ASYNC_TRIGGER_SYSTEM_PREFERENCES_CHANGED_EXAMPLE
  example = nullptr;
#endif

  connection.reset();
  monitor = nullptr;

  dispatcher->terminate();
  dispatcher = nullptr;

  std::cout << "finished" << std::endl;

  return 0;
}
