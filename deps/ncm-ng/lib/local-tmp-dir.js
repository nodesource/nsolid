'use strict'

const { mkdir } = require('node:fs/promises')

module.exports = localTmp

async function localTmp (tmpPath) {
  try {
    await mkdir(tmpPath, { recursive: true })
  } catch (_) {}

  return { tmpPath, tmpCleanupFn: () => {} }
}
