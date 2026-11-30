'use strict';

const {
  ArrayPrototypeMap,
  FunctionPrototypeCall,
  JSONStringify,
  Symbol,
} = primordials;

const nsolidApi = internalBinding('nsolid_api');
const {
  nsolid_consts,
  nsolid_counts,
  nsolid_tracer_s,
  nsolid_span_id_s,
} = nsolidApi;

const { now: perfNow } = require('internal/perf/utils');

const {
  getApi,
  kStartSpan,
} = require('internal/otel/core');
const {
  generateSpan,
} = require('internal/nsolid_trace');

const {
  DNSException,
  codes: {
    ERR_INVALID_ARG_TYPE,
    ERR_INVALID_ARG_VALUE,
  },
} = require('internal/errors');

const {
  createResolverClass,
} = require('internal/dns/utils');

const {
  validateFunction,
  validateStringWithoutNullBytes,
} = require('internal/validators');

const {
  QueryReqWrap,
} = internalBinding('cares_wrap');

const {
  hasObserver,
  startPerf,
  stopPerf,
} = require('internal/perf/observe');
const { assignFunctionName } = require('internal/util');

const {
  kDnsCount,
  kDnsResolve,
  kSpanDns,
  kSpanDnsAddress,
  kSpanDnsOpType,
  kSpanDnsHostname,
  kSpanEndError,
} = nsolid_consts;

const kPerfHooksDnsLookupResolveContext = Symbol('kPerfHooksDnsLookupResolveContext');

function onresolve(err, result, ttls) {
  const now = perfNow();
  err &&= new DNSException(err, this.bindingName, this.hostname);
  nsolidApi.pushDnsBucket(now - this[nsolid_tracer_s], this.hostname || '',
                          err ? err.code : '');
  if (ttls && this.ttl)
    result = ArrayPrototypeMap(
      result, (address, index) => ({ address, ttl: ttls[index] }));

  const span = this[nsolid_span_id_s];
  if (err) {
    if (span && generateSpan(kSpanDns)) {
      span._setEndReason(kSpanEndError);
      span.end(now);
    }

    this.callback(err);
  } else {
    if (span && generateSpan(kSpanDns)) {
      span._setBuiltinAttribute(kSpanDnsAddress, JSONStringify(result));
      span.end(now);
    }

    this.callback(null, result);
    if (this[kPerfHooksDnsLookupResolveContext] && hasObserver('dns')) {
      stopPerf(this, kPerfHooksDnsLookupResolveContext, { detail: { result } });
    }
  }
}

function resolver(bindingName) {
  function query(name, /* options, */ callback) {
    let options;
    if (arguments.length > 2) {
      options = callback;
      callback = arguments[2];
    }

    validateStringWithoutNullBytes(name, 'name');
    validateFunction(callback, 'callback');

    nsolid_counts[kDnsCount]++;

    const req = new QueryReqWrap();
    req.bindingName = bindingName;
    req.callback = callback;
    req.hostname = name;
    req.oncomplete = onresolve;
    req.ttl = !!(options?.ttl);

    const now = perfNow();
    req[nsolid_tracer_s] = now;

    if (generateSpan(kSpanDns)) {
      const api = getApi();
      const tracer = api.trace.getTracer('dns');
      const span = tracer[kStartSpan]('DNS resolve',
                                      { kind: api.SpanKind.CLIENT,
                                        startTime: now,
                                        type: kSpanDns,
                                        builtinAttributes: [
                                          kSpanDnsOpType, kDnsResolve,
                                          kSpanDnsHostname, name,
                                        ] });
      req[nsolid_span_id_s] = span;
    }

    const err = this._handle[bindingName](req, name);
    if (err) {
      const span = req[nsolid_span_id_s];
      if (span && generateSpan(kSpanDns)) {
        span._setEndReason(kSpanEndError);
        span.end();
      }

      throw new DNSException(err, bindingName, name);
    }

    if (hasObserver('dns')) {
      startPerf(req, kPerfHooksDnsLookupResolveContext, {
        type: 'dns',
        name: bindingName,
        detail: {
          host: name,
          ttl: req.ttl,
        },
      });
    }
    return req;
  }
  return assignFunctionName(bindingName, query);
}

// This is the callback-based resolver. There is another similar
// resolver in dns/promises.js with resolve methods that are based
// on promises instead.
const { Resolver, resolveMap } = createResolverClass(resolver);
Resolver.prototype.resolve = resolve;

function resolve(hostname, rrtype, callback) {
  let resolver;
  if (typeof rrtype === 'string') {
    resolver = resolveMap[rrtype];
  } else if (typeof rrtype === 'function') {
    resolver = resolveMap.A;
    callback = rrtype;
  } else {
    throw new ERR_INVALID_ARG_TYPE('rrtype', 'string', rrtype);
  }

  if (typeof resolver === 'function') {
    return FunctionPrototypeCall(resolver, this, hostname, callback);
  }
  throw new ERR_INVALID_ARG_VALUE('rrtype', rrtype);
}

module.exports = {
  Resolver,
};
