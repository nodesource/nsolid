#!/usr/bin/env node

// Prepends an N|Solid release section to a changelog file.
//
// The section lists every first-parent commit in <since>..HEAD (the commits
// that landed on the N|Solid base branch plus the upstream merge), in the same
// format as the existing changelog entries.
//
// Usage:
//   nsolid-release-changelog.mjs <changelog> <heading> [<since-ref>]

import { readFileSync, writeFileSync } from 'node:fs';
import { execFileSync } from 'node:child_process';

const [changelogPath, heading, sinceRef] = process.argv.slice(2);
if (!changelogPath || !heading) {
  console.error('Usage: nsolid-release-changelog.mjs <changelog> <heading> [<since-ref>]');
  process.exit(1);
}

const repository = process.env.GITHUB_REPOSITORY || 'nodesource/nsolid';
const repoUrl = `https://github.com/${repository}`;
const hasToken = Boolean(process.env.GH_TOKEN || process.env.GITHUB_TOKEN);

const SKIP_SUBJECTS = [
  /^Working on \d+\.\d+\.\d+/,
  /^\d{4}-\d{2}-\d{2}, Version \S+-nsolid-v\S+/,
];

function git(...args) {
  return execFileSync('git', args, { encoding: 'utf8', maxBuffer: 64 * 1024 * 1024 });
}

function listCommits() {
  const range = sinceRef ? [`${sinceRef}..HEAD`] : ['-1', 'HEAD'];
  const out = git('log', '--first-parent', '--format=%H%x00%an%x00%B%x1e', ...range);
  return out.split('\x1e')
    .map((record) => record.replace(/^\n/, ''))
    .filter(Boolean)
    .map((record) => {
      const [sha, author, body] = record.split('\x00');
      return { sha, author, body: body.trim(), subject: body.trim().split('\n')[0] };
    })
    .filter(({ subject }) => !SKIP_SUBJECTS.some((re) => re.test(subject)));
}

function findPr({ sha, body }) {
  const match = body.match(/^PR-URL: https:\/\/github\.com\/[^/]+\/[^/]+\/pull\/(\d+)/m);
  if (match) return match[1];
  if (!hasToken) return undefined;
  // A commit is usually linked to both the PR that introduced it and to a
  // release PR (`node-vX.Y.Z-nsolid-vA.B.C-release`). Prefer the former, and
  // fall back to the release PR for commits that only exist there.
  const jq = '(map(select(.head.ref | test("-release$") | not)) | sort_by(.number) | .[0].number)' +
    ' // (sort_by(.number) | .[0].number) // empty';
  try {
    const number = execFileSync('gh', [
      'api', `repos/${repository}/commits/${sha}/pulls`, '--jq', jq,
    ], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] }).trim();
    return number || undefined;
  } catch {
    // The commit may not be on GitHub yet (e.g. the upstream merge commit).
    return undefined;
  }
}

function escapeMarkdown(text) {
  return text.replace(/([\\*_])/g, '\\$1');
}

function formatCommit(commit) {
  const short = commit.sha.slice(0, 10);
  const subsystemMatch = commit.subject.match(/^([\w.,/-]+): (.*)$/);
  const subsystem = subsystemMatch ? subsystemMatch[1] : '';
  const message = subsystemMatch ?
    `**${subsystem}**: ${escapeMarkdown(subsystemMatch[2])}` :
    escapeMarkdown(commit.subject);
  const cves = [...commit.body.matchAll(/^CVE-ID: (CVE-\d+-\d+)$/gm)].map((m) => m[1]);
  const cvePrefix = cves.length ? `**(${cves.join(', ')})** ` : '';
  const pr = findPr(commit);
  const prLink = pr ? ` [#${pr}](${repoUrl}/pull/${pr})` : '';
  return {
    subsystem,
    line: `* \\[[\`${short}\`](${repoUrl}/commit/${short})] - ` +
      `${cvePrefix}${message} (${commit.author})${prLink}`,
  };
}

// Group by subsystem, keeping git log order inside each group. Commits without
// a subsystem (the upstream merge) go first.
const lines = listCommits()
  .map(formatCommit)
  .sort((a, b) => (a.subsystem < b.subsystem ? -1 : a.subsystem > b.subsystem ? 1 : 0))
  .map(({ line }) => line);

const section = `## ${heading}\n\n### Commits\n\n${lines.join('\n')}\n\n`;

// Insert before the first release section so the file header
// ("# N|Solid Changelog" and the lint directives) stays on top.
const text = readFileSync(changelogPath, 'utf8');
const firstSection = text.search(/^## /m);
const next = firstSection === -1 ?
  `${text.replace(/\n*$/, '\n\n')}${section}` :
  text.slice(0, firstSection) + section + text.slice(firstSection);
writeFileSync(changelogPath, next.replace(/\n+$/, '\n'));

console.log(`Added ${lines.length} changelog entries to ${changelogPath}`);
