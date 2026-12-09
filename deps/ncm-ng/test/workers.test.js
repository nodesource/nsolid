'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const fs = require('node:fs')
const path = require('node:path')
const crypto = require('node:crypto')
const { fixture, runWorker, load } = require('./helpers')

const identity = { name: 'fixture-package', version: '1.2.3' }

test('package info reads metadata and README while preserving input', async t => {
  const metadata = { ...identity, license: 'MIT' }
  const dir = fixture(t, { 'package.json': JSON.stringify(metadata), 'README.md': 'documentation' })
  const input = { ...identity, dir, extra: true }
  const result = await runWorker('general/getPackageInfo', input)
  assert.deepEqual(result.packageInfo, metadata)
  assert.deepEqual(result.packument, { readme: 'documentation', ...metadata })
  assert.equal(result.extra, true)
  assert.equal(input.packageInfo, undefined)
  fs.unlinkSync(path.join(dir, 'README.md'))
  assert.equal((await runWorker('general/getPackageInfo', input)).packument.readme, '')
})

test('package metadata reports malformed and missing package.json', async t => {
  const dir = fixture(t, { 'package.json': '{bad' })
  const w = require('../workers/general/getPackageInfo').worker
  assert.ok((await w.run({}, { dir })).error instanceof SyntaxError)
  fs.unlinkSync(path.join(dir, 'package.json'))
  assert.equal((await w.run({}, { dir })).error.code, 'ENOENT')
})

test('package JSON validation forwards parsed data and contextualizes parse errors', async t => {
  const dir = fixture(t, { 'package.json': JSON.stringify(identity) })
  const input = { ...identity, dir, marker: true }
  const result = await runWorker('general/validate-package-json', input)
  assert.deepEqual(result.packageJson, identity)
  assert.equal(result.marker, true)
  assert.equal(input.packageJson, undefined)
  fs.writeFileSync(path.join(dir, 'package.json'), '{')
  const w = require('../workers/general/validate-package-json').worker
  assert.match((await w.run({}, input)).error.message, /package.json parse failure fixture-package 1.2.3/)
  fs.unlinkSync(path.join(dir, 'package.json'))
  assert.equal((await w.run({}, input)).error.code, 'ENOENT')
})

for (const [value, deprecated, info] of [
  [undefined, false, undefined], [null, false, undefined], [false, false, undefined],
  [true, true, undefined], ['', true, ''], ['use replacement', true, 'use replacement'],
  [42, true, '42'], [{ reason: 'old' }, true, '{"reason":"old"}']
]) {
  test(`deprecation normalizes ${JSON.stringify(value)}`, async () => {
    const input = { ...identity, packageInfo: { deprecated: value } }
    const result = await runWorker('certifyNG/deprecated', input)
    assert.deepEqual(result.certData, { deprecated, deprecationInfo: info })
    assert.equal(result.certName, 'deprecated')
    assert.equal(result.worker, 'certifyNG/deprecated')
    assert.equal(result.packageInfo, input.packageInfo)
  })
}

for (const [packageInfo, original, corrected] of [
  [null, null, null], [{}, null, null], [{ license: 'mit' }, 'mit', 'MIT'],
  [{ licenses: [] }, [], null], [{ licenses: ['ISC'] }, 'ISC', 'ISC'],
  [{ license: { type: 'MIT' } }, { type: 'MIT' }, 'MIT'],
  [{ license: { name: 'ISC' } }, { name: 'ISC' }, 'ISC'],
  [{ license: { license: 'MIT' } }, { license: 'MIT' }, 'MIT'],
  [{ license: {} }, {}, null], [{ license: '   ' }, '   ', null],
  [{ license: 'unrecognizable-license' }, 'unrecognizable-license', null],
  [{ licenses: ['MIT', 'ISC'] }, ['MIT', 'ISC'], '(MIT OR ISC)'],
  [{ licenses: ['MIT', 'unrecognizable-license'] }, ['MIT', 'unrecognizable-license'], null],
  [{ licenses: [null] }, null, null]
]) {
  test(`license metadata ${JSON.stringify(packageInfo)}`, async () => {
    const result = await runWorker('certifyNG/license', { ...identity, packageInfo })
    assert.equal(result.certName, 'license')
    assert.deepEqual(result.certData, { original, corrected })
  })
}

test('readme recognizes mixed-case names, byte size, empty files and skips directories', async t => {
  const dir = fixture(t, { 'docs.txt': 'ignore', 'a-readme-dir/ignored': 'ignore', 'b-ReAdMe.txt': 'é' })
  const input = { ...identity, dir }
  assert.deepEqual((await runWorker('certifyBasic/readme', input)).certData, { hasReadme: true, size: 2 })
  fs.writeFileSync(path.join(dir, 'b-ReAdMe.txt'), '')
  assert.deepEqual((await runWorker('certifyBasic/readme', input)).certData, { hasReadme: true, size: 0 })
  fs.unlinkSync(path.join(dir, 'b-ReAdMe.txt'))
  assert.deepEqual((await runWorker('certifyBasic/readme', input)).certData, { hasReadme: false })
  assert.deepEqual((await runWorker('certifyBasic/readme', { dir: path.join(dir, 'missing') })).certData, { hasReadme: false })
})

test('disk usage sums filesystem entry sizes and counts nested files/directories', async t => {
  const dir = fixture(t, { 'one.txt': 'abc', 'nested/two.txt': '12345' })
  const entries = ['', 'one.txt', 'nested', 'nested/two.txt']
  const expandedSize = entries.reduce((sum, name) => sum + fs.lstatSync(path.join(dir, name)).size, 0)
  const result = await runWorker('certifyBasic/diskUsage', { ...identity, dir })
  assert.equal(result.certName, 'diskUsage')
  assert.deepEqual(result.certData, { expandedSize, fileCount: 2, dirCount: 1 })
  const w = require('../workers/certifyBasic/diskUsage').worker
  assert.equal((await w.run({}, { dir: path.join(dir, 'missing') })).error.code, 'ENOENT')
})

for (const scripts of [undefined, 'invalid', {}, { test: 'node test.js' }, { preinstall: 'echo a', install: 'echo b', postinstall: 'echo c', preuninstall: 'echo d', uninstall: 'echo e', postuninstall: 'echo f', test: 'echo g' }]) {
  test(`install script detection ${JSON.stringify(scripts)}`, async t => {
    const dir = fixture(t)
    const result = await runWorker('certifyNG/install-scripts', { ...identity, dir, packageJson: { scripts } })
    const expected = typeof scripts === 'object' ? Object.keys(scripts).filter(name => name !== 'test') : []
    assert.deepEqual(result.certData, { installScripts: expected.length > 0, scriptsOfNote: expected, hasGypFile: false })
  })
}

test('install worker flags root gyp files but ignores nested ones', async t => {
  const dir = fixture(t, { 'nested/binding.gyp': '{}' })
  const input = { ...identity, dir, packageJson: {} }
  assert.equal((await runWorker('certifyNG/install-scripts', input)).certData.hasGypFile, false)
  fs.writeFileSync(path.join(dir, 'binding.gyp'), '{}')
  assert.deepEqual((await runWorker('certifyNG/install-scripts', input)).certData,
    { installScripts: true, scriptsOfNote: [], hasGypFile: true })
})

test('integrity verifies SRI and sha1 fallback against real files', async t => {
  const body = Buffer.from('local tarball fixture')
  const dir = fixture(t, { 'package.tgz': body })
  const input = { ...identity, file: path.join(dir, 'package.tgz') }
  const sri = 'sha512-' + crypto.createHash('sha512').update(body).digest('base64')
  const sha1 = crypto.createHash('sha1').update(body).digest('hex')
  for (const dist of [{ integrity: sri, shasum: 'wrong-but-not-used' }, { shasum: sha1 }]) {
    const source = { ...input, packageInfo: { dist } }
    assert.equal(await runWorker('general/package-integrity', source), source)
  }
  const w = require('../workers/general/package-integrity').worker
  for (const [packageInfo, message] of [[{}, /no dist info/], [{ dist: { shasum: 'wrong' } }, /shasum mismatch/], [{ dist: { integrity: sri.replace(/.$/, 'A') } }, /SRI mismatch/]]) {
    const result = await w.run({}, { ...input, packageInfo })
    assert.match(result.error.message, message)
  }
  const result = await w.run({}, { ...input, file: path.join(dir, 'missing'), packageInfo: { dist: { integrity: sri } } })
  assert.equal(result.error.code, 'ENOENT')
})

test('cert writer accumulates single and multiple certifications with provenance', async t => {
  const cache = require('../lib/cache')
  const name = 'write-cert-fixture'
  t.after(() => { delete cache[name] })
  const input = { name, version: '1', worker: 'test-worker' }
  await runWorker('general/writeCert', { ...input, certName: 'one', certData: { ok: true } })
  await runWorker('general/writeCert', { ...input, certs: { two: { value: 2 }, three: {} } })
  await runWorker('general/writeCert', input)
  assert.deepEqual(cache[name].map(cert => cert.name), ['one', 'two', 'three'])
  for (const cert of cache[name]) {
    assert.equal(cert.package, name)
    assert.equal(cert.version, '1')
    assert.equal(cert.worker, 'test-worker')
    assert.ok(Number.isFinite(Date.parse(cert.created)))
  }
  assert.deepEqual(cache[name][0].data, { ok: true })
})

test('SCM handles absent, empty and non-git repository metadata', async () => {
  for (const repository of [undefined, { type: '', url: '' }, { type: 'git' }]) {
    const result = await runWorker('certifyBasic/scm', { ...identity, packageInfo: { repository } })
    assert.deepEqual(result.certData, {})
    assert.equal(result.version, 'any')
  }
  const repository = { type: 'svn', url: 'https://example.test/repo' }
  const result = await runWorker('certifyBasic/scm', { packageInfo: { repository } })
  assert.deepEqual(result.certData, repository)
})

test('SCM gathers remote tags and excludes invalid/prerelease final versions', async () => {
  const { EventEmitter } = require('node:events')
  const refs = new EventEmitter()
  const client = new EventEmitter()
  client.refs = refs
  const tcp = new EventEmitter()
  tcp.destroy = () => {}
  const transportStream = new EventEmitter()
  client.pipe = () => transportStream
  transportStream.pipe = () => {
    setImmediate(() => {
      for (const name of ['refs/heads/main', 'refs/tags/1.0.0', 'refs/tags/v2.0.0', 'refs/tags/v2.0.0^{}', 'refs/tags/3.0.0-beta.1']) refs.emit('data', { name, hash: 'hash' })
      client.emit('end')
    })
    return client
  }
  const { worker } = load('workers/certifyBasic/scm.js', {
    net: { connect: () => tcp }, 'git-fetch-pack': () => client,
    'git-transport-protocol': () => transportStream
  })
  const result = await worker.run({ worker }, {
    packageInfo: { repository: { type: 'git', url: 'git://example.test/repo' } },
    packument: { versions: { '1.0.0': {}, '2.0.0': {}, '3.0.0-beta.1': {}, '4.0.0': {}, invalid: {} } }
  })
  assert.ifError(result.error)
  assert.deepEqual(result.output.certData, {
    type: 'git', url: 'git://example.test/repo', tags: 3, versions: 5,
    finalVersions: 3, taggedVersions: 3, taggedFinalVersions: 2
  })
})
