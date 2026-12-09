'use strict'

const { test } = require('node:test')
const assert = require('node:assert/strict')
const scorer = require('../lib/default-scorer')

async function scores (name, data) {
  const result = await scorer.getScores('sample', '1.2.3', [{ name, data }])
  for (const score of result) {
    assert.equal(score.package, 'sample')
    assert.equal(score.version, '1.2.3')
    assert.equal(typeof score.title, 'string')
    assert.equal(score.pass, score.severity === 'NONE')
  }
  return result
}

const hitChecks = {
  eval: ['uses-eval', 'HIGH'],
  dynamicRequire: ['uses-dynamic-require', 'LOW'],
  strictMode: ['missing-strict-mode', 'LOW'],
  unsafeRegex: ['has-unsafe-regexps', 'MEDIUM'],
  deprecatedNodeAPIs: ['uses-deprecated-node-apis', 'MEDIUM'],
  lostCallbackErrs: ['has-lost-callback-errs', 'HIGH'],
  abandonedPromises: ['has-abandoned-promises', 'HIGH'],
  callbackInAsyncFn: ['has-callback-in-async-function', 'MEDIUM'],
  asyncWithoutAwait: ['has-async-without-await', 'LOW']
}
for (const [name, [scoreName, severity]] of Object.entries(hitChecks)) {
  test(`${name}: clean code passes and each hit gets its own score`, async () => {
    const clean = await scores(name, { hits: [] })
    assert.equal(clean.length, 1)
    assert.equal(clean[0].name, scoreName)
    assert.equal(clean[0].pass, true)
    const hits = [
      { locations: ['a.js:1'], message: 'first' },
      { locations: ['b.js:2', 'b.js:3'], message: 'second' }
    ]
    const result = await scores(name, { hits })
    assert.equal(result.length, 2)
    result.forEach((score, i) => {
      assert.equal(score.severity, severity)
      assert.deepEqual(score.data.locations, hits[i].locations)
      assert.ok(score.title.includes(hits[i].locations[0]))
    })
    if (name !== 'lostCallbackErrs') assert.equal((await scores(name, {}))[0].pass, true)
  })
}

test('all certification names are exposed; unknown certifications are ignored', async () => {
  assert.deepEqual(new Set(scorer.getCertNames()), new Set([
    'deprecated', 'readme', 'diskUsage', 'license', 'scm', 'installScripts', ...Object.keys(hitChecks)
  ]))
  assert.deepEqual(await scorer.getScores('sample', '1', [{ name: 'unknown', data: {} }]), [])
  assert.deepEqual(await scorer.getScores('sample', '1', []), [])
})

test('deprecation scores include the deprecation message', async () => {
  assert.equal((await scores('deprecated', { deprecated: false }))[0].pass, true)
  const [result] = await scores('deprecated', { deprecated: true, deprecationInfo: 'use new-package' })
  assert.equal(result.severity, 'HIGH')
  assert.match(result.title, /use new-package/)
})

for (const [data, severity] of [
  [{}, 'HIGH'], [{ original: 'bad', corrected: null }, 'HIGH'],
  [{ original: 'MIT', corrected: 'MIT' }, 'NONE'],
  [{ original: 'GPL-3.0', corrected: 'GPL-3.0' }, 'MEDIUM'],
  [{ original: 'Zlib', corrected: 'Zlib' }, 'MEDIUM'],
  [{ original: 'bad', corrected: 'invalid expression' }, 'MEDIUM']
]) {
  test(`license policy: ${JSON.stringify(data)}`, async () => {
    const [result] = await scores('license', data)
    assert.equal(result.group, 'compliance')
    assert.equal(result.severity, severity)
    assert.deepEqual(result.data, { spdx: data.corrected })
  })
}

test('missing readme produces only an existence score', async () => {
  const result = await scores('readme', { hasReadme: false })
  assert.equal(result.length, 1)
  assert.equal(result[0].severity, 'MEDIUM')
})
for (const [size, severity] of [[0, 'MEDIUM'], [500, 'MEDIUM'], [501, 'LOW'], [1000, 'LOW'], [1001, 'NONE']]) {
  test(`readme size boundary ${size}`, async () => {
    const result = await scores('readme', { hasReadme: true, size })
    assert.equal(result.length, 2)
    assert.equal(result[0].pass, true)
    assert.equal(result[1].severity, severity)
  })
}
for (const [size, severity] of [[19999, 'NONE'], [20000, 'LOW'], [49999, 'LOW'], [50000, 'MEDIUM'], [99999, 'MEDIUM'], [100000, 'HIGH'], [999999, 'HIGH'], [1000000, 'CRITICAL']]) {
  test(`disk size boundary ${size}`, async () => {
    const result = await scores('diskUsage', { expandedSize: size, fileCount: 1, dirCount: 1 })
    assert.equal(result.length, 3)
    assert.equal(result[0].severity, severity)
    assert.equal(result[1].pass, true)
    assert.equal(result[2].pass, true)
  })
}
for (const [fileCount, dirCount, expected] of [[99, 19, 'NONE'], [100, 20, 'MEDIUM']]) {
  test(`file and directory boundaries ${fileCount}/${dirCount}`, async () => {
    const result = await scores('diskUsage', { expandedSize: 1, fileCount, dirCount })
    assert.equal(result[1].severity, expected)
    assert.equal(result[2].severity, expected)
  })
}

test('SCM requires type and URL; non-git repositories need no tags', async () => {
  assert.equal((await scores('scm', {}))[0].severity, 'HIGH')
  const result = await scores('scm', { type: 'svn', url: 'https://example.test/repo' })
  assert.equal(result.length, 1)
  assert.equal(result[0].pass, true)
})
for (const [finalVersions, taggedFinalVersions, pass] of [[0, 0, false], [3, 0, false], [3, 1, true], [10, 8, false], [10, 9, true]]) {
  test(`git tag coverage ${taggedFinalVersions}/${finalVersions}`, async () => {
    const result = await scores('scm', { type: 'git', url: 'git://example.test/repo', finalVersions, taggedFinalVersions })
    assert.equal(result.length, 2)
    assert.equal(result[1].pass, pass)
  })
}

test('install-script scores ignore ordinary scripts and flag install hooks and gyp', async () => {
  for (const scriptsOfNote of [[], ['test', 'start'], ['preinstall'], ['install', 'postinstall', 'uninstall']]) {
    const result = await scores('installScripts', { installScripts: true, scriptsOfNote, hasGypFile: true })
    assert.equal(result[0].pass, !scriptsOfNote.some(name => /install/.test(name)))
    assert.equal(result[1].severity, 'CRITICAL')
  }
  const result = await scores('installScripts', { installScripts: false, hasGypFile: false })
  assert.equal(result.every(score => score.pass), true)
})
