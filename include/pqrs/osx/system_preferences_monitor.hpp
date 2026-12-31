#pragma once

// pqrs::osx::system_preferences_monitor v3.0.0

// (C) Copyright Takayama Fumihiko 2019.
// Distributed under the Boost Software License, Version 1.0.
// (See https://www.boost.org/LICENSE_1_0.txt)

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <pqrs/dispatcher.hpp>
#include <pqrs/osx/system_preferences.hpp>
#include <utility>

namespace pqrs::osx {
class system_preferences_monitor final : public dispatcher::dispatcher_client {
private:
  // Keep the guard first so member initialization failures also detach.
  pqrs::dispatcher::dispatcher_client_constructor_exception_guard dispatcher_client_constructor_exception_guard_{*this};

public:
  enum class make_error {
    invalid_check_interval,
    dispatcher_unavailable,
  };

  [[nodiscard]] static const char* make_error_message(make_error error) noexcept {
    switch (error) {
      case make_error::invalid_check_interval:
        return "check_interval must be positive";
      case make_error::dispatcher_unavailable:
        return "dispatcher is unavailable";
    }
    return "unknown make error";
  }

  struct handlers final {
    std::function<void(system_preferences::properties)> system_preferences_changed;
  };

  struct make_parameters final {
    // Keep this dispatcher alive until monitor destruction finishes.
    std::weak_ptr<pqrs::dispatcher::dispatcher> dispatcher;
    std::chrono::milliseconds check_interval{std::chrono::seconds(1)};
    system_preferences_monitor::handlers handlers{};
  };

  // Install settings and handlers before automatically starting periodic polls.
  // The first poll reports the current preferences; later polls report changes.
  // Handlers run on the dispatcher and may run before make returns. Create and
  // assign on the dispatcher when a handler references the owning variable.
  // Omitted handlers are ignored. Defer destruction from a handler until it
  // returns, for example by enqueueing a dispatcher task. Handler exceptions
  // are logged to stderr and subsequent notifications continue.
  // Return an error for a nonpositive interval or an unavailable dispatcher.
  // Allocation failures may throw.
  [[nodiscard]] static std::expected<std::unique_ptr<system_preferences_monitor>, make_error> make(make_parameters parameters) {
    if (parameters.check_interval <= std::chrono::milliseconds::zero()) {
      return std::unexpected(make_error::invalid_check_interval);
    }
    auto dispatcher = parameters.dispatcher.lock();
    if (!dispatcher) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    auto result = std::unique_ptr<system_preferences_monitor>(new system_preferences_monitor(dispatcher,
                                                                                             parameters.check_interval,
                                                                                             std::move(parameters.handlers)));
    if (!result->attached() || !result->enqueue_to_dispatcher([state = result.get()] {
          state->poll();
        })) {
      return std::unexpected(make_error::dispatcher_unavailable);
    }
    return result;
  }

  system_preferences_monitor(const system_preferences_monitor&) = delete;

  // Discard queued work and wait for executing queries and handlers before
  // returning. Destroy the monitor before terminating its dispatcher.
  ~system_preferences_monitor() override {
    detach_from_dispatcher();
  }

  // Force a notification even when preferences have not changed, for example
  // after a user account switch. The automatic first poll is delivered first.
  void async_trigger_system_preferences_changed() {
    enqueue_to_dispatcher([this] {
      notify(make_current_properties());
    });
  }

private:
  system_preferences_monitor(std::weak_ptr<dispatcher::dispatcher> weak_dispatcher,
                             std::chrono::milliseconds check_interval,
                             handlers callbacks)
      : dispatcher_client(weak_dispatcher),
        callbacks_(std::move(callbacks)),
        check_interval_(check_interval) {
    dispatcher_client_constructor_exception_guard_.initialize();
  }

  void notify(system_preferences::properties properties) {
    last_properties_ = properties;
    if (const auto& callback = callbacks_.system_preferences_changed) {
      try {
        callback(std::move(properties));
      } catch (const std::exception& error) {
        std::fprintf(stderr,
                     "cpp-osx-system_preferences_monitor: system_preferences_changed handler threw: %s\n",
                     error.what());
      } catch (...) {
        std::fputs("cpp-osx-system_preferences_monitor: system_preferences_changed handler threw an unknown exception\n",
                   stderr);
      }
    }
  }

  [[nodiscard]] static system_preferences::properties make_current_properties() {
    system_preferences::properties properties;
    properties.update();
    return properties;
  }

  void poll() {
    auto properties = make_current_properties();

    // Keep periodic polls behind immediate work and saturate large deadlines.
    const auto now = std::max(when_now(),
                              dispatcher::dispatcher::when_immediately());
    const auto delay = std::min(check_interval_,
                                dispatcher::time_point::max() - now);
    if (delay > std::chrono::milliseconds::zero()) {
      enqueue_to_dispatcher([this] {
        poll();
      },
                            now + delay);
    }

    if (last_properties_ != properties) {
      notify(std::move(properties));
    }
  }

  const handlers callbacks_;
  const std::chrono::milliseconds check_interval_;
  std::optional<system_preferences::properties> last_properties_;
};
} // namespace pqrs::osx
