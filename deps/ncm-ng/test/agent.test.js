'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const os = require('node:os')
const { EventEmitter } = require('node:events')
const { load, fixture } = require('./helpers')

function createAgent (t, mocks = {}) {
  const dir = fixture(t)
  const factory = load('agent.js', { os: { ...os, tmpdir: () => dir, cpus: () => Array(8).fill({}), loadavg: () => [0, 0, 0] }, ...mocks })
  return { agent: factory({ id: 1 }), factory, dir }
}

test('agent factory is a singleton with initialized cache, concurrency and timers', t => {
  const { agent, factory, dir } = createAgent(t)
  assert.equal(factory({ id: 2 }), agent)
  assert.deepEqual(agent.context, { id: 1 })
  assert.equal(agent.parallel, 4)
  assert.equal(agent.absoluteCacheDir, path.join(dir, 'nsolid'))
  assert.equal(fs.statSync(agent.absoluteCacheDir).isDirectory(), true)
  assert.equal(agent.isRunning, false)
  assert.deepEqual(agent.queue, [])
  assert.ok(agent.startTimer() instanceof Date)
  assert.ok(agent.stopTimer() >= 0)
})

test('agent names scoped packages consistently and dequeues FIFO batches', t => {
  const { agent } = createAgent(t)
  assert.equal(agent.normalizePkgVer({ name: '@scope/pkg-name', version: '1.2.3' }), 'scopepkgname1.2.3')
  assert.equal(agent.normalizePkgVer({}), '')
  assert.equal(agent.getPkgNameVer({ name: '@scope/pkg', version: '1' }), '@scope/pkg@1')
  agent.queue.push('a', 'b', 'c')
  assert.deepEqual(agent.dequeue(2), ['a', 'b'])
  assert.deepEqual(agent.dequeue(2), ['c'])
  assert.deepEqual(agent.dequeue(2), [])
})

test('agent enqueue rejects inaccessible paths, deduplicates pending requests and starts work', async t => {
  const { agent, dir } = createAgent(t)
  const calls = []
  let started
  const ready = new Promise(resolve => { started = resolve })
  t.mock.method(agent, 'runOnce', () => { calls.push('started'); started() })
  await new Promise(resolve => {
    agent.enqueue({ name: 'missing', version: '1', path: path.join(dir, 'missing'), callback: (...args) => {
      assert.deepEqual(args, [null, 'missing1', 'missing@1', false])
      resolve()
    } })
  })
  const pkg = { name: 'ok', version: '1', path: dir, callback () {} }
  agent.enqueue(pkg)
  await ready
  assert.deepEqual(agent.queue, [pkg])
  assert.deepEqual(agent.pending, ['ok1'])
  agent.enqueue(pkg)
  assert.equal(agent.queue.length, 1)
  assert.deepEqual(calls, ['started'])
})

test('agent processes queued requests in bounded batches and resets running flag', async t => {
  const { agent } = createAgent(t)
  const calls = []
  let active = 0
  let max = 0
  t.mock.method(agent, 'computeParallel', () => 2)
  t.mock.method(agent, 'certify', async pkg => {
    calls.push(pkg)
    max = Math.max(max, ++active)
    await new Promise(resolve => setImmediate(resolve))
    active--
  })
  agent.queue.push(1, 2, 3, 4, 5)
  const pending = agent.runOnce()
  await agent.runOnce()
  await pending
  assert.deepEqual(calls, [1, 2, 3, 4, 5])
  assert.equal(max, 2)
  assert.equal(agent.isRunning, false)
  assert.equal(agent.queue.length, 0)
})

test('agent loads child results and invokes callback with package identifiers', async t => {
  const child = new EventEmitter()
  let spawnArgs
  const { agent, dir } = createAgent(t, { child_process: { spawn: (...args) => { spawnArgs = args; return child } } })
  const data = { id: 'pkg1', data: [] }
  fs.writeFileSync(path.join(agent.absoluteCacheDir, 'pkg1.json'), JSON.stringify(data))
  let callbackArgs
  const result = agent.certify({ name: 'pkg', version: '1', path: dir, callback: (...args) => { callbackArgs = args } })
  assert.equal(spawnArgs[0], 'node')
  assert.ok(spawnArgs[1][0].endsWith('/parallel/ncm-agent.js'))
  assert.deepEqual(spawnArgs[1].slice(1), [dir, agent.absoluteCacheDir])
  assert.deepEqual(spawnArgs[2], { stdio: 'ignore' })
  child.emit('exit', 0)
  assert.equal(await result, 'pkg1')
  assert.deepEqual(callbackArgs, [null, 'pkg1', 'pkg@1', data])
})

for (const code of [0, 1]) {
  test(`agent schedules retry for ${code === 0 ? 'missing cache' : 'child failure'}`, async t => {
    const child = new EventEmitter()
    const { agent, dir } = createAgent(t, { child_process: { spawn: () => child } })
    const enqueue = t.mock.method(agent, 'enqueue', () => {})
    const pkg = { name: 'pkg', version: '1', path: dir, callback () {} }
    const result = agent.certify(pkg)
    child.emit('exit', code)
    assert.equal(await result, 'pkg1')
    assert.equal(enqueue.mock.callCount(), 1)
    assert.equal(enqueue.mock.calls[0].arguments[0], pkg)
  })
}

test('agent retry counter limits repeated enqueues', t => {
  const { agent } = createAgent(t)
  const enqueue = t.mock.method(agent, 'enqueue', () => {})
  for (let i = 0; i < 5; i++) agent.retry({}, 'pkg1', 1)
  assert.equal(enqueue.mock.callCount(), 2)
})
