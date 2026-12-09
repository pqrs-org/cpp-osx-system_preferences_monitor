[![Build Status](https://github.com/pqrs-org/cpp-osx-system_preferences_monitor/workflows/CI/badge.svg)](https://github.com/pqrs-org/cpp-osx-system_preferences_monitor/actions)
[![License](https://img.shields.io/badge/license-Boost%20Software%20License-blue.svg)](https://github.com/pqrs-org/cpp-osx-system_preferences_monitor/blob/main/LICENSE.md)

# cpp-osx-system_preferences_monitor

Monitor system preferences values and notify the change.

## Requirements

cpp-osx-system_preferences_monitor depends the following classes.

- [pqrs::dispatcher](https://github.com/pqrs-org/cpp-dispatcher)
- [pqrs::gsl](https://github.com/pqrs-org/cpp-gsl)
- [pqrs::osx::system_preferences](https://github.com/pqrs-org/cpp-osx-system_preferences)
- [pqrs::signal_slot](https://github.com/pqrs-org/cpp-signal_slot)

## Install

Copy `include/pqrs` and `vendor/vendor/include` directories into your include directory.

## Refreshing vendored dependencies

Run the following command from the repository root.

```shell
make -C vendor update
```
