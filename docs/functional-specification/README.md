# SDR++ Brown functional specification

The complete self-contained guide and plain-text specification are maintained in the shared handoff:

- `/common-volume/sdrpp-functional-spec/final/documentation/index.html`
- `/common-volume/sdrpp-functional-spec/final/documentation/specification.txt`

Scope: 66 user features organized by user scenarios and UI/core sections. Permitted inputs are HL2, Airspy discovery, SDR++ server connection, and RTL-SDR. Brown Audio includes shared-microphone behavior, and transmitter functions are covered where the selected source supports them. Multi-receiver WebSDR remains excluded. CW is one user feature with display and headless outputs; full-band figures are arithmetic planning estimates, not measured benchmarks.

Static validation entry point: `docs/functional-specification/validate_specification.py`; run it with the arguments recorded in the validation report.

Documentation only: no application source changes, build, deployment, or end-to-end test execution is claimed.
