#include <csignal>
#include <iostream>
#include <pqrs/osx/autorelease_pool.hpp>
#include <pqrs/osx/system_preferences_monitor.hpp>
#include <pthread.h>
#include <system_error>

namespace {
class async_trigger_system_preferences_changed_example final : public pqrs::dispatcher::dispatcher_client {
private:
  // Keep the guard first so member initialization failures also detach.
  pqrs::dispatcher::dispatcher_client_constructor_exception_guard dispatcher_client_constructor_exception_guard_{*this};

public:
  // The monitor must outlive this helper.
  async_trigger_system_preferences_changed_example(std::weak_ptr<pqrs::dispatcher::dispatcher> weak_dispatcher,
                                                   pqrs::osx::system_preferences_monitor& monitor)
      : dispatcher_client(weak_dispatcher),
        monitor_(monitor),
        timer_(*this) {
    dispatcher_client_constructor_exception_guard_.initialize([&] {
      timer_.start(
          [this] {
            monitor_.async_trigger_system_preferences_changed();
          },
          std::chrono::milliseconds(3000));
    });
  }

  ~async_trigger_system_preferences_changed_example() override {
    detach_from_dispatcher();
  }

private:
  pqrs::osx::system_preferences_monitor& monitor_;
  pqrs::dispatcher::extra::timer timer_;
};
} // namespace

int main() {
  sigset_t signals;
  sigemptyset(&signals);
  sigaddset(&signals,
            SIGINT);

  // The dispatcher thread inherits this mask, so main can receive SIGINT with sigwait.
  if (auto error = pthread_sigmask(SIG_BLOCK,
                                   &signals,
                                   nullptr);
      error != 0) {
    std::cerr << "pthread_sigmask: " << std::generic_category().message(error) << '\n';
    return 1;
  }

  auto time_source = std::make_shared<pqrs::dispatcher::hardware_time_source>();
  auto dispatcher = std::make_shared<pqrs::dispatcher::dispatcher>(
      time_source,
      pqrs::osx::autorelease_pool::execute_with_autorelease_pool);

  auto result = pqrs::osx::system_preferences_monitor::make({
      .dispatcher = dispatcher,
      .check_interval = std::chrono::milliseconds(1000),
      .handlers = {
          .system_preferences_changed = [](const auto& properties) {
            std::cout << "system_preferences_changed:" << std::endl;
            std::cout << "  use_fkeys_as_standard_function_keys: "
                      << properties.get_use_fkeys_as_standard_function_keys() << std::endl;
            std::cout << "  scroll_direction_is_natural: "
                      << properties.get_scroll_direction_is_natural() << std::endl;
          },
      },
  });
  if (!result) {
    std::cerr << "monitor::make failed: "
              << pqrs::osx::system_preferences_monitor::make_error_message(result.error()) << std::endl;
    return 1;
  }
  auto monitor = std::move(*result);

  // #define ENABLE_ASYNC_TRIGGER_SYSTEM_PREFERENCES_CHANGED_EXAMPLE 1

#ifdef ENABLE_ASYNC_TRIGGER_SYSTEM_PREFERENCES_CHANGED_EXAMPLE
  auto example = std::make_unique<async_trigger_system_preferences_changed_example>(dispatcher,
                                                                                    *monitor);
#endif

  // ============================================================

  int received_signal = 0;
  const auto wait_error = sigwait(&signals,
                                  &received_signal);

  // ============================================================

#ifdef ENABLE_ASYNC_TRIGGER_SYSTEM_PREFERENCES_CHANGED_EXAMPLE
  example = nullptr;
#endif

  monitor = nullptr;

  dispatcher->terminate();
  dispatcher = nullptr;

  if (wait_error != 0) {
    std::cerr << "sigwait: " << std::generic_category().message(wait_error) << '\n';
    return 1;
  }

  std::cout << "finished" << std::endl;

  return 0;
}
