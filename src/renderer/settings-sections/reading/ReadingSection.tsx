// Reader and page translation in the app settings' Advanced tab: Reader's look, whether Rio
// offers to translate, into what, and the languages and sites a profile always or never translates.
import { useCallback, useEffect, useState } from 'react'
import type { TranslateRule, TranslateRules } from '../../../shared/ipc/reading'
import { languageName, READER_FONTS, READER_KEYS, READER_TEXT_SIZES, READER_THEMES, READER_WIDTHS, TRANSLATE_OFFER_KEY, TRANSLATE_TARGET_KEY } from '../../../shared/reading'
import { clu } from '../../common/clu'
import { Button, Card, Row } from '../../common/controls'
import { invoke } from '../../common/invoke'
import { SwitchRow } from '../../internal/settings/panes/parts'
import { ProfilePicker, SettingSelect } from '../data/parts/fields'
import { useSettingsProfile } from '../data/parts/profile'
import { FONT_LABELS, THEME_LABELS, WIDTH_LABELS } from './labels'

const choices = <T extends string>(list: readonly T[], labels: Record<T, string>) => list.map((value) => ({ value, label: labels[value] }))

export function ReaderSection() {
  return (
    <Card>
      <SettingSelect settingKey={READER_KEYS.font} scope="global" label="Font" choices={choices(READER_FONTS, FONT_LABELS)} />
      <SettingSelect settingKey={READER_KEYS.size} scope="global" label="Text size" choices={READER_TEXT_SIZES.map((n) => ({ value: n, label: String(n) }))} />
      <SettingSelect settingKey={READER_KEYS.width} scope="global" label="Column width" choices={choices(READER_WIDTHS, WIDTH_LABELS)} />
      <SettingSelect settingKey={READER_KEYS.theme} scope="global" label="Colors" choices={choices(READER_THEMES, THEME_LABELS)} />
    </Card>
  )
}

const RULE_TEXT: Record<TranslateRule, (value: string) => string> = {
  'always-language': (v) => `Always translate ${languageName(v)}`,
  'never-language': (v) => `Never translate ${languageName(v)}`,
  'never-site': (v) => `Never translate ${v}`
}

function RuleList({ profileId }: { profileId: string }) {
  const [rules, setRules] = useState<TranslateRules | null>(null)
  const [error, setError] = useState(false)
  const load = useCallback(async () => {
    const r = await invoke(clu().translate.rules({ profileId }))
    if (r.ok) setRules(r.value)
    setError(!r.ok)
  }, [profileId])
  useEffect(() => {
    void load()
  }, [load])
  const remove = async (rule: TranslateRule, value: string) => {
    const r = await invoke(clu().translate.removeRule({ profileId, rule, value }))
    if (r.ok) await load()
    else setError(true)
  }
  if (error) {
    return (
      <p className="clu-settings-error" role="alert">
        The translation rules could not be read or changed.
      </p>
    )
  }
  if (!rules) return null
  const rows: [TranslateRule, string][] = [
    ...rules.always.map((v): [TranslateRule, string] => ['always-language', v]),
    ...rules.never.map((v): [TranslateRule, string] => ['never-language', v]),
    ...rules.sites.map((v): [TranslateRule, string] => ['never-site', v])
  ]
  if (rows.length === 0) return null
  return (
    <Card role="group" aria-label="Translation rules">
      {rows.map(([rule, value]) => (
        <Row key={`${rule} ${value}`} label={RULE_TEXT[rule](value)}>
          <Button aria-label={`Remove: ${RULE_TEXT[rule](value)}`} onClick={() => void remove(rule, value)}>
            Remove
          </Button>
        </Row>
      ))}
    </Card>
  )
}

export function TranslationSection() {
  const { profileId } = useSettingsProfile()
  const [languages, setLanguages] = useState<readonly string[] | null>(null)
  useEffect(() => {
    let live = true
    void invoke(clu().translate.languages({})).then((r) => {
      if (live) setLanguages(r.ok ? r.value.languages : [])
    })
    return () => {
      live = false
    }
  }, [])
  const into = [{ value: '', label: 'Automatic' }, ...(languages ?? []).map((value) => ({ value, label: languageName(value) })).sort((a, b) => a.label.localeCompare(b.label))]
  if (languages?.length === 0) {
    return (
      <Card>
        <Row label="Translate pages" hint="Rio translates on the Mac itself, which needs macOS 26 or later." />
      </Card>
    )
  }
  return (
    <>
      <Card>
        <SwitchRow settingKey={TRANSLATE_OFFER_KEY} label="Offer to translate pages in languages you don’t read" note="Pages are translated on this Mac; their text stays here." />
        <SettingSelect settingKey={TRANSLATE_TARGET_KEY} scope="global" label="Translate into" choices={into} />
        <Row label="Languages on this Mac" hint="macOS keeps them under General, Language & Region, Translation Languages.">
          <Button onClick={() => void clu().translate.openLanguageSettings({})}>Open System Settings</Button>
        </Row>
        <ProfilePicker hint="Whose rules are listed below." />
      </Card>
      {profileId ? <RuleList key={profileId} profileId={profileId} /> : null}
    </>
  )
}
