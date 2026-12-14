# Firmware changes

- For a bug fix, include a regression test that fails before the fix and passes afterward.
- For a feature, state observable acceptance criteria and add tests for normal operation, boundaries and relevant failures. Update the [invariants and bench checks](tests/README.md) when behavior changes.
- For hardware-only behavior, document the bench setup, expected result and observed result. Mark pending checks explicitly.

Run both checks before merging. The Firmware workflow runs them independently on pushes and pull requests and reports flash and static RAM in the build summary.

Run the host tests with a C++11 compiler and run the board build with Arduino CLI 1.6.0 and Python 3 in an isolated environment.

```sh
sh tests/run.sh
python3 -m pip install pyserial==3.5
arduino-cli core update-index
arduino-cli core install arduino:esp32@2.0.18-arduino.5
bash tests/build-nano.sh
```

Neither check uploads firmware or confirms CAN delivery. Record the board package and sketch settings when comparing memory usage with Arduino IDE.
