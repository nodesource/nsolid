'use strict';

const common = require('../common');
const assert = require('assert');
const { spawn } = require('child_process');
const http = require('http');
const path = require('path');

let traceRequests = 0;
const server = http.createServer((req, res) => {
  let size = 0;
  req.on('data', (chunk) => { size += chunk.length; });
  req.on('end', () => {
    if (req.url === '/v1/traces' && size > 0) traceRequests++;
    res.setHeader('content-type', 'application/x-protobuf');
    res.end();
  });
});

server.listen(0, '127.0.0.1', common.mustCall(() => {
  const env = {
    ...process.env,
    NSOLID_TRACING_MODULES_BLACKLIST: '',
    NSOLID_TRACING_ENABLED: '1',
    NSOLID_TRACE_SAMPLE_RATE: '1',
    NSOLID_OTLP: 'otlp',
    NSOLID_OTLP_CONFIG: JSON.stringify({
      url: `http://127.0.0.1:${server.address().port}`,
      protocol: 'http',
    }),
  };

  // Repeat the flood to exercise spans still being exported at process exit.
  let remaining = 10;
  function run() {
    const child = spawn(process.execPath,
                        [path.join(__dirname, 'test-http-pipeline-flood.js')],
                        { env, stdio: 'inherit' });
    child.on('error', common.mustNotCall());
    child.on('close', common.mustCall((code, signal) => {
      assert.strictEqual(signal, null);
      assert.strictEqual(code, 0);
      if (--remaining === 0) {
        server.close(common.mustCall(() => {
          assert(traceRequests > 0, 'expected nonempty OTLP trace requests');
        }));
      } else {
        run();
      }
    }));
  }
  run();
}));
