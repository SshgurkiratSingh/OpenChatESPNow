import settings from "../shared/settings.json";
import { BROADCAST, chatOf, type Command, type Message, type State } from "./model";

const contacts = [
  { mac: "02:51:10:22:01:10", name: "Riya Sharma", paired: true },
  { mac: "02:51:10:22:01:11", name: "Arjun Mehta", paired: true },
  { mac: "02:51:10:22:01:12", name: "Maya Rao", paired: false },
];
const [riya, arjun, maya] = contacts;
const item = (id: string, peer: string, body: string, outgoing = false, broadcast = false, unread = false): Message =>
  ({ id, peer, body, outgoing, broadcast, unread, status: outgoing ? "delivered" : "received" });

export const sample: State = {
  version: 1, revision: 1, name: "OpenChat Field Unit", mac: "02:51:10:22:01:23", keyReady: true,
  hardware: { controls: "rotary-gpio", oled: "SH1107", width: 128, height: 128, buzzerPreview: true },
  settings: { ...Object.fromEntries(settings.map((entry) => [entry.key, entry.default])), policy: 3 },
  radios: { esp: true, nrf: true, espSent: 27, nrfSent: 27, espFailed: 0, nrfFailed: 0 },
  pairSeconds: 0, nearby: [], contacts,
  messages: [
    item("1", maya.mac, "I’ll be at the south checkpoint around noon."),
    item("2", riya.mac, "How’s the link from the ridge?"),
    item("3", riya.mac, "Coming through clear. I have both radios enabled here.", true),
    item("4", arjun.mac, "Base camp is set up. Bring the spare battery when you come through.", false, false, true),
    item("5", arjun.mac, "Radio check complete. Channel 6 is clear.", false, true),
    item("6", riya.mac, "Perfect. Keep me posted when you reach the next checkpoint."),
    item("7", riya.mac, "Will do. Heading out in five.", true),
  ],
};

export function applyDemo(state: State, cmd: Command): State {
  const next = structuredClone(state);
  next.revision++;
  switch (cmd.op) {
    case "message.send": {
      const broadcast = cmd.mac === BROADCAST;
      next.messages.push({
        id: crypto.randomUUID(), peer: cmd.mac, body: cmd.body, outgoing: true, broadcast,
        unread: false, status: broadcast ? "sent" : "delivered",
      });
      next.messages = next.messages.slice(-next.settings.history);
      if (next.settings.policy !== 1) next.radios.espSent++;
      if (next.settings.policy === 1 || next.settings.policy === 3) next.radios.nrfSent++;
      break;
    }
    case "chat.read":
      for (const m of next.messages) if (chatOf(m) === cmd.mac) m.unread = false;
      break;
    case "contact.save": {
      const entry = next.contacts.find((c) => c.mac === cmd.mac);
      if (entry) entry.name = cmd.name;
      else if (next.settings.manualMac && next.contacts.length < 20) next.contacts.push({ mac: cmd.mac, name: cmd.name, paired: false });
      else throw new Error("Check manual MAC entry and available contact slots.");
      break;
    }
    case "contact.remove":
      next.contacts = next.contacts.filter((c) => c.mac !== cmd.mac);
      break;
    case "pair.start":
      next.pairSeconds = next.settings.pairWindow;
      next.nearby = [{ mac: "02:51:10:22:01:25", name: "OpenChat 0125", code: "562809", confirmed: false }];
      break;
    case "pair.confirm": {
      const peer = next.nearby.find((c) => c.mac === cmd.mac && c.code === cmd.code);
      if (!peer) throw new Error("Start pairing to find a nearby device.");
      const prior = next.contacts.find((c) => c.mac === peer.mac);
      if (prior) prior.paired = true;
      else if (next.contacts.length < 20) next.contacts.push({ ...peer, paired: true });
      else throw new Error("Contact list is full.");
      peer.confirmed = true;
      break;
    }
    case "pair.stop": next.pairSeconds = 0; next.nearby = []; break;
    case "settings.patch":
      Object.assign(next.settings, cmd.values);
      next.messages = next.messages.slice(-next.settings.history);
      break;
  }
  return next;
}
