'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const { EventEmitter } = require('node:events')
const { load } = require('./helpers')

// These older service modules depend on infrastructure no longer shipped in
// this package. Test their logic with explicit boundary doubles, offline.
test('process invoker sends payload and resolves IPC results only once', async t => {
  const child = new EventEmitter()
  let sent
  let options
  child.send = message => { sent = message }
  const invoker = load('lib/flow-invokers/process.js', {
    '../util': require('../util'),
    child_process: { fork: (file, args, opts) => {
      assert.ok(file.endsWith('/process-main.js'))
      assert.deepEqual(args, [])
      options = opts
      return child
    } }
  }).create({ name: 'test' })
  const original = process.execArgv
  process.execArgv = ['--inspect=0', '--inspect-brk', '--trace-warnings']
  t.after(() => { process.execArgv = original })
  const pending = invoker.invoke('flow', { x: 1 }, { y: 2 }, { z: 3 })
  assert.deepEqual(sent, { flowName: 'flow', input: { x: 1 }, config: { y: 2 }, parameters: { z: 3 } })
  assert.deepEqual(options.execArgv, ['--trace-warnings'])
  const result = { workers: {} }
  child.emit('message', result)
  child.emit('exit', 0, null)
  assert.equal(await pending, result)
})

for (const event of ['exit', 'error']) {
  test(`process invoker rejects on child ${event}`, async () => {
    const child = new EventEmitter()
    child.send = () => {}
    const invoker = load('lib/flow-invokers/process.js', {
      '../util': require('../util'), child_process: { fork: () => child }
    }).create()
    const pending = invoker.invoke('flow', {}, {})
    if (event === 'exit') {
      child.emit('exit', 7, 'SIGTERM')
      await assert.rejects(pending, { code: 7, signal: 'SIGTERM' })
    } else {
      const error = new Error('fork failed')
      child.emit('error', error)
      await assert.rejects(pending, err => err === error)
    }
  })
}

test('worker statistics retain the most recent 500 timings per worker', () => {
  const lines = []
  const stats = load('lib/worker-stats.js', { '../util': { logger: { getLogger: () => ({ info: line => lines.push(line) }) } } })
  stats.addWorkerTimings(Array.from({ length: 501 }, (_, i) => ['worker', i]))
  stats.addWorkerTimings([['other', 3]])
  stats.log()
  assert.equal(lines.length, 2)
  assert.match(lines[0], /worker: mean: 251 min: 1 max: 500/)
  assert.match(lines[1], /other: mean: 3 min: 3 max: 3/)
})

test('whitelist permits all production packages and trims development package list', () => {
  const prod = load('lib/white-listed-packages.js', {
    '../util': { getEnv: () => 'prod' }, fs: { readFileSync: () => assert.fail('prod needs no file') }
  })
  assert.equal(prod.isWhiteListed('anything'), true)
  const dev = load('lib/white-listed-packages.js', {
    '../util': { getEnv: () => 'dev' }, fs: { readFileSync: () => '  first  \n@scope/second\nfirst\n' }
  })
  assert.equal(dev.isWhiteListed('first'), true)
  assert.equal(dev.isWhiteListed('@scope/second'), true)
  assert.equal(dev.isWhiteListed('other'), false)
  assert.throws(() => load('lib/white-listed-packages.js', {
    '../util': { getEnv: () => 'dev' }, fs: { readFileSync: () => { throw new Error('missing file') } }
  }), /error reading whitelisted packages: missing file/)
})

test('Slack adapter skips disabled hooks and formats/sanitizes messages without sending externally', async () => {
  let webhook = ''
  const requests = []
  let failure
  const slack = load('lib/slack.js', {
    './config': { get: () => ({ SLACK_WEBHOOK: webhook }) },
    './client-request': async options => { requests.push(options); if (failure) throw failure },
    '../util': { ...require('../util'), getEnvName: () => 'test' }
  })
  await slack.postInfo('disabled')
  assert.equal(requests.length, 0)
  webhook = 'https://example.test/never-sent'
  await slack.postInfo('a & b < c > d', 'body <tag>')
  await slack.postError('error')
  const body = JSON.parse(requests[0].body)
  assert.equal(body.username, 'ncm-workers test')
  assert.equal(body.attachments[0].title, 'a &amp; b &lt; c &gt; d')
  assert.equal(body.attachments[0].fields[0].value, 'body &lt;tag&gt;')
  assert.equal(body.attachments[0].color, '#F0E040')
  assert.equal(JSON.parse(requests[1].body).attachments[0].color, '#FF0000')
  assert.equal(requests[0].method, 'POST')
  assert.equal(requests[0].uri, webhook)
  failure = Object.assign(new Error('disabled webhook'), { statusCode: 404 })
  await slack.postError('ignored')
  failure = new Error('offline')
  await slack.postError('logged')
})

test('queue-flow tool builds an API request and reports success and failures', async t => {
  let received
  let result = { status: 'ok' }
  const logs = t.mock.method(console, 'log', () => {})
  const tool = load('tools/queue-flow.js', { './lib/utils': {
    getApiUrl: () => 'http://example.test',
    httpRequest: async opts => { received = opts; if (result instanceof Error) throw result; return { body: result } }
  } })
  assert.deepEqual(await tool.queueFlow('http://example.test', 'flow', { a: 1 }), { status: 'ok' })
  assert.deepEqual(received.body, { flowName: 'flow', input: { a: 1 }, parameters: {} })
  assert.equal(received.uri, 'http://example.test/api/v1/run-flow')
  assert.equal(received.method, 'POST')
  await tool.main('local', 'flow', {})
  assert.match(logs.mock.calls.at(-1).arguments[0], /queued flow/)
  result = { status: 'error' }
  await tool.main('local', 'flow', {})
  assert.ok(logs.mock.calls.some(call => String(call.arguments[0]).includes('error queueing')))
  result = new Error('offline')
  await tool.main('local', 'flow', {})
  assert.equal(logs.mock.calls.at(-1).arguments[0], result)
})

test('certify tool queues one or all registry versions and contextualizes fetch errors', async () => {
  const queued = []
  let answer = { body: { versions: { '1.0.0': {}, '2.0.0': {} } } }
  const tool = load('tools/certifyNG.js', {
    'client-request/promise': async opts => {
      assert.equal(opts.uri, 'https://registry.npmjs.org/pkg')
      if (answer instanceof Error) throw answer
      return answer
    },
    './lib/utils': {}, './queue-flow': { main () {} },
    './lib/concurrent-runner': { create: () => ({ run: (...args) => queued.push(args), done: Promise.resolve() }) }
  })
  await tool.main('local', 'pkg', '1.0.0')
  assert.deepEqual(queued, [['local', 'certifyNG', { name: 'pkg', version: '1.0.0' }]])
  queued.length = 0
  await tool.main('local', 'pkg', '.')
  assert.deepEqual(queued.map(args => args[2].version), ['1.0.0', '2.0.0'])
  answer = new Error('offline')
  await assert.rejects(tool.main('local', 'pkg', '.'), /error getting packument for pkg: offline/)
})

test('legacy scorer exposes all certifications and matches shared policy for common cases', async () => {
  const old = require('../worker-flows/default-scorer')
  const current = require('../lib/default-scorer')
  assert.deepEqual(old.getCertNames(), current.getCertNames())
  const certs = [
    { name: 'deprecated', data: { deprecated: false } },
    { name: 'license', data: { original: 'MIT', corrected: 'MIT' } },
    { name: 'readme', data: { hasReadme: true, size: 1024 } },
    { name: 'diskUsage', data: { expandedSize: 1024, fileCount: 1, dirCount: 1 } },
    { name: 'scm', data: { type: 'git', url: 'git://example.test', finalVersions: 4, taggedFinalVersions: 4 } },
    { name: 'installScripts', data: { installScripts: false, hasGypFile: false } },
    ...old.getCertNames().slice(6).map(name => ({ name, data: { hits: [{ locations: ['a.js:1'], message: 'problem' }] } }))
  ]
  assert.deepEqual(await old.getScores('pkg', '1', certs), await current.getScores('pkg', '1', certs))
})

test('NCM API requires a URL', () => {
  const api = require('../lib/ncm-api')
  assert.throws(() => api.create(), /config.url was null/)
  assert.equal(api.create({ url: 'https://example.test' }).constructor.name, 'NcmApi')
})
