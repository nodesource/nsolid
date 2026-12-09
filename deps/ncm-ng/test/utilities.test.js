'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const joi = require('joi')
const json = require('../lib/json')
const spdx = require('../lib/spdx-license')
const helpers = require('../lib/helpers')
const { load, fixture } = require('./helpers')

for (const [input, expected] of [
  [null, null], [undefined, null], ['null', null], ['false', false],
  ['0', 0], ['{"a":[1]}', { a: [1] }], ['broken', undefined], [42, undefined]
]) {
  test(`JSON parsing: ${String(input)}`, async () => {
    assert.deepEqual(json.parse(input), expected)
    assert.deepEqual(await json.parseAsync(input), expected)
  })
}

test('JSON async parsing yields to the event loop', async () => {
  let complete = false
  const result = json.parseAsync('{}').then(() => { complete = true })
  assert.equal(complete, false)
  await result
  assert.equal(complete, true)
})

test('lineify renders primitives and nested objects', () => {
  assert.equal(json.lineify({ a: 'x', b: { c: true }, d: null, e: undefined }),
    'a: "x" b: { c: true } d: null e: undefined')
  assert.equal(json.lineify(3), '3')
  assert.equal(json.lineify({}), '')
})

test('property matcher checks presence, including falsy values', () => {
  const { match } = require('../lib/property-matcher')
  assert.deepEqual(match({ a: '', b: '', c: '', d: '' }, { a: 0, b: false, c: null }), ['d'])
  assert.deepEqual(match({}, {}), [])
})

test('schema validation accepts valid data and preserves Joi errors', () => {
  const validate = require('../lib/validate-schema')
  const schema = joi.object({ name: joi.string().required() })
  assert.equal(validate('sample', { name: 'ok' }, schema), undefined)
  assert.throws(() => validate('sample', {}, schema), { isJoi: true })
})

for (const [input, expected] of [
  [null, 'unknown'], [undefined, 'unknown'], ['', 'unknown'], ['null', 'unknown'],
  ['undefined', 'unknown'], ['unknown', 'unknown'], ['   ', 'unknown'],
  ['mit', 'MIT'], [{ type: 'ISC' }, 'ISC'], [{}, 'unknown'], [[], 'unknown'],
  [['MIT', 'MIT'], 'MIT'], [['MIT', { type: 'ISC' }], '(MIT OR ISC)'],
  ['(MIT OR ISC)', '(MIT OR ISC)'], ['not-a-license', 'not-a-license']
]) {
  test(`SPDX normalization: ${JSON.stringify(input)}`, () => {
    assert.equal(spdx.toCorrectedString(input), expected)
  })
}

test('SPDX policy accepts permissive licenses and rejects invalid expressions', () => {
  for (const license of ['MIT', 'ISC', 'Apache-2.0', 'BSD-3-Clause']) assert.equal(spdx.isValidNCM1(license), true)
  for (const license of ['GPL-3.0', 'invalid', null]) assert.equal(spdx.isValidNCM1(license), false)
  assert.equal(spdx.satisfies('MIT', '(MIT OR ISC)'), true)
  assert.equal(spdx.satisfies('MIT', 'broken expression'), false)
})

test('boolean severities and hit messages preserve source data', () => {
  const score = { name: 'check' }
  helpers.setBooleanSeverity(score, true, 'HIGH', 'pass', 'fail')
  assert.deepEqual(score, { name: 'check', pass: true, severity: 'NONE', title: 'pass' })
  helpers.setBooleanSeverity(score, false, 'HIGH', 'pass', 'fail')
  assert.equal(score.title, 'fail')
  assert.equal(score.pass, false)
  const hits = [{ locations: ['a.js:1', 'a.js:2'], message: 'problem' }]
  const base = { name: 'source' }
  const scores = helpers.setBooleanSeverityHits(base, hits, false, 'HIGH', 'ok', '%location%: %info%')
  assert.deepEqual(scores, [{ name: 'source', pass: false, severity: 'HIGH', title: 'a.js:1: problem', data: { locations: hits[0].locations } }])
  assert.deepEqual(base, { name: 'source' })
  assert.deepEqual(helpers.setBooleanSeverityHits({}, [], false, 'HIGH', 'ok', 'bad'), [])
  assert.equal(helpers.setBooleanSeverityHits(base, [], true, 'HIGH', 'ok', 'bad')[0], base)
})

test('value severity selects the first matching predicate', () => {
  const score = {}
  helpers.setValueSeverity(score, 10, { LOW: n => n > 5, HIGH: () => true })
  assert.deepEqual(score, { pass: false, severity: 'LOW' })
  helpers.setValueSeverity(score, 0, { HIGH: () => false })
  assert.deepEqual(score, { pass: true, severity: 'NONE' })
  for (const severity of ['none', 'low', 'medium', 'high', 'critical']) assert.equal(helpers.getVulnSeverity(severity), severity.toUpperCase())
  assert.equal(helpers.getVulnSeverity(null), 'MEDIUM')
  assert.equal(helpers.getVulnSeverity('bad'), 'MEDIUM')
  assert.equal(helpers.hs(null), '0')
  assert.equal(helpers.hs(1000), (1000).toLocaleString())
})

test('pool enforces capacity, clamps limits and releases entries', () => {
  const pool = require('../lib/fixed-size-pool').create('test', { maxSize: 2 })
  assert.equal(pool.isEmpty, true)
  const first = pool.add({ a: 1 })
  const second = pool.add('second')
  assert.equal(pool.add('overflow'), null)
  assert.equal(pool.isAvailable, false)
  assert.equal(pool.available, 0)
  assert.deepEqual(pool.getAll(), [{ id: first, object: { a: 1 } }, { id: second, object: 'second' }])
  assert.deepEqual(pool.get(first), { a: 1 })
  assert.equal(pool.delete(first), true)
  assert.equal(pool.delete(first), false)
  assert.equal(pool.get(first), undefined)
  assert.ok(pool.add('third') > second)
  pool.maxSize = 'bad'
  assert.equal(pool.maxSize, 2)
  pool.maxSize = -1
  assert.equal(pool.maxSize, 1)
  pool.maxSize = 1001
  assert.equal(pool.maxSize, 1000)
  assert.match(pool.status, /FixedSizePool\{test\}: maxSize: 1000/)
  assert.equal(require('../lib/fixed-size-pool').create('default').maxSize, 25)
})

test('configuration static initialization replaces keys and returns a copy', () => {
  const config = load('lib/config.js')
  assert.throws(() => config.get(), /not yet loaded/)
  config.log()
  config.initStatic({ TEST: 'first', REMOVE: true })
  const result = config.get()
  result.TEST = 'changed'
  assert.equal(config.get().TEST, 'first')
  config.initStatic({ TEST: 'second' })
  assert.deepEqual(config.get(), { TEST: 'second' })
  assert.ok(config.getConfigKeys().includes('TMP_PATH'))
  assert.deepEqual(config.getStaticConfigKeys(), ['NPM_FOLLOW_REGISTRY'])
  assert.equal(config.isStaticConfigKey('NPM_FOLLOW_REGISTRY'), true)
  assert.equal(config.isStaticConfigKey('TMP_PATH'), false)
  config.log()
})

test('lite ESLint formatter removes source while retaining diagnostics', () => {
  const results = [{ source: 'secret', filePath: 'a.js', messages: [{ message: 'bad' }] }]
  const formatted = require('../lib/eslint-format-json-lite')(results)
  assert.deepEqual(JSON.parse(formatted), [{ filePath: 'a.js', messages: [{ message: 'bad' }] }])
  assert.equal(Object.hasOwn(results[0], 'source'), false)
})

test('local temporary directory is created and cleanup keeps caller-owned data', async t => {
  const fs = require('node:fs')
  const path = require('node:path')
  const root = fixture(t)
  const localTmp = require('../lib/local-tmp-dir')
  const dir = path.join(root, 'nested', 'tmp')
  const result = await localTmp(dir)
  assert.equal(result.tmpPath, dir)
  assert.equal(fs.statSync(dir).isDirectory(), true)
  const marker = path.join(dir, 'keep.txt')
  fs.writeFileSync(marker, 'caller-owned data')
  assert.equal((await localTmp(dir)).tmpPath, dir)
  result.tmpCleanupFn()
  assert.equal(fs.readFileSync(marker, 'utf8'), 'caller-owned data')
})

test('delay resolves with seconds and does not keep the process alive', async t => {
  const delay = require('../lib/delay')
  t.mock.timers.enable({ apis: ['setTimeout'] })
  const result = delay(2)
  t.mock.timers.tick(2000)
  assert.equal(await result, 2)
})

test('logger shares level and returns logging methods', () => {
  const logger = require('../util/logger')
  const original = logger.getLogLevel()
  try {
    logger.setLogLevel('debug')
    const instance = logger.getLogger('/a/b', '/c/d.js')
    assert.equal(instance.getLogLevel(), 'debug')
    instance.setLogLevel('invalid')
    assert.equal(logger.getLogLevel(), 'info')
    for (const name of ['debug', 'info', 'warn', 'error', 'mute', 'ignoreStreamError']) assert.equal(typeof instance[name], 'function')
  } finally { logger.setLogLevel(original) }
})
