// The Developer ID app's provisioning profile and entitlements, for package.sh.
// macOS gives an app its Apple app identifier (one-time codes from Messages and Mail, passkeys) only from a Developer ID
// signature whose restricted entitlements a Developer ID provisioning profile embedded in the app grants; an app that
// claims a restricted entitlement its profile lacks does not launch. So the outer app gets Chromium's own entitlements
// plus Rio's (chromium/clu/app/app-entitlements-clu.plist), each restricted one only when the profile grants it.
//
//   node entitlements.mjs profile <decoded.plist> --team T --bundle-id B --cert-sha1 H
//       checks a profile decoded with `security cms -D` against the identity whose certificate has SHA-1 H; prints its
//       application-identifier
//   node entitlements.mjs merge --chromium <plist> --clu <template> --profile <decoded.plist> --team T --bundle-id B --cert-sha1 H --out <plist>
//       writes the outer app's entitlements; prints each restricted entitlement left out, one per line
//   node entitlements.mjs team <framework binary> --team T --bundle-id B
//       checks the team compiled into Chromium's Touch ID keychain group (MAC_TEAM_IDENTIFIER_STRING) is T
//   node entitlements.mjs signed --entitlements <xml> --profile <decoded.plist> --cert <leaf.der> --binary <framework binary> --team T --bundle-id B
//       checks a signed app: its entitlements, embedded profile, signing certificate and compiled team agree
import { createHash } from 'node:crypto'
import { execFileSync } from 'node:child_process'
import { readFileSync, writeFileSync } from 'node:fs'
import { argv, exit, stderr, stdout } from 'node:process'
import { fileURLToPath } from 'node:url'

const TEAM_RE = /^[A-Z0-9]{10}$/
const BUNDLE_RE = /^[A-Za-z0-9-]+(\.[A-Za-z0-9-]+)+$/

/** The team of a "Developer ID Application: Name (TEAMID1234)" identity, or ''. */
export function teamOf(identity) {
  const m = /\(([A-Z0-9]{10})\)$/.exec(String(identity ?? '').trim())
  return m ? m[1] : ''
}

function plutil(args, input) {
  return execFileSync('plutil', args, { encoding: 'utf8', input, stdio: ['pipe', 'pipe', 'pipe'] })
}

function extract(key, format, file) {
  try {
    return plutil(['-extract', key, format, '-o', '-', file])
  } catch {
    return null
  }
}

/** The SHA-1 of DER bytes, as `security find-identity` and `find-certificate -Z` print it. */
export function sha1(bytes) {
  return createHash('sha1').update(bytes).digest('hex').toUpperCase()
}

/** A decoded profile's DeveloperCertificates as SHA-1s; plutil prints each <data> as base64, and the array as its count. */
function certificates(file) {
  const count = Number(extract('DeveloperCertificates', 'raw', file)?.trim())
  if (!Number.isInteger(count) || count < 0 || count > 100) return []
  const out = []
  for (let i = 0; i < count; i++) {
    const b64 = extract(`DeveloperCertificates.${i}`, 'raw', file)?.trim() ?? ''
    if (/^[A-Za-z0-9+/=\s]+$/.test(b64)) out.push(sha1(Buffer.from(b64, 'base64')))
  }
  return out
}

/**
 * A decoded profile's fields: { appId, teams, expires (Date or null), entitlements, allDevices, listsDevices, certs }.
 * Junk fields come back empty.
 */
export function readProfile(file) {
  const json = (key) => {
    const text = extract(key, 'json', file)
    try {
      return text === null ? null : JSON.parse(text)
    } catch {
      return null
    }
  }
  const entitlements = json('Entitlements')
  const teams = json('TeamIdentifier')
  const expiresText = extract('ExpirationDate', 'raw', file)?.trim() ?? ''
  const expires = expiresText ? new Date(expiresText) : null
  return {
    appId: typeof entitlements?.['com.apple.application-identifier'] === 'string' ? entitlements['com.apple.application-identifier'] : '',
    teams: Array.isArray(teams) ? teams.filter((t) => typeof t === 'string') : [],
    expires: expires && !Number.isNaN(expires.getTime()) ? expires : null,
    entitlements: entitlements && typeof entitlements === 'object' && !Array.isArray(entitlements) ? entitlements : {},
    allDevices: extract('ProvisionsAllDevices', 'raw', file)?.trim() === 'true',
    listsDevices: extract('ProvisionedDevices', 'raw', file) !== null,
    certs: certificates(file)
  }
}

/**
 * Why the profile cannot sign this app as <team>.<bundleId> with the certificate whose SHA-1 is certSha1, or '' when it
 * can. macOS launches an app with restricted entitlements only under a Developer ID profile (ProvisionsAllDevices, no
 * device list) that lists the signing certificate; codesign, notarization and spctl never test that, so this does.
 */
export function profileProblem(profile, { team, bundleId, certSha1, now = new Date() }) {
  if (!TEAM_RE.test(team ?? '')) return `the signing identity names no team ('${team ?? ''}')`
  if (!BUNDLE_RE.test(bundleId ?? '')) return `bad bundle id '${bundleId ?? ''}'`
  if (profile.teams.length === 0) return 'the profile names no team'
  if (!profile.teams.includes(team)) return `the profile is for the team ${profile.teams.join(', ')}, the identity's is ${team}`
  if (profile.appId !== `${team}.${bundleId}`) return `the profile is for the App ID '${profile.appId}', not ${team}.${bundleId}`
  if (!profile.expires) return 'the profile has no expiration date'
  if (profile.expires.getTime() <= now.getTime()) return `the profile expired on ${profile.expires.toISOString()}`
  if (profile.listsDevices) return 'the profile lists devices (a development or ad hoc profile), not a Developer ID one'
  if (!profile.allDevices) return 'the profile is not a Developer ID profile (no ProvisionsAllDevices)'
  if (!/^[0-9A-F]{40}$/i.test(certSha1 ?? '')) return `no signing certificate SHA-1 to compare with the profile ('${certSha1 ?? ''}')`
  if (!profile.certs.includes(certSha1.toUpperCase())) {
    return `the profile does not list the signing certificate ${certSha1.toUpperCase()} (it lists ${profile.certs.join(', ') || 'none'})`
  }
  return ''
}

/**
 * The teams compiled in front of "<bundleId>.webauthn" in a binary: Chromium's Touch ID keychain group is
 * MAC_TEAM_IDENTIFIER_STRING "." MAC_BUNDLE_IDENTIFIER_STRING ".webauthn" (chrome_web_authentication_delegate.cc).
 * A build with no MAC_TEAM_ID gives ''.
 */
export function compiledTeams(bytes, bundleId) {
  const needle = Buffer.from(`.${bundleId}.webauthn\0`)
  const teams = new Set()
  for (let at = bytes.indexOf(needle); at !== -1; at = bytes.indexOf(needle, at + 1)) {
    let start = at
    while (start > 0 && start > at - 64 && /[A-Z0-9]/.test(String.fromCharCode(bytes[start - 1]))) start--
    teams.add(bytes.subarray(start, at).toString('latin1'))
  }
  return [...teams]
}

/** Why the binary's compiled Touch ID group is not <team>.<bundleId>.webauthn, or ''. */
export function compiledTeamProblem(bytes, { team, bundleId }) {
  const teams = compiledTeams(bytes, bundleId)
  if (teams.length === 0) return `the binary has no Touch ID keychain group for ${bundleId}`
  if (teams.length !== 1 || teams[0] !== team) {
    return `the binary's Touch ID keychain group is for the team '${teams.join("', '")}', not ${team}: build with the Developer ID set up (MAC_TEAM_ID)`
  }
  return ''
}

/** Why a signed app's entitlements, embedded profile and signing certificate do not agree, or ''. */
export function signedProblem({ entitlements, profile, certSha1, team, bundleId, now = new Date() }) {
  const problem = profileProblem(profile, { team, bundleId, certSha1, now })
  if (problem) return `the embedded profile: ${problem}`
  const appId = `${team}.${bundleId}`
  if (entitlements['com.apple.application-identifier'] !== appId) {
    return `the app is signed with the application identifier '${entitlements['com.apple.application-identifier'] ?? ''}', not ${appId}`
  }
  const ungranted = Object.entries(entitlements).filter(([key, value]) => isRestricted(key) && !grants(profile.entitlements[key], value))
  if (ungranted.length) return `the app is signed with ${ungranted.map(([k]) => k).join(', ')}, which the embedded profile does not grant`
  return ''
}

/** Entitlements macOS honors only when the embedded profile grants them. */
export function isRestricted(key) {
  return key === 'com.apple.application-identifier' || key === 'keychain-access-groups' || key.startsWith('com.apple.developer.')
}

// A profile value grants a wanted one when it is the same, or a pattern ending in '*' (TEAMID1234.*) that covers it.
function covers(pattern, value) {
  if (typeof pattern !== 'string' || typeof value !== 'string') return pattern === value
  return pattern.endsWith('*') ? value.startsWith(pattern.slice(0, -1)) : pattern === value
}

function grants(have, want) {
  if (have === undefined) return false
  if (Array.isArray(want)) return want.every((w) => (Array.isArray(have) ? have : [have]).some((h) => covers(h, w)))
  if (want === true) return have === true
  return (Array.isArray(have) ? have : [have]).some((h) => covers(h, want))
}

/** The entitlements an ad-hoc signature may keep: every one but the restricted ones (use_test_bundle_id in common.sh). */
export function unrestrictedEntitlements(entitlements) {
  return Object.fromEntries(Object.entries(entitlements).filter(([key]) => !isRestricted(key)))
}

/** Chromium's entitlements plus Rio's, each restricted one only when the profile grants it: { entitlements, dropped }. */
export function mergeEntitlements(chromium, clu, granted) {
  const entries = Object.entries({ ...chromium, ...clu })
  const kept = entries.filter(([key, value]) => !isRestricted(key) || grants(granted?.[key], value))
  return { entitlements: Object.fromEntries(kept), dropped: entries.filter((e) => !kept.includes(e)).map(([key]) => key) }
}

/** An entitlements plist as an object, with the template's ${CHROMIUM_TEAM_ID} and ${CHROMIUM_BUNDLE_ID} filled in. */
export function readEntitlements(file, { team, bundleId }) {
  const text = readFileSync(file, 'utf8').replaceAll('${CHROMIUM_TEAM_ID}', team).replaceAll('${CHROMIUM_BUNDLE_ID}', bundleId)
  const parsed = JSON.parse(plutil(['-convert', 'json', '-o', '-', '-'], text))
  if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) throw new Error(`${file} is not an entitlements dictionary`)
  return parsed
}

function writePlist(file, object) {
  writeFileSync(file, plutil(['-convert', 'xml1', '-o', '-', '-'], JSON.stringify(object)))
}

function options(args) {
  const o = {}
  for (let i = 0; i < args.length; i += 2) {
    if (!args[i].startsWith('--') || args[i + 1] === undefined) throw new Error(`bad argument '${args[i]}'`)
    o[args[i].slice(2)] = args[i + 1]
  }
  return o
}

function main([command, ...rest]) {
  if (command === 'profile') {
    const [file, ...more] = rest
    const o = options(more)
    const profile = readProfile(file)
    const problem = profileProblem(profile, { team: o.team, bundleId: o['bundle-id'], certSha1: o['cert-sha1'] })
    if (problem) throw new Error(problem)
    stdout.write(`${profile.appId}\n`)
    return
  }
  if (command === 'team') {
    const [file, ...more] = rest
    const o = options(more)
    const problem = compiledTeamProblem(readFileSync(file), { team: o.team, bundleId: o['bundle-id'] })
    if (problem) throw new Error(problem)
    return
  }
  if (command === 'signed') {
    const o = options(rest)
    for (const k of ['entitlements', 'profile', 'cert', 'binary', 'team', 'bundle-id']) if (!o[k]) throw new Error(`signed needs --${k}`)
    const ids = { team: o.team, bundleId: o['bundle-id'] }
    const entitlements = JSON.parse(plutil(['-convert', 'json', '-o', '-', o.entitlements]))
    const problem =
      signedProblem({ entitlements, profile: readProfile(o.profile), certSha1: sha1(readFileSync(o.cert)), ...ids }) ||
      compiledTeamProblem(readFileSync(o.binary), ids)
    if (problem) throw new Error(problem)
    return
  }
  if (command === 'unrestricted') {
    // An app's entitlements (codesign -d --entitlements - --xml; empty when it has none) without the restricted ones.
    const o = options(rest)
    for (const k of ['in', 'out']) if (!o[k]) throw new Error(`unrestricted needs --${k}`)
    const text = readFileSync(o.in, 'utf8')
    const parsed = text.trim() ? JSON.parse(plutil(['-convert', 'json', '-o', '-', '-'], text)) : {}
    if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) throw new Error(`${o.in} is not an entitlements dictionary`)
    writePlist(o.out, unrestrictedEntitlements(parsed))
    return
  }
  if (command === 'merge') {
    const o = options(rest)
    for (const k of ['chromium', 'clu', 'profile', 'team', 'bundle-id', 'cert-sha1', 'out']) if (!o[k]) throw new Error(`merge needs --${k}`)
    const ids = { team: o.team, bundleId: o['bundle-id'] }
    const profile = readProfile(o.profile)
    const problem = profileProblem(profile, { ...ids, certSha1: o['cert-sha1'] })
    if (problem) throw new Error(problem)
    const { entitlements, dropped } = mergeEntitlements(readEntitlements(o.chromium, ids), readEntitlements(o.clu, ids), profile.entitlements)
    writePlist(o.out, entitlements)
    for (const k of dropped) stdout.write(`${k}\n`)
    return
  }
  throw new Error(`unknown command '${command ?? ''}'`)
}

if (argv[1] && fileURLToPath(import.meta.url) === argv[1]) {
  try {
    main(argv.slice(2))
  } catch (e) {
    stderr.write(`entitlements.mjs: error: ${e instanceof Error ? e.message : e}\n`)
    exit(1)
  }
}
