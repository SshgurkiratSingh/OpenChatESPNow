"use client";

import { useState } from "react";
import { Antenna, Check, ChevronRight, Fingerprint, Gauge, MessageSquare, Monitor, Search, Volume2 } from "lucide-react";
import schema from "../shared/settings.json";
import { controlNames, supportsSetting, type State } from "../lib/model";

const allGroups = [...new Set(schema.map((item) => item.group))];
const groupIcons = {
  Radio: Antenna,
  Messaging: MessageSquare,
  Pairing: Fingerprint,
  "Display & keypad": Monitor,
  "Rotary encoder": Gauge,
  Sound: Volume2,
};

type Props = {
  state: State;
  active: boolean;
  demo: boolean;
  working: boolean;
  save: (values: Record<string, number>) => Promise<boolean>;
  testBuzzer: () => Promise<boolean>;
};

export function SettingPanel({ state, active, demo, working, save, testBuzzer }: Props) {
  const [group, setGroup] = useState(allGroups[0]);
  const [search, setSearch] = useState("");
  const [values, setValues] = useState<Record<string, number>>({});
  const available = schema.filter((item) => supportsSetting(state, item.key, item.applies));
  const groups = allGroups.filter((title) => available.some((item) => item.group === title));
  const term = search.trim().toLowerCase();
  const visible = available.filter((item) => term ? `${item.group} ${item.label}`.toLowerCase().includes(term) : item.group === group);
  const count = Object.keys(values).length;
  const valid = Object.entries(values).every(([key, value]) => {
    const item = available.find((entry) => entry.key === key);
    return item && Number.isInteger(value) && value >= (item.min ?? 0) && value <= (item.max ?? (item.choices?.length ?? 2) - 1);
  });
  function stage(key: string, value: number) {
    setValues((before) => {
      const next = { ...before };
      if (value === state.settings[key]) delete next[key];
      else next[key] = value;
      return next;
    });
  }
  return <section className="panel settings-panel">
    <div className="section-heading settings-heading">
      <div><h2>Handheld preferences</h2><p>{available.length} settings{state.hardware ? ` · ${controlNames[state.hardware.controls]}` : ""}</p></div>
      <label className="search"><Search size={17} /><input placeholder="Find a setting" aria-label="Find a setting" value={search} onChange={(e) => setSearch(e.target.value)} /></label>
    </div>
    <div className="settings-body">
      <nav className="settings-nav" aria-label="Setting categories">
        {groups.map((title) => {
          const Icon = groupIcons[title as keyof typeof groupIcons];
          const selected = group === title && !term;
          return <button type="button" aria-pressed={selected} className={selected ? "active" : ""} onClick={() => { setGroup(title); setSearch(""); }} key={title}>
            {Icon && <Icon size={17} />}<span>{title}</span><ChevronRight className="setting-chevron" size={14} />
          </button>;
        })}
      </nav>
      <form className="setting-form" onSubmit={async (event) => {
        event.preventDefault();
        if (count && valid && await save(values)) setValues({});
      }}>
        <div className="setting-section-title">
          <div><h3>{term ? "Search results" : group}</h3><p>{term ? `${visible.length} matches` : group === "Sound" ? "Key clicks, alerts and buzzer hardware" : `${visible.length} options`}</p></div>
          {!term && group === "Sound" && state.hardware?.buzzerPreview && <button className="button secondary compact" type="button"
            disabled={!active || working || !state.settings.buzzerEnabled || count > 0} onClick={() => void testBuzzer()}>
            <Volume2 size={16} />{demo ? "Play demo tone" : "Test buzzer"}
          </button>}
        </div>
        <div className="setting-list">
          {visible.map((item) => {
            const v = values[item.key] ?? state.settings[item.key];
            const disabled = !active || working;
            return <label className={`setting-row ${values[item.key] !== undefined ? "edited" : ""}`} key={item.key}>
              <span>{item.label}{item.unit && <small>{item.unit}</small>}</span>
              {item.choices ? <select value={v} disabled={disabled} onChange={(e) => stage(item.key, Number(e.target.value))}>
                {item.choices.map((name, i) => <option key={name} value={i}>{name}</option>)}
              </select> : item.toggle ? <input type="checkbox" className="switch" checked={!!v} disabled={disabled}
                onChange={(e) => stage(item.key, Number(e.target.checked))} />
                : <input className="number" type="number" min={item.min} max={item.max} required value={Number.isNaN(v) ? "" : v} disabled={disabled}
                  onChange={(e) => stage(item.key, e.target.valueAsNumber)} />}
            </label>;
          })}
          {!visible.length && <p className="empty">No matching settings.</p>}
        </div>
        <footer className="setting-footer"><span aria-live="polite">{count ? `${count} unsaved ${count === 1 ? "change" : "changes"}` : demo ? "Demo settings" : "Synced from handheld"}</span>
          {!!count && <button type="button" className="button secondary" onClick={() => setValues({})} disabled={working}>Discard</button>}
          <button type="submit" className="button primary" disabled={!count || !valid || !active || working}><Check size={16} />Save settings</button>
        </footer>
      </form>
    </div>
  </section>;
}
