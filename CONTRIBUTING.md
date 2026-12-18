# Contributing

Build both collectors with `make all test`. For changes to kernel probes, run `make vm` with matching kernel and module files as described in the README. Include the kernel version, an observable failure or hypothesis, and a regression test. Keep generated binaries and personal machine data out of commits.

When changing a metric, document its unit, event boundaries, aggregation rule and missing-value behavior. Keep payloads, identifiers and credentials out of reports.

## Development provenance

OpenAI Codex generated the initial implementation and tests, ran the local benchmarks and reviewed the results under the project owner's scope and privacy requirements. The [validation record](docs/validation.md) distinguishes measurements from open questions.
