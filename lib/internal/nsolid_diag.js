'use strict';

const {
  ArrayPrototypePush,
  ArrayPrototypeSlice,
  ArrayPrototypeSplice,
  Number,
  SafeWeakMap,
  String,
  StringPrototypeToLowerCase,
} = primordials;

const nsolidApi = internalBinding('nsolid_api');
const {
  nsolid_counts,
  nsolid_net_prot_s,
  nsolid_span_id_s,
  nsolid_tracer_s,
  nsolid_consts,
  nsolid_route_s,
} = nsolidApi;

const { now } = require('internal/perf/utils');
const {
  getApi,
  kStartSpan,
} = require('internal/otel/core');

const {
  extractSpanContextFromHttpHeaders,
  generateSpan,
  nsolidTracer,
} = require('internal/nsolid_trace');

const { URL } = require('internal/url');

const dc = require('diagnostics_channel');

const {
  kHttpClientAbortCount,
  kHttpClientCount,
  kHttpServerAbortCount,
  kHttpServerCount,
  kSpanHttpClient,
  kSpanHttpMethod,
  kSpanHttpProtocolVersion,
  kSpanHttpReqUrl,
  kSpanHttpServer,
  kSpanHttpStatusCode,
} = nsolid_consts;

const {
  kHttpMethodMap,
  kHttpMethodOther,
  kHttpVersion11,
  kHttpVersion2,
  kHttpVersionOther,
  kHttpSchemeHttp,
  kHttpSchemeHttps,
} = require('internal/nsolid_http_consts');

const undiciFetch = dc.tracingChannel('undici:fetch');
const http2Client = dc.tracingChannel('http2.client');
const http2Server = dc.tracingChannel('http2.server');

// WeakMap to store HTTP version per socket (undici client connections)
const socketVersionMap = new SafeWeakMap();

// To lazy load the http2 constants
let http2Constants;

let tracingEnabled = false;

function disableTracing() {
  undiciFetch.start.unbindStore();
  http2Client.start.unbindStore();
  http2Server.start.unbindStore();
}

function extractHttp2Url(headers, http2Constants) {
  const { HTTP2_HEADER_SCHEME, HTTP2_HEADER_PATH } = http2Constants;
  const authority = require('internal/http2/util').getAuthority(headers);
  return `${headers[HTTP2_HEADER_SCHEME]}://${authority}${headers[HTTP2_HEADER_PATH]}`;
}

function enableTracing() {
  const { contextManager } = require('internal/otel/context');

  undiciFetch.start.bindStore(contextManager._getALS(), (data) => {
    const { req } = data;
    const api = getApi();
    const tracer = api.trace.getTracer('http');
    const span = tracer[kStartSpan](`HTTP ${req.method}`,
                                    { kind: api.SpanKind.CLIENT,
                                      type: kSpanHttpClient });
    span._pushSpanDataString(kSpanHttpMethod, req.method);
    span._pushSpanDataString(kSpanHttpReqUrl, req.url);
    const { spanId, traceId } = span.spanContext();
    if (span._isSampled()) {
      req.headers.append('traceparent', `00-${traceId}-${spanId}-01`);
    } else {
      req.headers.append('traceparent', `00-${traceId}-${spanId}-00`);
    }

    return api.trace.setSpan(api.context.active(), span);
  });

  http2Client.start.bindStore(contextManager._getALS(), (data) => {
    const api = getApi();
    const tracer = api.trace.getTracer('http2');
    http2Constants ||= require('internal/http2/core').constants;
    const util = require('internal/http2/util');
    let headers = data.headers;
    if (headers === undefined) {
      headers = { __proto__: null };
      for (let i = 0; i < data.rawHeaders.length; i += 2) {
        headers[StringPrototypeToLowerCase(data.rawHeaders[i])] =
          data.rawHeaders[i + 1];
      }
    }
    const method = headers[http2Constants.HTTP2_HEADER_METHOD];
    const url = extractHttp2Url(headers, http2Constants);
    const span = tracer[kStartSpan](`HTTP ${method}`,
                                    { kind: api.SpanKind.CLIENT,
                                      type: kSpanHttpClient });
    span._pushSpanDataString(kSpanHttpMethod, method);
    span._pushSpanDataString(kSpanHttpReqUrl, url);
    span._pushSpanDataString(kSpanHttpProtocolVersion, '2');
    const { spanId, traceId } = span.spanContext();
    if (span._isSampled()) {
      headers.traceparent = `00-${traceId}-${spanId}-01`;
    } else {
      headers.traceparent = `00-${traceId}-${spanId}-00`;
    }

    if (data.rawHeaders) {
      const rawHeaders = ArrayPrototypeSlice(data.rawHeaders);
      rawHeaders[util.kSensitiveHeaders] = data.rawHeaders[util.kSensitiveHeaders];
      for (let i = 0; i < rawHeaders.length; i += 2) {
        if (StringPrototypeToLowerCase(rawHeaders[i]) === 'traceparent') {
          ArrayPrototypeSplice(rawHeaders, i, 2);
          i -= 2;
        }
      }
      ArrayPrototypePush(rawHeaders, 'traceparent', headers.traceparent);
      data.rawHeaders = rawHeaders;
      data.rawHeadersUpdated = true;
    } else {
      data.headersUpdated = true;
    }
    return api.trace.setSpan(api.context.active(), span);
  });

  http2Server.start.bindStore(contextManager._getALS(), (data) => {
    const api = getApi();
    const tracer = api.trace.getTracer('http2');
    http2Constants ||= require('internal/http2/core').constants;
    const { headers } = data;
    const method = headers[http2Constants.HTTP2_HEADER_METHOD];
    const url = extractHttp2Url(headers, http2Constants);
    const ctxt = extractSpanContextFromHttpHeaders(api.ROOT_CONTEXT, headers);
    const span = tracer[kStartSpan](`HTTP ${method}`,
                                    { kind: api.SpanKind.SERVER,
                                      type: kSpanHttpServer },
                                    ctxt);
    span._pushSpanDataString(kSpanHttpMethod, method);
    span._pushSpanDataString(kSpanHttpProtocolVersion, '2');
    span._pushSpanDataString(kSpanHttpReqUrl, url);
    return api.trace.setSpan(api.context.active(), span);
  });
}

function updateTracing() {
  const next = nsolidApi.getConfig()?.tracingEnabled === true &&
    generateSpan(kSpanHttpClient);
  if (next && !tracingEnabled) {
    enableTracing();
    tracingEnabled = true;
  } else if (!next && tracingEnabled) {
    disableTracing();
    tracingEnabled = false;
  }
}

nsolidTracer.on('flagsUpdated', updateTracing);
updateTracing();

dc.subscribe('undici:client:connected', ({ connectParams, socket }) => {
  const api = getApi();
  const span = api.trace.getSpan(api.context.active());
  const version = connectParams.version === 'h1' ? '1.1' : '2';
  const versionConst =
    connectParams.version === 'h1' ? kHttpVersion11 : kHttpVersion2;
  // Store the canonical enum value on the socket for later retrieval in
  // sendHeaders and histogram attribution.
  socketVersionMap.set(socket, versionConst);
  if (span && span.type === kSpanHttpClient) {
    span._pushSpanDataString(kSpanHttpProtocolVersion, version);
    return api.context.active();
  }
});

dc.subscribe('undici:client:sendHeaders', ({ request, socket }) => {
  const versionConst = socketVersionMap.get(socket);
  request[nsolid_net_prot_s] = versionConst;
});

dc.subscribe('undici:request:create', ({ request }) => {
  request[nsolid_tracer_s] = now();
  const api = getApi();
  const span = api.trace.getSpan(api.context.active());
  if (span) {
    request[nsolid_span_id_s] = span;
  }
});

dc.subscribe('undici:request:headers', ({ request, response }) => {
  if (response.statusCode < 200 && response.statusCode !== 101) return;
  nsolid_counts[kHttpClientCount]++;
  let host = '';
  let port = 0;
  if (request.origin) {
    try {
      const url = new URL(request.origin);
      host = url.hostname;
      port = Number(url.port) || (url.protocol === 'https:' ? 443 : 80);
    } catch {
      // Ignore malformed origin
    }
  }
  const errorType = response.statusCode >= 400 ?
    String(response.statusCode) : '';
  if (errorType) {
    nsolidApi.pushClientBucket(
      now() - request[nsolid_tracer_s],
      kHttpMethodMap[request.method] ?? kHttpMethodOther,
      response.statusCode,
      host,
      port,
      request[nsolid_net_prot_s] ?? kHttpVersionOther,
      errorType);
  } else {
    nsolidApi.pushClientBucket(
      now() - request[nsolid_tracer_s],
      kHttpMethodMap[request.method] ?? kHttpMethodOther,
      response.statusCode,
      host,
      port,
      request[nsolid_net_prot_s] ?? kHttpVersionOther);
  }
  request[nsolid_tracer_s] = undefined;
  if (generateSpan(kSpanHttpClient)) {
    const span = request[nsolid_span_id_s];
    if (span) {
      span._pushSpanDataUint64(kSpanHttpStatusCode, response.statusCode);
      if (response.statusCode >= 400) {
        span.setStatus({ code: getApi().SpanStatusCode.ERROR });
      }
    }
  }
});

dc.subscribe('undici:request:trailers', ({ request }) => {
  if (generateSpan(kSpanHttpClient)) {
    const span = request[nsolid_span_id_s];
    span?.end();
  }
});

dc.subscribe('undici:request:error', ({ request, error }) => {
  nsolid_counts[kHttpClientAbortCount]++;
  const start = request[nsolid_tracer_s];
  if (start !== undefined) {
    request[nsolid_tracer_s] = undefined;
    let host = '';
    let port = 0;
    if (request.origin) {
      try {
        const url = new URL(request.origin);
        host = url.hostname;
        port = Number(url.port) || (url.protocol === 'https:' ? 443 : 80);
      } catch {
        // Ignore malformed origin.
      }
    }
    nsolidApi.pushClientBucket(
      now() - start,
      kHttpMethodMap[request.method] ?? kHttpMethodOther,
      0,
      host,
      port,
      request[nsolid_net_prot_s] ?? kHttpVersionOther,
      typeof error?.code === 'string' ? error.code : 'Error');
  }
  if (generateSpan(kSpanHttpClient)) {
    const span = request[nsolid_span_id_s];
    if (span) {
      span.recordException(error);
      span.setStatus({
        code: getApi().SpanStatusCode.ERROR,
        message: error.message,
      });
      span.end();
    }
  }
});

dc.subscribe('http.client.request.error', ({ request, error }) => {
  const start = request[nsolid_tracer_s];
  if (request.res || start === undefined) return;
  request[nsolid_tracer_s] = undefined;
  nsolidApi.pushClientBucket(
    now() - start,
    kHttpMethodMap[request.method] ?? kHttpMethodOther,
    0,
    request.host || '',
    request.socket?.remotePort || 0,
    kHttpVersionOther,
    typeof error?.code === 'string' ? error.code : 'Error');
});

dc.subscribe('http2.client.stream.created', ({ stream, headers }) => {
  http2Constants ||= require('internal/http2/core').constants;
  let host = '';
  let port = 0;
  const authority = headers && require('internal/http2/util').getAuthority(headers);
  if (authority) {
    const scheme = headers[http2Constants.HTTP2_HEADER_SCHEME] ||
      (stream.session?.socket?.encrypted ? 'https' : 'http');
    try {
      const url = new URL(`${scheme}://${authority}`);
      host = url.hostname;
      port = Number(url.port) || (url.protocol === 'https:' ? 443 : 80);
    } catch {
      // Ignore malformed authority.
    }
  }
  stream[nsolid_tracer_s] = {
    start: now(),
    response: false,
    method: headers?.[http2Constants.HTTP2_HEADER_METHOD] || '',
    status: 0,
    host,
    port,
  };

  if (generateSpan(kSpanHttpClient)) {
    const api = getApi();
    const span = api.trace.getSpan(api.context.active());
    if (span) {
      stream[nsolid_span_id_s] = span;
    }
  }
});

dc.subscribe('http2.client.stream.finish', ({ stream, headers }) => {
  stream[nsolid_tracer_s].response = true;
  http2Constants ||= require('internal/http2/core').constants;
  stream[nsolid_tracer_s].status =
    Number(headers[http2Constants.HTTP2_HEADER_STATUS]) || 0;
  if (generateSpan(kSpanHttpClient)) {
    const span = stream[nsolid_span_id_s];
    if (span) {
      const status = headers[http2Constants.HTTP2_HEADER_STATUS];
      span._pushSpanDataUint64(kSpanHttpStatusCode, status);
      if (status >= 400) {
        span.setStatus({ code: getApi().SpanStatusCode.ERROR });
      }
    }
  }
});

dc.subscribe('http2.client.stream.error', ({ stream, error }) => {
  stream[nsolid_tracer_s].errorType =
    typeof error?.code === 'string' ? error.code : 'Error';
  if (generateSpan(kSpanHttpClient)) {
    const span = stream[nsolid_span_id_s];
    if (span) {
      span.recordException(error);
      span.setStatus({
        code: getApi().SpanStatusCode.ERROR,
        message: error.message,
      });
      span.end();
    }
  }
});

dc.subscribe('http2.client.stream.close', ({ stream, code }) => {
  http2Constants ||= require('internal/http2/core').constants;
  const tracingInfo = stream[nsolid_tracer_s];
  const span = stream[nsolid_span_id_s];
  if (code === http2Constants.NGHTTP2_NO_ERROR && tracingInfo.response) {
    nsolid_counts[kHttpClientCount]++;
    const errorType = tracingInfo.status >= 400 ?
      String(tracingInfo.status) : '';
    if (errorType) {
      nsolidApi.pushClientBucket(
        now() - tracingInfo.start,
        kHttpMethodMap[tracingInfo.method] ?? kHttpMethodOther,
        tracingInfo.status,
        tracingInfo.host,
        tracingInfo.port,
        kHttpVersion2,
        errorType);
    } else {
      nsolidApi.pushClientBucket(
        now() - tracingInfo.start,
        kHttpMethodMap[tracingInfo.method] ?? kHttpMethodOther,
        tracingInfo.status,
        tracingInfo.host,
        tracingInfo.port,
        kHttpVersion2);
    }
  } else {
    nsolid_counts[kHttpClientAbortCount]++;
    if (!tracingInfo.response) {
      nsolidApi.pushClientBucket(
        now() - tracingInfo.start,
        kHttpMethodMap[tracingInfo.method] ?? kHttpMethodOther,
        0,
        tracingInfo.host,
        tracingInfo.port,
        kHttpVersion2,
        tracingInfo.errorType || 'ERR_HTTP2_STREAM_ERROR');
    }
    if (span) {
      span.setStatus({
        code: getApi().SpanStatusCode.ERROR,
      });
    }
  }

  span?.end();
});

dc.subscribe('http2.server.stream.start', ({ stream, headers }) => {
  http2Constants ||= require('internal/http2/core').constants;
  stream[nsolid_tracer_s] = {
    start: now(),
    response: false,
    method: headers[http2Constants.HTTP2_HEADER_METHOD] || '',
    status: 0,
  };

  if (generateSpan(kSpanHttpServer)) {
    const api = getApi();
    const span = api.trace.getSpan(api.context.active());
    if (span) {
      stream[nsolid_span_id_s] = span;
    }
  }
});

dc.subscribe('http2.server.stream.finish', ({ stream, headers }) => {
  stream[nsolid_tracer_s].response = true;
  http2Constants ||= require('internal/http2/core').constants;
  stream[nsolid_tracer_s].status =
    Number(stream.sentHeaders?.[http2Constants.HTTP2_HEADER_STATUS]) || 0;
});

dc.subscribe('http2.server.stream.error', ({ stream, error }) => {
  if (generateSpan(kSpanHttpServer)) {
    const span = stream[nsolid_span_id_s];
    if (span) {
      span.recordException(error);
      span.setStatus({
        code: getApi().SpanStatusCode.ERROR,
        message: error.message,
      });
      span.end();
    }
  }
});

dc.subscribe('http2.server.stream.close', ({ stream, code }) => {
  http2Constants ||= require('internal/http2/core').constants;
  const tracingInfo = stream[nsolid_tracer_s];
  const span = stream[nsolid_span_id_s];
  if (code === http2Constants.NGHTTP2_NO_ERROR && tracingInfo.response) {
    nsolid_counts[kHttpServerCount]++;
    const encrypted = stream.session?.socket?.encrypted;
    const route = stream[nsolid_route_s] || '';
    const errorType = tracingInfo.status >= 500 ?
      String(tracingInfo.status) : '';
    if (errorType) {
      nsolidApi.pushServerBucket(
        now() - tracingInfo.start,
        kHttpMethodMap[tracingInfo.method] ?? kHttpMethodOther,
        tracingInfo.status,
        encrypted ? kHttpSchemeHttps : kHttpSchemeHttp,
        kHttpVersion2,
        route,
        errorType);
    } else {
      nsolidApi.pushServerBucket(
        now() - tracingInfo.start,
        kHttpMethodMap[tracingInfo.method] ?? kHttpMethodOther,
        tracingInfo.status,
        encrypted ? kHttpSchemeHttps : kHttpSchemeHttp,
        kHttpVersion2,
        route);
    }
  } else {
    nsolid_counts[kHttpServerAbortCount]++;
    if (span) {
      span.setStatus({
        code: getApi().SpanStatusCode.ERROR,
      });
    }
  }

  if (span) {
    if (stream.headersSent) {
      const status = stream.sentHeaders[http2Constants.HTTP2_HEADER_STATUS];
      span._pushSpanDataUint64(kSpanHttpStatusCode, status);
    }

    span.end();
  }
});

dc.subscribe('tracing:fastify.request.handler:start', ({ request, route }) => {
  if (route?.url && request?.raw) {
    // Store the route template using unified nsolid_route_s symbol
    request.raw[nsolid_route_s] = route.url;
    if (request.raw.stream) {
      request.raw.stream[nsolid_route_s] = route.url;
    }
  }
});

// Subscribe to HTTP response finish to capture Express routes
// Express sets req.route.path during request processing, available by response time
dc.subscribe('http.server.response.finish', ({ request, response }) => {
  // Mounted routers expose a relative template and a concrete baseUrl.
  const routePath = request?.route?.path;
  if (typeof routePath === 'string' && !request.baseUrl &&
      !request[nsolid_route_s]) {
    request[nsolid_route_s] = routePath;
  }
});
