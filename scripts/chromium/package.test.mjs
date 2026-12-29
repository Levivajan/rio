// Packaging and updates without a Chromium build: the Sparkle pin, sparkle.mjs (keys,
// signatures, the appcast, the loopback feed server), package.sh's checks and plans, on macOS a real ad-hoc package of
// a stand-in app when the pinned Sparkle is already fetched, and the self-signed mode of sign-dev.sh and package.sh
// with a throwaway identity. The update itself from one package to a newer one is scripts/chromium/update-smoke.sh (it
// runs Sparkle's installer, so it stays out of the unit run).
import { execFileSync, spawnSync } from 'node:child_process'
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from 'node:fs'
import { request } from 'node:http'
import { tmpdir } from 'node:os'
import { join, resolve } from 'node:path'
import { afterAll, beforeAll, describe, expect, it } from 'vitest'
import { compiledTeamProblem, compiledTeams, isRestricted, mergeEntitlements, profileProblem, readProfile, sha1, signedProblem, teamOf, unrestrictedEntitlements } from './entitlements.mjs'
import { appcastItem, appcastItems, buildAppcast, createFeedServer, feedShortVersion, isAllowedFeedUrl, keygen, publicKeyOf, readSeed, signBytes, verifyBytes } from './sparkle.mjs'

const REPO = resolve('.')
const SCRIPTS = join(REPO, 'scripts', 'chromium')
const MAC = process.platform === 'darwin'
const PIN = Object.fromEntries(
  readFileSync(join(REPO, 'chromium', 'sparkle.pin'), 'utf8').split('\n').filter((l) => /^[a-z0-9]+=/.test(l)).map((l) => [l.slice(0, l.indexOf('=')), l.slice(l.indexOf('=') + 1)])
)
const SPARKLE_CACHED = existsSync(join(REPO, 'out', 'sparkle', PIN.version ?? '', '.verified'))
const shellcheck = [process.env.SHELLCHECK, ...(process.env.PATH ?? '').split(':').map((d) => join(d, 'shellcheck'))].find((p) => p && existsSync(p))

let tmp = ''
beforeAll(() => {
  tmp = mkdtempSync(join(tmpdir(), 'clu-package-test-'))
})
afterAll(() => {
  rmSync(tmp, { recursive: true, force: true })
})

/** A stand-in Rio.app: Apple's true(1) as an arm64 executable and Rio's Info.plist keys. */
function standIn(dir, { id = 'org.example.rio.sparkle-smoke', version = '8127.18', short = '158.0.8127.18', min = '12.0', argsGn } = {}) {
  const app = join(dir, 'Rio.app')
  mkdirSync(join(app, 'Contents', 'MacOS'), { recursive: true })
  copyFileSync('/usr/bin/true', join(app, 'Contents', 'MacOS', 'Rio'))
  const keys = { CFBundleExecutable: 'Rio', CFBundleIdentifier: id, CFBundleName: 'Rio', CFBundlePackageType: 'APPL', CFBundleShortVersionString: short, CFBundleVersion: version, LSMinimumSystemVersion: min }
  const body = Object.entries(keys).map(([k, v]) => `<key>${k}</key><string>${v}</string>`).join('')
  writeFileSync(join(app, 'Contents', 'Info.plist'), `<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>${body}</dict></plist>`)
  if (argsGn) writeFileSync(join(dir, 'args.gn'), argsGn)
  return app
}

/** package.sh with no configuration but `env`; { status, out }. */
function pkg(args, env = {}) {
  const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
  const r = spawnSync(join(SCRIPTS, 'package.sh'), args, { cwd: REPO, env: { ...base, CLU_PACKAGE_ENV: join(tmp, 'none.env'), ...env }, encoding: 'utf8', timeout: 120_000 })
  return { status: r.status, out: `${r.stdout}${r.stderr}` }
}

describe('Sparkle pin', () => {
  it('names a release asset of Sparkle on GitHub with its published SHA-256', () => {
    expect(PIN.version).toMatch(/^\d+\.\d+\.\d+$/)
    expect(PIN.url).toBe(`https://github.com/sparkle-project/Sparkle/releases/download/${PIN.version}/Sparkle-${PIN.version}.tar.xz`)
    expect(PIN.sha256).toMatch(/^[0-9a-f]{64}$/)
    expect(PIN.commit).toMatch(/^[0-9a-f]{40}$/)
  })

  it.runIf(SPARKLE_CACHED)('keeps a fetched copy only when it matches the pin', () => {
    expect(readFileSync(join(REPO, 'out', 'sparkle', PIN.version, '.verified'), 'utf8').trim()).toBe(PIN.sha256)
    const r = spawnSync(join(SCRIPTS, 'fetch-sparkle.sh'), ['--offline'], { encoding: 'utf8' })
    expect(r.status).toBe(0)
    expect(existsSync(join(r.stdout.trim(), 'Sparkle.framework', 'Versions', 'B', 'Sparkle'))).toBe(true)
  })
})

describe('sparkle.mjs keys and signatures', () => {
  it('writes a 32-byte seed Sparkle reads, never over an existing key, and signs what Sparkle verifies', () => {
    const file = join(tmp, 'key')
    const pub = keygen(file)
    expect(statSync(file).mode & 0o777).toBe(0o600)
    expect(() => keygen(file)).toThrow(/never overwrites/)
    const seed = readSeed(file)
    expect(seed).toHaveLength(32)
    expect(publicKeyOf(seed)).toBe(pub)
    expect(Buffer.from(pub, 'base64')).toHaveLength(32)
    const bytes = Buffer.from('an update archive')
    const sig = signBytes(seed, bytes)
    expect(verifyBytes(pub, bytes, sig)).toBe(true)
    expect(verifyBytes(pub, Buffer.from('an update archivE'), sig)).toBe(false)
  })

  it('matches the Ed25519 test vector Sparkle and RFC 8032 use', () => {
    // RFC 8032 section 7.1, test 1: the empty message.
    const file = join(tmp, 'rfc')
    writeFileSync(file, Buffer.from('9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60', 'hex').toString('base64'))
    const seed = readSeed(file)
    expect(Buffer.from(publicKeyOf(seed), 'base64').toString('hex')).toBe('d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a')
    expect(Buffer.from(signBytes(seed, Buffer.alloc(0)), 'base64').toString('hex')).toBe(
      'e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b'
    )
  })

  it('refuses junk key files', () => {
    const write = (name, text) => {
      const f = join(tmp, name)
      writeFileSync(f, text)
      return f
    }
    expect(() => readSeed(join(tmp, 'missing'))).toThrow(/no key file/)
    expect(() => readSeed(write('notb64', 'not base64!'))).toThrow(/not base64/)
    expect(() => readSeed(write('short', Buffer.alloc(31).toString('base64')))).toThrow(/31 bytes/)
    expect(() => readSeed(write('legacy', Buffer.alloc(96).toString('base64')))).toThrow(/old 96-byte/)
    expect(verifyBytes('AAAA', Buffer.from('x'), 'AAAA')).toBe(false)
  })
})

describe('sparkle.mjs feed rules and appcast', () => {
  it.each([
    ['https://updates.example/clu/appcast.xml', true],
    ['http://127.0.0.1:47811/appcast.xml', true],
    ['http://localhost:8000/appcast.xml', true],
    ['http://[::1]:8000/appcast.xml', true],
    ['http://updates.example/appcast.xml', false],
    ['http://127.0.0.2/appcast.xml', false],
    ['http://foo.localhost/appcast.xml', false],
    ['file:///tmp/appcast.xml', false],
    ['javascript:alert(1)', false],
    ['https://user:pw@updates.example/a.xml', false],
    ['https://updates.example/a.xml#x', false],
    ['not a url', false],
    [`https://updates.example/${'a'.repeat(2048)}`, false]
  ])('%s is allowed: %s', (url, allowed) => {
    expect(isAllowedFeedUrl(url)).toBe(allowed)
  })

  const sig = Buffer.alloc(64, 7).toString('base64')
  const item = (over = {}) =>
    appcastItem({ version: '8127.19', short: '158.0.8127.19', minSystem: '12.0', url: 'https://updates.example/Rio-158.0.8127.19.zip', length: 1234, signature: sig, date: new Date(0), ...over })

  it('writes the item Sparkle reads, escaping the URL', () => {
    const xml = item({ url: 'https://updates.example/a.zip?x=1&y="2"' })
    expect(xml).toContain('<sparkle:version>8127.19</sparkle:version>')
    expect(xml).toContain('<sparkle:shortVersionString>158.0.8127.19 from 1970-01-01 0000 UTC</sparkle:shortVersionString>')
    expect(xml).toContain('<title>Rio 158.0.8127.19 from 1970-01-01 0000 UTC</title>')
    expect(xml).toContain('<sparkle:minimumSystemVersion>12.0</sparkle:minimumSystemVersion>')
    expect(xml).toContain('url="https://updates.example/a.zip?x=1&amp;y=&quot;2&quot;" length="1234"')
    expect(xml).toContain(`sparkle:edSignature="${sig}"`)
  })

  // One feed value has to read well on every installed build. Each mirror is that build's
  // display code: 1250 to 1341 (clu_update_rules.cc) show CleanUpdateVersion(short) and hide a
  // closed card for that string; 1360 and 1373 (UpdateDisplayVersion) show it with " (build N)";
  // later builds (UpdateDisplayVersion here) show its first word with the build.
  const clean = (raw) => {
    const t = raw.replace(/^[ \t\n\v\f\r]+|[ \t\n\v\f\r]+$/g, '')
    return t.length > 0 && t.length <= 64 && /^[0-9A-Za-z.+\-_ ]+$/.test(t) ? t : null
  }
  const numberOf = (build) => {
    const key = clean(build)
    const n = key ? key.slice(key.lastIndexOf('.') + 1) : ''
    return /^\d+$/.test(n) ? n : ''
  }
  const shownBy1341 = (short) => clean(short)
  const shownBy1373 = (short, build) => {
    const shown = clean(short)
    const n = numberOf(build)
    if (!n) return shown
    return shown ? `${shown} (build ${n})` : `build ${n}`
  }
  const shownNow = (short, build) => {
    let shown = clean(short)
    const n = numberOf(build)
    if (!n) return shown
    if (shown === `build ${n}`) shown = null
    else if (shown && /^\d/.test(shown) && shown.includes(' ')) shown = shown.slice(0, shown.indexOf(' '))
    return shown ? `${shown} (build ${n})` : `build ${n}`
  }
  const shortOf = (xml) => xml.match(/<sparkle:shortVersionString>(.*)<\/sparkle:shortVersionString>/)[1]

  it('writes a short version every installed build shows sensibly', () => {
    const a = shortOf(item({ version: '8127.18.1380', short: '158.0.8127.18', date: new Date('2026-11-11T23:30:41Z') }))
    const b = shortOf(item({ version: '8127.18.1381', short: '158.0.8127.18', date: new Date('2026-11-12T01:05:00Z') }))
    expect(a).toBe('158.0.8127.18 from 2026-11-11 2330 UTC')
    expect(feedShortVersion('158.0.8127.18', new Date('2026-11-11T23:30:41Z'))).toBe(a)

    // 1250 to 1341: shown whole, and each build's string differs from the last and from what those builds stored.
    expect(shownBy1341(a)).toBe('158.0.8127.18 from 2026-11-11 2330 UTC')
    expect(shownBy1341(b)).not.toBe(shownBy1341(a))
    expect(shownBy1341(a)).not.toBe('158.0.8127.18')
    // 1360 and 1373: the build once.
    const old = shownBy1373(a, '8127.18.1380')
    expect(old).toBe('158.0.8127.18 from 2026-11-11 2330 UTC (build 1380)')
    expect(old.match(/1380/g)).toHaveLength(1)
    expect(old.match(/build/g)).toHaveLength(1)
    // This build and later ones: the version and the build.
    expect(shownNow(a, '8127.18.1380')).toBe('158.0.8127.18 (build 1380)')
    expect(shownNow('158.0.8127.18 build 1360', '8127.18.1360')).toBe('158.0.8127.18 (build 1360)')
    expect(shownNow('158.0.8127.18', '8127.18.1322')).toBe('158.0.8127.18 (build 1322)')
  })

  it('refuses a junk publish date', () => {
    expect(() => item({ date: new Date('nope') })).toThrow(/publish date/)
  })

  it.each([
    [{ version: '8127.19<' }, /bad version/],
    [{ short: '' }, /bad short version/],
    [{ minSystem: 'twelve' }, /minimum system/],
    [{ url: 'http://updates.example/a.zip' }, /https/],
    [{ length: 0 }, /length/],
    [{ length: 1.5 }, /length/],
    [{ signature: 'nope' }, /signature/]
  ])('refuses junk: %o', (over, error) => {
    expect(() => item(over)).toThrow(error)
  })

  it('puts the new release first, replaces the same version, keeps at most N, and drops junk items', () => {
    const one = buildAppcast(item({ version: '8127.18', short: '158.0.8127.18' }), '8127.18')
    const two = buildAppcast(item(), '8127.19', one)
    expect(appcastItems(two).map((i) => i.version)).toEqual(['8127.19', '8127.18'])
    const again = buildAppcast(item({ length: 99 }), '8127.19', two)
    expect(appcastItems(again).map((i) => i.version)).toEqual(['8127.19', '8127.18'])
    expect(again).toContain('length="99"')
    expect(appcastItems(buildAppcast(item(), '8127.19', two, 1)).map((i) => i.version)).toEqual(['8127.19'])
    const junk = `${two}<item><sparkle:version>x<script></sparkle:version></item><item>no version</item>`
    expect(appcastItems(junk).map((i) => i.version)).toEqual(['8127.19', '8127.18'])
    expect(two).toMatch(/^<\?xml version="1.0" encoding="utf-8"\?>\n<rss version="2.0" xmlns:sparkle="http:\/\/www.andymatuschak.org\/xml-namespaces\/sparkle">/)
  })
})

describe('sparkle.mjs feed server', () => {
  let server
  let port = 0
  const lines = []
  const get = (path, method = 'GET') =>
    new Promise((done, fail) => {
      const req = request({ host: '127.0.0.1', port, path, method }, (res) => {
        let body = ''
        res.on('data', (c) => (body += c))
        res.on('end', () => done({ status: res.statusCode, body }))
      })
      req.on('error', fail)
      req.end()
    })

  beforeAll(async () => {
    const root = join(tmp, 'feed')
    mkdirSync(join(root, 'sub'), { recursive: true })
    writeFileSync(join(root, 'appcast.xml'), '<rss/>')
    writeFileSync(join(root, '.hidden'), 'secret')
    writeFileSync(join(tmp, 'outside.txt'), 'outside')
    server = createFeedServer(root, (l) => lines.push(l))
    await new Promise((done) => server.listen(0, '127.0.0.1', done))
    port = server.address().port
  })
  afterAll(() => new Promise((done) => server.close(done)))

  it('listens on 127.0.0.1 only and serves files inside its root', async () => {
    expect(server.address().address).toBe('127.0.0.1')
    expect(await get('/appcast.xml')).toEqual({ status: 200, body: '<rss/>' })
    expect((await get('/appcast.xml', 'HEAD')).status).toBe(200)
    expect(lines).toContain('GET /appcast.xml 200')
  })

  it.each([
    ['/../outside.txt', 404],
    ['/%2e%2e/outside.txt', 404],
    ['/sub/..%2f..%2foutside.txt', 404],
    ['/.hidden', 404],
    ['/sub', 404],
    ['/missing.zip', 404],
    ['/%E0%A4%A', 400]
  ])('refuses %s with %i', async (path, status) => {
    expect((await get(path)).status).toBe(status)
  })

  it('answers only GET and HEAD', async () => {
    expect((await get('/appcast.xml', 'POST')).status).toBe(405)
  })
})

describe.runIf(MAC)('package.sh checks and plans', () => {
  it('plans an ad-hoc package without configuration and refuses nothing', () => {
    const app = standIn(join(tmp, 'plan-adhoc'))
    const r = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'])
    expect(r.out).toContain('signature: ad-hoc')
    expect(r.out).toContain('no feed configured, so this package never checks')
    expect(r.out).toContain('codesign --force --sign -')
    expect(r.out).toContain('+ layout: osascript -l JavaScript dmg-background.js (1x, 2x); tiffutil -cathidpicheck')
    expect(r.out).toContain('pip install --require-hashes -r dmg-requirements.txt; dmgbuild -s dmg-settings.py')
    expect(r.out).toContain('Rio at 160,210, Applications at 480,210')
    expect(r.out).toContain('+ hdiutil verify')
    expect(r.out).not.toContain('notarytool')
    expect(r.out).not.toContain('would refuse')
    expect(r.status).toBe(0)
    expect(existsSync(join(tmp, 'plan-out'))).toBe(false)
  })

  it('refuses up front when no python3 on PATH is 3.10 or later, which dmgbuild needs', () => {
    const app = standIn(join(tmp, 'plan-old-python'))
    // Stand-ins shadow every python3 name with the Command Line Tools' 3.9.6.
    const bin = join(tmp, 'old-python-bin')
    mkdirSync(bin, { recursive: true })
    for (const name of ['python3', 'python3.10', 'python3.11', 'python3.12', 'python3.13', 'python3.14']) {
      writeFileSync(join(bin, name), '#!/bin/sh\n[ "$1" = -V ] && { echo "Python 3.9.6"; exit 0; }\nexit 1\n', { mode: 0o755 })
    }
    const r = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], { PATH: `${bin}:${process.env.PATH}` })
    expect(r.out).toContain('would refuse: the install window needs Python 3.10 or later for dmgbuild, and python3 on PATH is Python 3.9.6')
    expect(r.status).not.toBe(0)
    expect(existsSync(join(tmp, 'plan-out'))).toBe(false)
  })

  it('plans a Developer ID package through Chromium signing and notarytool, refusing what is missing', () => {
    const app = standIn(join(tmp, 'plan-devid'))
    const r = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], {
      CLU_SIGN_IDENTITY: 'Developer ID Application: Example Test (TEAMID1234)',
      CLU_NOTARY_PROFILE: 'clu-notary'
    })
    expect(r.out).toContain('sign_chrome.py')
    expect(r.out).toContain('--identity')
    expect(r.out).toContain("xcrun notarytool submit Rio.zip --keychain-profile 'clu-notary' --wait")
    expect(r.out).toContain('xcrun stapler staple')
    expect(r.out).toContain('-o runtime --timestamp')
    // sign_chrome.py signs without --force, so the staged copy loses earlier signatures first.
    expect(r.out.indexOf('codesign --remove-signature')).toBeGreaterThan(-1)
    expect(r.out.indexOf('codesign --remove-signature')).toBeLessThan(r.out.indexOf('+ python3'))
    expect(r.out).toMatch(/--identifier org\.example\.rio\.rio-ai .*Contents\/Helpers\/rio-ai/)
    expect(r.out).toMatch(/--identifier org\.example\.rio\.rio-translate .*Contents\/Helpers\/rio-translate/)
    expect(r.out).toMatch(/--identifier org\.example\.rio\.rio .*Contents\/Helpers\/rio\n/)
    expect(r.out).toContain('spctl -a -vv -t exec Rio.app; xcrun stapler validate Rio.app')
    expect(r.out).toMatch(/spctl -a -vv -t open --context context:primary-signature .*Rio\.dmg; xcrun stapler validate .*Rio\.dmg/)
    expect(r.out).toMatch(/would refuse: no '.*Rio Packaging\/sign_chrome.py'/)
    expect(r.out).toContain('would refuse: the keychain has no valid identity')
    expect(r.status).toBe(1)
  })

  // Every build shares Chromium's short version, so the archive is named by CFBundleVersion and a
  // GitHub feed's appcast names it under the build's own release, never latest/download.
  it("names the archive by CFBundleVersion and serves a GitHub feed's archive from the build's own release", () => {
    const dir = join(tmp, 'plan-gh')
    const app = standIn(dir, { version: '8127.18.1322' })
    const key = join(dir, 'key')
    keygen(key)
    const r = pkg(['--app', app, '--out', join(dir, 'out'), '--dry-run'], { CLU_UPDATE_FEED_URL: 'https://github.com/example/rio-updates/releases/latest/download/appcast.xml', CLU_UPDATE_KEY_FILE: key })
    expect(r.out).toContain('archives at https://github.com/example/rio-updates/releases/download/v8127.18.1322/')
    expect(r.out).toContain('--url https://github.com/example/rio-updates/releases/download/v8127.18.1322/Rio-8127.18.1322.zip')
    const based = pkg(['--app', app, '--out', join(dir, 'out'), '--dry-run'], { CLU_UPDATE_FEED_URL: 'https://github.com/example/rio-updates/releases/latest/download/appcast.xml', CLU_UPDATE_BASE_URL: 'https://cdn.example/rio', CLU_UPDATE_KEY_FILE: key })
    expect(based.out).toContain('--url https://cdn.example/rio/Rio-8127.18.1322.zip')
  })

  it('signs the Developer ID app as CLU_SIGN_IDENTIFIER plus the suffix when it differs from CLU_BUNDLE_ID', () => {
    const identity = { CLU_BUNDLE_ID: 'io.example.bundle', CLU_SIGN_IDENTIFIER: 'io.example.sign', CLU_SIGN_IDENTITY: 'Developer ID Application: Example Test (TEAMID1234)' }
    for (const [id, want] of [['io.example.bundle', 'io.example.sign'], ['io.example.bundle.test', 'io.example.sign.test']]) {
      const r = pkg(['--app', standIn(join(tmp, `plan-devid-${want}`), { id }), '--out', join(tmp, 'plan-out'), '--dry-run'], identity)
      expect(r.out).toContain(`the app signed as ${want})`)
      expect(r.out).toContain('--identifier io.example.sign.rio-ai ')
      expect(r.out).toContain('--identifier io.example.sign.rio-translate ')
      expect(r.out).not.toContain('is not this build')
    }

    // The inline driver against a stand-in of Chromium's signing package: get_parts is read through the module both
    // from pipeline (parts.get_parts) and from inside parts (sign_chrome), as upstream does.
    const pkgDir = join(tmp, 'Rio Packaging')
    mkdirSync(join(pkgDir, 'signing'), { recursive: true })
    const py = {
      '__init__.py': '',
      'config.py': 'class CodeSignConfig:\n    run_spctl_assess = True\n',
      'parts.py': [
        'class Part:',
        '    def __init__(self, identifier):',
        '        self.identifier = identifier',
        '        self.sign_with_identifier = False',
        'def get_parts(config):',
        '    return {"app": Part("io.example.bundle"), "framework": Part("io.example.bundle.framework")}',
        'def sign_chrome():',
        '    return get_parts(None)',
        ''
      ].join('\n'),
      'driver.py': [
        'import json',
        'from signing import config, parts',
        'def main(args):',
        '    seen = [parts.get_parts(None), parts.sign_chrome()]',
        '    print(json.dumps({"args": args, "spctl": config.CodeSignConfig().run_spctl_assess,',
        '        "parts": [{k: [v.identifier, v.sign_with_identifier] for k, v in p.items()} for p in seen]}))',
        ''
      ].join('\n')
    }
    for (const [name, body] of Object.entries(py)) writeFileSync(join(pkgDir, 'signing', name), body)
    const script = /^SIGN_CHROME_PY='([^']*)'$/m.exec(readFileSync(join(SCRIPTS, 'package.sh'), 'utf8'))?.[1]
    expect(script).toBeTruthy()
    const run = JSON.parse(execFileSync('python3', ['-I', '-c', script, pkgDir, 'io.example.sign.test', '--input', 'in', '--notarize', 'none'], { encoding: 'utf8' }))
    expect(run.args).toEqual(['--input', 'in', '--notarize', 'none'])
    expect(run.spctl).toBe(false)
    for (const parts of run.parts) {
      expect(parts.app).toEqual(['io.example.sign.test', true])
      expect(parts.framework).toEqual(['io.example.bundle.framework', false])
    }
  })

  // A 160 release built with the chrome target alone kept 158's signing scripts, which sign Aperitif helper
  // apps 160 no longer builds, so codesign failed on a missing helper.
  it("refuses signing scripts that differ from the app's checkout, and accepts matching ones", () => {
    const src = join(tmp, 'plan-stale')
    const app = standIn(join(src, 'out', 'Release'))
    const checkout = join(src, 'chrome', 'installer', 'mac', 'signing')
    const copied = join(src, 'out', 'Release', 'Rio Packaging', 'signing')
    mkdirSync(checkout, { recursive: true })
    mkdirSync(copied, { recursive: true })
    writeFileSync(join(src, 'out', 'Release', 'Rio Packaging', 'sign_chrome.py'), '')
    writeFileSync(join(checkout, 'parts.py'), "dylibs = ['libaperitif.dylib']\n")
    writeFileSync(join(copied, 'parts.py'), "helper = 'Helper (Aperitif).app'\n")
    // Generated in the out directory only, so never compared.
    writeFileSync(join(copied, 'build_props_config.py'), 'IS_CHROME_BRANDED = False\n')
    const identity = { CLU_SIGN_IDENTITY: 'Developer ID Application: Example Test (TEAMID1234)' }
    const stale = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], identity)
    expect(stale.out).toMatch(/would refuse: '.*Rio Packaging\/signing\/parts\.py' differs from the checkout's: build the release with the chrome\/installer\/mac target/)
    copyFileSync(join(checkout, 'parts.py'), join(copied, 'parts.py'))
    const fresh = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], identity)
    expect(fresh.out).not.toContain("differs from the checkout's")
    expect(fresh.out).not.toMatch(/would refuse: no '.*sign_chrome\.py'/)
  })

  it('reads ~/.clu/package.env style files, with the environment winning', () => {
    const app = standIn(join(tmp, 'plan-env'))
    const env = join(tmp, 'package.env')
    writeFileSync(env, '# local settings\nCLU_UPDATE_FEED_URL="https://updates.example/clu/appcast.xml"\nCLU_NOTARY_PROFILE=from-file\nNOT_CLU=1\n')
    const r = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], { CLU_PACKAGE_ENV: env, CLU_UPDATE_KEY_FILE: join(tmp, 'missing.key') })
    expect(r.out).toContain('feed https://updates.example/clu/appcast.xml, archives at https://updates.example/clu/')
    expect(r.out).toContain('would refuse: CLU_NOTARY_PROFILE needs CLU_SIGN_IDENTITY')
    expect(r.out).toMatch(/would refuse: the update key: no key file/)
    const winner = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], { CLU_PACKAGE_ENV: env, CLU_UPDATE_FEED_URL: 'https://other.example/a.xml', CLU_NOTARY_PROFILE: '', CLU_UPDATE_KEY_FILE: join(tmp, 'missing.key') })
    expect(winner.out).toContain('feed https://other.example/a.xml')
  })

  it.each([
    ['a feed that is not https', { CLU_UPDATE_FEED_URL: 'http://updates.example/appcast.xml' }, /must be https, or http to 127.0.0.1/],
    ['an identity that is not Developer ID', { CLU_SIGN_IDENTITY: 'Apple Development: me' }, /must be a Developer ID Application identity/]
  ])('refuses %s', (_name, env, error) => {
    const app = standIn(join(tmp, `refuse-${Object.keys(env)[0]}`))
    const r = pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], env)
    expect(r.out).toMatch(error)
    expect(r.status).toBe(1)
  })

  it.each([
    ['another bundle id', { id: 'org.chromium.Chromium' }, /bundle id 'org.chromium.Chromium' is not this build's \(org\.example\.rio, CLU_BUNDLE_ID\)/],
    ['a macOS older than Sparkle needs', { min: '11.0' }, /below 12.0/],
    ['a junk version', { version: '8127.18-rc 1' }, /bad CFBundleVersion/],
    ['a component build', { argsGn: 'is_component_build = true\n' }, /component build/]
  ])('refuses %s before doing anything', (_name, opts, error) => {
    const dir = join(tmp, `bad-${opts.id ?? opts.min ?? opts.argsGn?.length ?? 'v'}`)
    const app = standIn(dir, opts)
    const r = pkg(['--app', app, '--out', join(dir, 'out')])
    expect(r.out).toMatch(error)
    expect(r.status).toBe(1)
    expect(existsSync(join(dir, 'out'))).toBe(false)
  })

  it('refuses an app that is missing or not named Rio.app', () => {
    expect(pkg(['--app', join(tmp, 'nowhere', 'Rio.app'), '--dry-run']).out).toContain('no app at')
    const other = join(tmp, 'other', 'Other.app')
    mkdirSync(other, { recursive: true })
    expect(pkg(['--app', other, '--dry-run']).out).toContain('must be named Rio.app')
  })

  it('names the official build and PGO from args.gn', () => {
    const app = standIn(join(tmp, 'official'), { argsGn: 'is_official_build = true\nchrome_pgo_phase = 2\n' })
    expect(pkg(['--app', app, '--dry-run']).out).toContain('build: official, PGO')
  })
})

describe.runIf(MAC)('Rio.dmg install window', () => {
  it('draws the background at 1x and 2x and joins them', () => {
    const dir = join(tmp, 'dmg-background')
    mkdirSync(dir)
    for (const [file, scale] of [['bg.png', '1'], ['bg@2x.png', '2']]) {
      execFileSync('osascript', ['-l', 'JavaScript', join(SCRIPTS, 'dmg-background.js'), join(dir, file), scale])
    }
    const px = (f) => execFileSync('sips', ['-g', 'pixelWidth', '-g', 'pixelHeight', join(dir, f)], { encoding: 'utf8' })
    expect(px('bg.png')).toMatch(/pixelWidth: 640\s+pixelHeight: 400/)
    expect(px('bg@2x.png')).toMatch(/pixelWidth: 1280\s+pixelHeight: 800/)
    execFileSync('tiffutil', ['-cathidpicheck', join(dir, 'bg.png'), join(dir, 'bg@2x.png'), '-out', join(dir, 'bg.tiff')])
    expect(existsSync(join(dir, 'bg.tiff'))).toBe(true)
  })

  it('pins dmgbuild and its dependencies by hash and lays out a fixed window', () => {
    const req = readFileSync(join(SCRIPTS, 'dmg-requirements.txt'), 'utf8').split('\n').filter((l) => l && !l.startsWith('#'))
    expect(req).toHaveLength(3)
    for (const l of req) expect(l).toMatch(/^[a-z-]+==[0-9.]+ --hash=sha256:[0-9a-f]{64}$/)
    const settings = readFileSync(join(SCRIPTS, 'dmg-settings.py'), 'utf8')
    expect(settings).toContain('window_rect = ((200, 120), (640, 400))')
    expect(settings).toContain('icon_size = 128')
    expect(settings).toContain("os.path.basename(app): (160, 210)")
    expect(settings).toContain("'Applications': (480, 210)")
    for (const k of ['show_toolbar', 'show_sidebar', 'show_pathbar', 'show_status_bar']) expect(settings).toContain(`${k} = False`)
    expect(readFileSync(join(SCRIPTS, 'package.sh'), 'utf8')).not.toMatch(/osascript[^\n]*Finder|tell application/)
  })
})

describe.runIf(MAC && SPARKLE_CACHED)('package.sh makes an ad-hoc Rio.dmg from an existing app', () => {
  it('signs, embeds Sparkle with the feed keys, verifies the image, and signs the update archive', { timeout: 120_000 }, () => {
    const dir = join(tmp, 'real')
    const app = standIn(dir)
    const key = join(dir, 'key')
    const pub = keygen(key)
    const out = join(dir, 'out')
    const r = pkg(['--app', app, '--out', out], { CLU_UPDATE_FEED_URL: 'http://127.0.0.1:9/appcast.xml', CLU_UPDATE_KEY_FILE: key })
    expect(r.out).not.toContain('error')
    expect(r.status).toBe(0)
    expect(readdirSync(out).sort()).toEqual(['Rio-8127.18.zip', 'Rio.dmg', 'appcast.xml', 'package.txt'])
    expect(spawnSync('hdiutil', ['verify', '-quiet', join(out, 'Rio.dmg')]).status).toBe(0)
    // The install window, read from the image (mounted without Finder seeing it).
    const mount = join(dir, 'mnt')
    mkdirSync(mount)
    execFileSync('hdiutil', ['attach', '-nobrowse', '-readonly', '-noautoopen', '-mountpoint', mount, join(out, 'Rio.dmg')])
    try {
      const names = readdirSync(mount).sort()
      expect(names).toEqual(['.DS_Store', '.background.tiff', 'Applications', 'Rio.app'])
      const ds = readFileSync(join(mount, '.DS_Store'))
      const u16 = (t) => Buffer.from(t, 'utf16le').swap16()
      const iloc = (name, x, y) => {
        const b = Buffer.alloc(16)
        b.writeUInt32BE(x, 0)
        b.writeUInt32BE(y, 4)
        return Buffer.concat([u16(name), Buffer.from('Ilocblob'), Buffer.from([0, 0, 0, 16]), b.subarray(0, 8)])
      }
      expect(ds.includes(iloc('Rio.app', 160, 210))).toBe(true)
      expect(ds.includes(iloc('Applications', 480, 210))).toBe(true)
      expect(ds.includes(Buffer.from('{{200, 120}, {640, 400}}'))).toBe(true)
      expect(ds.includes(Buffer.from('backgroundImageAlias'))).toBe(true)
      expect(ds.includes(Buffer.from('.background.tiff'))).toBe(true)
      expect(ds.includes(Buffer.from('ShowToolbar'))).toBe(true)
      const tiff = execFileSync('tiffutil', ['-info', join(mount, '.background.tiff')], { encoding: 'utf8' })
      expect(tiff).toMatch(/Image Width: 640 Image Length: 400/)
      expect(tiff).toMatch(/Image Width: 1280 Image Length: 800/)
    } finally {
      execFileSync('hdiutil', ['detach', '-quiet', mount])
    }
    const summary = readFileSync(join(out, 'package.txt'), 'utf8')
    expect(summary).toContain('signature: adhoc')
    expect(summary).toContain('notarized: no')
    expect(summary).toMatch(/gatekeeper: .*rejected/)
    const appcast = readFileSync(join(out, 'appcast.xml'), 'utf8')
    const signature = /sparkle:edSignature="([^"]+)"/.exec(appcast)?.[1] ?? ''
    expect(appcast).toContain('url="http://127.0.0.1:9/Rio-8127.18.zip"')
    expect(verifyBytes(pub, readFileSync(join(out, 'Rio-8127.18.zip')), signature)).toBe(true)
    // The update archive holds the signed app with Sparkle and the keys Rio's updater reads.
    const unzip = join(dir, 'unzip')
    execFileSync('ditto', ['-x', '-k', join(out, 'Rio-8127.18.zip'), unzip])
    const info = join(unzip, 'Rio.app', 'Contents', 'Info.plist')
    const key_ = (k) => execFileSync('plutil', ['-extract', k, 'raw', '-o', '-', info], { encoding: 'utf8' }).trim()
    expect(key_('SUFeedURL')).toBe('http://127.0.0.1:9/appcast.xml')
    expect(key_('SUPublicEDKey')).toBe(pub)
    expect(key_('SUEnableAutomaticChecks')).toBe('true')
    expect(key_('SUScheduledCheckInterval')).toBe('3600')
    expect(key_('SUEnableSystemProfiling')).toBe('false')
    expect(spawnSync('codesign', ['--verify', '--deep', '--strict', join(unzip, 'Rio.app')]).status).toBe(0)
    expect(execFileSync('lipo', ['-archs', join(unzip, 'Rio.app', 'Contents', 'Frameworks', 'Sparkle.framework', 'Versions', 'B', 'Sparkle')], { encoding: 'utf8' }).trim()).toBe('arm64')
    // Nothing it copied stays registered with LaunchServices.
    const dump = spawnSync('/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister', ['-dump'], { encoding: 'utf8', maxBuffer: 512 * 1024 * 1024 }).stdout
    expect(dump.includes(`${out}/`)).toBe(false)
  })
})

/** sign-dev.sh with no configuration but `env`; { status, out }. */
function signDev(args, env = {}) {
  const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
  const r = spawnSync(join(SCRIPTS, 'sign-dev.sh'), args, { cwd: REPO, env: { ...base, CLU_PACKAGE_ENV: join(tmpdir(), 'clu-no-package.env'), ...env }, encoding: 'utf8', timeout: 120_000 })
  return { status: r.status, out: `${r.stdout}${r.stderr}` }
}

describe.runIf(MAC)('self-signed mode', () => {
  // A throwaway "Test Self-Signed" identity in its own keychain, made the same way as the real one.
  // security(1) runs with a private HOME, so the user's keychain search list and trust settings never change.
  let dir = ''
  let keychain = ''
  let env = {}
  beforeAll(() => {
    dir = join(tmp, 'self-signed')
    const home = join(dir, 'home')
    mkdirSync(join(home, 'Library', 'Preferences'), { recursive: true })
    const password = 'test-password'
    keychain = join(dir, 'signing', 'rio-signing.keychain-db')
    mkdirSync(join(dir, 'signing'))
    writeFileSync(join(dir, 'signing', 'keychain-password'), password, { mode: 0o600 })
    const conf = join(dir, 'cert.cnf')
    writeFileSync(conf, '[req]\ndistinguished_name = dn\nprompt = no\nx509_extensions = ext\n[dn]\nCN = Test Self-Signed\n[ext]\nbasicConstraints = critical, CA:false\nkeyUsage = critical, digitalSignature\nextendedKeyUsage = critical, codeSigning\nsubjectKeyIdentifier = hash\n')
    const sh = (cmd, args) => execFileSync(cmd, args, { env: { ...process.env, HOME: home }, stdio: 'pipe' })
    sh('openssl', ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-sha256', '-days', '2', '-config', conf, '-keyout', join(dir, 'key.pem'), '-out', join(dir, 'cert.pem')])
    sh('openssl', ['pkcs12', '-export', '-inkey', join(dir, 'key.pem'), '-in', join(dir, 'cert.pem'), '-name', 'Test Self-Signed', '-passout', `pass:${password}`, '-out', join(dir, 'id.p12')])
    sh('security', ['create-keychain', '-p', password, keychain])
    sh('security', ['unlock-keychain', '-p', password, keychain])
    sh('security', ['import', join(dir, 'id.p12'), '-k', keychain, '-f', 'pkcs12', '-P', password, '-T', '/usr/bin/codesign'])
    sh('security', ['set-key-partition-list', '-S', 'apple-tool:,apple:', '-s', '-k', password, keychain])
    // Chromium's entitlements, as the checkout holds them.
    const src = join(dir, 'src')
    mkdirSync(join(src, 'chrome', 'app'), { recursive: true })
    const plist = (keys) => `<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>${keys.map((k) => `<key>${k}</key><true/>`).join('')}</dict></plist>`
    writeFileSync(join(src, 'chrome', 'app', 'app-entitlements.plist'), plist(['com.apple.security.device.camera']))
    writeFileSync(join(src, 'chrome', 'app', 'helper-renderer-entitlements.plist'), plist(['com.apple.security.cs.allow-jit']))
    writeFileSync(join(src, 'chrome', 'app', 'helper-gpu-entitlements.plist'), plist(['com.apple.security.cs.allow-jit']))
    env = { CLU_SIGN_IDENTITY: 'Test Self-Signed', CLU_SIGN_IDENTIFIER: 'org.example.signing', CLU_SIGN_KEYCHAIN: keychain, CLU_CHROMIUM_SRC: src }
    // Keychain and signing steps take tens of seconds while a build loads the Mac.
  }, 120_000)

  /** A stand-in with a renderer helper and a resource. */
  function nested(name) {
    const app = standIn(join(dir, name), { id: 'org.example.rio' })
    const helper = join(app, 'Contents', 'Helpers', 'Rio Helper (Renderer).app')
    mkdirSync(join(helper, 'Contents', 'MacOS'), { recursive: true })
    copyFileSync('/usr/bin/true', join(helper, 'Contents', 'MacOS', 'Rio Helper (Renderer)'))
    writeFileSync(join(helper, 'Contents', 'Info.plist'), '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>CFBundleExecutable</key><string>Rio Helper (Renderer)</string><key>CFBundleIdentifier</key><string>org.example.rio.helper.renderer</string><key>CFBundlePackageType</key><string>APPL</string></dict></plist>')
    mkdirSync(join(app, 'Contents', 'Resources'))
    writeFileSync(join(app, 'Contents', 'Resources', 'resource.txt'), 'one')
    return app
  }
  const requirement = (app) => execFileSync('codesign', ['-d', '-r-', app], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
  const entitlements = (path) => execFileSync('codesign', ['-d', '--entitlements', '-', '--xml', path], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })

  it('gives two different builds the same designated requirement, with no cdhash in it', { timeout: 120_000 }, () => {
    const a = nested('a')
    const b = nested('b')
    writeFileSync(join(b, 'Contents', 'Resources', 'resource.txt'), 'two')
    for (const app of [a, b]) {
      const r = signDev([app], env)
      expect(r.out).toContain('self-signed, no passkey entitlement')
      expect(r.status).toBe(0)
      expect(spawnSync('codesign', ['--verify', '--deep', '--strict', app]).status).toBe(0)
    }
    expect(requirement(a)).toMatch(/^designated => identifier "org.example.signing" and certificate (root|leaf) = H"[0-9a-f]{40}"\n$/)
    expect(requirement(b)).toBe(requirement(a))
    const cdhash = (app) => /CDHash=(\w+)/.exec(spawnSync('codesign', ['-dvvv', app], { encoding: 'utf8' }).stderr)?.[1]
    expect(cdhash(a)).not.toBe(cdhash(b))
    // Chromium's entitlements per part, and no passkey entitlement or hardened runtime.
    const helper = join(a, 'Contents', 'Helpers', 'Rio Helper (Renderer).app')
    expect(entitlements(helper)).toContain('com.apple.security.cs.allow-jit')
    expect(entitlements(a)).toContain('com.apple.security.device.camera')
    expect(entitlements(a)).not.toContain('public-key-credential')
    expect(spawnSync('codesign', ['-dvv', a], { encoding: 'utf8' }).stderr).toMatch(/flags=0x0\(none\)/)
  })

  // The build install-rio.sh installs is out/Release/Rio.app as sign-dev.sh signed it, so with a feed it
  // carries Sparkle and the update keys, as a package does.
  it.runIf(SPARKLE_CACHED)('embeds Sparkle and the update keys before signing when a feed is configured', { timeout: 120_000 }, () => {
    const app = nested('feed')
    const key = join(dir, 'ed25519.key')
    execFileSync('node', [join(SCRIPTS, 'sparkle.mjs'), 'keygen', key], { stdio: 'pipe' })
    const feed = 'https://example.org/rio/appcast.xml'
    const r = signDev([app], { ...env, CLU_UPDATE_FEED_URL: feed, CLU_UPDATE_KEY_FILE: key })
    expect(r.out).toContain(`embedded Sparkle with the feed ${feed}`)
    expect(r.status).toBe(0)
    const info = join(app, 'Contents', 'Info.plist')
    const read = (k) => execFileSync('plutil', ['-extract', k, 'raw', '-o', '-', info], { encoding: 'utf8' }).trim()
    expect(read('SUFeedURL')).toBe(feed)
    expect(read('SUPublicEDKey')).toBe(execFileSync('node', [join(SCRIPTS, 'sparkle.mjs'), 'pubkey', key], { encoding: 'utf8' }).trim())
    expect(read('SUEnableSystemProfiling')).toBe('false')
    expect(existsSync(join(app, 'Contents', 'Frameworks', 'Sparkle.framework'))).toBe(true)
    expect(spawnSync('codesign', ['--verify', '--deep', '--strict', app]).status).toBe(0)
    expect(signDev(['--dry-run', app], { ...env, CLU_UPDATE_FEED_URL: 'http://example.com/appcast.xml', CLU_UPDATE_KEY_FILE: key }).out).toContain('would refuse: CLU_UPDATE_FEED_URL must be https')
  })

  it('plans without a provisioning profile and refuses a missing keychain, identity or password', { timeout: 120_000 }, () => {
    const app = nested('plan')
    const plan = signDev(['--dry-run', app], env)
    expect(plan.out).toContain(`--keychain ${keychain} --timestamp=none`)
    expect(plan.out).not.toContain('provisioning profile')
    expect(plan.out).not.toContain('--entitlements <entitlements>')
    expect(plan.status).toBe(0)
    expect(signDev(['--dry-run', app], { ...env, CLU_SIGN_KEYCHAIN: join(dir, 'none.keychain-db') }).out).toContain('would refuse: no signing keychain at')
    expect(signDev(['--dry-run', app], { ...env, CLU_SIGN_IDENTITY: 'Someone Else' }).out).toContain('has no code signing identity "Someone Else"')
    const bare = join(dir, 'bare')
    mkdirSync(bare)
    copyFileSync(keychain, join(bare, 'rio-signing.keychain-db'))
    const r = signDev(['--dry-run', app], { ...env, CLU_SIGN_KEYCHAIN: join(bare, 'rio-signing.keychain-db') })
    expect(r.out).toContain('would refuse: no keychain password at')
    expect(r.status).toBe(1)
  })

  it('plans a package with the keychain, without notarization, and refuses a notary profile', { timeout: 120_000 }, () => {
    const app = nested('pkg-plan')
    const r = pkg(['--app', app, '--out', join(dir, 'pkg-plan-out'), '--dry-run'], env)
    expect(r.out).toContain('self-signed from')
    expect(r.out).toContain(`codesign --sign 'Test Self-Signed' --keychain ${keychain} --timestamp=none`)
    expect(r.out).not.toMatch(/notarytool|sign_chrome\.py|-o runtime|would refuse/)
    expect(r.status).toBe(0)
    const notary = pkg(['--app', app, '--dry-run'], { ...env, CLU_NOTARY_PROFILE: 'clu-notary' })
    expect(notary.out).toContain('would refuse: CLU_NOTARY_PROFILE with CLU_SIGN_KEYCHAIN')
    expect(notary.status).toBe(1)
  })

  it.runIf(SPARKLE_CACHED)('packages a self-signed Rio.dmg whose app keeps the requirement', { timeout: 120_000 }, () => {
    const app = nested('pkg')
    const out = join(dir, 'pkg-out')
    const r = pkg(['--app', app, '--out', out], env)
    expect(r.out).not.toContain('error')
    expect(r.status).toBe(0)
    const summary = readFileSync(join(out, 'package.txt'), 'utf8')
    expect(summary).toContain('signature: Test Self-Signed')
    expect(summary).toMatch(/designated requirement: identifier "org.example.signing" and certificate (root|leaf) = H"[0-9a-f]{40}"/)
    expect(summary).toContain('notarized: no')
    expect(summary).toMatch(/gatekeeper: .*rejected/)
    expect(spawnSync('codesign', ['--verify', join(out, 'Rio.dmg')]).status).toBe(0)
  })
})

// macOS offers one-time codes from Messages and Mail only to an app with an Apple app identifier, which a
// Developer ID signature gets from an embedded provisioning profile. Fixture profiles only: never a real one.
describe.runIf(MAC)('Developer ID provisioning profile and entitlements', () => {
  const TEAM = 'TEAMID1234'
  /** A decoded provisioning profile's plist, as `security cms -D` prints one. */
  // The identity's certificate as the profile's DeveloperCertificates carries it (DER bytes; any bytes hash the same way).
  const CERT = Buffer.from('fixture Developer ID certificate')
  const OTHER_CERT = Buffer.from('a renewed Developer ID certificate')
  const profilePlist = ({ team = TEAM, appId = `${TEAM}.org.example.rio.sparkle-smoke`, expires = '2099-01-01T00:00:00Z', extra = '', allDevices = true, devices = null, certs = [CERT] } = {}) =>
    [
      '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>',
      '<key>Name</key><string>Fixture profile</string>',
      allDevices ? '<key>ProvisionsAllDevices</key><true/>' : '',
      devices === null ? '' : `<key>ProvisionedDevices</key><array>${devices.map((d) => `<string>${d}</string>`).join('')}</array>`,
      certs === null ? '' : `<key>DeveloperCertificates</key><array>${certs.map((c) => `<data>${c.toString('base64')}</data>`).join('')}</array>`,
      team === null ? '' : `<key>TeamIdentifier</key><array><string>${team}</string></array>`,
      expires === null ? '' : `<key>ExpirationDate</key><date>${expires}</date>`,
      '<key>Entitlements</key><dict>',
      appId === null ? '' : `<key>com.apple.application-identifier</key><string>${appId}</string>`,
      `<key>com.apple.developer.team-identifier</key><string>${team}</string>`,
      `<key>keychain-access-groups</key><array><string>${team}.*</string></array>`,
      extra,
      '</dict></dict></plist>'
    ].join('')
  const PASSKEY = '<key>com.apple.developer.web-browser.public-key-credential</key><true/>'
  const write = (name, body) => {
    const file = join(tmp, name)
    writeFileSync(file, body)
    return file
  }
  /** The fixture wrapped in CMS the way Apple ships profiles, signed by a throwaway openssl certificate. */
  const signedProfile = (name, opts) => {
    const plistFile = write(`${name}.plist`, profilePlist(opts))
    const key = join(tmp, 'fixture-key.pem')
    const cert = join(tmp, 'fixture-cert.pem')
    if (!existsSync(cert)) execFileSync('openssl', ['req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', key, '-out', cert, '-days', '1', '-subj', '/CN=Rio fixture profile'], { stdio: 'ignore' })
    const out = join(tmp, `${name}.provisionprofile`)
    execFileSync('openssl', ['smime', '-sign', '-binary', '-nodetach', '-outform', 'DER', '-in', plistFile, '-signer', cert, '-inkey', key, '-out', out], { stdio: 'ignore' })
    return out
  }
  const ids = { team: TEAM, bundleId: 'org.example.rio.sparkle-smoke', certSha1: sha1(CERT), now: new Date('2026-11-11T00:00:00Z') }

  it('takes a profile only for <team>.<bundle id>, of the identity team, unexpired', () => {
    expect(teamOf('Developer ID Application: Test (ABCDE12345)')).toBe('ABCDE12345')
    expect(teamOf('Developer ID Application: No Team')).toBe('')
    const read = (name, opts) => readProfile(write(name, profilePlist(opts)))
    const good = read('profile-good.plist')
    expect(good).toMatchObject({ appId: `${TEAM}.org.example.rio.sparkle-smoke`, teams: [TEAM] })
    expect(good.expires?.toISOString()).toBe('2099-01-01T00:00:00.000Z')
    expect(profileProblem(good, ids)).toBe('')
    expect(profileProblem(read('profile-app.plist', { appId: `${TEAM}.org.example.other` }), ids)).toContain("the profile is for the App ID 'TEAMID1234.org.example.other'")
    expect(profileProblem(read('profile-noapp.plist', { appId: null }), ids)).toContain("the App ID ''")
    expect(profileProblem(read('profile-team.plist', { team: 'OTHERTEAM1', appId: `OTHERTEAM1.org.example.rio.sparkle-smoke` }), ids)).toContain('the profile is for the team OTHERTEAM1')
    expect(profileProblem(read('profile-noteam.plist', { team: null }), ids)).toBe('the profile names no team')
    expect(profileProblem(read('profile-old.plist', { expires: '2026-11-10T00:00:00Z' }), ids)).toContain('the profile expired on 2026-11-10')
    expect(profileProblem(read('profile-noexp.plist', { expires: null }), ids)).toBe('the profile has no expiration date')
    expect(profileProblem(good, { ...ids, team: '' })).toContain('names no team')
    // Junk: not a plist at all.
    const junk = readProfile(write('profile-junk.plist', 'not a plist'))
    expect(junk).toEqual({ appId: '', teams: [], expires: null, entitlements: {}, allDevices: false, listsDevices: false, certs: [] })
    expect(profileProblem(junk, ids)).toBe('the profile names no team')
  })

  // macOS launches the app only under a Developer ID profile that lists the signing certificate.
  it('takes only a Developer ID profile that lists the signing certificate', () => {
    const read = (name, opts) => readProfile(write(name, profilePlist(opts)))
    const good = read('devid-good.plist', { certs: [OTHER_CERT, CERT] })
    expect(good).toMatchObject({ allDevices: true, listsDevices: false, certs: [sha1(OTHER_CERT), sha1(CERT)] })
    expect(profileProblem(good, ids)).toBe('')
    expect(profileProblem(good, { ...ids, certSha1: sha1(CERT).toLowerCase() })).toBe('')
    // Xcode's automatic development profile: a device list and no ProvisionsAllDevices.
    const dev = read('devid-development.plist', { allDevices: false, devices: ['00008112-000A1C2E3F45801E'] })
    expect(profileProblem(dev, ids)).toBe('the profile lists devices (a development or ad hoc profile), not a Developer ID one')
    expect(profileProblem(read('devid-both.plist', { devices: [] }), ids)).toContain('lists devices')
    expect(profileProblem(read('devid-noall.plist', { allDevices: false }), ids)).toBe('the profile is not a Developer ID profile (no ProvisionsAllDevices)')
    // The certificate was renewed and the profile still lists the old one.
    const stale = read('devid-stale.plist', { certs: [OTHER_CERT] })
    expect(profileProblem(stale, ids)).toBe(`the profile does not list the signing certificate ${sha1(CERT)} (it lists ${sha1(OTHER_CERT)})`)
    expect(profileProblem(read('devid-nocerts.plist', { certs: null }), ids)).toContain('(it lists none)')
    expect(profileProblem(read('devid-junkcert.plist', { certs: [] }), ids)).toContain('(it lists none)')
    expect(profileProblem(good, { ...ids, certSha1: 'none' })).toContain('no signing certificate SHA-1')
    expect(profileProblem(good, { ...ids, certSha1: undefined })).toContain('no signing certificate SHA-1')
    const cli = (file, cert) => spawnSync('node', [join(SCRIPTS, 'entitlements.mjs'), 'profile', file, '--team', TEAM, '--bundle-id', ids.bundleId, '--cert-sha1', cert], { encoding: 'utf8' })
    expect(cli(write('devid-cli.plist', profilePlist()), sha1(CERT)).stdout.trim()).toBe(`${TEAM}.org.example.rio.sparkle-smoke`)
    const refused = cli(write('devid-cli-dev.plist', profilePlist({ allDevices: false, devices: ['x'] })), sha1(CERT))
    expect(refused.status).toBe(1)
    expect(refused.stderr).toContain('not a Developer ID one')
  })

  // Chromium's Touch ID keychain group is MAC_TEAM_IDENTIFIER_STRING.<bundle id>.webauthn.
  it('reads the team compiled into the Touch ID keychain group', () => {
    const bin = (...strings) => Buffer.concat([Buffer.from([0xcf, 0xfa, 0xed, 0xfe]), ...strings.map((x) => Buffer.from(`${x}\0`)), Buffer.from([0, 1, 2])])
    const want = { team: TEAM, bundleId: 'io.example.rio' }
    expect(compiledTeams(bin('junk', `${TEAM}.io.example.rio.webauthn`), 'io.example.rio')).toEqual([TEAM])
    expect(compiledTeamProblem(bin(`${TEAM}.io.example.rio.webauthn`), want)).toBe('')
    // MAC_TEAM_ID empty: the group starts with the dot.
    expect(compiledTeams(bin('.io.example.rio.webauthn'), 'io.example.rio')).toEqual([''])
    expect(compiledTeamProblem(bin('.io.example.rio.webauthn'), want)).toContain("is for the team '', not TEAMID1234")
    expect(compiledTeamProblem(bin('OTHERTEAM1.io.example.rio.webauthn'), want)).toContain("'OTHERTEAM1'")
    expect(compiledTeamProblem(bin('TEAMID1234.io.example.other.webauthn'), want)).toBe('the binary has no Touch ID keychain group for io.example.rio')
    expect(compiledTeamProblem(Buffer.alloc(0), want)).toContain('no Touch ID keychain group')
    const file = write('framework-bin', bin('.io.example.rio.webauthn'))
    const r = spawnSync('node', [join(SCRIPTS, 'entitlements.mjs'), 'team', file, '--team', TEAM, '--bundle-id', 'io.example.rio'], { encoding: 'utf8' })
    expect(r.status).toBe(1)
    expect(r.stderr).toContain('MAC_TEAM_ID')
  })

  // package.sh checks the signed app itself, since codesign, notarization and spctl never test the
  // profile against the signature and nothing launches the app before it ships.
  it('checks a signed app: entitlements granted by its embedded profile, its certificate listed, its team compiled', () => {
    const bundleId = 'io.example.rio'
    const profile = readProfile(write('signed-profile.plist', profilePlist({ appId: `${TEAM}.${bundleId}` })))
    const entitlements = { 'com.apple.application-identifier': `${TEAM}.${bundleId}`, 'keychain-access-groups': [`${TEAM}.${bundleId}.webauthn`], 'com.apple.security.device.camera': true }
    const base = { entitlements, profile, certSha1: sha1(CERT), team: TEAM, bundleId, now: ids.now }
    expect(signedProblem(base)).toBe('')
    expect(signedProblem({ ...base, certSha1: sha1(OTHER_CERT) })).toContain('the embedded profile: the profile does not list the signing certificate')
    expect(signedProblem({ ...base, entitlements: { ...entitlements, 'com.apple.application-identifier': undefined } })).toContain("signed with the application identifier ''")
    expect(signedProblem({ ...base, entitlements: { ...entitlements, 'com.apple.developer.web-browser.public-key-credential': true } })).toContain(
      'com.apple.developer.web-browser.public-key-credential, which the embedded profile does not grant'
    )
    // The CLI as package.sh runs it on the signed app's files.
    const ent = join(tmp, 'signed-ent.plist')
    writeFileSync(ent, execFileSync('plutil', ['-convert', 'xml1', '-o', '-', '-'], { input: JSON.stringify(entitlements) }))
    const cert = write('signed-cert.der', CERT)
    const run = (binary, c = cert) =>
      spawnSync('node', [join(SCRIPTS, 'entitlements.mjs'), 'signed', '--entitlements', ent, '--profile', join(tmp, 'signed-profile.plist'), '--cert', c, '--binary', binary, '--team', TEAM, '--bundle-id', bundleId], { encoding: 'utf8' })
    expect(run(write('signed-bin', `x\0${TEAM}.${bundleId}.webauthn\0`)).status).toBe(0)
    expect(run(write('signed-bin-noteam', `x\0.${bundleId}.webauthn\0`)).stderr).toContain("is for the team ''")
    expect(run(join(tmp, 'signed-bin'), write('signed-other.der', OTHER_CERT)).stderr).toContain('does not list the signing certificate')
  })

  it('signs with each restricted entitlement only when the profile grants it', () => {
    const chromium = { 'com.apple.security.device.camera': true, 'com.apple.developer.associated-domains': ['webcredentials:example.com'] }
    const clu = {
      'com.apple.application-identifier': `${TEAM}.io.example.rio`,
      'com.apple.developer.team-identifier': TEAM,
      'keychain-access-groups': [`${TEAM}.io.example.rio.webauthn`],
      'com.apple.developer.web-browser.public-key-credential': true
    }
    const granted = { 'com.apple.application-identifier': `${TEAM}.io.example.rio`, 'com.apple.developer.team-identifier': TEAM, 'keychain-access-groups': [`${TEAM}.*`] }
    const today = mergeEntitlements(chromium, clu, granted)
    expect(today.entitlements).toEqual({
      'com.apple.security.device.camera': true,
      'com.apple.application-identifier': `${TEAM}.io.example.rio`,
      'com.apple.developer.team-identifier': TEAM,
      'keychain-access-groups': [`${TEAM}.io.example.rio.webauthn`]
    })
    expect(today.dropped).toEqual(['com.apple.developer.associated-domains', 'com.apple.developer.web-browser.public-key-credential'])
    // Once Apple grants passkeys, the same template signs with them, with no change here.
    const later = mergeEntitlements(chromium, clu, { ...granted, 'com.apple.developer.web-browser.public-key-credential': true })
    expect(later.entitlements['com.apple.developer.web-browser.public-key-credential']).toBe(true)
    expect(later.dropped).toEqual(['com.apple.developer.associated-domains'])
    // A group outside the profile's, another team's app id, or a false grant is left out.
    const other = mergeEntitlements({}, clu, { 'com.apple.application-identifier': `OTHERTEAM1.io.example.rio`, 'keychain-access-groups': ['OTHERTEAM1.*'], 'com.apple.developer.web-browser.public-key-credential': false })
    expect(other.entitlements).toEqual({})
    expect(isRestricted('com.apple.security.cs.allow-jit')).toBe(false)
  })

  it("merges Chromium's plist with Rio's template for the profile's app id", () => {
    const decoded = write('merge-profile.plist', profilePlist({ appId: `${TEAM}.io.example.rio` }))
    const chromium = write('merge-chromium.plist', '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>com.apple.security.device.camera</key><true/></dict></plist>')
    const out = join(tmp, 'merge-out.plist')
    const r = spawnSync('node', [join(SCRIPTS, 'entitlements.mjs'), 'merge', '--chromium', chromium, '--clu', join(REPO, 'chromium', 'clu', 'app', 'app-entitlements-clu.plist'), '--profile', decoded, '--team', TEAM, '--bundle-id', 'io.example.rio', '--cert-sha1', sha1(CERT), '--out', out], { encoding: 'utf8' })
    expect(r.stderr).toBe('')
    expect(r.stdout.trim()).toBe('com.apple.developer.web-browser.public-key-credential')
    expect(JSON.parse(execFileSync('plutil', ['-convert', 'json', '-o', '-', out], { encoding: 'utf8' }))).toEqual({
      'com.apple.security.device.camera': true,
      'com.apple.application-identifier': `${TEAM}.io.example.rio`,
      'com.apple.developer.team-identifier': TEAM,
      'keychain-access-groups': [`${TEAM}.io.example.rio.webauthn`]
    })
    // A profile that grants passkeys signs them in, with no change to the template or the script.
    const granted = write('merge-passkey.plist', profilePlist({ appId: `${TEAM}.io.example.rio`, extra: PASSKEY }))
    const later = spawnSync('node', [join(SCRIPTS, 'entitlements.mjs'), 'merge', '--chromium', chromium, '--clu', join(REPO, 'chromium', 'clu', 'app', 'app-entitlements-clu.plist'), '--profile', granted, '--team', TEAM, '--bundle-id', 'io.example.rio', '--cert-sha1', sha1(CERT), '--out', out], { encoding: 'utf8' })
    expect(later.stdout).toBe('')
    expect(execFileSync('plutil', ['-extract', 'com\\.apple\\.developer\\.web-browser\\.public-key-credential', 'raw', '-o', '-', out], { encoding: 'utf8' }).trim()).toBe('true')
    const wrong = spawnSync('node', [join(SCRIPTS, 'entitlements.mjs'), 'profile', decoded, '--team', TEAM, '--bundle-id', 'io.example.other', '--cert-sha1', sha1(CERT)], { encoding: 'utf8' })
    expect(wrong.status).toBe(1)
    expect(wrong.stderr).toContain("entitlements.mjs: error: the profile is for the App ID 'TEAMID1234.io.example.rio'")
  })

  it('plans the profile into the app before signing and refuses a missing, unsigned, wrong or expired one', () => {
    const app = standIn(join(tmp, 'plan-profile'))
    const plan = (profile) => pkg(['--app', app, '--out', join(tmp, 'plan-out'), '--dry-run'], { CLU_SIGN_IDENTITY: `Developer ID Application: Example Test (${TEAM})`, CLU_SIGN_PROFILE: profile })
    const good = plan(signedProfile('plan-good'))
    // The fixture identity is in no keychain, so the only profile refusal left is the certificate it cannot compare.
    expect(good.out).toContain("no signing certificate SHA-1 to compare with the profile ('none')")
    expect(good.out.match(/would refuse: the provisioning profile/g)).toHaveLength(1)
    expect(good.out).toContain('has no Contents/Frameworks/Rio Framework.framework binary to read the compiled team from')
    expect(good.out).not.toContain('not a provisioning profile')
    expect(good.out).toContain(`app identifier: ${TEAM}.org.example.rio.sparkle-smoke`)
    expect(good.out).toMatch(/\+ cp .*plan-good\.provisionprofile .*Rio\.app\/Contents\/embedded\.provisionprofile/)
    expect(good.out).toContain('each restricted entitlement only when the profile grants it')
    expect(good.out.indexOf('embedded.provisionprofile')).toBeLessThan(good.out.indexOf('+ python3'))
    expect(good.out).toContain(`com.apple.application-identifier must be ${TEAM}.org.example.rio.sparkle-smoke`)
    expect(plan(join(tmp, 'no-such.provisionprofile')).out).toContain('would refuse: no provisioning profile at')
    expect(plan(write('plain.provisionprofile', profilePlist())).out).toContain('is not a provisioning profile')
    expect(plan(signedProfile('plan-old', { expires: '2020-01-01T00:00:00Z' })).out).toContain('the profile expired on 2020-01-01')
    expect(plan(signedProfile('plan-team', { team: 'OTHERTEAM1', appId: 'OTHERTEAM1.org.example.rio.sparkle-smoke' })).out).toContain('the profile is for the team OTHERTEAM1')
    expect(plan(signedProfile('plan-dev', { allDevices: false, devices: ['00008112-000A1C2E3F45801E'] })).out).toContain('not a Developer ID one')
    expect(plan(signedProfile('plan-app', { appId: `${TEAM}.org.example.rio` })).out).toContain(`the profile is for the App ID '${TEAM}.org.example.rio', not ${TEAM}.org.example.rio.sparkle-smoke`)
  })
  // Package-smoke.sh copies the Developer ID Rio.app and re-signs it ad hoc under the test
  // bundle id. Its restricted entitlements and profile would make macOS kill the copy at launch, so they go.
  it('signs the test copy without restricted entitlements or the profile', { timeout: 120_000 }, () => {
    const dir = mkdtempSync(join(tmp, 'test-copy-'))
    const app = standIn(dir, { id: 'org.example.rio' })
    writeFileSync(join(app, 'Contents', 'embedded.provisionprofile'), 'profile')
    const ents = write('devid-app-entitlements.plist', [
      '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict>',
      '<key>com.apple.application-identifier</key><string>ABCDE12345.org.example.rio</string>',
      '<key>com.apple.developer.team-identifier</key><string>ABCDE12345</string>',
      '<key>keychain-access-groups</key><array><string>ABCDE12345.org.example.rio.webauthn</string></array>',
      '<key>com.apple.security.device.camera</key><true/>',
      '</dict></plist>'
    ].join(''))
    execFileSync('codesign', ['--force', '--sign', '-', '--entitlements', ents, app], { stdio: 'ignore' })
    const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
    const r = spawnSync('bash', ['-c', 'source "$1" && use_test_bundle_id "$2"', '_', join(SCRIPTS, 'common.sh'), app],
      { env: { ...base, CLU_PACKAGE_ENV: join(tmp, 'none.env'), RIO_APPS: join(dir, 'Applications') }, encoding: 'utf8' })
    expect(r.stderr).toBe('')
    expect(r.status).toBe(0)
    const signed = execFileSync('codesign', ['-d', '--entitlements', '-', '--xml', app], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'pipe'] })
    expect(signed).toContain('com.apple.security.device.camera')
    for (const key of ['com.apple.application-identifier', 'com.apple.developer.team-identifier', 'keychain-access-groups']) expect(signed).not.toContain(key)
    expect(existsSync(join(app, 'Contents', 'embedded.provisionprofile'))).toBe(false)
    expect(execFileSync('plutil', ['-extract', 'CFBundleIdentifier', 'raw', '-o', '-', join(app, 'Contents', 'Info.plist')], { encoding: 'utf8' }).trim()).toBe('org.example.rio.test')
    expect(spawnSync('codesign', ['--verify', '--deep', '--strict', app]).status).toBe(0)
    expect(unrestrictedEntitlements({ 'com.apple.application-identifier': 'x', 'keychain-access-groups': ['x'], 'com.apple.developer.y': true, 'com.apple.security.cs.allow-jit': true })).toEqual({ 'com.apple.security.cs.allow-jit': true })
  })

  // package.txt names the App ID a Developer ID package is signed with,
  // read from the signed app's entitlements; the lines are package.sh's own.
  it('records the application identifier of a Developer ID package in package.txt', () => {
    const script = readFileSync(join(SCRIPTS, 'package.sh'), 'utf8')
    const assign = script.split('\n').find((l) => /^\s*signed_app_id=/.test(l))
    const record = script.split('\n').find((l) => l.includes("'application identifier: %s\\n'"))
    expect(assign).toBeDefined()
    expect(record).toBeDefined()
    expect(script.indexOf(assign)).toBeLessThan(script.indexOf('rm -rf "$check"\nelse'))
    const check = mkdtempSync(join(tmp, 'signed-check-'))
    writeFileSync(join(check, 'entitlements.plist'), '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>com.apple.application-identifier</key><string>ABCDE12345.org.example.rio</string><key>com.apple.security.device.camera</key><true/></dict></plist>')
    const out = execFileSync('bash', ['-c', `set -euo pipefail\ncheck=$1\n${assign}\n${record}`, '_', check], { encoding: 'utf8' })
    expect(out).toBe('application identifier: ABCDE12345.org.example.rio\n')
  })
})

describe('publish-release.sh repository', () => {
  const publish = (env) => {
    const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
    const r = spawnSync(join(SCRIPTS, 'publish-release.sh'), ['--out', join(tmp, 'no-package')], { cwd: REPO, env: { ...base, CLU_PACKAGE_ENV: join(tmp, 'none.env'), ...env }, encoding: 'utf8', timeout: 60_000 })
    return { status: r.status, out: `${r.stdout}${r.stderr}` }
  }
  it('has no default repository and refuses until CLU_RELEASES_REPO names one', () => {
    const none = publish({})
    expect(none.status).toBe(1)
    expect(none.out).toContain('set CLU_RELEASES_REPO')
    expect(publish({ CLU_RELEASES_REPO: 'not a repo' }).out).toContain('set CLU_RELEASES_REPO')
    const set = publish({ CLU_RELEASES_REPO: 'example/rio-updates' })
    expect(set.out).not.toContain('CLU_RELEASES_REPO')
    expect(set.out).toContain('no-package/package.txt')
  })

  // A missing key falls back to the placeholder bundle id, or signs with the bundle id; neither ships.
  it('refuses a package without the official identity, or one that does not carry it', () => {
    const out = join(tmp, 'identity-package')
    mkdirSync(out, { recursive: true })
    const write = (id, identifier) =>
      writeFileSync(join(out, 'package.txt'), `Rio 158.0.8127.18 (8127.18)\nbundle id: ${id}\ndesignated requirement: identifier "${identifier}" and certificate root = H"${'0'.repeat(40)}"\n`)
    const run = (env) => {
      const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
      const r = spawnSync(join(SCRIPTS, 'publish-release.sh'), ['--out', out], { cwd: REPO, env: { ...base, CLU_PACKAGE_ENV: join(tmp, 'none.env'), CLU_RELEASES_REPO: 'example/rio-updates', ...env }, encoding: 'utf8', timeout: 60_000 })
      return { status: r.status, out: `${r.stdout}${r.stderr}` }
    }
    write('com.rio-test.app', 'com.rio-test.signing')
    expect(run({}).out).toContain('a release needs CLU_BUNDLE_ID and CLU_SIGN_IDENTIFIER')
    expect(run({ CLU_BUNDLE_ID: 'com.rio-test.app' }).out).toContain('CLU_BUNDLE_ID is set but CLU_SIGN_IDENTIFIER is not')
    expect(run({ CLU_BUNDLE_ID: 'org.example.rio', CLU_SIGN_IDENTIFIER: 'com.rio-test.signing' }).out).toContain("the bundle id 'org.example.rio' is the tree's placeholder")
    const ids = { CLU_BUNDLE_ID: 'com.rio-test.app', CLU_SIGN_IDENTIFIER: 'com.rio-test.signing' }
    write('com.rio-test.other', 'com.rio-test.signing')
    expect(run(ids).out).toContain("the package's bundle id is 'com.rio-test.other', not com.rio-test.app")
    write('com.rio-test.app', 'com.rio-test.app')
    const moved = run(ids)
    expect(moved.status).toBe(1)
    expect(moved.out).toContain('not for com.rio-test.signing (CLU_SIGN_IDENTIFIER)')
  })

  // Only a repository with no release, or a latest release without package.txt, skips the identity
  // comparison; a gh failure stops the release. A stand-in gh on PATH answers; nothing reaches the network.
  it('compares the identity with the latest release, and stops when gh fails', () => {
    const out = join(tmp, 'compare-package')
    const bin = join(tmp, 'compare-bin')
    mkdirSync(out, { recursive: true })
    mkdirSync(bin, { recursive: true })
    const txt = (identifier) => `Rio 158.0.8127.18 (8127.18)\nbundle id: com.rio-test.app\ndesignated requirement: identifier "${identifier}" and certificate root = H"${'0'.repeat(40)}"\n`
    writeFileSync(join(out, 'package.txt'), txt('com.rio-test.signing'))
    writeFileSync(join(tmp, 'compare-same.txt'), txt('com.rio-test.signing'))
    writeFileSync(join(tmp, 'compare-other.txt'), txt('com.rio-test.other'))
    writeFileSync(
      join(bin, 'gh'),
      [
        '#!/bin/sh',
        'case "$FAKE_GH:$1 $2" in',
        '  fail:*) echo "gh: error connecting to api.github.com" >&2; exit 1 ;;',
        '  none:"release list") echo 0 ;;',
        '  *:"release list") echo 1 ;;',
        '  bare:"release view") echo Rio.dmg ;;',
        '  *:"release view") printf "Rio.dmg\\npackage.txt\\n" ;;',
        '  *:"release download")',
        '    while [ $# -gt 0 ]; do [ "$1" = --dir ] && dir=$2; shift; done',
        '    cp "$FAKE_GH_PACKAGE" "$dir/package.txt" ;;',
        '  *) exit 1 ;;',
        'esac',
        ''
      ].join('\n'),
      { mode: 0o755 }
    )
    const run = (mode, previous = '') => {
      const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
      const env = { ...base, PATH: `${bin}:${process.env.PATH}`, FAKE_GH: mode, FAKE_GH_PACKAGE: previous, CLU_PACKAGE_ENV: join(tmp, 'none.env'), CLU_RELEASES_REPO: 'example/rio-updates', CLU_BUNDLE_ID: 'com.rio-test.app', CLU_SIGN_IDENTIFIER: 'com.rio-test.signing' }
      const r = spawnSync(join(SCRIPTS, 'publish-release.sh'), ['--out', out], { cwd: REPO, env, encoding: 'utf8', timeout: 60_000 })
      return { status: r.status, out: `${r.stdout}${r.stderr}` }
    }
    const failed = run('fail')
    expect(failed.status).toBe(1)
    expect(failed.out).toContain('gh could not list the releases of example/rio-updates')
    expect(failed.out).not.toContain('no package.txt to compare')
    // Past the identity, the stand-in package has no feed: that is the next refusal.
    expect(run('none').out).toContain('example/rio-updates has no release yet')
    expect(run('none').out).toContain("the package's feed is ''")
    // No package.txt: the requirement comes from the app in the latest release's Rio-*.zip, which this stand-in lacks.
    const bare = run('bare')
    expect(bare.status).toBe(1)
    expect(bare.out).toContain("gh could not download the latest release's update archive")
    const other = run('other', join(tmp, 'compare-other.txt'))
    expect(other.status).toBe(1)
    expect(other.out).toContain("the package's designated requirement is")
    expect(other.out).toContain('the latest release\'s is')
    const same = run('same', join(tmp, 'compare-same.txt'))
    expect(same.out).not.toContain('the latest release\'s is')
    expect(same.out).toContain("the package's feed is ''")
  })

  // A release is tagged and titled by CFBundleVersion (every build shares the short version), its
  // archive is Rio-<CFBundleVersion>.zip, and the appcast names it under that release's own download URL.
  it('tags each build by CFBundleVersion and checks the appcast names its own release', () => {
    const out = join(tmp, 'tag-package')
    const bin = join(tmp, 'tag-bin')
    mkdirSync(out, { recursive: true })
    mkdirSync(bin, { recursive: true })
    writeFileSync(join(bin, 'gh'), '#!/bin/sh\n[ "$1 $2" = "release list" ] && echo 0\n', { mode: 0o755 })
    const feed = 'https://github.com/example/rio-updates/releases/latest/download/appcast.xml'
    const write = (archive, url) => {
      writeFileSync(join(out, 'package.txt'), `Rio 158.0.8127.18 (8127.18.1322)\nbundle id: com.rio-test.app\ndesignated requirement: identifier "com.rio-test.signing" and certificate root = H"${'0'.repeat(40)}"\nfeed: ${feed}\nupdate archive: ${archive}\n`)
      writeFileSync(join(out, archive), 'zip')
      writeFileSync(join(out, 'appcast.xml'), `<enclosure url="${url}" sparkle:edSignature="x"/>`)
    }
    writeFileSync(join(out, 'Rio.dmg'), 'dmg')
    const run = () => {
      const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
      const env = { ...base, PATH: `${bin}:${process.env.PATH}`, CLU_PACKAGE_ENV: join(tmp, 'none.env'), CLU_RELEASES_REPO: 'example/rio-updates', CLU_BUNDLE_ID: 'com.rio-test.app', CLU_SIGN_IDENTIFIER: 'com.rio-test.signing' }
      const r = spawnSync(join(SCRIPTS, 'publish-release.sh'), ['--out', out], { cwd: REPO, env, encoding: 'utf8', timeout: 60_000 })
      return { status: r.status, out: `${r.stdout}${r.stderr}` }
    }
    write('Rio-8127.18.1322.zip', 'https://github.com/example/rio-updates/releases/download/v8127.18.1322/Rio-8127.18.1322.zip')
    const ok = run()
    expect(ok.status).toBe(0)
    expect(ok.out).toContain('would run: gh release create v8127.18.1322 --repo example/rio-updates --title Rio 158.0.8127.18 (build 1322)')
    expect(ok.out).toContain('Rio-8127.18.1322.zip')
    write('Rio-8127.18.1322.zip', 'https://github.com/example/rio-updates/releases/latest/download/Rio-8127.18.1322.zip')
    const latest = run()
    expect(latest.status).toBe(1)
    expect(latest.out).toContain('appcast.xml does not name https://github.com/example/rio-updates/releases/download/v8127.18.1322/Rio-8127.18.1322.zip')
    write('Rio-158.0.8127.18.zip', 'https://github.com/example/rio-updates/releases/download/v8127.18.1322/Rio-158.0.8127.18.zip')
    const short = run()
    expect(short.status).toBe(1)
    expect(short.out).toContain("the update archive is 'Rio-158.0.8127.18.zip', not Rio-8127.18.1322.zip")
  })

  // The move from the self-signed release to Developer ID is one deliberate step, never a silent
  // change of the designated requirement.
  it('takes a new Developer ID requirement only with --new-identity', () => {
    const out = join(tmp, 'new-identity-package')
    const bin = join(tmp, 'new-identity-bin')
    mkdirSync(out, { recursive: true })
    mkdirSync(bin, { recursive: true })
    const selfSigned = `identifier "com.rio-test.app" and certificate root = H"${'0'.repeat(40)}"`
    const devid = 'identifier "com.rio-test.app" and anchor apple generic and certificate leaf[subject.OU] = TEAMID1234'
    const txt = (requirement) => `Rio 158.0.8127.18 (8127.18.1322)\nbundle id: com.rio-test.app\ndesignated requirement: ${requirement}\n`
    writeFileSync(join(tmp, 'new-identity-previous.txt'), txt(selfSigned))
    writeFileSync(
      join(bin, 'gh'),
      ['#!/bin/sh', 'case "$1 $2" in', '  "release list") echo 1 ;;', '  "release view") echo package.txt ;;', '  "release download")', '    while [ $# -gt 0 ]; do [ "$1" = --dir ] && dir=$2; shift; done', `    cp "${join(tmp, 'new-identity-previous.txt')}" "$dir/package.txt" ;;`, 'esac', ''].join('\n'),
      { mode: 0o755 }
    )
    const run = (requirement, args = []) => {
      writeFileSync(join(out, 'package.txt'), txt(requirement))
      const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
      const env = { ...base, PATH: `${bin}:${process.env.PATH}`, CLU_PACKAGE_ENV: join(tmp, 'none.env'), CLU_RELEASES_REPO: 'example/rio-updates', CLU_BUNDLE_ID: 'com.rio-test.app', CLU_SIGN_IDENTIFIER: 'com.rio-test.app' }
      const r = spawnSync(join(SCRIPTS, 'publish-release.sh'), ['--out', out, ...args], { cwd: REPO, env, encoding: 'utf8', timeout: 60_000 })
      return { status: r.status, out: `${r.stdout}${r.stderr}` }
    }
    const refused = run(devid)
    expect(refused.status).toBe(1)
    expect(refused.out).toContain('--new-identity for a deliberate move to Developer ID')
    // Past the identity, the stand-in package has no feed: that is the next refusal.
    const moved = run(devid, ['--new-identity'])
    expect(moved.out).toContain('new identity: the designated requirement moves')
    expect(moved.out).toContain("the package's feed is ''")
    expect(run(selfSigned, ['--new-identity']).out).toContain('--new-identity, but the designated requirement is the latest release')
    expect(run(`identifier "com.rio-test.app" and certificate root = H"${'1'.repeat(40)}"`, ['--new-identity']).out).toContain('--new-identity moves to a Developer ID requirement')
  })

  // Sparkle on the self-signed builds takes the first Developer ID build only when its archive verifies with the
  // EdDSA key those builds carry, so --new-identity checks that against the latest release's own archive.
  it.runIf(MAC)('with --new-identity, checks the archive against the EdDSA key of the latest release', () => {
    const dir = join(tmp, 'new-identity-key')
    const out = join(dir, 'out')
    const bin = join(dir, 'bin')
    for (const d of [out, bin, join(dir, 'old'), join(dir, 'new')]) mkdirSync(d, { recursive: true })
    const key = join(dir, 'ed.key')
    const pub = keygen(key)
    const otherPub = keygen(join(dir, 'other.key'))
    /** A release archive: Rio.app with just an Info.plist naming `edKey`. */
    const archive = (where, name, edKey) => {
      const app = join(where, 'Rio.app')
      rmSync(app, { recursive: true, force: true })
      mkdirSync(join(app, 'Contents'), { recursive: true })
      const ed = edKey ? `<key>SUPublicEDKey</key><string>${edKey}</string>` : ''
      writeFileSync(join(app, 'Contents', 'Info.plist'), `<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>CFBundleIdentifier</key><string>com.rio-test.app</string>${ed}</dict></plist>`)
      const zip = join(where, name)
      rmSync(zip, { force: true })
      execFileSync('ditto', ['-c', '-k', '--keepParent', app, zip])
      return zip
    }
    const self = `identifier "com.rio-test.app" and certificate root = H"${'0'.repeat(40)}"`
    const devid = 'identifier "com.rio-test.app" and anchor apple generic and certificate leaf[subject.OU] = TEAMID1234'
    const feed = 'https://github.com/example/rio-updates/releases/latest/download/appcast.xml'
    const txt = (requirement, version) => `Rio 158.0.8127.18 (${version})\nbundle id: com.rio-test.app\ndesignated requirement: ${requirement}\nfeed: ${feed}\nupdate archive: Rio-${version}.zip\n`
    writeFileSync(join(dir, 'previous.txt'), txt(self, '8127.18.1322'))
    writeFileSync(
      join(bin, 'gh'),
      ['#!/bin/sh', 'case "$1 $2" in', '  "release list") echo 1 ;;', '  "release view") printf "package.txt\\nRio-158.0.8127.18.zip\\n" ;;', '  "release download")',
        '    while [ $# -gt 0 ]; do [ "$1" = --dir ] && dir=$2; [ "$1" = --pattern ] && pat=$2; shift; done',
        `    if [ "$pat" = package.txt ]; then cp "${join(dir, 'previous.txt')}" "$dir/package.txt"; else cp "${join(dir, 'old', 'Rio-158.0.8127.18.zip')}" "$dir/"; fi ;;`,
        'esac', ''].join('\n'),
      { mode: 0o755 }
    )
    const version = '8127.18.1342'
    const url = `https://github.com/example/rio-updates/releases/download/v${version}/Rio-${version}.zip`
    const pack = (newKey, signWith = key, requirement = devid) => {
      const zip = archive(join(dir, 'new'), `Rio-${version}.zip`, newKey)
      copyFileSync(zip, join(out, `Rio-${version}.zip`))
      const bytes = readFileSync(zip)
      const item = appcastItem({ version, short: '158.0.8127.18', minSystem: '13.0', url, length: bytes.length, signature: signBytes(readSeed(signWith), bytes) })
      writeFileSync(join(out, 'appcast.xml'), buildAppcast(item, version))
      writeFileSync(join(out, 'Rio.dmg'), 'dmg')
      writeFileSync(join(out, 'package.txt'), txt(requirement, version))
    }
    const run = (args = ['--new-identity']) => {
      const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
      const env = { ...base, PATH: `${bin}:${process.env.PATH}`, CLU_PACKAGE_ENV: join(tmp, 'none.env'), CLU_RELEASES_REPO: 'example/rio-updates', CLU_BUNDLE_ID: 'com.rio-test.app', CLU_SIGN_IDENTIFIER: 'com.rio-test.app' }
      const r = spawnSync(join(SCRIPTS, 'publish-release.sh'), ['--out', out, ...args], { cwd: REPO, env, encoding: 'utf8', timeout: 60_000 })
      return { status: r.status, out: `${r.stdout}${r.stderr}` }
    }
    archive(join(dir, 'old'), 'Rio-158.0.8127.18.zip', pub)

    pack(pub)
    const ok = run()
    expect(ok.out).toContain("the archive verifies with the installed builds' EdDSA key")
    expect(ok.out).toContain('nothing published')
    expect(ok.status).toBe(0)

    // Every update must verify with the installed key, not only the identity move.
    pack(pub, key, self)
    const same = run([])
    expect(same.out).toContain("the archive verifies with the installed builds' EdDSA key")
    expect(same.status).toBe(0)
    pack(pub, join(dir, 'other.key'), self)
    const unverified = run([])
    expect(unverified.status).toBe(1)
    expect(unverified.out).toContain("the installed builds would refuse this update: the archive's EdDSA signature does not verify")

    pack(otherPub, join(dir, 'other.key'))
    expect(run().out).toContain('Sparkle takes a new signing identity or a new EdDSA key, never both')
    pack(pub, join(dir, 'other.key'))
    expect(run().out).toContain("the installed builds would refuse this update: the archive's EdDSA signature does not verify")
    pack(undefined)
    expect(run().out).toContain('carries no SUPublicEDKey')
    archive(join(dir, 'old'), 'Rio-158.0.8127.18.zip', undefined)
    pack(pub)
    expect(run().out).toContain("the app in the latest release's Rio-158.0.8127.18.zip carries no SUPublicEDKey")
  })

  it('package.sh and sign-dev.sh refuse a bundle id with no signing identifier', () => {
    const app = standIn(join(tmp, 'identity-pair'))
    const packaged = pkg(['--app', app, '--dry-run'], { CLU_BUNDLE_ID: 'com.rio-test.app' })
    expect(packaged.status).toBe(1)
    expect(packaged.out).toContain('CLU_BUNDLE_ID is set but CLU_SIGN_IDENTIFIER is not')
    const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
    const signed = spawnSync(join(SCRIPTS, 'sign-dev.sh'), ['--dry-run', app], { cwd: REPO, env: { ...base, CLU_PACKAGE_ENV: join(tmp, 'none.env'), CLU_BUNDLE_ID: 'com.rio-test.app' }, encoding: 'utf8', timeout: 60_000 })
    expect(signed.status).toBe(1)
    expect(`${signed.stdout}${signed.stderr}`).toContain('CLU_BUNDLE_ID is set but CLU_SIGN_IDENTIFIER is not')
  })
})

// No release on the releases repository has a package.txt yet, so the identity comes from the app in the
// latest release's own update archive.
describe.runIf(MAC)('publish-release.sh without package.txt in the latest release', () => {
  let dir
  beforeAll(() => {
    dir = mkdtempSync(join(tmpdir(), 'clu-publish-nopkg-'))
  })
  afterAll(() => rmSync(dir, { recursive: true, force: true }))

  it("compares the designated requirement with the app in the latest release's archive", () => {
    const out = join(dir, 'out')
    const bin = join(dir, 'bin')
    const old = join(dir, 'old')
    for (const d of [out, bin, join(old, 'Rio.app', 'Contents', 'MacOS')]) mkdirSync(d, { recursive: true })
    const app = join(old, 'Rio.app')
    writeFileSync(join(app, 'Contents', 'Info.plist'), '<?xml version="1.0" encoding="UTF-8"?><plist version="1.0"><dict><key>CFBundleIdentifier</key><string>com.rio-test.app</string><key>CFBundleExecutable</key><string>Rio</string></dict></plist>')
    copyFileSync('/usr/bin/true', join(app, 'Contents', 'MacOS', 'Rio'))
    // The self-signed releases' kind of requirement (an ad-hoc signature has only an implicit one).
    execFileSync('codesign', ['--force', '--sign', '-', '--identifier', 'com.rio-test.app', `-r=designated => identifier "com.rio-test.app" and certificate root = H"${'0'.repeat(40)}"`, app], { stdio: 'ignore' })
    const shown = spawnSync('codesign', ['-d', '-r-', app], { encoding: 'utf8' })
    const oldRequirement = `${shown.stdout}${shown.stderr}`.match(/^designated => (.*)$/m)?.[1] ?? ''
    expect(oldRequirement).not.toBe('')
    execFileSync('ditto', ['-c', '-k', '--keepParent', app, join(old, 'Rio-158.0.8127.18.zip')])
    writeFileSync(
      join(bin, 'gh'),
      ['#!/bin/sh', 'case "$1 $2" in', '  "release list") echo 1 ;;', '  "release view") printf "appcast.xml\\nRio-158.0.8127.18.zip\\nRio.dmg\\n" ;;', '  "release download")',
        '    while [ $# -gt 0 ]; do [ "$1" = --dir ] && dir=$2; [ "$1" = --pattern ] && pat=$2; shift; done',
        `    [ "$pat" = 'Rio-*.zip' ] && cp "${join(old, 'Rio-158.0.8127.18.zip')}" "$dir/" ;;`,
        'esac', ''].join('\n'),
      { mode: 0o755 }
    )
    const devid = 'identifier "com.rio-test.app" and anchor apple generic and certificate leaf[subject.OU] = TEAMID1234'
    const run = (requirement, args = []) => {
      writeFileSync(join(out, 'package.txt'), `Rio 158.0.8127.18 (8127.18.1342)\nbundle id: com.rio-test.app\ndesignated requirement: ${requirement}\n`)
      const base = Object.fromEntries(Object.entries(process.env).filter(([k]) => !k.startsWith('CLU_')))
      const env = { ...base, PATH: `${bin}:${process.env.PATH}`, CLU_PACKAGE_ENV: join(dir, 'none.env'), CLU_RELEASES_REPO: 'example/rio-updates', CLU_BUNDLE_ID: 'com.rio-test.app', CLU_SIGN_IDENTIFIER: 'com.rio-test.app' }
      const r = spawnSync(join(SCRIPTS, 'publish-release.sh'), ['--out', out, ...args], { cwd: REPO, env, encoding: 'utf8', timeout: 60_000 })
      return { status: r.status, out: `${r.stdout}${r.stderr}` }
    }
    const refused = run(devid)
    expect(refused.status).toBe(1)
    expect(refused.out).toContain('has no package.txt: comparing with the app in its Rio-158.0.8127.18.zip')
    expect(refused.out).toContain(`the latest release's is '${oldRequirement}' (--new-identity for a deliberate move to Developer ID)`)
    // Past the identity, the stand-in package has no feed: that is the next refusal.
    const moved = run(devid, ['--new-identity'])
    expect(moved.out).toContain(`new identity: the designated requirement moves from '${oldRequirement}'`)
    expect(moved.out).toContain("the package's feed is ''")
    expect(run(oldRequirement).out).toContain("the package's feed is ''")
    expect(run(`identifier "com.rio-test.app" and certificate root = H"${'1'.repeat(40)}"`, ['--new-identity']).out).toContain('--new-identity moves to a Developer ID requirement')
  })
})

describe('never the default browser', () => {
  it('has no code that sets the default browser or registers Rio with LaunchServices', () => {
    const files = execFileSync('git', ['ls-files', 'chromium/clu', 'chromium/patches', 'scripts', 'src'], { cwd: REPO, encoding: 'utf8' })
      .split('\n')
      .filter((f) => f && !f.endsWith('package.test.mjs'))
    const banned = /\bSetAsDefaultBrowser\(|\bSetAsDefaultClientForScheme\(|LSSetDefaultHandlerForURLScheme|setDefaultApplicationAtURL|--make-default-browser|lsregister[^\n]*\s-(f|R)\b/
    const hits = files.filter((f) => existsSync(join(REPO, f)) && banned.test(readFileSync(join(REPO, f), 'utf8')))
    expect(hits).toEqual([])
  })

  it('asks macOS only from the button the user presses (platform.requestDefaultBrowser, CluDefaultBrowser)', () => {
    const files = execFileSync('git', ['ls-files', 'chromium/clu', 'chromium/patches'], { cwd: REPO, encoding: 'utf8' })
      .split('\n')
      .filter((f) => f && !f.includes('browsertest'))
    const hits = files.filter((f) => existsSync(join(REPO, f)) && /StartSetAsDefault/.test(readFileSync(join(REPO, f), 'utf8')))
    expect(hits).toEqual(['chromium/clu/browser/ui/webui/clu_default_browser.cc'])
    const service = readFileSync(join(REPO, 'chromium/clu/browser/ui/webui/clu_default_browser.cc'), 'utf8')
    expect(service.match(/StartSetAsDefault/g)).toHaveLength(1)
    // Only CluPlatformHandler, the bridge's platform.requestDefaultBrowser, and the menu's Set as Default Browser row
    // (platform.setDefaultBrowser in CluWindowCommands, run only when the user picks it) call Request().
    const callers = files.filter((f) => existsSync(join(REPO, f)) && /CluDefaultBrowser::Get\(\)\.Request\(/.test(readFileSync(join(REPO, f), 'utf8')))
    expect(callers).toEqual(['chromium/clu/browser/ui/webui/clu_platform_handler.cc', 'chromium/clu/browser/ui/webui/clu_window_commands.cc'])
  })
})

describe.skipIf(!shellcheck)('packaging scripts', () => {
  it('are shellcheck-clean', () => {
    const files = ['fetch-sparkle.sh', 'package.sh', 'package-smoke.sh', 'update-smoke.sh'].map((f) => join(SCRIPTS, f))
    const r = spawnSync(shellcheck, ['-x', ...files], { encoding: 'utf8' })
    expect(`${r.stdout}${r.stderr}`).toBe('')
  })
})
