# Build Instructions

Configure the project with CMake and select the logging verbosity using
`LOG_LEVEL`. The level includes all more severe levels:

- `ERROR`: errors only
- `INFO`: errors and informational messages
- `DEBUG`: errors, informational messages, and debug messages

For example:

```sh
cmake -S . -B build -DLOG_LEVEL=INFO
cmake --build build
```

Replace `INFO` with `ERROR` or `DEBUG` as needed. If `LOG_LEVEL` is omitted,
it defaults to `DEBUG`.