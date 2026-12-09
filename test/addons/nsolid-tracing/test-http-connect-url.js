'use strict';

const common = require('../../common');
const { checkTracesOnExit } = require('../../common/nsolid-traces');
const { setupNSolid } = require('./utils');
const assert = require('assert');
const http = require('http');
const binding = require(`./build/${common.buildType}/binding`);

setupNSolid({ lookup: false }, common.mustSucceed(() => {
  const server = http.createServer(common.mustNotCall());
  server.on('connect', common.mustCall((req, socket) => {
    assert.strictEqual(req.url, 'example.com:80');
    socket.end('HTTP/1.1 200 Connection established\r\n\r\n');
  }));
  server.listen(0, '127.0.0.1', common.mustCall(() => {
    const port = server.address().port;
    const url = `http://127.0.0.1:${port}/example.com:80`;
    checkTracesOnExit(binding, [{
      attributes: {
        'http.method': 'CONNECT',
        'http.status_code': 200,
        'http.status_text': 'Connection established',
        'http.url': url,
        'network.protocol.version': '1.1',
      },
      end_reason: binding.kSpanEndOk,
      name: 'HTTP CONNECT',
      parentId: '0000000000000000',
      thread_id: 0,
      kind: binding.kClient,
      type: binding.kSpanHttpClient,
      children: [{
        attributes: {
          'http.method': 'CONNECT',
          'http.url': `http://127.0.0.1:${port}example.com:80`,
          'network.protocol.version': '1.1',
        },
        end_reason: binding.kSpanEndOk,
        name: 'HTTP CONNECT',
        thread_id: 0,
        kind: binding.kServer,
        type: binding.kSpanHttpServer,
      }],
    }]);

    const req = http.request(url, { method: 'CONNECT' });
    req.on('connect', common.mustCall((res, socket) => {
      assert.strictEqual(res.statusCode, 200);
      socket.resume();
      socket.on('end', common.mustCall(() => server.close()));
    }));
    req.end();
  }));
}));
