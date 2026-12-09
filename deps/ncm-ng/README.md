# ncm-ng

Run the offline test suite with Node.js 22.13 or newer:

```sh
npm install
npm test
npm run test:coverage
```

Tests use `node:test` and `node:assert/strict`, with no additional test dependencies.
No build is needed. Temporary fixtures and CLI output live outside the checkout
and are removed after each test. The tests never contact npm, DNS servers, Git
servers, Slack, or the private API, and do not execute fixture install scripts.

To run one area or one case:

```sh
node --test test/workers.test.js
node --test --test-name-pattern='license' test/scorer.test.js
```

The suite covers:

- Agent initialization, queueing, batching, retries, child results and identifiers.
- Worker validation, cloning, input forwarding, errors, cancellation and timeouts.
- Flow registration, schema compatibility, sequential and parallel execution.
- Memory and priority queues, runner lifecycle, capacity and failure handling.
- All scoring functions, severity thresholds, SPDX normalization and policies.
- Package metadata, README detection, disk usage, lifecycle scripts, licenses,
  deprecation, module discovery, integrity verification and certification cache.
- Command execution, output limits, timeouts, errors and environment handling.
- HTTP retries and parsing, DNS fallback and cancellation, and legacy adapters.
- ESLint rule visitors, with ESTree/context fixtures rather than an ESLint engine.
- Real certification and strict-mode CLI processes, including scoped dependencies,
  rule selection, whitelist ranges, successful policies and policy violations.

Network/service modules use explicit dependency doubles. Their tests verify local
logic, not compatibility with live services or undeclared dependencies.
Coverage reports describe loaded modules, including those tested with doubles;
unloaded files are not included in Node's coverage total.

Known limits in the existing application:

- The AST certification worker is a no-op. Its rule visitors and scorers are tested
  separately, but the CLI currently produces no AST findings.
- The legacy queued service cannot load as shipped: its invoker registry imports a
  missing `batch` module, and the process invoker imports a missing `lib/util`.
  The queued runner and invoker logic are tested with those boundaries replaced.
- Other legacy service paths reference absent environment/logger helpers,
  `client-request`, `body-parser`, or `async`. The configuration `init()` path
  references an undefined `root`; certification uses `initStatic()` instead.
- Old standalone dependency-harvesting scripts, the legacy strict wrapper,
  interactive `--config` editor launch, and live service integrations are not
  exercised by this suite.

For a manual certification check of a local package:

```sh
node -e '
try {
  require("./parallel/ncm-agent").certify(process.argv[1], false)
    .then(scores => console.log(JSON.stringify(scores, null, 2)))
    .catch(err => { console.error(err.stack); process.exitCode = 1 });
} catch (err) {
  console.error(err.stack);
  process.exitCode = 1;
}
' /absolute/path/to/package
```

To enforce the root `config.json` policy against an application's installed direct
dependencies, run `node parallel/agent.js /absolute/path/to/app`. A violation prints
its score and exits with status 1. The CLI currently hides uncaught exceptions, so
use the diagnostic command above if it exits silently.
