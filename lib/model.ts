export const BROADCAST = "FF:FF:FF:FF:FF:FF";
export const MAX_MESSAGE = 140;
export type Contact = { mac: string; name: string; paired: boolean };
export type Message = { id: string; peer: string; body: string; outgoing: boolean; broadcast: boolean; unread: boolean; status: string };
export type Nearby = { mac: string; name: string; code: string; confirmed: boolean };
export type Controls = "five-way" | "rotary-gpio" | "rotary-i2c";
export type Hardware = { controls: Controls; oled: string; width: number; height: number; buzzerPreview: boolean };
export type State = {
  version: 1;
  revision: number;
  name: string;
  mac: string;
  keyReady: boolean;
  hardware?: Hardware;
  settings: Record<string, number>;
  radios: { esp: boolean; nrf: boolean; espSent: number; nrfSent: number; espFailed: number; nrfFailed: number };
  pairSeconds: number;
  nearby: Nearby[];
  contacts: Contact[];
  messages: Message[];
};
export type Command =
  | { op: "state.get"; revision?: number }
  | { op: "message.send"; mac: string; body: string }
  | { op: "chat.read"; mac: string }
  | { op: "contact.save"; mac: string; name: string }
  | { op: "contact.remove"; mac: string }
  | { op: "pair.start" | "pair.stop" }
  | { op: "pair.confirm"; mac: string; code: string }
  | { op: "settings.patch"; values: Record<string, number> }
  | { op: "buzzer.test" };

export function normalizeMac(input: string) {
  const value = input.trim();
  if (!/^(?:[\da-f]{12}|(?:[\da-f]{2}:){5}[\da-f]{2}|(?:[\da-f]{2}-){5}[\da-f]{2})$/i.test(value)) return "";
  const hex = value.replace(/[:-]/g, "").toUpperCase();
  if (hex === "000000000000" || parseInt(hex.slice(0, 2), 16) % 2) return "";
  return hex.match(/.{2}/g)!.join(":");
}

export const bytes = (text: string) => new TextEncoder().encode(text).length;
export const chatOf = (message: Message) => message.broadcast ? BROADCAST : message.peer;
export const initials = (name: string) => name.trim().split(/\s+/).slice(0, 2).map((word) => word[0]).join("").toUpperCase();
export const controlNames: Record<Controls, string> = {
  "five-way": "Five-way buttons",
  "rotary-gpio": "Rotary encoder",
  "rotary-i2c": "I²C rotary encoder",
};

export function supportsSetting(state: State, key: string, applies?: string) {
  if (!Object.prototype.hasOwnProperty.call(state.settings, key)) return false;
  if (applies === "rotary") return state.hardware?.controls === "rotary-gpio" || state.hardware?.controls === "rotary-i2c";
  if (applies === "rotary-gpio") return state.hardware?.controls === "rotary-gpio";
  return true;
}

export function isState(input: unknown): input is State {
  if (!input || typeof input !== "object") return false;
  const s = input as State;
  return s.version === 1 && Number.isSafeInteger(s.revision) && typeof s.name === "string"
    && typeof s.mac === "string" && typeof s.keyReady === "boolean" && Number.isFinite(s.pairSeconds)
    && (s.hardware === undefined || (
      !!s.hardware && Object.hasOwn(controlNames, s.hardware.controls) && typeof s.hardware.oled === "string"
      && Number.isSafeInteger(s.hardware.width) && Number.isSafeInteger(s.hardware.height)
      && typeof s.hardware.buzzerPreview === "boolean"))
    && !!s.settings && typeof s.settings === "object" && Object.values(s.settings).every(Number.isFinite)
    && typeof s.radios?.esp === "boolean" && typeof s.radios?.nrf === "boolean"
    && Array.isArray(s.contacts) && s.contacts.every((c) => typeof c?.mac === "string" && typeof c.name === "string")
    && Array.isArray(s.nearby) && s.nearby.every((p) => typeof p?.mac === "string" && typeof p.name === "string" && typeof p.code === "string")
    && Array.isArray(s.messages) && s.messages.every((m) => typeof m?.id === "string" && typeof m.body === "string"
      && typeof m.peer === "string" && typeof m.status === "string" && typeof m.outgoing === "boolean");
}
