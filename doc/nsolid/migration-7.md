# N|Solid 7.0 release notes and migration guide

Status: unreleased. These changes apply to the N|Solid 7.x runtime.

N|Solid 7 removes legacy agents and application-defined custom commands.
Use the gRPC agent for Console connectivity and standard OTLP for external
metrics and traces. Remote source code reads are disabled by default.

## Removed APIs and configuration

| Removed in 7.0                                                                 | Migration                                                                                                             |
| ------------------------------------------------------------------------------ | --------------------------------------------------------------------------------------------------------------------- |
| ZeroMQ agent and `nsolid.zmq`                                                  | Use `NSOLID_GRPC` or `NSOLID_SAAS` for Console connectivity, profiling and snapshots.                                 |
| StatsD agent and `nsolid.statsd`                                               | Use `NSOLID_OTLP=otlp` with a standard OTLP endpoint.                                                                 |
| `nsolid.on(commandName, handler)` and custom request `return`/`throw` handlers | Remove registrations and callers. Expose any required application operation through an application-managed interface. |
| C++ `CustomCommand` API                                                        | Remove addon calls and rebuild affected addons for 7.x. The generic `RunCommand` callback API remains available.      |
| `datadog`, `dynatrace` and `newrelic` exporter types                           | Use `otlp` with a collector or the vendor's standard OTLP endpoint.                                                   |

Built-in Console commands, including metrics, profiling, heap snapshots,
configuration updates and gated source reads, remain available through gRPC.
They do not require the removed custom-command APIs.

Remove legacy ZeroMQ environment variables: `NSOLID_COMMAND`,
`NSOLID_COMMAND_REMOTE`, `NSOLID_DATA`, `NSOLID_DATA_REMOTE`, `NSOLID_BULK`,
`NSOLID_BULK_REMOTE`, `NSOLID_PUBKEY`, `NSOLID_STORAGE_PUBKEY` and
`NSOLID_DISABLE_IPV6`. Remove the `command`, `data`, `bulk`, `pubkey` and
`disableIpv6` options from API and package configuration.

Remove `NSOLID_STATSD`, `NSOLID_STATSD_BUCKET` and `NSOLID_STATSD_TAGS`, and
the `statsd`, `statsdBucket` and `statsdTags` API/package settings. Legacy
ZeroMQ and StatsD settings are ignored with migration warnings; StatsD fields
in remote reconfiguration requests are ignored.

Removed vendor exporter selections and their endpoint configuration are also
ignored with a migration warning. Replace their `zone`, `key`, `site`, `token`
and vendor-specific `url` settings with standard OTLP configuration. Calling
the removed custom-command APIs requires application or addon changes;
there is no compatibility handler for those calls.

If both `NSOLID_COMMAND` and `NSOLID_SAAS` were set, the SaaS token now takes
effect. Remove stale `NSOLID_SAAS` tokens when using an on-premises
`NSOLID_GRPC` endpoint: the runtime sends a configured SaaS token to that
endpoint and requires TLS, except with testing tokens.

## Standard OTLP export

Datadog, Dynatrace and New Relic users should send metrics and traces to an
OTLP collector or a standard OTLP endpoint supported by their vendor.
Configure the vendor's required authentication headers through
`OTEL_EXPORTER_OTLP_HEADERS` or in the collector. Check dashboards and alerts
against the generic OTLP metric names, types and resource attributes when
migrating from vendor-specific formats.

N|Solid exports cumulative counters. For Dynatrace and other endpoints that
accept only delta counters, route metrics through an OpenTelemetry Collector
with the [`cumulativetodelta` processor][cumulative-to-delta]. Setting
`OTEL_EXPORTER_OTLP_METRICS_TEMPORALITY_PREFERENCE=DELTA` does not change the
temporality of N|Solid's exported counters. See [Dynatrace's metrics ingestion
requirements][dynatrace-metrics].

For an OTLP/HTTP collector on localhost, leave `NSOLID_OTLP_CONFIG` unset:

```bash
NSOLID_OTLP=otlp \
OTEL_EXPORTER_OTLP_ENDPOINT=http://127.0.0.1:4318 \
OTEL_EXPORTER_OTLP_PROTOCOL=http/protobuf \
nsolid app.js
```

For OTLP/gRPC, use `OTEL_EXPORTER_OTLP_PROTOCOL=grpc` and the collector's
gRPC endpoint, typically `http://127.0.0.1:4317` for a local collector.
Alternatively, set `NSOLID_OTLP_CONFIG` to a JSON object with `url` and
`protocol` (`http` or `grpc`, default `http`). API and package configuration
use `otlp: 'otlp'` and `otlpConfig` with the same fields. Omit the endpoint
config to choose the endpoint and protocol through `OTEL_EXPORTER_OTLP_*`.

## Source code access requires an explicit opt-in

`sourceCodeEnabled` defaults to `false`. Remote `source_code` requests are
rejected while it is disabled, so existing Console source views become
unavailable after upgrading until an administrator enables them.

Have a Console administrator enable source reads through Console configuration
for the processes that need them. The runtime also supports explicit local
opt-ins through `NSOLID_SOURCE_CODE_ENABLED=1`, the package.json
`nsolid.sourceCodeEnabled` field, or `nsolid.start({ sourceCodeEnabled: true })`.
Setting `sourceCodeEnabled` to `false` disables subsequent remote source reads.

## N|Solid 6.x compatibility

N|Solid 6.x retains these legacy APIs and agents, with security and bug fixes
but no new features, while Console 6 compatibility is maintained. Applications
that still depend on removed APIs must migrate before upgrading to 7.x.

[cumulative-to-delta]: https://github.com/open-telemetry/opentelemetry-collector-contrib/blob/main/processor/cumulativetodeltaprocessor/README.md
[dynatrace-metrics]: https://docs.dynatrace.com/docs/ingest-from/opentelemetry/otlp-api/ingest-otlp-metrics/about-metrics-ingest
