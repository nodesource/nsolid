// Flags: --expose-internals
'use strict';

const common = require('../common');
const assert = require('assert');
const { internalBinding } = require('internal/test/binding');
const { nsolidApi } = require('internal/async_hooks');
const { generateSpan } = require('internal/nsolid_trace');
const binding = internalBinding('nsolid_api');
const cares = internalBinding('cares_wrap');
const { UV_ENOENT } = internalBinding('uv');
const { kSpanDns } = binding.nsolid_consts;
const spanSymbol = binding.nsolid_span_id_s;
const dns = require('dns');

function checkSpan(span, error = true, type, value) {
  assert.strictEqual(span.ended, false);
  assert(span._isSampled());
  const method = error ? '_pushSpanDataUint64' : '_pushSpanDataString';
  const write = span[method];
  span[method] = common.mustCall(function(actual, data) {
    assert.strictEqual(generateSpan(kSpanDns), 0);
    assert.strictEqual(actual, error ? binding.nsolid_consts.kSpanEndReason : type);
    assert.strictEqual(data, error ? binding.nsolid_consts.kSpanEndError : value);
    return write.call(this, actual, data);
  });
  const push = span._pushSpanDataDouble;
  span._pushSpanDataDouble = common.mustCall(function(type, time) {
    assert.strictEqual(type, binding.nsolid_consts.kSpanEnd);
    assert.strictEqual(generateSpan(kSpanDns), 0);
    return push.call(this, type, time);
  });
}

// Control the JS flag view without removing a native span consumer.
const flags = nsolidApi.traceFlags;
nsolidApi.traceFlags = new Uint32Array(1);

for (const all of [false, true]) {
  for (const error of [false, true]) {
    nsolidApi.traceFlags[0] = kSpanDns;
    let req;
    cares.getaddrinfo = common.mustCall((request) => {
      req = request;
      return 0;
    });
    const addresses = ['127.0.0.1'];
    dns.lookup('example.test', { all }, common.mustCall((err, address, family) => {
      assert.strictEqual(req[spanSymbol].ended, true);
      if (error) {
        assert.strictEqual(err.code, 'ENOENT');
      } else {
        assert.strictEqual(err, null);
        if (all) {
          assert.deepStrictEqual(address, [{ address: '127.0.0.1', family: 4 }]);
        } else {
          assert.strictEqual(address, '127.0.0.1');
          assert.strictEqual(family, 4);
        }
      }
    }));
    checkSpan(req[spanSymbol], error, binding.nsolid_consts.kSpanDnsAddress,
              JSON.stringify(all ? [{ address: '127.0.0.1', family: 4 }] : '127.0.0.1'));
    nsolidApi.traceFlags[0] = 0;
    assert.strictEqual(generateSpan(kSpanDns), 0);
    req.oncomplete(error ? UV_ENOENT : 0, addresses);
  }
}

for (const error of [false, true]) {
  nsolidApi.traceFlags[0] = kSpanDns;
  let req;
  cares.getnameinfo = common.mustCall((request) => {
    req = request;
    return 0;
  });
  dns.lookupService('127.0.0.1', 80, common.mustCall((err, hostname, service) => {
    assert.strictEqual(req[spanSymbol].ended, true);
    if (error) {
      assert.strictEqual(err.code, 'ENOENT');
    } else {
      assert.strictEqual(err, null);
      assert.strictEqual(hostname, 'example.test');
      assert.strictEqual(service, 'http');
    }
  }));
  checkSpan(req[spanSymbol], error, binding.nsolid_consts.kSpanDnsHostname, 'example.test');
  nsolidApi.traceFlags[0] = 0;
  req.oncomplete(error ? UV_ENOENT : 0, 'example.test', 'http');
}

const resolver = new dns.Resolver();
for (const reverse of [false, true]) {
  for (const error of [false, true]) {
    nsolidApi.traceFlags[0] = kSpanDns;
    let req;
    const bindingName = reverse ? 'getHostByAddr' : 'queryA';
    resolver._handle[bindingName] = common.mustCall((request) => {
      req = request;
      return 0;
    });
    const result = reverse ? ['example.test'] : ['127.0.0.1'];
    const callback = common.mustCall((err, addresses) => {
      assert.strictEqual(req[spanSymbol].ended, true);
      if (error) {
        assert.strictEqual(err.code, 'ENOENT');
      } else {
        assert.strictEqual(err, null);
        assert.deepStrictEqual(addresses, reverse ? result :
          [{ address: '127.0.0.1', ttl: 42 }]);
      }
    });
    if (reverse) {
      resolver.reverse('127.0.0.1', callback);
    } else {
      resolver.resolve4('example.test', { ttl: true }, callback);
    }
    checkSpan(req[spanSymbol], error, binding.nsolid_consts.kSpanDnsAddress,
              JSON.stringify(reverse ? result : [{ address: '127.0.0.1', ttl: 42 }]));
    nsolidApi.traceFlags[0] = 0;
    req.oncomplete(error ? UV_ENOENT : 0, result, [42]);
  }
}

// Submission errors have separate completion paths.
nsolidApi.traceFlags[0] = kSpanDns;
let resolveReq;
resolver._handle.queryA = common.mustCall((req) => {
  resolveReq = req;
  checkSpan(req[spanSymbol]);
  nsolidApi.traceFlags[0] = 0;
  return UV_ENOENT;
});
assert.throws(() => resolver.resolve4('example.test', common.mustNotCall()),
              { code: 'ENOENT' });
assert.strictEqual(resolveReq[spanSymbol].ended, true);

let disabledReq;
resolver._handle.queryA = common.mustCall((req) => {
  disabledReq = req;
  assert.strictEqual(req[spanSymbol], undefined);
  return 0;
});
resolver.resolve4('example.test', common.mustSucceed((addresses) => {
  assert.deepStrictEqual(addresses, ['127.0.0.1']);
}));
disabledReq.oncomplete(0, ['127.0.0.1']);

nsolidApi.traceFlags[0] = kSpanDns;
let serviceReq;
cares.getnameinfo = common.mustCall((req) => {
  serviceReq = req;
  checkSpan(req[spanSymbol]);
  nsolidApi.traceFlags[0] = 0;
  return UV_ENOENT;
});
assert.throws(() => dns.lookupService('127.0.0.1', 80, common.mustNotCall()),
              { code: 'ENOENT' });
assert.strictEqual(serviceReq[spanSymbol].ended, true);

// Keep flags off until the deferred lookup submission error has completed.
nsolidApi.traceFlags[0] = kSpanDns;
let lookupReq;
cares.getaddrinfo = common.mustCall((req) => {
  lookupReq = req;
  return UV_ENOENT;
});
dns.lookup('example.test', common.mustCall((err) => {
  assert.strictEqual(err.code, 'ENOENT');
  assert.strictEqual(lookupReq[spanSymbol].ended, true);
  nsolidApi.traceFlags = flags;
}));
checkSpan(lookupReq[spanSymbol]);
nsolidApi.traceFlags[0] = 0;

cares.getaddrinfo = common.mustCall((req) => {
  assert.strictEqual(req[spanSymbol], undefined);
  process.nextTick(() => req.oncomplete(0, ['127.0.0.1']));
  return 0;
});
dns.lookup('example.test', common.mustSucceed((address, family) => {
  assert.strictEqual(address, '127.0.0.1');
  assert.strictEqual(family, 4);
}));
