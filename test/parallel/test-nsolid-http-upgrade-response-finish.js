'use strict';
const common = require('../common');
const assert = require('node:assert/strict');
const nsolid = require('nsolid');
const dc = require('node:diagnostics_channel');
const http = require('node:http');
const net = require('node:net');

let observed;
dc.channel('http.server.response.finish').subscribe(({ response, socket }) => {
  observed = { finished: response.finished, writableFinished: response.writableFinished,
               queued: socket.writableLength };
});
const server = http.createServer((req, res) => res.end('ok'));
server.on('upgrade', common.mustCall((req, socket) => {
  socket.cork();
  socket.write('HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\nUpgrade: test\r\n\r\n');
  setImmediate(() => {
    socket.uncork();
    socket.end();
  });
}));
server.listen(0, '127.0.0.1', () => {
  const client = net.connect(server.address().port, '127.0.0.1', () => {
    client.write('GET / HTTP/1.1\r\nHost: localhost\r\n\r\n' +
                 'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: Upgrade\r\nUpgrade: test\r\n\r\n');
  });
  let received = '';
  client.on('data', (chunk) => received += chunk);
  client.on('end', () => {
    server.close();
    const got200and101 = received.startsWith('HTTP/1.1 200 OK\r\n') &&
      received.includes('okHTTP/1.1 101 Switching Protocols\r\n');
    assert.ok(got200and101);
    assert.strictEqual(observed.finished, true);
    assert.strictEqual(observed.writableFinished, false);
    assert.ok(observed.queued > 0);
    assert.strictEqual(nsolid.traceStats.httpServerCount, 1);
    assert.strictEqual(nsolid.traceStats.httpServerAbortCount, 0);
  });
});
