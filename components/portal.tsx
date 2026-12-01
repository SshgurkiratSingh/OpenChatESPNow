"use client";

import { useEffect, useRef, useState, type FormEvent, type ReactNode } from "react";
import {
  Activity, Antenna, ArrowLeft, Bluetooth, Check, CheckCheck, ChevronRight, CircleAlert,
  Cpu, Fingerprint, Globe2, LockKeyhole, Menu, MessageSquare, Plus, RadioTower, RefreshCw,
  Search, Send, Settings2, Signal, Unplug, UserRound, UsersRound, X,
} from "lucide-react";
import schema from "../shared/settings.json";
import { Bridge } from "../lib/bridge";
import { applyDemo, sample } from "../lib/demo";
import { BROADCAST, MAX_MESSAGE, bytes, chatOf, initials, normalizeMac, type Command, type Contact, type Nearby, type State } from "../lib/model";

const navigation = [
  ["Messages", MessageSquare], ["Broadcast", RadioTower], ["Contacts", UsersRound],
  ["Pair devices", Fingerprint], ["Radio status", Activity], ["Settings", Settings2],
] as const;
type Page = typeof navigation[number][0];
const description: Record<Page, string> = {
  Messages: "Direct chats with your nearby devices.",
  Broadcast: "Send a message to devices on your network.",
  Contacts: "Manage the MAC addresses saved on your handheld.",
  "Pair devices": "Find another OpenChat handheld and compare pairing codes.",
  "Radio status": "Inspect the two radio links on your handheld.",
  Settings: "Manage radio, messaging, pairing and handset preferences.",
};
const groups = [...new Set(schema.map((s) => s.group))];
const policies = schema.find((s) => s.key === "policy")!.choices!;

function Avatar({ name, mac, size = "" }: { name: string; mac: string; size?: string }) {
  const tone = parseInt(mac.slice(-2), 16) % 4;
  return <span className={`avatar tone-${tone} ${size}`}>
    {mac === BROADCAST ? <RadioTower size={20} /> : initials(name) || <UserRound size={18} />}
  </span>;
}

function Dialog({ title, close, children }: { title: string; close: () => void; children: ReactNode }) {
  const ref = useRef<HTMLDialogElement>(null);
  useEffect(() => { ref.current?.showModal(); }, []);
  return <dialog ref={ref} onCancel={(event) => { event.preventDefault(); close(); }} className="dialog" aria-labelledby="dialog-title">
    <div className="dialog-heading"><h2 id="dialog-title">{title}</h2><button type="button" className="icon-button" aria-label="Close" onClick={close}><X size={20} /></button></div>
    {children}
  </dialog>;
}

function SettingPanel({ state, active, save }: { state: State; active: boolean; save: (values: Record<string, number>) => Promise<boolean> }) {
  const [group, setGroup] = useState(groups[0]);
  const [search, setSearch] = useState("");
  const [values, setValues] = useState<Record<string, number>>({});
  const [saving, setSaving] = useState(false);
  const visible = schema.filter((item) => search ? `${item.group} ${item.label}`.toLowerCase().includes(search.toLowerCase()) : item.group === group);
  const count = Object.keys(values).length;
  const valid = Object.entries(values).every(([key, value]) => {
    const item = schema.find((entry) => entry.key === key)!;
    return Number.isInteger(value) && value >= (item.min ?? 0) && value <= (item.max ?? (item.choices?.length ?? 2) - 1);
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
    <div className="section-heading"><div><h2>Handheld preferences</h2><p>{schema.length} configurable settings</p></div>
      <label className="search"><Search size={17} /><input placeholder="Find a setting" aria-label="Find a setting" value={search} onChange={(e) => setSearch(e.target.value)} /></label>
    </div>
    <div className="tabs" aria-label="Setting categories">
      {groups.map((title) => <button type="button" className={group === title && !search ? "current" : ""} onClick={() => { setGroup(title); setSearch(""); }} key={title}>{title}</button>)}
    </div>
    <form onSubmit={async (event) => {
      event.preventDefault();
      if (!valid) return;
      setSaving(true);
      if (await save(values)) setValues({});
      setSaving(false);
    }}>
      <div className="setting-list">
        {visible.map((item) => {
          const value = values[item.key] ?? state.settings[item.key] ?? item.default;
          return <label className="setting-row" key={item.key}>
            <span>{item.label}{item.unit && <small>{item.unit}</small>}</span>
            {item.choices ? <select value={value} disabled={!active || saving} onChange={(e) => stage(item.key, Number(e.target.value))}>
              {item.choices.map((name, i) => <option key={name} value={i}>{name}</option>)}
            </select> : item.toggle ? <input type="checkbox" className="switch" checked={!!value} disabled={!active || saving}
              onChange={(e) => stage(item.key, Number(e.target.checked))} />
              : <input className="number" type="number" required min={item.min} max={item.max} value={Number.isNaN(value) ? "" : value} disabled={!active || saving}
                onChange={(e) => stage(item.key, e.target.valueAsNumber)} />}
          </label>;
        })}
        {!visible.length && <p className="empty">No matching settings.</p>}
      </div>
      <footer className="setting-footer"><span>{count ? `${count} unsaved ${count === 1 ? "change" : "changes"}` : "Settings are stored on the handheld."}</span>
        {count > 0 && <button type="button" className="button secondary" onClick={() => setValues({})} disabled={saving}>Discard</button>}
        <button type="submit" className="button primary" disabled={!count || !valid || !active || saving}>{saving ? "Saving…" : "Save settings"}</button>
      </footer>
    </form>
  </section>;
}

export default function Portal() {
  const [page, setPage] = useState<Page>("Messages");
  const [demo, setDemo] = useState(sample);
  const [live, setLive] = useState<State | null>(null);
  const [mode, setMode] = useState<"demo" | "device">("demo");
  const [link, setLink] = useState<"idle" | "connecting" | "ready" | "lost">("idle");
  const [sideOpen, setSideOpen] = useState(false);
  const [mobileThread, setMobileThread] = useState(false);
  const [selected, setSelected] = useState(sample.contacts[0].mac);
  const [query, setQuery] = useState("");
  const [drafts, setDrafts] = useState<Record<string, string>>({});
  const [status, setStatus] = useState<{ text: string; error?: boolean } | null>(null);
  const [working, setWorking] = useState(false);
  const [modal, setModal] = useState<"new" | "contact" | "pair" | "remove" | null>(null);
  const [editing, setEditing] = useState<Contact | null>(null);
  const [candidate, setCandidate] = useState<Nearby | null>(null);
  const [address, setAddress] = useState("");
  const [contactName, setContactName] = useState("");
  const [pairUntil, setPairUntil] = useState(0);
  const [now, setNow] = useState(0);
  const bridge = useRef<Bridge | null>(null);
  const operation = useRef(false);
  const revision = useRef(0);
  const viewer = useRef<HTMLDivElement>(null);
  const demoMode = mode === "demo";
  const state = demoMode ? demo : live;
  const active = demoMode || link === "ready";
  const thread = page === "Broadcast" ? BROADCAST : selected;
  const profile = state?.contacts.find((c) => c.mac === thread);
  const name = thread === BROADCAST ? "Network broadcast" : profile?.name || thread || "Conversation";
  const draft = drafts[thread] || "";
  const history = state?.messages.filter((m) => chatOf(m) === thread) || [];
  const pairing = !!state?.pairSeconds;
  const seconds = Math.max(0, Math.ceil((pairUntil - now) / 1000));

  useEffect(() => () => bridge.current?.disconnect(), []);
  useEffect(() => {
    if (!status || status.error) return;
    const timer = setTimeout(() => setStatus(null), 4500);
    return () => clearTimeout(timer);
  }, [status]);
  useEffect(() => {
    if (viewer.current) viewer.current.scrollTop = viewer.current.scrollHeight;
  }, [thread, history.length]);
  useEffect(() => {
    if (!pairing) { setPairUntil(0); return; }
    const current = Date.now();
    setNow(current);
    setPairUntil(current + (state?.pairSeconds ?? 0) * 1000);
    const timer = setInterval(() => setNow(Date.now()), 1000);
    return () => clearInterval(timer);
  }, [pairing, state?.pairSeconds]);
  useEffect(() => {
    if (demoMode && pairing && pairUntil && !seconds) setDemo((prev) => applyDemo(prev, { op: "pair.stop" }));
  }, [demoMode, pairing, pairUntil, seconds]);
  useEffect(() => {
    if (link !== "ready") return;
    const timer = setInterval(() => {
      const connection = bridge.current;
      if (!connection?.connected || connection.busy || operation.current || document.hidden) return;
      void connection.request({ op: "state.get", revision: revision.current }).then(({ state }) => {
        if (state && bridge.current === connection && connection.connected) {
          revision.current = state.revision;
          setLive(state);
        }
      }).catch(() => undefined);
    }, 2500);
    return () => clearInterval(timer);
  }, [link]);

  async function connect() {
    if (link === "connecting") return;
    setLink("connecting");
    setStatus(null);
    const connection = new Bridge(() => {
      setLink("lost");
      setStatus({ text: "Bluetooth disconnected. Reopen Phone bridge on the handheld to reconnect.", error: true });
    });
    bridge.current = connection;
    try {
      const device = await connection.connect();
      revision.current = device.revision;
      setLive(device);
      setDrafts({});
      setMobileThread(false);
      setSelected(device.contacts[0]?.mac || device.messages.find((m) => !m.broadcast)?.peer || "");
      setMode("device");
      setLink("ready");
      setStatus({ text: `Connected to ${device.name}.` });
    } catch (error) {
      setLink(mode === "demo" ? "idle" : "lost");
      setStatus({ text: error instanceof Error ? error.message : String(error), error: true });
    }
  }

  async function run(command: Command, success?: string) {
    if (!active || operation.current) return false;
    operation.current = true;
    setWorking(true);
    try {
      if (demoMode) setDemo(applyDemo(demo, command));
      else {
        const connection = bridge.current;
        if (!connection?.connected) throw new Error("Connect to the handheld first.");
        const result = await connection.request(command);
        const update = command.op === "state.get" ? result
          : await connection.request({ op: "state.get", revision: revision.current }).catch(() => null);
        if (update?.state && bridge.current === connection && connection.connected) {
          revision.current = update.state.revision;
          setLive(update.state);
        }
        if (!update) {
          setStatus({ text: "The handheld accepted the command. The workspace will sync on its next update." });
          return true;
        }
      }
      if (success) setStatus({ text: success });
      return true;
    } catch (error) {
      setStatus({ text: error instanceof Error ? error.message : String(error), error: true });
      return false;
    } finally {
      operation.current = false;
      setWorking(false);
    }
  }

  function changePage(next: Page) {
    setPage(next);
    setSideOpen(false);
    if (next === "Broadcast" && state?.messages.some((m) => m.broadcast && m.unread)) void run({ op: "chat.read", mac: BROADCAST });
  }
  function openChat(mac: string) {
    setSelected(mac);
    setMobileThread(true);
    changePage("Messages");
    setModal(null);
    if (state?.messages.some((m) => chatOf(m) === mac && m.unread)) void run({ op: "chat.read", mac });
  }
  function contactForm(contact: Contact | null) {
    setStatus(null);
    setEditing(contact);
    setAddress(contact?.mac || "");
    setContactName(contact?.name || "");
    setModal("contact");
  }
  async function addContact(event: FormEvent) {
    event.preventDefault();
    const mac = normalizeMac(address);
    if (!mac || mac === state?.mac || !contactName.trim() || bytes(contactName.trim()) > 30) {
      setStatus({ error: true, text: "Enter a valid peer MAC and a name up to 30 UTF-8 bytes." });
      return;
    }
    if (await run({ op: "contact.save", mac, name: contactName.trim() }, "Contact saved.")) setModal(null);
  }
  async function send(event: FormEvent) {
    event.preventDefault();
    if (!thread || !draft.trim() || bytes(draft.trim()) > MAX_MESSAGE) return;
    if (await run({ op: "message.send", mac: thread, body: draft.trim() }, demoMode ? "Demo message sent." : "Message queued on handheld."))
      setDrafts((prev) => ({ ...prev, [thread]: "" }));
  }

  const chatMap = new Map<string, { mac: string; title: string; preview: string; unread: number }>();
  if (state) {
    for (const m of [...state.messages].reverse()) {
      const mac = chatOf(m);
      if (mac === BROADCAST) continue;
      const found = chatMap.get(mac);
      if (found) found.unread += Number(m.unread);
      else chatMap.set(mac, { mac, title: state.contacts.find((c) => c.mac === mac)?.name || mac, preview: m.body, unread: Number(m.unread) });
    }
    for (const c of state.contacts) if (!chatMap.has(c.mac)) chatMap.set(c.mac, { mac: c.mac, title: c.name, preview: "Start a conversation", unread: 0 });
  }
  const chats = [...chatMap.values()].filter((c) => `${c.title} ${c.mac} ${c.preview}`.toLowerCase().includes(query.toLowerCase()));
  const unread = state?.messages.filter((m) => m.unread && !m.broadcast).length || 0;
  const connectedText = link === "ready" ? "Connected" : demoMode ? "Demo workspace" : "Disconnected";
  const policy = policies[state?.settings.policy ?? 0];

  return <div className="shell">
    {sideOpen && <button className="scrim" aria-label="Close navigation" onClick={() => setSideOpen(false)} />}
    <aside className={`sidebar ${sideOpen ? "expanded" : ""}`}>
      <div className="brand"><span className="brand-symbol"><RadioTower size={22} strokeWidth={2.3} /></span><span>OpenChat</span></div>
      <div className="nav-label">WORKSPACE</div>
      <nav aria-label="Workspace">
        {navigation.map(([label, Icon]) => <button type="button" className={page === label ? "active" : ""} aria-current={page === label ? "page" : undefined}
          key={label} onClick={() => changePage(label)}><Icon size={19} strokeWidth={1.75} />{label}{label === "Messages" && unread > 0 && <span className="nav-count">{unread}</span>}</button>)}
      </nav>
      <div className="side-bottom">
        <div className="side-radio"><div className="side-radio-title"><Signal size={17} /><span>Radio links</span></div>
          <div><span>ESP-NOW</span><span className={state?.radios.esp ? "ready" : ""}>{state?.radios.esp ? "Ready" : "Offline"}</span></div>
          <div><span>nRF24</span><span className={state?.radios.nrf ? "ready" : ""}>{state?.radios.nrf ? "Ready" : "Offline"}</span></div>
        </div>
        <div className="sidebar-device"><Cpu size={19} /><span>OpenChat ESP32</span><small>v1</small></div>
      </div>
    </aside>
    <div className="workspace">
      <header className="topbar">
        <div className="top-left"><button type="button" className="icon-button mobile-menu" onClick={() => setSideOpen(!sideOpen)} aria-label="Open navigation"><Menu size={22} /></button>
          <span>Workspace</span><ChevronRight size={15} /><strong>{page}</strong>
        </div>
        <div className="top-actions"><span className={`connection ${link === "ready" ? "linked" : ""}`}><i />{connectedText}</span>
          {link === "ready" ? <button className="button primary connect" type="button" onClick={() => {
            bridge.current?.disconnect();
            setLink("lost");
            setStatus({ text: "Bluetooth disconnected." });
          }}><Unplug size={17} />Disconnect</button>
            : <button className="button primary connect" type="button" disabled={link === "connecting"} onClick={connect}><Bluetooth size={17} />{link === "connecting" ? "Connecting…" : "Connect device"}</button>}
        </div>
      </header>
      <main>
        <div className="page-heading">
          <div><h1>{page}</h1><p>{description[page]}</p></div>
          {page === "Messages" && <button className="button secondary" type="button" disabled={!active} onClick={() => setModal("new")}><Plus size={19} />New message</button>}
          {page === "Contacts" && <button className="button primary" type="button" disabled={!active || !state?.settings.manualMac} onClick={() => contactForm(null)}><Plus size={19} />Add contact</button>}
          {page === "Pair devices" && <button className="button primary" type="button" disabled={!active || working || !state?.keyReady} onClick={() => void run({ op: pairing ? "pair.stop" : "pair.start" })}><Fingerprint size={18} />{pairing ? "Stop pairing" : "Start pairing"}</button>}
          {page === "Radio status" && <button className="button secondary" type="button" disabled={!active || working} onClick={() => void run({ op: "state.get" }, "Radio status refreshed.")}><RefreshCw size={17} />Refresh</button>}
        </div>
        {demoMode ? <div className="banner"><span className="banner-icon"><Bluetooth size={17} /></span>
          <div><strong>Demo mode</strong><span> Connect your handheld for live messaging. On its OLED, open Phone bridge and press OK.</span></div>
        </div> : link === "lost" ? <div className="banner"><CircleAlert size={18} /><div><strong>Handheld offline.</strong> Reconnect to resume live messaging.</div>
          <button className="button secondary compact" type="button" onClick={() => { setMode("demo"); setDrafts({}); setSelected(demo.contacts[0]?.mac || ""); setStatus(null); }}>Open demo</button>
        </div> : !state?.keyReady && <div className="banner"><LockKeyhole size={18} /><strong>Set the shared group key over USB to enable messaging.</strong></div>}
        {status && <div className={`toast ${status.error ? "error" : ""}`} role={status.error ? "alert" : "status"}>
          {status.error ? <CircleAlert size={18} /> : <Check size={18} />}<span>{status.text}</span>
          <button type="button" className="icon-button" aria-label="Dismiss message" onClick={() => setStatus(null)}><X size={17} /></button>
        </div>}
        {(page === "Messages" || page === "Broadcast") && <section className={`panel messaging ${page === "Broadcast" ? "broadcast" : ""} ${mobileThread ? "thread-open" : ""}`}>
          {page === "Messages" && <div className="conversations">
            <div className="conversations-title"><h2>Conversations</h2><span>{chatMap.size}</span></div>
            <label className="search"><Search size={17} /><input aria-label="Search conversations" placeholder="Search conversations" value={query} onChange={(e) => setQuery(e.target.value)} /></label>
            <div className="people">{chats.map((chat) => <button type="button" className={`person ${chat.mac === selected ? "selected" : ""}`} aria-pressed={chat.mac === selected}
              key={chat.mac} onClick={() => openChat(chat.mac)}>
              <Avatar name={chat.title} mac={chat.mac} /><span className="person-copy"><strong>{chat.title}</strong><small>{chat.preview}</small></span>
              {chat.unread > 0 && <span className="unread">{chat.unread}</span>}
            </button>)}
              {!chats.length && <p className="empty">{query ? "No matches." : "Add a contact to start chatting."}</p>}
            </div>
          </div>}
          <div className="thread">
            {thread ? <>
              <div className="thread-heading">
                {page === "Messages" && <button type="button" className="icon-button back" aria-label="Back to conversations" onClick={() => setMobileThread(false)}><ArrowLeft size={20} /></button>}
                <Avatar name={name} mac={thread} size="large" />
                <div className="thread-title"><h2>{name}</h2><span>{thread === BROADCAST ? "All nearby devices with your group key" : thread}</span></div>
                <span className="secured"><LockKeyhole size={14} />{state?.keyReady ? "Group encrypted" : "Key required"}</span>
              </div>
              <div className="message-log" ref={viewer} role="log" aria-label="Message history">
                <div className="timeline"><span />{demoMode ? "Demo conversation" : "Message history"}<span /></div>
                {!history.length && <div className="blank-thread"><MessageSquare size={24} /><p>{thread === BROADCAST ? "No broadcasts yet." : "Start the conversation."}</p></div>}
                {history.map((message) => <div key={message.id} className={`message ${message.outgoing ? "outgoing" : "incoming"}`}>
                  {message.broadcast && !message.outgoing && <small>{state?.contacts.find((c) => c.mac === message.peer)?.name || message.peer}</small>}
                  <div className="bubble">{message.body}</div>
                  {message.outgoing && <span className={`delivery ${message.status === "failed" ? "failed" : ""}`}>
                    {message.status === "delivered" ? <CheckCheck size={15} /> : message.status === "failed" ? <CircleAlert size={14} /> : <Check size={14} />}
                    {message.status.charAt(0).toUpperCase() + message.status.slice(1)}
                  </span>}
                </div>)}
              </div>
              <form className="compose" onSubmit={send}>
                <div className="compose-row">
                  <textarea rows={1} aria-label={thread === BROADCAST ? "Broadcast message" : "Message"} value={draft} placeholder={thread === BROADCAST ? "Write a broadcast…" : "Write a message…"}
                    disabled={!active || !state?.keyReady} onChange={(e) => setDrafts((prev) => ({ ...prev, [thread]: e.target.value }))}
                    onKeyDown={(e) => { if (e.key === "Enter" && !e.shiftKey && !e.nativeEvent.isComposing) { e.preventDefault(); e.currentTarget.form?.requestSubmit(); } }} />
                  <button className="button primary send" type="submit" disabled={!active || working || !state?.keyReady || !draft.trim() || bytes(draft.trim()) > MAX_MESSAGE}><Send size={17} />{thread === BROADCAST ? "Broadcast" : "Send"}</button>
                </div>
                <div className="compose-meta"><span><Antenna size={15} />{policy}</span><span className={bytes(draft.trim()) > MAX_MESSAGE ? "danger" : ""}>{bytes(draft.trim())} / {MAX_MESSAGE} bytes</span></div>
              </form>
            </> : <div className="blank-thread"><MessageSquare size={28} /><h2>Select a conversation</h2><p>Choose a contact to write a message.</p></div>}
          </div>
        </section>}
        {page === "Contacts" && <section className="panel directory">
          <div className="section-heading"><div><h2>Saved contacts</h2><p>{state?.contacts.length || 0} of 20 slots used</p></div></div>
          {state?.contacts.map((contact) => <div className="directory-row" key={contact.mac}>
            <Avatar name={contact.name} mac={contact.mac} /><div><strong>{contact.name}</strong><small>{contact.mac}</small></div>
            <span className={`tag ${contact.paired ? "ready" : ""}`}>{contact.paired ? "Paired" : "Manual MAC"}</span>
            <button type="button" className="button secondary compact" disabled={!active} onClick={() => contactForm(contact)}>Edit</button>
            <button type="button" className="button secondary compact" onClick={() => openChat(contact.mac)}>Message</button>
          </div>)}
          {!state?.contacts.length && <p className="empty">No contacts saved. Add a MAC or pair a nearby device.</p>}
        </section>}
        {page === "Pair devices" && <section className="panel directory">
          <div className="section-heading"><div><h2>Nearby handhelds</h2><p>{pairing ? `Pairing open for ${seconds}s` : "Enable pairing on both devices to begin."}</p></div><Fingerprint size={25} /></div>
          {state?.nearby.map((peer) => <div className="directory-row" key={peer.mac}>
            <Avatar name={peer.name} mac={peer.mac} /><div><strong>{peer.name}</strong><small>{peer.mac}</small></div>
            {state.contacts.some((c) => c.mac === peer.mac && c.paired) ? <span className="tag ready">Paired</span> : <button type="button" className="button secondary compact" disabled={!active || peer.confirmed} onClick={() => { setCandidate(peer); setModal("pair"); }}>{peer.confirmed ? "Awaiting peer" : "Compare code"}</button>}
          </div>)}
          {!state?.nearby.length && <p className="empty">{pairing ? "Listening for nearby devices…" : "No active pairing session."}</p>}
        </section>}
        {page === "Radio status" && state && <div className="radio-grid">
          {([
            { label: "ESP-NOW", ready: state.radios.esp, sent: state.radios.espSent, failed: state.radios.espFailed, channel: state.settings.espChannel, Icon: Signal },
            { label: "nRF24", ready: state.radios.nrf, sent: state.radios.nrfSent, failed: state.radios.nrfFailed, channel: state.settings.nrfChannel, Icon: Antenna },
          ]).map(({ label, ready, sent, failed, channel, Icon }) => <section className="panel radio-card" key={label}>
            <div className="section-heading"><span className="radio-icon"><Icon size={24} /></span><span className={`tag ${ready ? "ready" : ""}`}>{ready ? "Ready" : "Offline"}</span></div>
            <h2>{label}</h2><p>Channel {channel}</p><dl><div><dt>Transmissions</dt><dd>{sent}</dd></div><div><dt>Errors</dt><dd>{failed}</dd></div></dl>
          </section>)}
          <section className="panel radio-card wide"><div><h2>Transport policy</h2><p>{policy}</p></div><button type="button" className="button secondary" onClick={() => changePage("Settings")}><Settings2 size={17} />Radio settings</button></section>
        </div>}
        {page === "Settings" && state && <SettingPanel key={mode} state={state} active={active} save={(values) => run({ op: "settings.patch", values }, "Settings saved.")} />}
        <footer className="workspace-footer"><span><Globe2 size={15} />Off-grid messenger</span><span>{demoMode ? "Sample data" : state?.mac || "Handheld offline"}</span></footer>
      </main>
    </div>
    {modal === "new" && <Dialog title="New message" close={() => setModal(null)}>
      <p>Choose a contact to start a direct conversation.</p>
      {state?.contacts.map((c) => <button key={c.mac} type="button" className="person" onClick={() => openChat(c.mac)}><Avatar name={c.name} mac={c.mac} /><span className="person-copy"><strong>{c.name}</strong><small>{c.mac}</small></span></button>)}
      {!state?.contacts.length && <button className="button primary" type="button" disabled={!state?.settings.manualMac} onClick={() => contactForm(null)}><Plus size={18} />Add a contact</button>}
    </Dialog>}
    {modal === "contact" && <Dialog title={editing ? "Edit contact" : "Add contact"} close={() => setModal(null)}>
      <form className="dialog-form" onSubmit={addContact}>
        <label>Name<input required maxLength={30} value={contactName} onChange={(e) => setContactName(e.target.value)} placeholder="Contact name" /></label>
        <label>ESP-NOW MAC<input required readOnly={!!editing} value={address} onChange={(e) => setAddress(e.target.value)} placeholder="02:00:00:00:00:01" maxLength={17} /></label>
        {status?.error && <p className="danger" role="alert">{status.text}</p>}
        <div className="dialog-actions">{editing && <button type="button" className="button secondary" onClick={() => setModal("remove")}>Remove</button>}
          <button className="button primary" type="submit" disabled={!active || working}>Save contact</button></div>
      </form>
    </Dialog>}
    {modal === "remove" && editing && <Dialog title="Remove contact" close={() => setModal(null)}>
      <p>Remove {editing.name} from saved contacts?</p>
      {status?.error && <p className="danger" role="alert">{status.text}</p>}
      <div className="dialog-actions"><button className="button secondary" type="button" onClick={() => setModal("contact")}>Cancel</button>
        <button className="button primary" type="button" disabled={!active || working} onClick={async () => { if (await run({ op: "contact.remove", mac: editing.mac }, "Contact removed.")) setModal(null); }}>Remove contact</button></div>
    </Dialog>}
    {modal === "pair" && candidate && <Dialog title="Compare pairing codes" close={() => setModal(null)}>
      <p>On {candidate.name}, select this handheld in Pair nearby. Confirm only if both codes match.</p>
      <div className="pair-code">{candidate.code}</div>
      {status?.error && <p className="danger" role="alert">{status.text}</p>}
      <button className="button primary" type="button" disabled={!active || working} onClick={async () => {
        if (await run({ op: "pair.confirm", mac: candidate.mac, code: candidate.code }, demoMode ? "Demo contact paired." : "Confirmation sent. Waiting for the peer.")) setModal(null);
      }}><Check size={18} />Codes match</button>
    </Dialog>}
  </div>;
}
