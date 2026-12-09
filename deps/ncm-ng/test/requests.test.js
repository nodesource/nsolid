'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const { load } = require('./helpers')

function response (statusCode, body) {
  return { response: { statusCode, destroy () { this.destroyed = true } }, body: body == null ? body : Buffer.from(body) }
}
function requester (fn) {
  return load('lib/client-request.js', { 'client-request/promise': fn })
}

test('request wrapper returns decoded body, optionally parses JSON and copies options', async () => {
  const options = { method: 'GET', uri: 'https://example.test', json: true }
  let received
  const request = requester(async opts => { received = opts; return response(200, '{"ok":true}') })
  const result = await request(options)
  assert.deepEqual(result.body, { ok: true })
  assert.equal(received.json, false)
  assert.equal(options.json, true)
  assert.notEqual(received, options)
  assert.equal((await requester(async () => response(204, null))({})).body, null)
  assert.equal((await requester(async () => response(200, 'text'))({})).body, 'text')
  assert.equal((await requester(async () => response(200, 'invalid'))({ json: true })).body, undefined)
})

for (const status of [404, 408, 500, 502, 503, 504]) {
  test(`HTTP ${status} is retried and can recover`, async () => {
    let calls = 0
    const request = requester(async () => response(++calls === 1 ? status : 200, 'body'))
    assert.equal((await request({ retries: 1 })).body, 'body')
    assert.equal(calls, 2)
  })
}

test('retry exhaustion reports status, truncates response and destroys unsuccessful response', async () => {
  let calls = 0
  let last
  const request = requester(async () => { calls++; last = response(503, 'x'.repeat(60)); return last })
  await assert.rejects(request({ retries: 2, method: 'GET', uri: 'https://example.test' }), err => {
    assert.equal(err.statusCode, 503)
    assert.match(err.message, /503 GET https:\/\/example.test/)
    assert.ok(err.message.includes('x'.repeat(30) + '...'))
    return true
  })
  assert.equal(calls, 3)
  assert.equal(last.response.destroyed, true)
})

test('nonretryable status fails immediately, including stream/no-body responses', async () => {
  let calls = 0
  const request = requester(async () => { calls++; return response(403, 'denied') })
  await assert.rejects(request({ stream: true, method: 'GET', uri: 'url' }), { message: '403 GET url', statusCode: 403 })
  assert.equal(calls, 1)
  await assert.rejects(requester(async () => response(400, null))({ method: 'GET', uri: 'url' }), { message: '400 GET url' })
})

test('timeout errors retry but unrelated transport errors propagate immediately', async () => {
  const timeout = new Error('request timeout')
  let calls = 0
  const request = requester(async () => { calls++; throw timeout })
  await assert.rejects(request({ retries: 1 }), err => err === timeout)
  assert.equal(calls, 2)
  const failure = new Error('connection refused')
  calls = 0
  await assert.rejects(requester(async () => { calls++; throw failure })({}), err => err === failure)
  assert.equal(calls, 1)
})

test('HTTP errors carrying response data are processed like regular responses', async () => {
  const failure = Object.assign(new Error('HTTP error'), response(400, 'bad request'))
  await assert.rejects(requester(async () => { throw failure })({}), { statusCode: 400 })
})

function dnsLookup (Resolver) {
  const lookup = load('lib/custom-dns-lookup.js', { dns: { Resolver } })
  return hostname => new Promise((resolve, reject) => lookup(hostname, {}, (err, address, family) => err ? reject(err) : resolve({ address, family })))
}

test('DNS prefers IPv4 and falls back to IPv6', async () => {
  const calls = []
  class Resolver {
    resolve4 (host, cb) { calls.push([host, 4]); cb(null, ['127.0.0.1', '127.0.0.2']) }
    resolve6 (host, cb) { calls.push([host, 6]); cb(null, ['::1']) }
    cancel () {}
  }
  assert.deepEqual(await dnsLookup(Resolver)('example.test'), { address: '127.0.0.1', family: 4 })
  assert.deepEqual(calls, [['example.test', 4]])
  Resolver.prototype.resolve4 = (host, cb) => cb(Object.assign(new Error('not found'), { code: 'ENODATA' }))
  assert.deepEqual(await dnsLookup(Resolver)('example.test'), { address: '::1', family: 6 })
})

test('DNS reports exhaustion and timeout cancellation', async t => {
  class EmptyResolver {
    resolve4 (host, cb) { cb(null, []) }
    resolve6 (host, cb) { cb(null, []) }
    cancel () {}
  }
  await assert.rejects(dnsLookup(EmptyResolver)('empty.test'), /No addresses/)
  t.mock.timers.enable({ apis: ['setTimeout'] })
  let callback
  class StalledResolver {
    resolve4 (host, cb) { callback = cb }
    cancel () { callback(Object.assign(new Error('cancelled'), { code: 'ECANCELLED' })) }
  }
  const result = dnsLookup(StalledResolver)('stalled.test')
  t.mock.timers.tick(1000)
  await assert.rejects(result, /DNS resolution timed out/)
})

test('DNS propagates programming errors rather than trying another family', async t => {
  t.mock.timers.enable({ apis: ['setTimeout'] })
  class BrokenResolver {
    resolve4 (host, cb) { cb(new TypeError('bad argument')) }
    cancel () {}
  }
  await assert.rejects(dnsLookup(BrokenResolver)('bad.test'), /bad argument/)
})

test('JSON request error middleware forwards clean requests and formats parse errors', () => {
  const parser = () => {}
  const { parseBody, parseBodyErrorHandler } = load('lib/json-request-parser.js', {
    'body-parser': { json: options => { assert.equal(options.type(), true); return parser } }
  })
  assert.equal(parseBody, parser)
  let next = 0
  parseBodyErrorHandler(null, {}, {}, () => { next++ })
  assert.equal(next, 1)
  const res = { status (code) { assert.equal(code, 400); return this }, send (body) { assert.deepEqual(body, { error: 'invalid JSON: bad token' }) } }
  parseBodyErrorHandler(new Error('bad token'), {}, res, () => assert.fail('must handle invalid JSON'))
})

test('tool URL and argument helpers map supported environments and reject malformed keys', t => {
  const utils = load('tools/lib/utils.js', { 'client-request/promise': async () => ({}) })
  for (const [env, expected] of [
    ['local', 'http://localhost:3001/ncm-workers'], ['localhost:4000', 'http://localhost:4000/ncm-workers'],
    ['prod', 'https://private-api.nodesource.com/ncm-workers'],
    ['staging', 'https://staging.private-api.nodesource.com/ncm-workers'],
    ['dev-42', 'https://dev.private-api.nodesource.com/ncm-workers-42'], ['invalid', null]
  ]) assert.equal(utils.getApiUrl(env), expected)
  const saved = process.env.NCM_ENV
  t.after(() => { if (saved === undefined) delete process.env.NCM_ENV; else process.env.NCM_ENV = saved })
  delete process.env.NCM_ENV
  assert.equal(utils.getApiUrl(), 'http://localhost:3001/ncm-workers')
  process.env.NCM_ENV = 'prod'
  assert.equal(utils.getApiUrl(), utils.getApiUrl('prod'))
  assert.match(utils.getEnvHelp(), /localhost:PORT/)
  assert.deepEqual(utils.inputArgsToObject(['name:', 'example', 'version:', 1]), { name: 'example', version: '1' })
  assert.throws(() => utils.inputArgsToObject(['name', 'example']), /colon/)
})

test('tool HTTP helper parses JSON and retains upstream HTTP responses', async t => {
  let answer = { body: Buffer.from('{"ok":true}') }
  const utils = load('tools/lib/utils.js', { 'client-request/promise': async () => {
    if (answer instanceof Error) throw answer
    return answer
  } })
  assert.deepEqual((await utils.httpRequest({ json: true })).body, { ok: true })
  answer = { body: Buffer.from('text') }
  assert.equal((await utils.httpRequest({})).body, 'text')
  answer = Object.assign(new Error('status error'), { response: {}, body: Buffer.from('denied') })
  assert.equal((await utils.httpRequest({})).body, 'denied')
  answer = new Error('offline')
  await assert.rejects(utils.httpRequest({}), /offline/)
  answer = { body: Buffer.from('invalid') }
  const log = t.mock.method(console, 'log', () => {})
  await assert.rejects(utils.httpRequest({ json: true }), SyntaxError)
  assert.equal(log.mock.callCount(), 1)
})
